// End-to-end RDP client implementation.

#include "rtsc/client/client.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "rtsc/proto/finalization.h"
#include "rtsc/proto/input.h"
#include "rtsc/proto/mcs.h"
#include "rtsc/proto/output.h"
#include "rtsc/proto/share.h"

namespace rtsc::client {

namespace {

constexpr size_t kReadChunk = 16384;

// One wheel notch is WHEEL_DELTA = 120 rotation units on the wire
// ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.1 "Number of rotation units"); the UI layer
// reports notches instead (ui::InputEvent::wheel_delta).
constexpr int kWheelUnitsPerNotch = 120;

// The rotation field is 9 bits two's complement, so the range it can carry is
// -256..+255: PTRFLAGS_WHEEL_NEGATIVE (0x0100) is the field's sign bit, which
// makes 0x0300 mean -256. The splitter below advances in symmetric steps of 255
// so both directions are identical; that leaves the single -256 code point
// unused, which is harmless (a notch is 120 units, so -256 is not reachable
// anyway). 255 is therefore the step size, NOT "the whole range".
constexpr int kWheelStep = 255;

// A single UI wheel event is expanded to at most this many wire events
// (8 * 255 units = 2,040 units = 17 notches). The cap bounds what a garbage or
// hostile wheel_delta can amplify into; a real wheel cannot scroll 17 notches
// in one event. The excess rotation is DROPPED -- not folded or clamped into a
// remaining chunk -- and the lost amount is accumulated (in UNITS) in
// dropped_wheel_units_count_ so that the truncation is observable rather than
// silent.
constexpr int kMaxWheelChunksPerEvent = 8;

// The statistics window: a frame rate and a bandwidth over the last second.
constexpr auto kStatWindow = std::chrono::seconds(1);

}  // namespace

Client::Client(security::ConnectionDriver driver, uint16_t width, uint16_t height)
    : driver_(std::move(driver)), graphics_(width, height) {
    driver_.SetSessionPduHandler(
        [this](const std::vector<uint8_t>& pdu) { OnSessionPdu(pdu); });
    activity_id_ = GenerateActivityId();
}

bool Client::RebindAudioInputForReconnect() {
    if (audio_input_ == nullptr || audio_input_transport_ == nullptr) {
        return false;
    }
    if (audio_input_channel_id_ != 0) {
        driver_.EraseChannelHandler(audio_input_channel_id_);
    }
    audio_input_channel_id_ = driver_.ChannelIdForName(audio_input_channel_name_);
    audio_input_attached_ = false;
    if (audio_input_channel_id_ == 0) return false;
    driver_.SetChannelHandler(
        audio_input_channel_id_, [this](const uint8_t* data, size_t size) {
            if (audio_input_transport_ != nullptr) {
                audio_input_transport_->OnChannelData(data, size);
            }
        });
    audio_input_->Reset();
    audio_input_->Start();
    audio_input_attached_ = true;
    return true;
}

uint16_t Client::StartRailChannel(uint32_t build_number, uint32_t client_flags) {
    const uint16_t id = driver_.ChannelIdForName(proto::kRailChannelName);
    if (id == 0) return 0;
    rail_channel_id_ = id;
    driver_.SetChannelHandler(
        id, [this](const uint8_t* data, size_t size) { rail_.OnChannelData(data, size); });
    // [MS-RDPERP] 2.2.2.4.1: SPI_SETWORKAREA carries "the portion of the screen
    // not obscured by the system taskbar", which the server uses to place a
    // maximized RemoteApp window. It defaulted to (0,0,0,0) -- an empty work
    // area -- because no front-end ever called set_work_area(); the granted
    // desktop size is the only value this class knows and a sane default. An
    // explicit set_work_area() from the front-end still wins.
    if (!rail_.work_area_explicit()) {
        rail_.set_work_area(static_cast<int16_t>(driver_.desktop_width()),
                            static_cast<int16_t>(driver_.desktop_height()));
        rail_.clear_work_area_explicit();
    }
    rail_.Start(build_number, client_flags);
    return id;
}

channel::RdpeiClient& Client::InstallAudioInput(
    channel::IAudioCaptureDevice* device, channel::IRdpeiDataSink* sink,
    const std::string& channel_name) {
    // Reinstalling replaces the previous handler rather than layering a second
    // one on the same static channel: two handlers would both answer the caps
    // request and leave two AUDIO_INPUT channels open.
    if (audio_input_transport_ != nullptr && audio_input_channel_id_ != 0) {
        driver_.EraseChannelHandler(audio_input_channel_id_);
    }
    audio_input_transport_ = std::make_unique<channel::DrdynvcClient>(
        nullptr, [this](const std::vector<uint8_t>& m) {
            if (audio_input_channel_id_ != 0 && channel_send_) {
                channel_send_(audio_input_channel_id_, m);
            }
        });
    audio_input_transport_->SetReliableSendFn(
        [this](const std::vector<uint8_t>& m) {
            if (audio_input_channel_id_ == 0) return false;
            if (reliable_channel_send_) {
                return reliable_channel_send_(audio_input_channel_id_, m);
            }
            if (channel_send_) {
                channel_send_(audio_input_channel_id_, m);
                return true;
            }
            return false;
        });
    auto handler = std::make_unique<channel::RdpeiClient>(
        audio_input_transport_.get(), device, sink);
    audio_input_transport_->AddListener(handler.get());
    channel::RdpeiClient& ref = *handler;
    audio_input_ = std::move(handler);
    const uint16_t id = driver_.ChannelIdForName(channel_name);
    audio_input_channel_id_ = id;
    audio_input_channel_name_ = channel_name;
    audio_input_attached_ = false;
    if (id != 0) {
        driver_.SetChannelHandler(
            id, [this](const uint8_t* data, size_t size) {
                if (audio_input_transport_ != nullptr) {
                    audio_input_transport_->OnChannelData(data, size);
                }
            });
    }
    return ref;
}

bool Client::StartAudioInput(uint32_t build_number, uint32_t options) {
    (void)build_number;
    (void)options;
    // Fail closed: without a resolved static channel id or a sender the feature
    // cannot work, and staying silent would look like a muted microphone.
    if (audio_input_ == nullptr || audio_input_transport_ == nullptr ||
        audio_input_channel_id_ == 0 || !channel_send_) {
        return false;
    }
    audio_input_->Start();
    audio_input_attached_ = true;
    return true;
}

void Client::PumpAudioInput() {
    // RdpeiClient::Poll() itself emits only while the server opened a stream
    // (phase kStreaming), so an unattached handler streams nothing; checking
    // attachment here as well would be a second gate for the same condition.
    if (audio_input_ == nullptr) return;
    audio_input_->Poll();
}

void Client::NoteFrame() {
    const Clock::time_point now = Clock::now();
    frame_times_.push_back(now);
    while (frame_times_.size() > 1 &&
           now - frame_times_.front() >= kStatWindow) {
        frame_times_.pop_front();
    }
}

double Client::frames_per_second() const noexcept {
    if (frame_times_.size() < 2) return 0.0;
    const double secs =
        std::chrono::duration<double>(frame_times_.back() - frame_times_.front())
            .count();
    if (!(secs > 0.0)) return 0.0;
    return static_cast<double>(frame_times_.size() - 1) / secs;
}

void Client::NoteInputSent() {
    last_input_send_ = Clock::now();
    has_input_pending_ = true;
}

void Client::NoteInboundData(size_t bytes) {
    const Clock::time_point now = Clock::now();
    // The round-trip closes on the first inbound data after an input write.
    if (has_input_pending_) {
        rtt_ms_ = std::chrono::duration<double, std::milli>(now - last_input_send_)
                      .count();
        has_rtt_ = true;
        has_input_pending_ = false;
    }
    inbound_bytes_total_ += bytes;
    inbound_bytes_.push_back({now, bytes});
    while (inbound_bytes_.size() > 1 &&
           now - inbound_bytes_.front().first >= kStatWindow) {
        inbound_bytes_.pop_front();
    }
}

double Client::bandwidth_mbps() const noexcept {
    if (inbound_bytes_.size() < 2) return 0.0;
    size_t total = 0;
    for (const auto& e : inbound_bytes_) total += e.second;
    const double secs =
        std::chrono::duration<double>(inbound_bytes_.back().first -
                                      inbound_bytes_.front().first)
            .count();
    if (!(secs > 0.0)) return 0.0;
    return static_cast<double>(total) * 8.0 / secs / 1.0e6;
}

void Client::OnSessionPdu(const std::vector<uint8_t>& pdu) {
    if (pdu.empty()) return;

    // Fast-path PDUs start with a byte whose low two bits are the action.
    if ((pdu[0] & 0x03) == 0x00) {
        // The fast-path length may be a two-byte form (bit7 of the length byte
        // set), so the PDU's real extent has to be derived before parsing.
        proto::FastPathLength len;
        std::vector<uint8_t> framed = pdu;
        if (proto::FastPathLength::parse(pdu.data() + 1, pdu.size() - 1, len) ==
                proto::Status::Ok &&
            len.value <= pdu.size()) {
            framed.resize(len.value);
        }
        proto::FastPathOutputPdu fp;
        if (proto::FastPathOutputPdu::parse(framed.data(), framed.size(), fp) ==
            proto::Status::Ok) {
            ++fastpath_pdu_count_;
            // A fragmented update (FIRST/NEXT/LAST) must be reassembled before
            // it is dispatched ([MS-RDPEGR] 2.2.9.1.2.1 / 2.2.7.2.6): the
            // fragments are parts of one update, not updates of their own.
            proto::FastPathOutputPdu completed;
            const auto r = fastpath_reassembler_.Feed(fp, completed);
            if (r == proto::FastPathReassembler::Result::kComplete) {
                ++fastpath_update_count_;
                graphics_applied_ops_ += static_cast<uint64_t>(
                    graphics_.ApplyFastPathOutput(completed));
            } else if (r == proto::FastPathReassembler::Result::kError) {
                // batch455: a rejected fragment sequence is a desync signal,
                // not silence (see fastpath_reassembly_fail_count()).
                ++fastpath_reassembly_fail_count_;
            }
        } else {
            // batch455: a fast-path PDU that parsed as an action but failed to
            // decode its body means the stream is malformed.
            ++fastpath_parse_fail_count_;
        }
        return;
    }

    // Slow-path: TPKT / X.224 / MCS / share data header.
    proto::McsSendData sd;
    if (proto::McsSendData::parse_indication(pdu.data(), pdu.size(), sd) !=
        proto::Status::Ok) {
        ++slowpath_parse_fail_count_;  // batch455
        return;
    }
    // [MS-RDPBCGR] 2.2.8.1.1.1.1: totalLength == 0x8000 marks a T.128 FlowPDU,
    // which MUST be ignored rather than counted as a malformed graphics PDU.
    {
        proto::ShareControlHeader ctrl;
        if (proto::ShareControlHeader::parse(sd.user_data.data(),
                                         sd.user_data.size(),
                                         ctrl) == proto::Status::Ok &&
            ctrl.is_flow_pdu()) {
            return;
        }
    }
    ++slowpath_pdu_count_;
    proto::SlowPathGraphicsUpdate upd;
    const proto::Status pst = proto::SlowPathGraphicsUpdate::parse(
        sd.user_data.data(), sd.user_data.size(), upd);
    if (pst == proto::Status::Ok) {
        ++slowpath_update_count_;
        graphics_applied_ops_ +=
            static_cast<uint64_t>(graphics_.ApplySlowPathUpdate(upd));
    } else {
        // batch456/457 triage: separate "a known non-graphics share PDU" from
        // genuinely malformed bytes. The real-machine sample turned out to be a
        // kSetErrorInfo share DATA PDU (pdu_type2=0x2F) -- its share-control type
        // IS kData, so checking only ctrl.type was too narrow. Any well-formed
        // ShareDataHeader whose pdu_type2 is not kUpdate is a known
        // non-graphics PDU; both are rejected, but only malformed bytes signal a
        // desynchronised stream.
        proto::ShareControlHeader ctrl;
        proto::ShareDataHeader data_hdr;
        const bool ctrl_ok = proto::ShareControlHeader::parse(
                                 sd.user_data.data(), sd.user_data.size(),
                                 ctrl) == proto::Status::Ok;
        const bool data_ok = proto::ShareDataHeader::parse(
                                 sd.user_data.data(), sd.user_data.size(),
                                 data_hdr) == proto::Status::Ok;
        if (ctrl_ok && ctrl.type == proto::SharePduType::kData &&
            data_ok && !data_hdr.control.is_flow_pdu() &&
            data_hdr.control.total_length == sd.user_data.size() &&
            // [MS-RDPBCGR] 3.2.5.2: the compression usage information in the
            // share data header MUST be examined, and compressed data MUST be
            // decompressed before it is processed. The client has no bulk
            // decompression on this path, so a layout declared compressed is
            // ignored rather than parsed from the compressed stream (which
            // would install a layout built out of compressed bytes).
            (data_hdr.compressed_type & proto::kPacketCompressed) == 0 &&
            data_hdr.pdu_type2 == proto::ShareDataPduType::kMonitorLayout) {
            // [MS-RDPEBCGR] 2.2.12.1 / 3.2.5.12.1: the optional Monitor Layout
            // PDU carries the session monitor layout, and the multi-surface
            // pipeline is built from it. Before this branch the PDU fell into
            // the non-graphics bucket below and was dropped, so the pipeline
            // stayed single-surface for the whole session; a
            // Deactivation-Reactivation ([MS-RDPBCGR] 1.3.1.3) that re-ran the
            // Capability Exchange then left the previous session's monitor
            // surfaces in place. An unrepresentable layout is ignored by
            // set_monitor_layout() itself, which restores the single-surface
            // path.
            proto::MonitorLayoutPdu layout;
            if (proto::MonitorLayoutPdu::parse_body(
                    sd.user_data.data() + proto::ShareDataHeader::kSize,
                    sd.user_data.size() - proto::ShareDataHeader::kSize,
                    layout) == proto::Status::Ok) {
                graphics_.set_monitor_layout(layout.monitors);
            }
            return;
        }
        if ((ctrl_ok && ctrl.type != proto::SharePduType::kData) ||
            (data_ok && data_hdr.pdu_type2 != proto::ShareDataPduType::kUpdate)) {
            ++slowpath_nongraphics_count_;
        } else {
            ++slowpath_parse_fail_count_;
            // batch457: capture the first rejected PDU's raw MCS user_data so a
            // totalLength mismatch can be told apart from an MCS segmentation
            // fragment. Bounded, and only the first sample is kept.
            if (slowpath_rejected_pdu_dump_.empty()) {
                const size_t take = (std::min)(sd.user_data.size(),
                                               kMaxRejectedPduDumpBytes);
                slowpath_rejected_pdu_dump_.assign(sd.user_data.begin(),
                                                   sd.user_data.begin() +
                                                       static_cast<std::ptrdiff_t>(take));
            }
            if (rejected_pdu_sink_) {
                rejected_pdu_sink_(sd.user_data);
            }
        }
    }
}

bool Client::Connect(net::Transport& transport, std::string& error) {
    const auto start = driver_.Start();
    if (!start.to_send.empty() &&
        !transport.Write(start.to_send.data(), start.to_send.size())) {
        error = "failed to send the X.224 Connection Request";
        return false;
    }
    if (start.failed) {
        error = start.error;
        return false;
    }

    uint8_t buf[kReadChunk];
    // A bounded handshake: a silent peer costs a bounded-wait timeout, not a
    // failed connect, so the loop only gives up on a wall-clock deadline.
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!driver_.session_active()) {
        const int n = transport.Read(buf, sizeof(buf));
        if (n == net::kReadTimeout) {
            if (std::chrono::steady_clock::now() >= deadline) break;
            continue;
        }
        if (n <= 0) {
            error = "peer closed or read error during connect";
            return false;
        }
        NoteInboundData(static_cast<size_t>(n));
        const auto step = driver_.OnData(buf, static_cast<size_t>(n));
        if (step.failed) {
            error = step.error;
            return false;
        }
        if (!step.to_send.empty() &&
            !transport.Write(step.to_send.data(), step.to_send.size())) {
            error = "write failed during connect";
            return false;
        }
        if (step.active) return true;
    }
    error = "connection did not reach the active session";
    return false;
}

