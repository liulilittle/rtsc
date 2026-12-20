// End-to-end RDP client: ties the connection driver (protocol + security) to
// the graphics pipeline and the window's input, so a socket loop plus a window
// is all a front-end needs.
//
// The connection driver already sequences X.224 -> TLS -> CredSSP -> MCS ->
// Client Info -> licensing -> capability exchange -> finalization. Once the
// session is active the driver hands every inbound PDU here, where Fast-Path
// and slow-path graphics updates are composited onto the surface. Window input
// is encoded back into Fast-Path input PDUs.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "rtsc/channel/rail_client.h"
#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpei_client.h"
#include "rtsc/client/graphics.h"
#include "rtsc/client/session_info.h"
#include "rtsc/net/transport.h"
#include "rtsc/proto/output.h"
#include "rtsc/security/connection_driver.h"
#include "rtsc/ui/window.h"

namespace rtsc::client {

class Client {
 public:
    // Static virtual channel name that carries the RDPEAI dynamic channel.
    static constexpr const char* kDefaultAudioInputChannelName = "rdpei";

    Client(security::ConnectionDriver driver, uint16_t width, uint16_t height);

    // Test hook: apply one decrypted post-session server PDU through the same
    // path Pump uses (Fast-Path or slow-path).
    void ApplyInboundPduForTest(const std::vector<uint8_t>& pdu) {
        OnSessionPdu(pdu);
    }

    // batch473 test hook: drop the per-session state the way Reconnect does.
    // Reconnect() itself needs a full handshake peer, so the reset is exposed
    // directly to keep it unit-testable.
    void ResetForReconnectForTest() { ResetForReconnect(); }
    bool RebindAudioInputForReconnectForTest() {
        return RebindAudioInputForReconnect();
    }

    // Test hook: seed the server input capability flags the way a Demand Active
    // PDU would, so a capability-gated encoder can be exercised without a full
    // handshake peer.
    void SetServerInputFlagsForTest(uint16_t flags) {
        driver_.SetServerInputFlagsForTest(flags);
    }

    // Test hook: install a scripted TLS transport before Connect().
    void SetTlsTransportForTest(std::unique_ptr<tls::TlsTransport> tls) {
        driver_.SetTlsTransportForTest(std::move(tls));
    }

    // Test hook: route one inbound static virtual-channel message (the MCS Send
    // Data user_data, i.e. CHANNEL_PDU_HEADER + payload) to the registered
    // handler for `channel_id`, exactly as ConnectionDriver::OnData does once
    // the session is active.
    void DeliverChannelPduForTest(uint16_t channel_id,
                                  const std::vector<uint8_t>& user_data) {
        driver_.DeliverChannelPduForTest(channel_id, user_data);
    }

    // Test hook: model the MCS channel ids the server assigned to the advertised
    // static virtual channels. Production gets them from the Server Network Data;
    // a unit test that has not run the join has none.
    void SeedStaticChannelsForTest(std::vector<uint16_t> ids) {
        driver_.SeedStaticChannelsForTest(std::move(ids));
    }

    // Registers a handler for inbound PDUs on a static virtual channel. The
    // handler receives the raw MCS Send Data PDU bytes. This only forwards to
    // the connection driver, which routes post-active PDUs by MCS channel id;
    // the I/O channel stays with the graphics handler installed at
    // construction.
    void RegisterChannel(uint16_t channel_id,
                         std::function<void(const uint8_t*, size_t)> handler) {
        driver_.SetChannelHandler(channel_id, std::move(handler));
    }

    // Removes the handler registered for a static virtual-channel id.
    bool UnregisterChannel(uint16_t channel_id) {
        return driver_.EraseChannelHandler(channel_id);
    }

