// Client-side session setup state machine: the Capability Exchange and
// Connection Finalization phases that follow the Client Info PDU.
//
// Reference: docs/spec/capabilities.md section 12 (the S0..S6 state machine),
// [MS-RDPBCGR] 1.3.1.1 phase 8 and 3.2.5.3.13..3.2.5.3.22.
//
// This machine sits above ConnectMachine. It consumes complete inbound MCS Send
// Data PDUs (already decrypted by the security layer, already TPKT-framed) and
// produces the client PDUs, each wrapped in its own MCS Send Data frame.
//
// Enhanced RDP Security note (docs/spec/security-layer.md section 1.3): under
// TLS/CredSSP there is no RDP security header on any PDU except Client Info and
// licensing, so the share control header follows the MCS payload directly.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/capabilities.h"
#include "rtsc/proto/multimon.h"

namespace rtsc::proto {

// States S0..S6 of capabilities.md section 12.1.
enum class SessionPhase : uint8_t {
    kInit,              // S0: before the licensing phase completes
    kWaitDemandActive,  // S1: waiting for the Demand Active PDU
    kConfirmSent,       // S2: Confirm Active sent, finalization batch emitted
    kFinalizing,        // S3: waiting for the server's Synchronize/Control/FontMap
    kActive,            // S4: Font Map received, the session is usable
    kDeactivated,       // S5: Deactivate All received
    kClosed,            // S6: connection dropped
};

const char* to_string(SessionPhase phase);

// Logon information reported by the server's Save Session Info PDU
// ([MS-RDPBCGR] 2.2.10.1.1). Only the pieces this client can use are kept:
// the session id and the domain/user of INFOTYPE_LOGON_LONG, and the
// auto-reconnect cookie of INFOTYPE_LOGON_EXTENDED_INFO.
struct SaveSessionInfo {
    bool has_logon = false;
    uint32_t session_id = 0;
    std::string domain;
    std::string user_name;