bool Client::Reconnect(net::Transport& transport, std::string& error) {
    // Rebuild the ARC_CS_PRIVATE_PACKET ([MS-RDPBCGR] 2.2.1.11.1.1.1) from the
    // server's ARC_SC_PRIVATE_PACKET before the session state is dropped.
    std::vector<uint8_t> cookie;
    const auto& logon = driver_.logon_info();
    if (logon.has_auto_reconnect_cookie &&
        logon.auto_reconnect_random.size() == 16) {
        cookie.reserve(28);
        const auto put32 = [&cookie](uint32_t v) {
            cookie.push_back(static_cast<uint8_t>(v & 0xFF));
            cookie.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            cookie.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            cookie.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        };
        put32(28);  // cbLen
        put32(logon.auto_reconnect_version);
        put32(logon.auto_reconnect_logon_id);
        cookie.insert(cookie.end(), logon.auto_reconnect_random.begin(),
                      logon.auto_reconnect_random.end());
    }
    driver_.ResetForReconnect(std::move(cookie));
    ResetForReconnect();
    return Connect(transport, error);
}

void Client::ResetForReconnect() {
    // An in-progress fragment sequence belongs to the dropped session; keeping
    // it would prepend stale bytes to the first update of the new one.
    fastpath_reassembler_.Reset();
    // The rejected-PDU dump keeps only the first sample (the capture is gated on
    // it being empty). Across a reconnect that "first" must become the NEW
    // session's first: otherwise the old session's bytes hide every later
    // malformed PDU, and the diagnostic stops describing the live session.
    slowpath_rejected_pdu_dump_.clear();
    // batch469: pointer state is session-scoped too -- a cached-pointer PDU in
    // the new session must not resurrect the previous session's cursor shape.
    graphics_.ResetPointerState();
    // batch655: the primary-order parser state (orderType, bounds, per-order
    // delta/base fields) and the brush cache are session-scoped too.
    graphics_.ResetOrderState();
    // The multi-monitor layout is session-scoped too ([MS-RDPBCGR] 2.2.12.1 is
    // sent by the server as part of the session it describes). A reconnect
    // reuses the pipeline, so a new session that never sends its own Monitor
    // Layout PDU would otherwise be painted onto the previous session's virtual
    // desktop and per-monitor surfaces. An empty layout restores the documented
    // single-surface path (origin (0,0), no monitor surfaces).
    graphics_.set_monitor_layout({});
    // The RDPGFX session state belongs to this Client too: this pipeline paints
    // the surfaces a server creates by surfaceId, and the ClearCodec counter
    // follows the session's stream. The front-end resets the channel client, not
    // the pipeline, so without this the new session draws onto the old surfaces
    // and rejects its first ClearCodec stream.
    graphics_.ResetRdpGfxSessionState();
    // batch473: an outstanding input write belongs to the dropped session. If
    // has_input_pending_ survived, the first inbound byte of the NEW session
    // would be scored as closing the OLD round-trip, producing a bogus RTT that
    // spans the disconnect ([MS-RDPBCGR] 5.3.8.2 measures a single request).
    has_input_pending_ = false;
    has_rtt_ = false;
    rtt_ms_ = 0.0;
}