    // Sets the function used to send complete rail channel messages. The
    // function receives the MCS channel id the server assigned to the rail
    // channel and the message (CHANNEL_PDU_HEADER + RAIL orders); it returns
    // false on a write failure. Must be called before StartRailChannel().
    void SetRailSender(
        std::function<bool(uint16_t, const std::vector<uint8_t>&)> send) {
        rail_send_ = std::move(send);
        rail_.SetReliableSendFn([this](const std::vector<uint8_t>& m) {
            if (rail_channel_id_ != 0 && rail_send_) {
                return rail_send_(rail_channel_id_, m);
            }
            return false;
        });
    }

    // The RAIL handler. The front-end installs an OrderHandler to react to the
    // inbound server orders (window move / minmax / taskbar / exec result /
    // get appid response, ...).
    channel::RailClient& rail() { return rail_; }

    // Sets the function used to send one static virtual-channel message
    // (CHANNEL_PDU_HEADER + payload) for a dynamic-channel client such as
    // DrdynvcClient. Same shape as SetRailSender: the front-end owns the
    // transport, so the session only encodes. Must be called before
    // InstallAudioInput().
    void SetChannelSender(
        std::function<void(uint16_t, const std::vector<uint8_t>&)> send) {
        channel_send_ = std::move(send);
    }
    void SetReliableChannelSender(
        std::function<bool(uint16_t, const std::vector<uint8_t>&)> send) {
        reliable_channel_send_ = std::move(send);
    }

    // Installs the RDPEAI microphone-redirection handler ([MS-RDPEAI] 2.1,
    // drdynvc "AUDIO_INPUT") on the static virtual channel whose name matches
    // `channel_name` (default "rdpei"). Returns a reference owned by this
    // Client; the device and sink are borrowed and must outlive it.
    channel::RdpeiClient& InstallAudioInput(
        channel::IAudioCaptureDevice* device, channel::IRdpeiDataSink* sink,
        const std::string& channel_name = kDefaultAudioInputChannelName);

    // Starts the audio-input channel: registers the handler on its static
    // channel id and runs the RDPEAI sequence (Start waits for the drdynvc caps
    // exchange). Returns false when the server did not advertise `channel_name`
    // or no sender was installed -- an unattached feature must fail closed
    // rather than silently capture nothing.
    bool StartAudioInput(uint32_t build_number = 0, uint32_t options = 0);

    bool audio_input_attached() const { return audio_input_attached_; }
    channel::RdpeiClient* audio_input() { return audio_input_.get(); }

    // Pulls one captured block from the RDPEAI device and streams it, exactly as
    // the session loop would. A no-op until StartAudioInput succeeded, so an
    // unattended feature cannot emit anything.
    void PumpAudioInput();

    // Resolves the rail static virtual channel id from the Server Network Data,
    // registers the RAIL handler on it and starts the RAIL session (Handshake +
    // ClientStatus). Returns the channel id, or 0 when the server did not assign
    // a rail channel. Call after Connect(), once the channel join completed.
    uint16_t StartRailChannel(uint32_t build_number = 0,
                              uint32_t client_flags = 0);

    // Launches the RemoteApp through TS_RAIL_ORDER_EXEC ([MS-RDPERP] 3.3.5.2.2.1).
    // This is what actually starts the published application: advertising RAIL
    // caps + INFO_RAIL without it leaves an empty desktop. Returns false when
    // the program is empty (ExeOrFile MUST be present) or the order cannot be
    // built; sends nothing in that case.
    bool LaunchRemoteApp(const std::u16string& program,
                         const std::u16string& working_dir,
                         const std::u16string& arguments);

    // Drives the connection sequence to the active session. Blocking.
    bool Connect(net::Transport& transport, std::string& error);

    // Drops the previous session's protocol state and re-runs the connection
    // sequence on `transport`, carrying the auto-reconnect cookie captured from
    // the previous session's Save Session Info PDU (if any). The window-facing
    // objects (graphics surface, statistics) are preserved; virtual channel
    // handlers stay registered. Returns like Connect().
    bool Reconnect(net::Transport& transport, std::string& error);

