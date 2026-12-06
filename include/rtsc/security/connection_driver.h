// Connection driver: ties the protocol state machine (ConnectMachine) and the
// security layer (SecurityLayer) into one in-memory byte pump.
//
// Reference: docs/spec/security-integration.audit-a.md section 5.1.
//
// The driver owns no socket. Start() emits the first plaintext PDU; OnData()
// consumes whatever the peer sent and returns the next bytes to send. That
// makes the whole connection sequence (X.224 -> TLS -> CredSSP -> EUAR -> MCS ->
// Client Info) drivable from a test vector, a capture replay, or a socket loop.
//
// The precise hand-off point matters and is fixed here:
//   * X.224 Connection Request / Confirm travel in the clear.
//   * After the Confirm selects an external protocol, the security layer runs.
//   * MCS Connect Initial and everything after it is sent through the layer.
//
// A plaintext TPKT framer is kept separately from the security layer because
// before the handshake there is no encryption to hide the TPKT header, and
// after it the security layer returns whole frames itself.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/proto/connect_machine.h"
#include "rtsc/proto/licensing_machine.h"
#include "rtsc/proto/session_setup.h"
#include "rtsc/security/security_layer.h"
#include "rtsc/security/standard_rdp_security.h"

namespace rtsc::security {

struct DriverStep {
    std::vector<uint8_t> to_send;  // bytes for the socket (possibly empty)
    bool done = false;             // Client Info PDU has been sent
    bool active = false;           // session reached S4 (Font Map received)
    bool failed = false;
    std::string error;
};

class ConnectionDriver {
 public:
    ConnectionDriver(proto::ConnectMachine::Config machine_config,
                     proto::ConnectMachine::Credentials credentials,
                     Config security_config);

    // Move-only: owns the security layer (a unique_ptr) and the machine.
    ConnectionDriver(ConnectionDriver&&) = default;
    ConnectionDriver& operator=(ConnectionDriver&&) = default;
    ConnectionDriver(const ConnectionDriver&) = delete;
    ConnectionDriver& operator=(const ConnectionDriver&) = delete;

    // Test hook: install a scripted TLS transport in the security layer the
    // driver builds when the handshake starts.
    void SetTlsTransportForTest(std::unique_ptr<tls::TlsTransport> tls) {
        tls_for_test_ = std::move(tls);
    }

    // Test hook: pretend the server's Demand Active PDU advertised these input
    // capability flags. The override is consulted even before a session exists,
    // so a capability-gated encoder can be unit-tested without a handshake peer.
    void SetServerInputFlagsForTest(uint16_t flags) {
        server_input_flags_override_ = flags;
        server_input_flags_override_valid_ = true;
    }

    // Test hook: put the driver in the post-attach, pre-active state in which
    // SendApplicationPdu/SendChannelPdu accept data (both channel ids are
    // non-zero). Without it those senders correctly refuse, and a unit test of
    // the encoder contract would see zero writes. Production never sets it.
    void SetChannelIdsForTest(uint16_t user_channel_id,
                              uint16_t io_channel_id) {
        machine_.state().user_channel_id = user_channel_id;
        machine_.state().io_channel_id = io_channel_id;
        // The senders read the cached member, not the machine state, so both
        // must move together.
        io_channel_id_ = io_channel_id;
    }

    // Emits the X.224 Connection Request (plaintext).
    DriverStep Start();

    // Consumes bytes from the peer and returns the next bytes to send.
    DriverStep OnData(const uint8_t* data, size_t size);

    proto::ConnectMachine& machine() { return machine_; }
    SecurityLayer* security() { return security_.get(); }
    bool security_active() const { return security_ != nullptr; }

    // batch795: the licensing phase. Licensing runs before the session can go
    // active, so a failure here is the first thing an operator needs when a
    // session never comes up. Null before the machine is created (pre-Client
    // Info); callers must treat that as "not started".
    const proto::LicenseState* licensing_state() const {
        return licensing_ ? &licensing_->state() : nullptr;
    }
    const std::string& phase_name() const;

    // Standard RDP Security (PROTOCOL_RDP) is selected instead of the external
    // TLS/CredSSP security layer. Exposed for diagnostics and tests.
    bool standard_rdp() const { return standard_rdp_; }
    StandardRdpSecurity* standard_security() { return standard_.get(); }