bool Client::Pump(net::Transport& transport, std::string& error) {
    uint8_t buf[kReadChunk];
    const auto read_start = std::chrono::steady_clock::now();
    const int n = transport.Read(buf, sizeof(buf));
    read_ms_ += std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - read_start).count();
    ++read_calls_;
    if (n == net::kReadTimeout) {
        // The peer is silent. This is the normal idle case, not a disconnect:
        // keep the session alive and let the caller carry on pumping window
        // messages. Treating it as an error would end the session the moment
        // the server went quiet (and, before the bounded wait existed, froze
        // the window for the whole socket timeout).
        return true;
    }
    if (n <= 0) {
        error = "peer closed or read error";
        return false;
    }
    NoteInboundData(static_cast<size_t>(n));
    const auto pump_start = std::chrono::steady_clock::now();
    const auto step = driver_.OnData(buf, static_cast<size_t>(n));
    pump_decode_ms_ +=
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - pump_start)
            .count();
    ++pump_data_calls_;
    if (step.failed) {
        error = step.error;
        return false;
    }
    if (!step.to_send.empty()) {
        if (!transport.Write(step.to_send.data(), step.to_send.size())) {
            error = "write failed";
            return false;
        }
        outbound_bytes_total_ += step.to_send.size();
    }
    // Deactivation-Reactivation ([MS-RDPBCGR] 1.3.1.3): the replayed Demand
    // Active can grant a different desktop size, and the graphics surface must
    // follow it or every later frame is decoded into a stale-sized bitmap.
    if (step.active) {
        const uint16_t w = driver_.desktop_width();
        const uint16_t h = driver_.desktop_height();
        if (w != 0 && h != 0 &&
            (w != graphics_.surface().width() ||
             h != graphics_.surface().height())) {
            graphics_.Resize(w, h);
        }
    }
    return true;
}