    // One read/process/write cycle after Connect(). Blocking. Returns false on
    // disconnect or a protocol failure.
    bool Pump(net::Transport& transport, std::string& error);

    // Reads until the transport is momentarily empty, applying every PDU that
    // arrived. A frame reaches the client as several PDUs -- the server tiles
    // the desktop into <=16 KB bands, one TS_GRAPHICS_UPDATE each -- so a loop
    // that pumps one read per iteration renders the bands in sequence and shows
    // a half-updated picture (the horizontal tear of a game without vertical
    // sync, most visible while dragging a window inside the session).
    //
    // Returns the number of reads that carried data (0 = nothing was queued),
    // or -1 on disconnect/protocol failure. Stops on the first bounded-wait
    // timeout (socket empty) or after `max_reads` reads, so a peer that streams
    // without pause cannot hold the caller. `error` is set only when it returns
    // -1.
    //
    // `reached_idle` is the honest signal the render loop needs: true only when
    // the loop stopped because the socket went quiet, false when the budget ran
    // out with data still queued. Presenting on a non-idle stop shows a partial
    // picture, which is exactly the tear this method exists to avoid; the caller
    // must keep pumping (and must not present) until idle.
    int PumpDrain(net::Transport& transport, std::string& error,
                  bool* reached_idle = nullptr, int max_reads = 512,
                  int time_budget_ms = 0);

    // Encodes a window input event as a Fast-Path input PDU.
    std::vector<uint8_t> EncodeInput(const ui::InputEvent& ev) const;

    // Slow-path TS_INPUT_EVENT encoding ([MS-RDPBCGR] 2.2.8.1.1). Used by
    // SendInput when the server did not advertise INPUT_FLAG_FASTPATH_INPUT2;
    // a caller that only wants the framing can call EncodeSlowPathInput.
    // Returns the complete TS_INPUT_PDU_DATA (numEvents + pad + events), which
    // for a wheel event carries every rotation chunk, matching the fast path.
    std::vector<uint8_t> EncodeSlowPathInput(const ui::InputEvent& ev) const;

    // Encodes the Secure Attention Sequence (Ctrl+Alt+Del) as a Fast-Path input
    // PDU: six scancode events (Ctrl down, Alt down, Delete down, Delete up,
    // Alt up, Ctrl up) in one PDU. mstsc triggers this from Ctrl+Alt+End.
    std::vector<uint8_t> EncodeCtrlAltDel() const;

    // Slow-path SAS / Pause encoders: same scancode sequences in
    // TS_INPUT_EVENT framing, for a server without INPUT_FLAG_FASTPATH_INPUT2.
    std::vector<uint8_t> EncodeSlowPathCtrlAltDel() const;
    std::vector<uint8_t> EncodeSlowPathPauseKey() const;

    // Sends an input event through the post-active application data plane
    // (TLS or Standard RDP Security). Returns false with `error` set on a
    // write failure. `encoded`, when non-null, reports whether the event
    // produced a PDU at all: a horizontal wheel the server did not advertise
    // is deliberately dropped by EncodeInput, and callers that report "sent"
    // counts must not treat that as a successful injection.
    bool SendInput(net::Transport& transport, const ui::InputEvent& ev,
                   std::string& error, bool* encoded = nullptr);

    // Sends a static virtual channel message (CHANNEL_PDU_HEADER + channel PDU)
    // through the post-active application data plane. Returns false with
    // `error` set on a write failure.
    bool SendChannelPdu(net::Transport& transport, uint16_t channel_id,
                        const std::vector<uint8_t>& pdu, std::string& error);

    // Sends the SAS over `transport` through the security layer. The framing
    // follows the server's INPUT_FLAG_FASTPATH_INPUT2 advertisement.
    // Returns false with `error` set on a write failure.
    bool SendCtrlAltDel(net::Transport& transport, std::string& error);