    // Wraps an application-level PDU for the post-active data plane (e.g. a
    // Fast-Path input PDU). Both security models place it in an MCS Send Data
    // Request on the I/O channel; under Standard RDP Security the request is
    // then RC4-encrypted when enabled, under TLS/CredSSP it goes through the
    // security layer framed the same way. Returns empty when the session is not
    // ready.
    std::vector<uint8_t> SendApplicationPdu(const std::vector<uint8_t>& pdu);

    // Wraps a static virtual channel message for the post-active data plane.
    // `pdu` is the channel payload (CHANNEL_PDU_HEADER + channel PDU). Under
    // both security models it is placed in an MCS Send Data Request on
    // `channel_id`; under Standard RDP Security the request is then
    // RC4-encrypted when enabled. Returns empty when the session is not ready.
    std::vector<uint8_t> SendChannelPdu(uint16_t channel_id,
                                        const std::vector<uint8_t>& pdu);

    // The handler receives each inbound PDU once the session is active (i.e.
    // after the capability exchange / connection finalization completed). The
    // graphics layer uses it to consume bitmap / pointer updates. This is the
    // I/O channel's handler: PDUs whose MCS channel id equals io_channel_id_.
    void SetSessionPduHandler(
        std::function<void(const std::vector<uint8_t>&)> handler) {
        session_pdu_handler_ = std::move(handler);
    }

    // Registers a handler for inbound PDUs on a static virtual channel (any
    // MCS channel id other than the I/O channel). The handler receives the raw
    // MCS Send Data PDU bytes (transport header included). A PDU on an
    // unregistered channel is counted and dropped, never handed to the graphics
    // handler: a virtual channel must not be mistaken for graphics data.
    void SetChannelHandler(
        uint16_t channel_id,
        std::function<void(const uint8_t*, size_t)> handler) {
        channel_handlers_[channel_id] = std::move(handler);
    }

    // Removes a static virtual-channel handler and its map entry. Returns true
    // only when a registered channel id was erased.
    bool EraseChannelHandler(uint16_t channel_id) {
        return channel_handlers_.erase(channel_id) != 0;
    }

    // Test hook: deliver one static virtual-channel message to the registered
    // handler, exactly as OnData does for a post-active MCS Send Data PDU.
    void DeliverChannelPduForTest(uint16_t channel_id,
                                  const std::vector<uint8_t>& user_data) {
        auto it = channel_handlers_.find(channel_id);
        if (it == channel_handlers_.end() || !it->second) return;
        it->second(user_data.data(), user_data.size());
    }

    // Test hook: the MCS channel ids assigned to the advertised static virtual
    // channels, in advertisement order. Production reads them from the Server
    // Network Data during the join; a unit test that never joined has none.
    void SeedStaticChannelsForTest(std::vector<uint16_t> ids) {
        machine_.state().static_virtual_channels = std::move(ids);
    }
    size_t unrouted_channel_count() const { return unrouted_channel_count_; }

    // Test hook: observe whether a map key exists independently of whether its
    // callable is empty. This distinguishes true unregister from a tombstone.
    bool HasChannelHandlerForTest(uint16_t channel_id) const {
        return channel_handlers_.find(channel_id) != channel_handlers_.end();
    }

    // Maps a static virtual channel name (as advertised in the Client Network
    // Data, in order) to the MCS channel id the server assigned in the Server
    // Network Data. The ids are assigned in the order the client listed the
    // channels, so name[i] corresponds to static_virtual_channels[i]. Returns 0
    // when the name was not advertised or the server did not assign a matching
    // id.
    uint16_t ChannelIdForName(const std::string& name) const;

    // The MCS user channel id the server assigned in the Attach User Confirm
    // ([MS-RDPBCGR] 2.2.5.1.1.1). Zero before the attach user exchange
    // completes; outbound Send Channel PDUs (SendChannelPdu) are dropped while
    // it is still zero, so a diagnostics print of this value separates a
    // "join never completed" gap from a "security-layer drop".
    uint16_t user_channel_id() const {
        return machine_.state().user_channel_id;
    }

    bool session_active() const { return session_ != nullptr && session_->active(); }

    // Whether the server advertised INPUT_FLAG_MOUSE_HWHEEL (0x0100) in the
    // Demand Active Input capability set. False before the Demand Active PDU is
    // processed; [MS-RDPBCGR] forbids sending PTRFLAGS_HWHEEL otherwise.
    bool server_supports_hwheel() const {
        if (session_ == nullptr) return false;
        return (session_->state().server_input_flags &
                proto::InputCapabilitySet::kInputFlagMouseHWheel) != 0;
    }