int Client::PumpDrain(net::Transport& transport, std::string& error,
                      bool* reached_idle, int max_reads, int time_budget_ms) {
    error.clear();
    if (reached_idle != nullptr) *reached_idle = true;
    if (max_reads <= 0) return 0;
    int with_data = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < max_reads; ++i) {
        const size_t data_before = pump_data_calls_;
        if (!Pump(transport, error)) return -1;
        if (pump_data_calls_ == data_before) {
            // The bounded wait elapsed: the socket is momentarily empty, so
            // everything that had arrived has been applied.
            if (reached_idle != nullptr) *reached_idle = true;
            return with_data;
        }
        ++with_data;
        // A peer that streams without pause must not monopolise the caller:
        // the UI thread runs its message pump between drain calls, and a
        // drain that decodes for hundreds of milliseconds freezes the window
        // behind it (menus/clicks queue up and look dead). The time budget
        // yields control back at a fixed cadence; `reached_idle` stays false
        // because the socket is still busy, so the caller keeps pumping next
        // iteration instead of presenting a partial picture.
        if (time_budget_ms > 0 &&
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start)
                    .count() >= time_budget_ms) {
            if (reached_idle != nullptr) *reached_idle = false;
            return with_data;
        }
    }
    // The budget ran out with the last read still carrying data, so more may be
    // queued. Reporting "idle" here would let the caller present a picture that
    // is only partly applied.
    if (reached_idle != nullptr) *reached_idle = false;
    return with_data;
}