    // Sends the Pause/Break two-key sequence (Ctrl(EXTENDED1) + NumLock)
    // through the security layer, in fast-path or slow-path framing per the
    // server's capability. Returns false with `error` set on a write failure.
    bool SendPauseKey(net::Transport& transport, std::string& error);

    // Sends TS_FRAME_ACKNOWLEDGE_PDU ([MS-RDPRFX] 2.2.3.1) for a Frame Marker
    // this client has finished presenting. The server uses the acknowledgement
    // to pace how many frames it keeps in flight; without it the server can only
    // throttle the session as a whole, which the operator sees as the desktop
    // stuttering. `frame_id` is 0xFFFFFFFF to acknowledge every in-flight frame.
    // Returns false with `error` set on a write failure; a PDU the security
    // layer drops (no active share) is reported as success with nothing sent.
    bool SendFrameAcknowledge(net::Transport& transport, uint32_t frame_id,
                              std::string& error);

    ui::Surface& surface() { return graphics_.surface(); }
    GraphicsPipeline& graphics() { return graphics_; }
    bool active() const { return driver_.session_active(); }

    // batch499: writes the session's persistent bitmap cache tiles to disk using
    // the directory the connection advertised. The front-end calls this when
    // the session ends so the next connection can advertise the keys in its
    // Persistent Key List PDU. Returns false when no directory was configured
    // or a write failed.
    bool SavePersistentBitmapCache() {
        return graphics_.SavePersistentBitmapCache(
            driver_.bitmap_cache_dir());
    }

    // The desktop size the server granted (Demand Active). The front-end uses
    // this to size its window and surface so the default view is 1:1 lossless.
    uint16_t desktop_width() const { return driver_.desktop_width(); }
    uint16_t desktop_height() const { return driver_.desktop_height(); }
    security::ConnectionDriver& driver() { return driver_; }

    // The multi-monitor layout the server reported (Monitor Layout PDU,
    // 2.2.12.1). Empty for a single-monitor session.
    const std::vector<proto::MonitorDef>& monitors() const {
        return driver_.monitors();
    }
    bool has_monitor_layout() const { return driver_.has_monitor_layout(); }

    // Session statistics for the Connection information dialog. NoteFrame() is
    // called by the front-end after each Present(). NoteInputSent() is called
    // right before an input PDU is written to the transport; the round-trip is
    // then closed by the next inbound server data (NoteInboundData).
    void NoteFrame();
    double frames_per_second() const noexcept;
    void NoteInputSent();
    void NoteInboundData(size_t bytes);
    bool has_rtt() const noexcept { return has_rtt_; }
    double rtt_ms() const noexcept { return rtt_ms_; }
    double bandwidth_mbps() const noexcept;

    // Total inbound bytes since the session started, monotonic and never
    // windowed. bandwidth_mbps() divides by a short window, so a sparse
    // sample inflates it; this total is the honest "is the server actually
    // sending anything" measure.
    size_t inbound_bytes_total() const noexcept { return inbound_bytes_total_; }

    // Cumulative time spent inside Client::Pump (read + protocol decode), and
    // the number of Pump calls that actually got data. The session re-sends
    // the desktop on a fixed cadence, so this separates transport wait from
    // decode cost when diagnosing idle CPU.
    double pump_decode_ms() const noexcept { return pump_decode_ms_; }
    size_t pump_data_calls() const noexcept { return pump_data_calls_; }

    // Cumulative bytes written to the transport. Outbound volume is the honest
    // measure of whether the client is flooding the wire (and therefore
    // spending its time inside send()).
    size_t outbound_bytes_total() const noexcept { return outbound_bytes_total_; }

    // Cumulative wall time spent inside the transport read (Winsock select +
    // recv) and the number of reads. The decode timing starts after this, so
    // the pair separates transport cost from protocol cost.
    double read_ms() const noexcept { return read_ms_; }
    size_t read_calls() const noexcept { return read_calls_; }