    bool has_auto_reconnect_cookie = false;
    uint32_t auto_reconnect_version = 0;
    uint32_t auto_reconnect_logon_id = 0;
    std::vector<uint8_t> auto_reconnect_random;  // 16 bytes when present
};

// Parses the Save Session Info body, i.e. the bytes after the 18-byte share
// data header. Unknown infoTypes are ignored (Status::Ok, nothing recorded);
// a malformed body is rejected without touching `out`. INFOTYPE_LOGON (v1) is
// not decoded: modern servers send LOGON_LONG or LOGON_EXTENDED_INFO.
Status ParseSaveSessionInfo(const uint8_t* data, size_t size,
                            SaveSessionInfo& out);

// Builds the body of a LOGON_LONG Save Session Info PDU (2.2.10.1.1.2) for the
// server role. `domain` and `user` are UTF-8; they are encoded as null-
// terminated UTF-16LE. Returns an empty vector when a string is invalid UTF-8
// or exceeds the v1 field limits (52 / 512 bytes).
std::vector<uint8_t> EncodeSaveSessionInfoLogon(uint32_t session_id,
                                                const std::string& domain,
                                                const std::string& user);

// Builds the body of a LOGON_EXTENDED_INFO Save Session Info PDU
// (2.2.10.1.1.4) carrying LOGON_EX_AUTORECONNECTCOOKIE: the server-supplied
// ARC_SC_PRIVATE_PACKET (cbLen 28, version, logon id, 16 random bytes). The
// client stores it for a later reconnect.
std::vector<uint8_t> EncodeSaveSessionInfoCookie(uint32_t version,
                                                 uint32_t logon_id,
                                                 const uint8_t random[16]);

struct SessionSetupState {
    SessionPhase phase = SessionPhase::kInit;
    uint16_t user_channel_id = 0;
    uint16_t server_channel_id = 0;  // Demand Active pduSource
    uint32_t share_id = 0;
    CapabilitySetList server_capabilities;
    // The desktop size the server actually granted, taken from the bitmap
    // capability set of the Demand Active PDU. The client advertises its own
    // size, but the server's answer is authoritative for a lossless 1:1 view.
    uint16_t desktop_width = 0;
    uint16_t desktop_height = 0;
    // The server's Bitmap Capability Set preferredBitsPerPixel ([MS-RDPBCGR]
    // 2.2.7.1.2). This is the session color depth and decides whether TS_COLOR
    // fields carry palette indices (<=8bpp) or RGB components. Zero means "not
    // yet seen in the Demand Active".
    uint16_t server_preferred_bpp = 0;
    // The server's advertised Input capability flags (TS_INPUT_CAPABILITYSET
    // inputFlags, [MS-RDPBCGR] 2.2.7.1.6). Gates client input features the
    // server did not accept, e.g. PTRFLAGS_HWHEEL MUST NOT be sent unless
    // INPUT_FLAG_MOUSE_HWHEEL (0x0100) is set.
    uint16_t server_input_flags = 0;
    // Multi-monitor layout reported by the server's optional Monitor Layout PDU
    // (2.2.12.1). Empty until that PDU arrives; a single-monitor session never
    // sends it, so the client keeps its single-surface path.
    bool has_monitor_layout = false;
    std::vector<MonitorDef> monitors;
    // Last Set Error Info PDU, if any (recorded but does not change the state).
    bool has_error_info = false;
    uint32_t error_info = 0;
    // The last Save Session Info PDU (2.2.10.1.1): logon identity and the
    // auto-reconnect cookie. Does not change the session phase.
    SaveSessionInfo logon_info;
    std::string error;  // populated when phase == kClosed due to a failure
};

// One step's output: the client PDUs to send (each already MCS-framed) and the
// resulting session status.
struct SessionStep {
    std::vector<std::vector<uint8_t>> to_send;
    bool active = false;  // reached S4
    bool failed = false;
    std::string error;
};

class SessionSetupMachine {
 public:
    struct Config {
        uint16_t user_channel_id = 0;  // from Attach User Confirm
        uint16_t io_channel_id = 0;    // from Server Network Data
        uint16_t desktop_width = 1280;
        uint16_t desktop_height = 1024;
        uint16_t color_depth = 24;
        std::string source_descriptor = "RTSC";
        // RemoteApp (RAIL) session: only then may the Confirm Active carry
        // TS_RAIL_CAPS ([MS-RDPERP]; mstsc sets it via remoteapplicationmode).
        bool rail_mode = false;
        // [MS-RDPBCGR] 2.2.1.17: send the Client Persistent Key List PDU during
        // Connection Finalization. Empty when no persistent cache exists; it
        // still tells the server the client supports the exchange.
        bool persistent_key_list_enabled = true;
        // Directory holding the persistent bitmap cache files (RDP8bmp format).
        // Read at startup to populate the Persistent Key List PDU; empty
        // disables disk persistence.
        std::string bitmap_cache_dir;
        // Audio redirection: claim TS_SOUND_CAPABILITYSET so the server streams
        // audio on the rdpsnd static virtual channel.
        bool audio_redirect = false;
    };

    explicit SessionSetupMachine(const Config& config);

    // Enters S1 (waiting for Demand Active). Call once the licensing phase is
    // done, i.e. right after the Client Info PDU has been sent.
    void Start();

    // Consumes a complete inbound PDU (TPKT-framed MCS Send Data) and returns
    // the client PDUs to send.
    SessionStep OnPdu(const uint8_t* data, size_t size);

    const SessionSetupState& state() const { return state_; }
    // Test hook: lets a test seed server capability flags without replaying a
    // full handshake. Production code never mutates state_ from outside.
    void SetServerInputFlagsForTest(uint16_t flags) {
        state_.server_input_flags = flags;
    }
    bool active() const { return state_.phase == SessionPhase::kActive; }

 private:
    SessionStep Fail(const std::string& reason);

    // S1: a Demand Active PDU -> build Confirm Active + the finalization batch.
    SessionStep HandleDemandActive(const uint8_t* data, size_t size);
    // S2/S3: dispatch on the share PDU type.
    SessionStep HandleSharePdu(const uint8_t* data, size_t size);

    // Wraps a slow-path data payload into an MCS Send Data frame.
    std::vector<uint8_t> FrameDataPdu(ShareDataPduType type,
                                      const std::vector<uint8_t>& payload) const;

    Config config_;
    SessionSetupState state_;
    bool confirm_sent_ = false;
    // True once a Confirm Active has already been emitted, i.e. this machine is
    // re-running the activation after a Deactivation-Reactivation Sequence.
    // [MS-RDPBCGR] 1.3.1.3 excludes the Persistent Key List PDU from that re-run.
    bool reactivated_ = false;
};

}  // namespace rtsc::proto