std::vector<uint8_t> Client::EncodeSlowPathInput(const ui::InputEvent& ev) const {
    // batch453: the return value is a complete TS_INPUT_PDU_DATA, not one bare
    // event. The wheel path needs multiple events (one per rotation chunk), so
    // the old single-event shape could not carry them at all.
    auto wrap = [](const std::vector<std::vector<uint8_t>>& events) {
        return proto::EncodeSlowPathInputPdu(events);
    };
    switch (ev.kind) {
        case ui::InputEvent::Kind::kKey:
            return wrap({proto::EncodeSlowPathKeyboardEvent(
                ev.scancode, ev.key_release, ev.key_extended,
                /*extended1=*/false)});
        case ui::InputEvent::Kind::kUnicode:
            // [MS-RDPBCGR] 2.2.7.1.6: INPUT_FLAG_UNICODE advertises the server's
            // support for Unicode Keyboard Event notifications; a server without
            // it decodes scancodes only, so this event would arrive as an unknown
            // event code and the character would be lost silently.
            if (!driver_.server_supports_unicode()) {
                ++dropped_unicode_event_count_;
                return {};
            }
            return wrap({proto::EncodeSlowPathUnicodeEvent(ev.unicode_code,
                                                           ev.key_release)});
        case ui::InputEvent::Kind::kMouseMove:
            return wrap({proto::EncodeSlowPathPointerEvent(proto::kPtrMove, ev.x,
                                                          ev.y, false)});
        case ui::InputEvent::Kind::kRelative:
            // Same gate as the fast-path branch: without INPUT_FLAG_MOUSE_RELATIVE
            // the server reads this body as an absolute position.
            if (!driver_.server_supports_relative_mouse()) {
                ++dropped_relative_mouse_count_;
                return {};
            }
            // TS_POINTERX_EVENT with relative deltas (messageType 0x8004).
            return wrap({proto::EncodeSlowPathRelativeMouseEvent(
                proto::kPtrMove, ev.dx, ev.dy)});
        case ui::InputEvent::Kind::kMouseButton: {
            uint16_t flags = 0;
            if (ev.button == 1) flags |= proto::kPtrButton1;
            if (ev.button == 2) flags |= proto::kPtrButton2;
            if (ev.button == 3) flags |= proto::kPtrButton3;
            const bool extended = (ev.button == 4 || ev.button == 5);
            if (extended && !driver_.server_supports_mousex()) {
                // [MS-RDPBCGR] 2.2.8.1.1.3.1.1.4 / 2.2.7.1.6: X1/X2 exist only
                // in the Extended Mouse Event, and support for it is advertised
                // by INPUT_FLAG_MOUSEX. A server without that flag cannot decode
                // them at all, so the event must be dropped (counted, not silent)
                // rather than sent as a plain POINTER event -- a plain event
                // carries no X bits and would be read as a bare click at (x,y).
                ++dropped_extended_button_count_;
                return {};
            }
            if (ev.button == 4) flags |= proto::kPtrXButton1;
            if (ev.button == 5) flags |= proto::kPtrXButton2;
            if (ev.button_down) flags |= proto::kPtrDown;
            return wrap({proto::EncodeSlowPathPointerEvent(flags, ev.x, ev.y,
                                                           extended)});
        }
        case ui::InputEvent::Kind::kMouseWheel: {
            // Same rotation splitting as the fast path (batch453): one slow-path
            // event carries at most 255 of the 9-bit two's-complement field. The
            // old code sent only `units & mask`, which for 3 notches wrote 104
            // instead of 360 -- a silent truncation to ~0.87 notch with no chunk
            // and no counter. Every chunk is emitted largest magnitude first in
            // ONE PDU; the dropped-unit counter matches the fast path.
            const int64_t units =
                static_cast<int64_t>(ev.wheel_delta) * kWheelUnitsPerNotch;
            const int64_t magnitude = units < 0 ? -units : units;
            int64_t chunks = magnitude / kWheelStep;
            if (magnitude % kWheelStep != 0) ++chunks;
            if (chunks == 0) chunks = 1;  // a zero delta stays one no-op event
            if (chunks > kMaxWheelChunksPerEvent) {
                // Count the rotation units that never reach the server, exactly
                // as the fast path does, so a hostile delta cannot rotate for free.
                const int64_t emitted =
                    kMaxWheelChunksPerEvent * kWheelStep;
                dropped_wheel_units_count_ +=
                    static_cast<size_t>(magnitude - emitted);
                chunks = kMaxWheelChunksPerEvent;
            }
            std::vector<std::vector<uint8_t>> events;
            events.reserve(static_cast<size_t>(chunks));
            int64_t remaining = magnitude;
            for (int64_t i = 0; i < chunks; ++i) {
                const int64_t part =
                    remaining < kWheelStep ? remaining : kWheelStep;
                remaining -= part;
                const int64_t rotation = units < 0 ? -part : part;
                uint16_t flags =
                    (ev.horizontal ? proto::kPtrHwheel : proto::kPtrWheel) |
                    static_cast<uint16_t>(rotation &
                                          proto::kPtrWheelRotationMask);
                events.push_back(
                    proto::EncodeSlowPathPointerEvent(flags, ev.x, ev.y,
                                                      false));
            }
            return wrap(events);
        }
        case ui::InputEvent::Kind::kSync:
            return wrap({proto::EncodeSlowPathSyncEvent(ev.sync_flags)});
        case ui::InputEvent::Kind::kClose:
        case ui::InputEvent::Kind::kNone:
        case ui::InputEvent::Kind::kUiCommand:
        default:
            return {};
    }
}

