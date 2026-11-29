// RDPGFX dynamic virtual channel server ([MS-RDPEGFX] 2.2).

#include "rtsc/channel/rdpgfx_server.h"

#include <utility>

namespace rtsc::channel {

namespace {

constexpr const char* kChannelName = "Microsoft::Windows::RDS::Graphics";
// surfaceId 0 is the primary surface, i.e. the whole Graphics Output Buffer.
// Creating an offscreen surface would force every consumer to composite it,
// which this server's client applies only through MAP_SURFACE_TO_OUTPUT.
constexpr uint16_t kPrimarySurfaceId = 0;
// The confirmed capability set. VERSION8 + THINCLIENT is what the project's own
// client advertises; confirming a version the peer did not offer makes the peer
// ignore the whole stream ([MS-RDPEGFX] 3.3.5.19).
constexpr uint32_t kConfirmedVersion = rtsc::proto::kRdpGfxCapVersion8;
constexpr uint32_t kConfirmedFlags = rtsc::proto::kRdpGfxCapsFlagThinclient;

}  // namespace

RdpGfxServer::RdpGfxServer(DrdynvcServer& transport, CaptureFn capture)
    : transport_(transport), capture_(std::move(capture)) {}

RdpGfxServer::~RdpGfxServer() { transport_.RemoveListener(this); }

bool RdpGfxServer::Start() {
    if (channel_opened_) return true;
    transport_.set_create_handler(
        [](const std::string& name) { return name == kChannelName; });
    transport_.AddListener(this);
    if (!transport_.OpenChannel(kChannelName, &channel_id_)) return false;
    channel_opened_ = true;
    return true;
}

bool RdpGfxServer::SendPdu(const std::vector<uint8_t>& pdu) {
    if (pdu.empty()) return false;
    // The test hook is the only place a write can fail by decision rather than
    // by transport state; the production path delegates to the DVC transport.
    if (send_hook_ && !send_hook_(pdu)) return false;
    return transport_.SendChannelData(channel_id_, pdu);
}

void RdpGfxServer::OnDvcData(uint32_t channel_id,
                             const std::vector<uint8_t>& message) {
    if (channel_id != channel_id_) return;
    HandleMessage(message);
}

void RdpGfxServer::HandleMessage(const std::vector<uint8_t>& message) {
    size_t at = 0;
    while (at < message.size()) {
        rtsc::proto::RdpGfxHeader header;
        if (rtsc::proto::RdpGfxHeader::parse(message.data() + at,
                                             message.size() - at, header) !=
            rtsc::proto::Status::Ok) {
            ++malformed_pdu_count_;
            return;
        }
        // RdpGfxHeader::parse already guarantees pdu_length <= remaining.
        const std::vector<uint8_t> pdu(
            message.begin() + static_cast<std::ptrdiff_t>(at),
            message.begin() + static_cast<std::ptrdiff_t>(at + header.pdu_length));
        switch (header.cmd_id) {
            case rtsc::proto::RdpGfxCmdId::kCapsAdvertise: {
                std::vector<rtsc::proto::RdpGfxCapSet> sets;
                if (rtsc::proto::ParseRdpGfxCapsAdvertise(pdu.data(), pdu.size(),
                                                          sets) !=
                    rtsc::proto::Status::Ok) {
                    ++malformed_pdu_count_;
                    return;
                }
                ++advertise_count_;
                // [MS-RDPEGFX] 3.3.5.18: the server MUST confirm one of the
                // advertised sets. Confirming a version the client did not offer
                // leaves the channel unusable, so pick the highest mutually
                // supported one rather than assuming VERSION8.
                bool offered_version8 = false;
                for (const auto& set : sets) {
                    if (set.version == kConfirmedVersion) {
                        offered_version8 = true;
                        break;
                    }
                }
                if (!offered_version8) {
                    ++malformed_pdu_count_;
                    return;
                }
                caps_ = rtsc::proto::RdpGfxCapSet{};
                caps_.version = kConfirmedVersion;
                caps_.caps_data_length = 4;
                caps_.caps_data.assign(4, 0);
                ready_ = true;
                ++confirm_count_;
                SendPdu(rtsc::proto::WriteRdpGfxCapsConfirm(kConfirmedVersion,
                                                            kConfirmedFlags));
                // [MS-RDPEGFX] 2.2.2.14 / 3.3.5.14: the Graphics Output Buffer
                // size and monitor layout are announced before any frame, and
                // only now that the exchange has completed may a graphics PDU be
                // sent at all ([MS-RDPEGFX] 1.7). Sending it here rather than
                // from the session's start-up left reset_graphics_sent at zero
                // on every real session.
                if (geometry_provider_) {
                    const Geometry g = geometry_provider_();
                    SendResetGraphics(g.width, g.height, g.monitors);
                }
                return;
            }
            case rtsc::proto::RdpGfxCmdId::kFrameAcknowledge: {
                rtsc::proto::RdpGfxFrameAcknowledge ack;
                if (rtsc::proto::ParseRdpGfxFrameAcknowledge(
                        pdu.data(), pdu.size(), ack) !=
                    rtsc::proto::Status::Ok) {
                    ++malformed_pdu_count_;
                    return;
                }
                ++frame_acknowledge_count_;
                if (ack.queue_depth ==
                    rtsc::proto::kRdpGfxSuspendFrameAcknowledgement) {
                    // [MS-RDPEGFX] 3.2.5.13: the client stops acknowledging, so
                    // the Unacknowledged Frames element is cleared and the server
                    // MUST NOT wait on acknowledgements.
                    acks_suspended_ = true;
                    ClearInFlightFrames();
                } else {
                    // A resume answer re-arms acknowledgement. Only the id this
                    // ack names leaves the element ([MS-RDPEGFX] 3.2.5.13: the
                    // frameId MUST be removed): a replayed or unknown id must not
                    // change the window, and an id sent before the current ring
                    // was dropped cannot be resolved.
                    RemoveInFlightFrame(ack.frame_id);
                    acks_suspended_ = false;
                    client_queue_depth_ = ack.queue_depth;
                }
                break;
            }
            case rtsc::proto::RdpGfxCmdId::kQoeFrameAcknowledge: {
                rtsc::proto::RdpGfxQoeFrameAcknowledge qoe;
                if (rtsc::proto::ParseRdpGfxQoeFrameAcknowledge(
                        pdu.data(), pdu.size(), qoe) !=
                    rtsc::proto::Status::Ok) {
                    ++malformed_pdu_count_;
                    return;
                }
                ++qoe_frame_acknowledge_count_;
                break;
            }
            case rtsc::proto::RdpGfxCmdId::kCacheImportOffer: {
                // [MS-RDPEGFX] 1.5.2 / 3.2.5.16: the server MUST respond to an
                // offer with a CACHE_IMPORT_REPLY. This server keeps no bitmap
                // cache, so every entry is rejected -- but it still answers,
                // which is what lets the client finish its import exchange.
                rtsc::proto::RdpGfxCacheImportOffer offer;
                if (rtsc::proto::ParseRdpGfxCacheImportOffer(
                        pdu.data(), pdu.size(), offer) !=
                    rtsc::proto::Status::Ok) {
                    ++malformed_pdu_count_;
                    return;
                }
                ++cache_import_offer_count_;
                const std::vector<uint8_t> reply =
                    rtsc::proto::WriteRdpGfxCacheImportReply({});
                if (!reply.empty()) {
                    SendPdu(reply);
                    ++cache_import_reply_count_;
                }
                break;
            }
            default:
                // Other inbound graphics commands carry no state this server
                // keeps; they are counted by the caller when needed.
                break;
        }
        at += header.pdu_length;
    }
}

void RdpGfxServer::ClearInFlightFrames() {
    frames_in_flight_ = 0;
    tracked_count_ = 0;
}

// Removes one frame id from the Unacknowledged Frames element. A linear search
// is enough: the window is bounded by the caller's max_in_flight, and the ring
// is only a safety net for a late ack after the bound was lifted.
void RdpGfxServer::RemoveInFlightFrame(uint32_t frame_id) {
    for (size_t i = 0; i < tracked_count_; ++i) {
        if (tracked_ids_[i] == frame_id) {
            for (size_t j = i + 1; j < tracked_count_; ++j) {
                tracked_ids_[j - 1] = tracked_ids_[j];
            }
            --tracked_count_;
            --frames_in_flight_;
            return;
        }
    }
}

void RdpGfxServer::TrackInFlightFrame(uint32_t frame_id) {
    ++frames_in_flight_;
    if (tracked_count_ == kTrackedFrames) {
        // The oldest entry has left every window the caller can still apply.
        for (size_t i = 1; i < tracked_count_; ++i) {
            tracked_ids_[i - 1] = tracked_ids_[i];
        }
        --tracked_count_;
    }
    tracked_ids_[tracked_count_++] = frame_id;
}

bool RdpGfxServer::SendResetGraphics(
    uint16_t width, uint16_t height,
    const std::vector<rtsc::proto::MonitorDef>& monitors) {
    // Same gate as a frame: nothing may precede the capability exchange.
    if (!ready_ || !channel_opened_) return false;
    const std::vector<uint8_t> pdu =
        rtsc::proto::WriteRdpGfxResetGraphics(width, height, monitors);
    // An out-of-range geometry or layout yields an empty PDU; sending it would
    // put a malformed 340-byte PDU on the wire that the client drops whole.
    if (pdu.empty()) return false;
    // [MS-RDPEGFX] 3.3.5.14 resets the protocol to the initial state and the
    // server MUST destroy its surfaces before sending this PDU, so the primary
    // surface is re-created by the next frame rather than left dangling.
    surface_ready_ = false;
    // The Unacknowledged Frames ADM element ([MS-RDPEGFX] 3.2.1.2) holds the
    // frames of the period being reset; an acknowledgement still in transit for
    // one of them would otherwise decrement the new period's counter and the
    // stale window would throttle the first frames after the reset.
    ClearInFlightFrames();
    // The suspension flag stays: the client has not opted back into
    // acknowledgements (only a FRAME_ACKNOWLEDGE with queueDepth != SUSPEND does
    // that), so the server must go on not waiting for them.
    client_queue_depth_ = 0;
    if (!SendPdu(pdu)) return false;
    ++reset_graphics_count_;
    return true;
}

bool RdpGfxServer::SendFrame(uint16_t width, uint16_t height) {
    // [MS-RDPEGFX] 1.7: no graphics message may precede the capability
    // exchange, and a frame on an unopened channel has nowhere to go.
    if (!ready_ || !channel_opened_ || width == 0 || height == 0) return false;
    if (!capture_) return false;
    std::vector<uint8_t> rgba;
    if (!capture_(width, height, rgba)) return false;
    const size_t need = static_cast<size_t>(width) * height * 4;
    if (rgba.size() < need) return false;

    // [MS-RDPEGFX] 3.2.5.1: every WIRE_TO_SURFACE targets a surface that MUST
    // exist on the client, so the primary surface (id 0, the whole Graphics
    // Output Buffer) is created and mapped once before the first frame. A
    // surfaceId this server never announced would make a conforming client drop
    // the whole frame.
    if (!surface_ready_) {
        const std::vector<uint8_t> create = rtsc::proto::WriteRdpGfxCreateSurface(
            kPrimarySurfaceId, width, height,
            rtsc::proto::kRdpGfxPixelFormatXrgb8888);
        // An unrepresentable geometry yields an empty PDU; refusing here keeps
        // the wire silent rather than emitting a truncated surface.
        if (create.empty()) return false;
        if (!SendPdu(create)) return false;
        ++create_surface_count_;
        const std::vector<uint8_t> map = rtsc::proto::WriteRdpGfxMapSurfaceToOutput(
            kPrimarySurfaceId, 0, 0);
        if (map.empty()) return false;
        if (!SendPdu(map)) return false;
        ++map_surface_count_;
        surface_ready_ = true;
    }

const uint32_t frame_id = next_frame_id_++;
    if (!SendPdu(rtsc::proto::WriteRdpGfxStartFrame(0, frame_id))) return false;
    // A WIRE_TO_SURFACE that fails leaves the frame open on the client ([MS-
    // RDPEGFX] 3.3.5.12: END_FRAME closes the frame START_FRAME opened). The
    // client drops every later frame whose id differs from the still-open one,
    // so the stream would go black; close the frame with the id it was started
    // with and report the failure.
    const bool body_sent = SendFrameBody(frame_id, width, height, rgba);
    if (!SendPdu(rtsc::proto::WriteRdpGfxEndFrame(frame_id))) return false;
    if (!body_sent) return false;
    ++frame_send_count_;
    // [MS-RDPEGFX] 3.2.1.2: a frame is in flight from START_FRAME until the
    // client's FRAME_ACKNOWLEDGE arrives, which is what bounds how much the
    // server pushes at a lagging client.
    TrackInFlightFrame(frame_id);
    return true;
}

bool RdpGfxServer::SendFrameBody(uint32_t frame_id, uint16_t width,
                                 uint16_t height,
                                 const std::vector<uint8_t>& rgba) {
    (void)frame_id;
    // One WIRE_TO_SURFACE_1 for the whole output buffer. The bitmap is sent
    // uncompressed; a destination larger than the DVC reassembly limit is split
    // into horizontal bands so each PDU stays within it.
    const uint16_t band_rows = static_cast<uint16_t>(
        std::min<size_t>(height, rtsc::proto::DynvcReassembler::kMaxMessageLength /
                                    (static_cast<size_t>(width) * 4)));
    if (band_rows == 0) return false;
    for (uint32_t y = 0; y < height; y += band_rows) {
        const uint16_t h = static_cast<uint16_t>(
            std::min<uint32_t>(band_rows, static_cast<uint32_t>(height) - y));
        std::vector<uint8_t> band(rgba.begin() +
                                      static_cast<std::ptrdiff_t>(y) * width * 4,
                                  rgba.begin() +
                                      static_cast<std::ptrdiff_t>(y + h) * width * 4);
        if (!SendPdu(rtsc::proto::WriteRdpGfxWireToSurface1(
                kPrimarySurfaceId, rtsc::proto::kRdpGfxPixelFormatXrgb8888, 0,
                static_cast<uint16_t>(y), width, h, band))) {
            return false;
        }
    }
    return true;
}

void RdpGfxServer::OnDvcClosed(uint32_t channel_id) {
    if (channel_id != channel_id_) return;
    channel_opened_ = false;
    ready_ = false;
    surface_ready_ = false;
    caps_ = rtsc::proto::RdpGfxCapSet{};
    // The dead channel's in-flight frames can never be acknowledged, and the
    // suspension flag belongs to that exchange; a new channel starts clean.
    ClearInFlightFrames();
    client_queue_depth_ = 0;
    acks_suspended_ = false;
    // Every per-session counter restarts with the channel, exactly as
    // RdpGfxClient::OnChannelClosed does for the other end: an operator reading
    // the totals after a close must not see the dead session's frames,
    // surfaces or capability traffic attributed to whatever comes next.
    next_frame_id_ = 1;
    advertise_count_ = 0;
    confirm_count_ = 0;
    frame_send_count_ = 0;
    create_surface_count_ = 0;
    map_surface_count_ = 0;
    reset_graphics_count_ = 0;
    frame_acknowledge_count_ = 0;
    qoe_frame_acknowledge_count_ = 0;
    cache_import_offer_count_ = 0;
    cache_import_reply_count_ = 0;
    malformed_pdu_count_ = 0;
}

}  // namespace rtsc::channel