    // The connection's activity id (generated once at construction), shown in
    // the dialog next to the UTC timestamp.
    const std::string& activity_id() const noexcept { return activity_id_; }

    // Number of PTRFLAGS_HWHEEL events dropped because the server did not
    // advertise INPUT_FLAG_MOUSE_HWHEEL in its Input Capability Set. Monotonic:
    // never reset. Gating is normal capability negotiation, not a protocol
    // failure, so the session is not disconnected; the count makes the drop
    // observable in diagnostics instead of silent.
    size_t dropped_hwheel_count() const noexcept {
        return dropped_hwheel_count_;
    }

    // Number of relative pointer events dropped because the server did not
    // advertise INPUT_FLAG_MOUSE_RELATIVE in its Input Capability Set.
    // Monotonic, never reset; same rationale as dropped_hwheel_count().
    size_t dropped_relative_mouse_count() const noexcept {
        return dropped_relative_mouse_count_;
    }

    // Number of X1/X2 button events dropped because the server did not advertise
    // INPUT_FLAG_MOUSEX in its Input Capability Set. Those buttons exist only in
    // the Extended Mouse Event (TS_POINTERX_EVENT / TS_FP_POINTERX_EVENT), so a
    // server that did not set the flag has no way to decode them. Monotonic,
    // never reset; same rationale as dropped_hwheel_count().
size_t dropped_extended_button_count() const noexcept {
            return dropped_extended_button_count_;
        }
    // Number of Unicode keyboard events dropped because the server did not
    // advertise INPUT_FLAG_UNICODE (0x0010) in its Input Capability Set
    // ([MS-RDPBCGR] 2.2.7.1.6). Such a server decodes only scancodes, so a
    // TS_UNICODE_KEYBOARD_EVENT would surface as an unknown event code.
    // Monotonic, never reset; same rationale as dropped_hwheel_count().
    size_t dropped_unicode_event_count() const noexcept {
        return dropped_unicode_event_count_;
    }

    // Number of wheel rotation UNITS (WHEEL_DELTA = 120 units per notch, NOT
    // notches) dropped when one UI event exceeded
    // kMaxWheelChunksPerEvent chunks. The chunk cap bounds the PDU a garbage
    // or hostile wheel_delta can amplify into, and the excess rotation never
    // reaches the server, so it is accounted here instead of vanishing
    // silently. Monotonic and never reset.
    size_t dropped_wheel_units_count() const noexcept {
        return dropped_wheel_units_count_;
    }

    // Post-session inbound PDU statistics: the total fast/slow-path PDU count
    // and the count that decoded into a graphics update plus the number of
    // drawing operations those updates applied to the surface. A session that
    // receives zero PDUs after active is a capability / server-side gap, while
    // PDUs that decode but apply zero ops point at the update dispatch, and
    // applied ops with no rendered frames point at the render gate.
    size_t fastpath_pdu_count() const noexcept { return fastpath_pdu_count_; }
    size_t fastpath_update_count() const noexcept {
        return fastpath_update_count_;
    }
    size_t slowpath_pdu_count() const noexcept {
        return slowpath_pdu_count_;
    }
    size_t slowpath_update_count() const noexcept {
        return slowpath_update_count_;
    }
    uint64_t graphics_applied_ops() const noexcept {
        return graphics_applied_ops_;
    }

    // PDU-rejection triage (batch455): a session that receives no PDUs at all is
    // a capability/server gap, but PDUs that arrive and are REJECTED mean the
    // byte stream is malformed or desynchronised -- a different operational
    // signal that was previously indistinguishable from "no data". The three
    // counters separate fast-path parse failures from fragmented-sequence
    // reassembler errors from slow-path parse failures.
    size_t fastpath_parse_fail_count() const noexcept {
        return fastpath_parse_fail_count_;
    }
    size_t fastpath_reassembly_fail_count() const noexcept {
        return fastpath_reassembly_fail_count_;
    }
    size_t slowpath_parse_fail_count() const noexcept {
        return slowpath_parse_fail_count_;
    }
    // batch456: a share-control PDU that is NOT a data PDU (e.g. Server
    // Redirection, [MS-RDPBCGR] 2.2.14) reaches the graphics pipeline only
    // because the connection driver forwards every post-active PDU. Rejecting
    // it is correct, but counting it as a "parse failure" makes an unimplemented
    // feature indistinguishable from a malformed stream. This counter separates
    // "not a graphics update (known type, unimplemented)" from "broken bytes".
    size_t slowpath_nongraphics_count() const noexcept {
        return slowpath_nongraphics_count_;
    }