std::vector<uint8_t> Client::EncodeInput(const ui::InputEvent& ev) const {
    using proto::EncodeFastPathInputPdu;
    using proto::EncodeKeyboardEvent;
    using proto::EncodeMouseEvent;
    using proto::EncodeRelativeMouseEvent;
    using proto::EncodeSlowPathRelativeMouseEvent;
    using proto::EncodeSyncEvent;

    switch (ev.kind) {
        case ui::InputEvent::Kind::kKey:
            return EncodeFastPathInputPdu(
                {EncodeKeyboardEvent(ev.scancode, ev.key_release,
                                     ev.key_extended)});
        case ui::InputEvent::Kind::kUnicode:
            // TS_FP_UNICODE_KEYBOARD_EVENT ([MS-RDPBCGR] 2.2.8.1.2.2.2): the
            // server maps the code point through the session keyboard layout,
            // so this is the only way to type a character the client's own
            // layout has no scancode for. One event per UTF-16 code unit.
            // Same capability gate as the slow-path branch: [MS-RDPBCGR]
            // 2.2.7.1.6 ties this event to INPUT_FLAG_UNICODE, and a server
            // without it decodes only scancodes.
            if (!driver_.server_supports_unicode()) {
                ++dropped_unicode_event_count_;
                return {};
            }
            return EncodeFastPathInputPdu(
                {proto::EncodeUnicodeEvent(ev.unicode_code, ev.key_release)});
        case ui::InputEvent::Kind::kMouseMove:
            return EncodeFastPathInputPdu(
                {EncodeMouseEvent(proto::kPtrMove, ev.x, ev.y)});
        case ui::InputEvent::Kind::kRelative:
            // [MS-RDPBCGR] 2.2.8.1.1.3.1.1.4: a relative pointer event is only
            // legal when the server advertised INPUT_FLAG_MOUSE_RELATIVE; the
            // body layout is otherwise indistinguishable from an absolute
            // position, so sending it would move the remote cursor to (dx,dy).
            // Dropping is correct (the flag is per-session capability
            // negotiation, not a protocol violation) but must not be silent.
            if (!driver_.server_supports_relative_mouse()) {
                ++dropped_relative_mouse_count_;
                return {};
            }
            // TS_FP_RELPOINTER_EVENT (eventCode 5): signed deltas, no position.
            return EncodeFastPathInputPdu({EncodeRelativeMouseEvent(
                proto::kPtrMove, ev.dx, ev.dy)});
        case ui::InputEvent::Kind::kMouseButton: {
            uint16_t flags = 0;
            if (ev.button == 1) flags |= proto::kPtrButton1;
            if (ev.button == 2) flags |= proto::kPtrButton2;
            if (ev.button == 3) flags |= proto::kPtrButton3;
            // A MOUSEX event (eventCode 2) carries PTRXFLAGS, not PTRFLAGS:
            // X1/X2 are PTRXFLAGS_BUTTON1/2 = 0x0001/0x0002 ([MS-RDPBCGR]
            // 2.2.8.1.1.3.1.1.4). The 0x1000/0x2000 PTRFLAGS bits belong to the
            // plain POINTER event, where they are the left/right buttons; using
            // them on X events aliased X1 on the left button on the server.
            const bool extended = (ev.button == 4 || ev.button == 5);
            // [MS-RDPBCGR] 2.2.7.1.6 / 2.2.8.1.1.3.1.1.4: Extended Mouse Events
            // require INPUT_FLAG_MOUSEX. Without it the server has no way to
            // decode an X event; sending a plain POINTER event instead would lose
            // the button entirely (it has no X bits), so the event is dropped and
            // counted -- same treatment as the horizontal wheel below.
            if (extended && !driver_.server_supports_mousex()) {
                ++dropped_extended_button_count_;
                return {};
            }
            if (ev.button == 4) flags |= proto::kPtrXButton1;
            if (ev.button == 5) flags |= proto::kPtrXButton2;
            if (ev.button_down) flags |= proto::kPtrDown;
            return EncodeFastPathInputPdu(
                {EncodeMouseEvent(flags, ev.x, ev.y, extended)});
        }
        case ui::InputEvent::Kind::kMouseWheel: {
            // [MS-RDPBCGR] 2.2.8.1.1.3.1.1.1: PTRFLAGS_HWHEEL MUST NOT be sent
            // to a server that did not indicate support in its Input
            // Capability Set. A vertical wheel is an ordinary MOUSE event and
            // is never gated. Dropping the event is the correct behaviour
            // (disconnecting over one unsupported axis would be far worse than
            // degrading it to vertical-only), but it must not be silent, hence
            // the monotonic counter.
            if (ev.horizontal && !driver_.server_supports_hwheel()) {
                ++dropped_hwheel_count_;
                return {};
            }
            // The UI layer reports notches; the wire carries WHEEL_DELTA (120)
            // rotation units per notch. FreeRDP PR #6806 fixed the old
            // "positive value plus negative flag" encoding (the server saw 136
            // instead of 120). PTRFLAGS_WHEEL_NEGATIVE (0x0100) is the sign bit
            // OF the 9-bit two's-complement WheelRotationMask field, so the
            // masked value must be sent as-is and the bit must not be OR'ed in
            // separately (that made -1 look like 0x0301 = -257, not -120).
            //
            // One UI event can exceed that field (3 notches = 360 units, field
            // -256..+255), so it is split into chunks of at most 255 units in
            // the SAME Fast-Path PDU. All chunks carry the sign of the original
            // delta and are emitted largest magnitude first (a fixed order, so
            // the byte stream is deterministic). Up to the cap below, the sum
            // of the chunks is the source rotation. The cap is 8 chunks =
            // 2,040 units = 17 notches; any rotation beyond it is DROPPED (no
            // partial remainder is folded into the last chunk, so every wire
            // value stays an exact 255-unit step) and the discarded UNITS are
            // added to dropped_wheel_units_count_. This is a deliberate bound
            // on a hostile delta, but the loss is counted, not silent.
            const int64_t units =
                static_cast<int64_t>(ev.wheel_delta) * kWheelUnitsPerNotch;
            const int64_t magnitude = units < 0 ? -units : units;
            int64_t chunks = magnitude / kWheelStep;
            if (magnitude % kWheelStep != 0) ++chunks;
            if (chunks == 0) chunks = 1;  // a zero delta stays one no-op event
            if (chunks > kMaxWheelChunksPerEvent) {
                chunks = kMaxWheelChunksPerEvent;
            }
            std::vector<std::vector<uint8_t>> events;
            events.reserve(static_cast<size_t>(chunks));
            int64_t remaining = magnitude;
            for (int64_t i = 0; i < chunks; ++i) {
                const int64_t part =
                    remaining < kWheelStep ? remaining : kWheelStep;
                remaining -= part;
                const int64_t rotation = units < 0 ? -part : part;
                uint16_t flags =
                    ev.horizontal ? proto::kPtrHwheel : proto::kPtrWheel;
                flags |= static_cast<uint16_t>(
                    rotation & proto::kPtrWheelRotationMask);
                events.push_back(EncodeMouseEvent(flags, ev.x, ev.y));
            }
            // `remaining` is the part of |units| that did not fit in the cap:
            // count the rotation UNITS that never reach the server. Zero when
            // the delta fits (including the exact 17-notch boundary).
            if (remaining > 0) {
                dropped_wheel_units_count_ += static_cast<size_t>(remaining);
            }
            return EncodeFastPathInputPdu(events);
        }
        case ui::InputEvent::Kind::kClose:
        case ui::InputEvent::Kind::kNone:
            return {};
        case ui::InputEvent::Kind::kSync:
            // TS_FP_SYNC_KEYBOARD_EVENT ([MS-RDPBCGR] 2.2.8.1.2.1): the server
            // needs the current NumLock/CapsLock/ScrollLock state after a toggle.
            return EncodeFastPathInputPdu({EncodeSyncEvent(ev.sync_flags)});
        default:
            return {};
    }
}