    // Whether the server advertised INPUT_FLAG_FASTPATH_INPUT2 in its Input
    // Capability Set. [MS-RDPBCGR] 2.2.7.1.4: a client that does not support
    // this flag "will not be able to use fast-path input"; a server that did
    // not set it expects the slow-path TS_INPUT_EVENT framing instead, so the
    // client must encode its keyboard/pointer events that way.
    bool server_supports_fastpath_input() const {
        if (session_ == nullptr) return false;
        return (session_->state().server_input_flags &
                proto::InputCapabilitySet::kInputFlagFastPathInput2) != 0;
    }

    // The shareId the server assigned in its Demand Active PDU
    // ([MS-RDPBCGR] 2.2.1.13.1), or 0 before the session is active. Every
    // client-to-server share data PDU must echo it; a client that sends 0 has
    // its PDU rejected by the server's share check.
    uint32_t share_id() const {
        if (session_ == nullptr) return 0;
        return session_->state().share_id;
    }

    // Whether the server advertised INPUT_FLAG_MOUSEX (0x0004) in its Input
    // Capability Set. X1/X2 buttons exist only in the Extended Mouse Event, so a
    // server that did not set this flag cannot decode them; the encoder must drop
    // those events. False before the Demand Active PDU is processed.
    bool server_supports_mousex() const {
        if (session_ == nullptr && !server_input_flags_override_valid_) {
            return false;
        }
        const uint16_t flags = server_input_flags_override_valid_
                                   ? server_input_flags_override_
                                   : session_->state().server_input_flags;
        return (flags & proto::InputCapabilitySet::kInputFlagMouseX) != 0;
    }

    // Whether the server advertised INPUT_FLAG_MOUSE_RELATIVE (0x0080) in its
    // Input Capability Set. False before the Demand Active PDU is processed;
    // [MS-RDPBCGR] forbids sending relative pointer deltas otherwise.
    bool server_supports_relative_mouse() const {
        if (session_ == nullptr && !server_input_flags_override_valid_) {
            return false;
        }
        const uint16_t flags = server_input_flags_override_valid_
                                   ? server_input_flags_override_
                                   : session_->state().server_input_flags;
        return (flags & proto::InputCapabilitySet::kInputFlagMouseRelative) != 0;
    }

    // Whether the server advertised INPUT_FLAG_UNICODE (0x0010) in its Input
    // Capability Set. [MS-RDPBCGR] 2.2.7.1.6: that flag "indicates support for
    // Unicode Keyboard Event notifications"; a server that did not set it can
    // only decode scancodes, so a TS_UNICODE_KEYBOARD_EVENT would be read as an
    // unknown event code and dropped. False before the Demand Active PDU is
    // processed. Same test-hook semantics as server_supports_mousex().
    bool server_supports_unicode() const {
        if (session_ == nullptr && !server_input_flags_override_valid_) {
            return false;
        }
        const uint16_t flags = server_input_flags_override_valid_
                                   ? server_input_flags_override_
                                   : session_->state().server_input_flags;
        return (flags & proto::InputCapabilitySet::kInputFlagUnicode) != 0;
    }

    // Whether the server advertised the Remote Programs capability set in the
    // Demand Active PDU. [MS-RDPERP] 3.3.5.1: a RAIL-capable server MUST include
    // it (together with the Window List set); a desktop session omits both, and
    // sending TS_RAIL_ORDER_EXEC there is answered by silence.
    bool server_supports_rail() const {
        if (session_ == nullptr) return false;
        const auto& sets = session_->state().server_capabilities.sets;
        for (const auto& set : sets) {
            if (set.type == proto::CapabilityType::kRail) return true;
        }
        return false;
    }

    // The desktop size the server granted, taken from the Demand Active bitmap
    // capability set. Before that PDU is processed this falls back to the size
    // the client advertised (machine_config_), so a caller can always size its
    // surface from the negotiated desktop.
    uint16_t desktop_width() const {
        if (session_ != nullptr && session_->state().desktop_width != 0) {
            return session_->state().desktop_width;
        }
        return static_cast<uint16_t>(machine_config_.desktop_width);
    }
    uint16_t desktop_height() const {
        if (session_ != nullptr && session_->state().desktop_height != 0) {
            return session_->state().desktop_height;
        }
        return static_cast<uint16_t>(machine_config_.desktop_height);
    }