    // batch457: the first slow-path PDU rejected as malformed, verbatim (bounded
    // to kMaxRejectedPduDumpBytes). Classification alone could not tell a
    // totalLength mismatch from an MCS segmentation fragment; the raw bytes can.
    // Empty when no such rejection has happened.
    const std::vector<uint8_t>& slowpath_rejected_pdu_dump() const {
        return slowpath_rejected_pdu_dump_;
    }
    static constexpr size_t kMaxRejectedPduDumpBytes = 64;

    // Installs a sink that is called with the raw bytes of every post-active PDU
    // the graphics pipeline rejects. Returns the number of times the sink ran.
    // Used by the GUI's RTSC_PDU_REJECT_TRACE to record evidence without
    // embedding diagnostics in the library.
    void SetRejectedPduSink(
        std::function<void(const std::vector<uint8_t>&)> sink) {
        rejected_pdu_sink_ = std::move(sink);
    }

    // Outbound SendChannelPdu triage (批377): a static virtual channel PDU that
    // never reaches the wire keeps the DVC caps / Graphics CREATE from
    // completing, so the surface stays black. The three monotonic counters
    // separate "dropped before TLS because the session/user channel was not
    // ready" (wire_empty) from "reached the transport but the write failed"
    // (write_failed) from "written successfully" (wire_ok).
    size_t channel_wire_empty_count() const noexcept {
        return channel_wire_empty_count_;
    }
    size_t channel_write_failed_count() const noexcept {
        return channel_write_failed_count_;
    }
    size_t channel_write_ok_count() const noexcept {
        return channel_write_ok_count_;
    }

    // batch1048 defect2: outbound input triage, mirroring the channel counters
    // above. SendApplicationPdu can refuse an input PDU before the wire when a
    // reconnect has not yet reattached the MCS user/I/O channel ids; SendPdu
    // previously returned true on the resulting empty wire, so the GUI counted
    // the event as sent while zero bytes reached the server. This monotonic
    // counter makes that silent drop observable, and SendInput clears its
    // `encoded` flag on the same path so callers that gate "sent" counters on
    // `encoded` stop inflating them.
    size_t input_wire_empty_count() const noexcept {
        return input_wire_empty_count_;
    }

 private:
    // Applies one inbound post-session PDU (Fast-Path or slow-path).
    void OnSessionPdu(const std::vector<uint8_t>& pdu);

    // batch473: drops every piece of per-session state that belongs to the
    // connection being replaced. Split out of Reconnect so the reset itself is
    // unit-testable -- Reconnect() needs a full handshake peer and has no test
    // target.
    void ResetForReconnect();

    // Wraps `pdu` in the security layer and writes it to `transport`. Returns
    // false with `error` set on a write failure. An empty PDU is not sent.
    // batch1048: the `dropped` out-param, when non-null, reports that the
    // driver refused the PDU before the wire (see input_wire_empty_count()).
    bool SendPdu(net::Transport& transport, const std::vector<uint8_t>& pdu,
                 std::string& error);
    bool SendPdu(net::Transport& transport, const std::vector<uint8_t>& pdu,
                 std::string& error, bool* dropped);