std::vector<uint8_t> Client::EncodeCtrlAltDel() const {
    return proto::EncodeFastPathInputPdu(proto::EncodeCtrlAltDel());
}

std::vector<uint8_t> Client::EncodeSlowPathCtrlAltDel() const {
    return proto::EncodeSlowPathInputPdu(proto::EncodeSlowPathCtrlAltDel());
}

std::vector<uint8_t> Client::EncodeSlowPathPauseKey() const {
    return proto::EncodeSlowPathInputPdu(proto::EncodeSlowPathPauseKey());
}

bool Client::SendPdu(net::Transport& transport,
                     const std::vector<uint8_t>& pdu, std::string& error,
                     bool* dropped) {
    if (pdu.empty()) return true;
    // Post-active input is application data on the secured transport. Under
    // TLS the driver's security layer wraps it; under Standard RDP Security
    // the driver puts it inside an MCS Send Data Request and applies RC4.
    const auto wire = driver_.SendApplicationPdu(pdu);
    if (wire.empty()) {
        // batch1048 defect2: the driver refuses the PDU before the wire when a
        // reconnect has not yet reattached the MCS user/I/O channel ids. Count
        // the silent drop and report it to SendInput so the caller does not
        // inflate its "sent" counters. Mirrors SendChannelPdu's wire_empty
        // triage (batch377). Still returns true: a drop is not a write failure.
        ++input_wire_empty_count_;
        if (dropped != nullptr) *dropped = true;
        return true;
    }
    if (dropped != nullptr) *dropped = false;
    if (!transport.Write(wire.data(), wire.size())) {
        error = "input write failed";
        return false;
    }
    outbound_bytes_total_ += wire.size();
    return true;
}