    // The persistent bitmap cache directory the client advertised. Exposed so
    // the graphics pipeline can write received tiles back to the same location
    // the session setup machine reads on the next connection.
    const std::string& bitmap_cache_dir() const {
        return machine_config_.bitmap_cache_dir;
    }

    // The multi-monitor layout the server reported (Monitor Layout PDU,
    // 2.2.12.1). Empty for a single-monitor session.
    const std::vector<proto::MonitorDef>& monitors() const {
        static const std::vector<proto::MonitorDef> kEmpty;
        return session_ != nullptr ? session_->state().monitors : kEmpty;
    }
    bool has_monitor_layout() const {
        return session_ != nullptr && session_->state().has_monitor_layout;
    }

    // Logon identity / auto-reconnect cookie from the server's Save Session
    // Info PDU ([MS-RDPBCGR] 2.2.10.1.1). Empty until that PDU arrives.
    const proto::SaveSessionInfo& logon_info() const {
        static const proto::SaveSessionInfo kEmpty;
        return session_ != nullptr ? session_->state().logon_info : kEmpty;
    }

    // Last Set Error Info code from the server ([MS-RDPBCGR] 2.2.5.1.1). It
    // explains a disconnect the transport alone cannot describe.
    bool has_error_info() const {
        return session_ != nullptr && session_->state().has_error_info;
    }
    uint32_t error_info() const {
        return session_ != nullptr ? session_->state().error_info : 0;
    }

    // Prepares this driver for a reconnect attempt ([MS-RDPBCGR] 1.3.1.5).
    // Rebuilds the connection machine (a fresh join queue and channel ids) and
    // drops the per-session security/licensing/setup state. Static virtual
    // channel handlers and the session PDU handler stay registered: channel ids
    // are derived from the advertised name order and are stable across
    // reconnects. `cookie` is the 28-byte ARC_CS_PRIVATE_PACKET from the
    // previous session (empty for a plain retry).
    void ResetForReconnect(std::vector<uint8_t> cookie = {});

 private:
    DriverStep Fail(const std::string& reason);
    // Runs the security handshake with the buffered ciphertext; returns the
    // bytes to send (may be empty while more input is needed).
    DriverStep DriveSecurity(const uint8_t* data, size_t size);
    // Routes a post-Client-Info PDU to the licensing / session setup machine.
    void RoutePostConnect(const std::vector<uint8_t>& pdu, DriverStep& out);
    // Emits a post-connect PDU through whichever data plane is active.
    void AppendOutbound(const std::vector<uint8_t>& pdu, DriverStep& out);
    // Creates the licensing/session machines after Client Info was sent.
    void BeginPostClientInfo(DriverStep& out);
    // Parses TS_UD_SC_SEC1 out of an MCS Connect Response.
    bool CaptureServerSecurity(const std::vector<uint8_t>& frame,
                               std::string& why);

    proto::ConnectMachine machine_;
    proto::ConnectMachine::Config machine_config_;
    Config security_config_;
    std::unique_ptr<SecurityLayer> security_;
    std::unique_ptr<tls::TlsTransport> tls_for_test_;
    proto::ConnectMachine::Credentials credentials_;

    // Standard RDP Security (PROTOCOL_RDP) data plane. Mutually exclusive with
    // security_ (TLS/CredSSP).
    bool standard_rdp_ = false;
    std::unique_ptr<StandardRdpSecurity> standard_;

    // Post-Client-Info phase.
    std::unique_ptr<proto::LicensingMachine> licensing_;
    std::unique_ptr<proto::SessionSetupMachine> session_;
    std::function<void(const std::vector<uint8_t>&)> session_pdu_handler_;

    // Post-active routing: I/O channel id (from Server Network Data) and the
    // static virtual channel handlers. io_channel_id_ is latched once the MCS
    // connection response has been parsed.
    uint16_t io_channel_id_ = 0;
    // Test-only override for the server input capability flags (see
    // SetServerInputFlagsForTest). Production never sets it.
    uint16_t server_input_flags_override_ = 0;
    bool server_input_flags_override_valid_ = false;
    std::map<uint16_t, std::function<void(const uint8_t*, size_t)>> channel_handlers_;
    size_t unrouted_channel_count_ = 0;

    // Plaintext phase: accumulate bytes and peel complete TPKT frames. The
    // header is kept because ConnectMachine::OnData requires the whole frame.
    std::vector<uint8_t> plain_buf_;
    bool client_info_sent_ = false;
};

}  // namespace rtsc::security