    security::ConnectionDriver driver_;
    GraphicsPipeline graphics_;
    // Reassembles fragmented fast-path output updates ([MS-RDPBCGR] 2.2.9.1.2.1
    // / 2.2.7.2.6). The size is the MaxRequestSize this client advertises in its
    // Multifragment Update Capability Set.
    proto::FastPathReassembler fastpath_reassembler_{
        proto::kDefaultMaxRequestSize};
    channel::RailClient rail_;
    std::function<bool(uint16_t, const std::vector<uint8_t>&)> rail_send_;
    uint16_t rail_channel_id_ = 0;

    // RDPEAI audio input: the drdynvc transport and the SNDIN handler are one
    // unit; the front-end supplies the capture device and the sink. `attached`
    // mirrors whether StartAudioInput resolved a static channel id, so a
    // feature that never attached can be reported instead of silently muted.
    std::unique_ptr<channel::DrdynvcClient> audio_input_transport_;
    std::unique_ptr<channel::RdpeiClient> audio_input_;
    std::function<void(uint16_t, const std::vector<uint8_t>&)> channel_send_;
    std::function<bool(uint16_t, const std::vector<uint8_t>&)>
        reliable_channel_send_;
    std::string audio_input_channel_name_;

    bool RebindAudioInputForReconnect();
    uint16_t audio_input_channel_id_ = 0;
    bool audio_input_attached_ = false;

    using Clock = std::chrono::steady_clock;
    std::deque<Clock::time_point> frame_times_;
    std::deque<std::pair<Clock::time_point, size_t>> inbound_bytes_;
    size_t inbound_bytes_total_ = 0;
    double pump_decode_ms_ = 0.0;
    size_t pump_data_calls_ = 0;
    size_t outbound_bytes_total_ = 0;
    double read_ms_ = 0.0;
    size_t read_calls_ = 0;
    Clock::time_point last_input_send_{};
    bool has_input_pending_ = false;
    bool has_rtt_ = false;
    double rtt_ms_ = 0.0;
    std::string activity_id_;
    // EncodeInput() is const but must record gated horizontal-wheel drops and
    // chunk-cap wheel losses, so these diagnostic counters are mutable. They
    // are monotonic and never reset.
    mutable size_t dropped_hwheel_count_ = 0;
    mutable size_t dropped_relative_mouse_count_ = 0;
    mutable size_t dropped_extended_button_count_ = 0;
            mutable size_t dropped_unicode_event_count_ = 0;
    mutable size_t dropped_wheel_units_count_ = 0;
    // Post-session PDU diagnostics (see fastpath_pdu_count() /
    // graphics_applied_ops() above). Monotonic, accumulated in OnSessionPdu.
    size_t fastpath_pdu_count_ = 0;
    size_t fastpath_update_count_ = 0;
    size_t slowpath_pdu_count_ = 0;
    size_t slowpath_update_count_ = 0;
    uint64_t graphics_applied_ops_ = 0;
    // batch455: PDU rejection triage, monotonic (see the accessors above).
    size_t fastpath_parse_fail_count_ = 0;
    size_t fastpath_reassembly_fail_count_ = 0;
    size_t slowpath_parse_fail_count_ = 0;
    // batch456: share-control PDUs of a known non-graphics type (Server
    // Redirection et al.), rejected by design rather than as malformed bytes.
    size_t slowpath_nongraphics_count_ = 0;
    // batch557: raw bytes of the first malformed slow-path PDU (bounded).
    std::vector<uint8_t> slowpath_rejected_pdu_dump_;
    std::function<void(const std::vector<uint8_t>&)> rejected_pdu_sink_;
    // Outbound SendChannelPdu triage (批377): monotonic, accumulated in
    // SendChannelPdu (see channel_wire_empty_count() et al.).
    size_t channel_wire_empty_count_ = 0;
    size_t channel_write_failed_count_ = 0;
    size_t channel_write_ok_count_ = 0;
    // batch1048 defect2: see input_wire_empty_count() above.
    size_t input_wire_empty_count_ = 0;
};

}  // namespace rtsc::client