bool Client::SendPdu(net::Transport& transport,
                     const std::vector<uint8_t>& pdu, std::string& error) {
    return SendPdu(transport, pdu, error, nullptr);
}

bool Client::SendInput(net::Transport& transport, const ui::InputEvent& ev,
                       std::string& error, bool* encoded) {
    // EncodeInput applies the event-level gates first (an unsupported
    // horizontal wheel is dropped there); only a non-empty result then picks
    // the framing: fast-path when the server advertised it, slow-path otherwise
    // ([MS-RDPBCGR] 2.2.7.1.4).
    //
    // batch452: the slow-path branch must wrap the single TS_INPUT_EVENT in a
    // complete TS_INPUT_PDU_DATA (numEvents(2) + pad2Octets(2)). Sending the
    // bare event made the server read numEvents from the eventHeader/type pair
    // (0x0000 for kScancode), so every slow-path key/click was silently ignored.
    // EncodeCtrlAltDel / SendPauseKey already used EncodeSlowPathInputPdu; this
    // path was the one that missed the framing.
    const std::vector<uint8_t> fast = EncodeInput(ev);
    if (fast.empty()) {
        if (encoded != nullptr) *encoded = false;
        return true;  // deliberately dropped, not a transport failure
    }
    std::vector<uint8_t> slow_wire;
    const std::vector<uint8_t>& pdu =
        driver_.server_supports_fastpath_input()
            ? fast
            : (slow_wire = EncodeSlowPathInput(ev));
    // batch1048 defect2: encoded must mean "actually written to the wire", not
    // merely "produced a PDU". During a reconnect the driver can refuse the
    // PDU (no user/I/O channel ids) and SendPdu drops it before the transport;
    // report that as encoded=false so the GUI's counter gating does not claim
    // the input was sent.
    bool dropped = false;
    const bool ok = SendPdu(transport, pdu, error, &dropped);
    if (encoded != nullptr) *encoded = !pdu.empty() && !dropped;
    return ok;
}

bool Client::SendChannelPdu(net::Transport& transport, uint16_t channel_id,
                            const std::vector<uint8_t>& pdu,
                            std::string& error) {
    if (pdu.empty()) return true;
    const auto wire = driver_.SendChannelPdu(channel_id, pdu);
    if (wire.empty()) {
        // The PDU was dropped before reaching the transport. Distinguishing
        // "user channel not joined" from "security layer not ready" requires
        // the driver's user_channel_id, so a zero here after active means the
        // attach-user exchange never completed and every static virtual
        // channel PDU is silently lost.
        ++channel_wire_empty_count_;
        return true;
    }
    if (!transport.Write(wire.data(), wire.size())) {
        ++channel_write_failed_count_;
        error = "channel write failed";
        return false;
    }
    ++channel_write_ok_count_;
    return true;
}

bool Client::SendCtrlAltDel(net::Transport& transport, std::string& error) {
    // [MS-RDPBCGR] 2.2.7.1.4: the SAS is ordinary scancode input, so the same
    // framing gate as SendInput applies.
    const auto pdu = driver_.server_supports_fastpath_input()
                         ? EncodeCtrlAltDel()
                         : EncodeSlowPathCtrlAltDel();
    return SendPdu(transport, pdu, error);
}

bool Client::SendPauseKey(net::Transport& transport, std::string& error) {
    // Pause is a four-key scancode sequence; a server without fast-path input
    // support expects the same events in slow-path TS_INPUT_EVENT framing.
    const auto pdu = driver_.server_supports_fastpath_input()
                         ? proto::EncodeFastPathInputPdu(proto::EncodePauseKey())
                         : EncodeSlowPathPauseKey();
    return SendPdu(transport, pdu, error);
}

bool Client::SendFrameAcknowledge(net::Transport& transport, uint32_t frame_id,
                                std::string& error) {
    // pduSource is the client's own MCS channel id, the same one every other
    // client-to-server share PDU carries.
    const uint32_t share_id = driver_.share_id();
    if (share_id == 0) {
        // No active share yet: there is nothing the server could match this
        // acknowledgement against, and sending shareId 0 would be rejected.
        return true;
    }
    const auto pdu = proto::BuildFrameAcknowledgePdu(
        driver_.user_channel_id(), share_id, frame_id);
    return SendPdu(transport, pdu, error);
}

bool Client::LaunchRemoteApp(const std::u16string& program,
                             const std::u16string& working_dir,
                             const std::u16string& arguments) {
    if (program.empty()) return false;
    // [MS-RDPERP] 3.3.5.1: only a server that advertised the Remote Programs
    // capability set will act on the EXEC order. A desktop session omits it and
    // never answers, so refuse instead of sending into silence.
    if (!driver_.server_supports_rail()) return false;
    // The handshake may not have arrived yet when the front-end calls this
    // right after the channel joined; QueueLaunchRemoteApp defers until it does
    // ([MS-RDPERP] 1.3.2.4 / 3.2.5.2.1).
    return rail_.QueueLaunchRemoteApp(program, working_dir, arguments);
}

}  // namespace rtsc::client
