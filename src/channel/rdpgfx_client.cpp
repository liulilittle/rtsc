// RDPGFX dynamic virtual channel client ([MS-RDPEGFX] 2.2).

#include "rtsc/channel/rdpgfx_client.h"

namespace rtsc::channel {
namespace {

constexpr const char* kChannelName = "Microsoft::Windows::RDS::Graphics";

}  // namespace

RdpGfxClient::RdpGfxClient(DrdynvcClient& transport)
    : transport_(transport) {}

RdpGfxClient::~RdpGfxClient() { transport_.RemoveListener(this); }

void RdpGfxClient::Reset() {
    channel_id_ = 0;
    started_ = false;
    channel_opened_ = false;
    ready_ = false;
    caps_ = rtsc::proto::RdpGfxCapSet{};
    last_frame_id_ = 0;
    total_frames_decoded_ = 0;
    current_frame_id_ = 0;
    frame_open_ = false;
    // The deferred-creation flag belongs to the old session: the DVC caps
    // exchange restarts on a reconnect, so a create that was waiting on the old
    // session's caps must not fire against the new one before its own caps
    // exchange completes.
    create_pending_ = false;
    channel_data_count_ = 0;
    confirm_parse_fail_count_ = 0;
    segmented_decode_fail_count_ = 0;
    header_parse_fail_count_ = 0;
    pdu_parse_fail_count_ = 0;
    // batch471: these are per-session diagnostics too; a reconnect starts a new
    // session, so the counters restart with it (the other clients already do
    // this for their counters).
    advertise_count_ = 0;
    transport_send_failed_ = false;
    transport_send_fail_count_ = 0;
    frame_acknowledge_count_ = 0;
    cache_import_offer_count_ = 0;
    cache_import_reply_count_ = 0;
    qoe_frame_acknowledge_count_ = 0;
    // batch472: the caps-confirm counter is a per-session diagnostic too.
    confirm_count_ = 0;
    // RDP_SEGMENTED_DATA history belongs to the channel session: a match in
    // the new session must not resolve against the previous one's bytes.
    bulk_decompressor_ = rtsc::proto::BulkDecompressor();
}

bool RdpGfxClient::SendCapsAdvertise() {
    if (!channel_opened_ || channel_id_ == 0) return false;
    const std::vector<uint8_t> pdu = advertise_minimal_
        ? rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal()
        : rtsc::proto::WriteRdpGfxCapsAdvertiseFull(v10_flags_);
    if (!transport_.SendChannelData(channel_id_, pdu)) {
        MarkTransportSendFailure();
        return false;
    }
    ++advertise_count_;
    return true;
}

bool RdpGfxClient::SendFrameAcknowledge(uint32_t queue_depth, uint32_t frame_id,
                                        uint32_t total_frames_decoded) {
    // [MS-RDPEGFX] 1.7: capability exchange takes place before any graphics
    // messages flow on the wire.
    if (!channel_opened_ || channel_id_ == 0 || !ready_) return false;
    const std::vector<uint8_t> pdu = rtsc::proto::WriteRdpGfxFrameAcknowledge(
        queue_depth, frame_id, total_frames_decoded);
    if (!transport_.SendChannelData(channel_id_, pdu)) {
        MarkTransportSendFailure();
        return false;
    }
    ++frame_acknowledge_count_;
    return true;
}

bool RdpGfxClient::SendCacheImportOffer(
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata>& entries) {
    // [MS-RDPEGFX] 1.7: capability exchange takes place before any graphics
    // messages flow on the wire.
    if (!channel_opened_ || channel_id_ == 0 || !ready_) return false;
    const std::vector<uint8_t> pdu =
        rtsc::proto::WriteRdpGfxCacheImportOffer(entries);
    // cacheEntriesCount is a u16, so the encoder returns an empty vector for a
    // list that cannot be described. Sending that as a DYNVC_DATA payload put a
    // zero-length graphics PDU on the wire and reported success.
    if (pdu.empty()) return false;
    if (!transport_.SendChannelData(channel_id_, pdu)) {
        MarkTransportSendFailure();
        return false;
    }
    ++cache_import_offer_count_;
    return true;
}

bool RdpGfxClient::SendQoeFrameAcknowledge(uint32_t frame_id,
                                           uint32_t timestamp,
                                           uint16_t time_diff_se,
                                           uint16_t time_diff_edr) {
    // [MS-RDPEGFX] 1.7: capability exchange takes place before any graphics
    // messages flow on the wire.
    if (!channel_opened_ || channel_id_ == 0 || !ready_) return false;
    const std::vector<uint8_t> pdu = rtsc::proto::WriteRdpGfxQoeFrameAcknowledge(
        frame_id, timestamp, time_diff_se, time_diff_edr);
    if (!transport_.SendChannelData(channel_id_, pdu)) {
        MarkTransportSendFailure();
        return false;
    }
    ++qoe_frame_acknowledge_count_;
    return true;
}

bool RdpGfxClient::ResendCapsAdvertise() {
    if (!channel_opened_ || channel_id_ == 0) return false;
    // [MS-RDPEGFX] 3.3.5.19: the reset is available only when the confirmed
    // capability set is VERSION103 or later.
    if (!rtsc::proto::IsResettableRdpGfxCapVersion(caps_.version)) return false;
    if (!SendCapsAdvertise()) return false;
    // The client MUST reset the channel state and MUST ignore any messages
    // sent by the server until the new CAPS_CONFIRM is received. That includes
    // the frame tracking state: an open frame from before the reset is dropped
    // and the decoded-frame counter restarts.
    ready_ = false;
    caps_ = rtsc::proto::RdpGfxCapSet{};
    current_frame_id_ = 0;
    frame_open_ = false;
    last_frame_id_ = 0;
    total_frames_decoded_ = 0;
    // The RDP_SEGMENTED_DATA context belongs to the reset channel state too: a
    // segment of the new period must not resolve a back-reference against bytes
    // produced before the reset ([MS-RDPEGFX] 3.1.9.1 lets segments reference
    // earlier output). Reset() and OnChannelClosed() already drop it.
    bulk_decompressor_ = rtsc::proto::BulkDecompressor();
    return true;
}

bool RdpGfxClient::Start() {
    if (started_) return true;
    transport_.AddListener(this);
    // The Graphics DVC is created BY THE SERVER ([MS-RDPEGFX] 1.5.1): the
    // client advertises RNS_UD_CS_SUPPORT_DYNVC_GFX_PROTOCOL and the server
    // initiates DYNVC_CREATE_REQ naming "Microsoft::Windows::RDS::Graphics";
    // OnChannelCreateRequest/OnChannelCreateAccepted adopt that channel and
    // advertise the capability sets. The client must NOT open a second,
    // client-initiated Graphics channel: the duplicate wedges the server's
    // graphics state machine (no CAPS_CONFIRM, no DVC data) and the surface
    // stays black.
    started_ = true;
    return true;
}

void RdpGfxClient::OnCapsResponse(uint16_t) {
    // The DVC caps exchange just completed: a deferred Start() may now create
    // the channel, because the DVC manager accepts CREATE_REQ only from here on.
    EnsureChannel();
}

void RdpGfxClient::EnsureChannel() {
    if (!create_pending_ || channel_id_ != 0) return;
    channel_id_ = transport_.CreateChannel(kChannelName);
    create_pending_ = false;
}

bool RdpGfxClient::OnChannelCreateRequest(const std::string& name) {
    // [MS-RDPEGFX] 2.1 / [MS-RDPEDYC] 2.2.2.1: the server creates the
    // Graphics channel and names it; accept only that name. A VOR (Video
    // Optimized Remoting) name is rejected so the DVC manager answers with
    // the failure status and the server keeps the graphics on RDPGFX instead
    // of switching to a video codec the client cannot decode.
    return name == kChannelName;
}

void RdpGfxClient::OnChannelCreateAccepted(uint32_t channel_id,
                                           const std::string& name) {
        if (name != kChannelName) return;
    // Adopt the server-chosen id: the DVC manager already put it in its active
    // set, so channel data flows to OnChannelData without a CREATE_RSP. The
    // local id from a deferred Start() (if any) is replaced, not reused: the
    // two id spaces are independent ([MS-RDPEDYC] 2.2.2.1).
    channel_id_ = channel_id;
    create_pending_ = false;
    channel_opened_ = true;
    SendCapsAdvertise();
}

void RdpGfxClient::OnChannelCreated(uint32_t channel_id) {
    if (channel_id != channel_id_) return;
    channel_opened_ = true;
    // [MS-RDPEGFX] 2.2.2.18: the client advertises its capability sets as
    // soon as the channel is created.
    SendCapsAdvertise();
}

void RdpGfxClient::OnStartFrame(const rtsc::proto::RdpGfxStartFrame& pdu) {
    current_frame_id_ = pdu.frame_id;
    frame_open_ = true;
}

void RdpGfxClient::OnEndFrame(const rtsc::proto::RdpGfxEndFrame& pdu) {
    // [MS-RDPEGFX] 3.3.5.12: every successfully decoded END_FRAME MUST be
    // acknowledged, and 2.2.2.13 takes the frameId from the START_FRAME *and*
    // END_FRAME messages. Gating on frame_open_ dropped the frame of a server
    // that groups by END_FRAME alone, so its Unacknowledged Frames element grew
    // without bound and it throttled the stream. frame_open_ guards the in-frame
    // mismatch check only; without an open frame the END_FRAME id is the frame id.
    if (frame_open_ && pdu.frame_id != current_frame_id_) return;
    frame_open_ = false;
    last_frame_id_ = pdu.frame_id;
    ++total_frames_decoded_;
    if (!auto_frame_acknowledge_) return;
    // [MS-RDPEGFX] 2.2.2.13 / 3.3.5.13: the client MUST send
    // FRAME_ACKNOWLEDGE in response to END_FRAME. queueDepth 0 = unavailable.
    SendFrameAcknowledge(0, pdu.frame_id, total_frames_decoded_);
}

void RdpGfxClient::OnChannelData(
    uint32_t channel_id, const std::vector<uint8_t>& data) {
    if (channel_id != channel_id_) return;
    // Counted here, before the wrap check: the diagnostic counts inbound
    // channel messages, and a segmented PDU is one of them. Counting it inside
    // OnDvcMessage would under-count exactly the wrapped traffic.
    ++channel_data_count_;
    // [MS-RDPEGFX] 2.1: the server MAY wrap the graphics messages of one PDU
    // in an RDP_SEGMENTED_DATA structure (descriptor 0xE0 SINGLE carrying an
    // RDP8_BULK_ENCODED_DATA body, or 0xE1 MULTIPART carrying a segment
    // array), and a real Windows server does exactly that. Treating such a
    // buffer as a run of RDPGFX_HEADERs made its first byte look like a
    // command id: a wrapped CAPS_CONFIRM was counted as a parse failure and
    // the channel never became ready, so every RDPGFX session against such a
    // server stayed black. Unwrap first, then dispatch what it carried.
    if (!data.empty() &&
        (data[0] == rtsc::proto::BulkDecompressor::kSegmentedDescriptorSingle ||
         data[0] == rtsc::proto::BulkDecompressor::kSegmentedDescriptorMultipart)) {
        std::vector<uint8_t> unwrapped;
        if (bulk_decompressor_.Decompress(data, &unwrapped) == 0) {
            // A rejected segment leaves the history in an unknown state: drop
            // the context so a later segment cannot decode against garbage.
            bulk_decompressor_ = rtsc::proto::BulkDecompressor();
            ++segmented_decode_fail_count_;
            return;
        }
        OnDvcMessage(unwrapped);
        return;
    }
    OnDvcMessage(data);
}

void RdpGfxClient::OnDvcMessage(const std::vector<uint8_t>& data) {
    // [MS-RDPEGFX] 2.1: decoding one channel message yields one or more
    // graphics messages, so a single reassembled buffer may carry several PDUs
    // back to back. Each RDPGFX_HEADER states its own pduLength; every one of
    // them must be dispatched, and a length that disagrees with the buffer is a
    // transport error (2.2.1.5) that drops the rest.
    //
    // The first PDU is the capability confirm, but it does not end the message:
    // a server packs CAPS_CONFIRM + RESET_GRAPHICS + CREATE_SURFACE +
    // MAP_SURFACE_TO_OUTPUT + START/WIRE/END into one channel message (FreeRDP's
    // rdpgfx_send_surface_frame_command writes START+WIRE+END into a single
    // write). Handing the whole buffer to the confirm parser and returning dropped
    // everything after it, leaving the client with no surface and no frame -- a
    // permanently black session.
    size_t at = 0;
    while (at < data.size()) {
        rtsc::proto::RdpGfxHeader header;
        if (rtsc::proto::RdpGfxHeader::parse(data.data() + at,
                                            data.size() - at,
                                            header) != rtsc::proto::Status::Ok) {
            // The header carries the command id and the length of everything that
            // follows. Rejecting one cannot be attributed to a payload parser:
            // the walk stops here, so PDUs packed behind it in this message are
            // never dispatched either (batch743).
            ++header_parse_fail_count_;
            return;
        }
        const std::vector<uint8_t> pdu(
            data.begin() + static_cast<std::ptrdiff_t>(at),
            data.begin() + static_cast<std::ptrdiff_t>(at + header.pdu_length));
        if (!ready_) {
            // The capability confirm arms the channel ([MS-RDPEGFX] 3.3.5.19);
            // everything that follows in this same message must still be
            // dispatched, so it goes through DispatchWire like any later PDU.
            if (header.cmd_id != rtsc::proto::RdpGfxCmdId::kCapsConfirm) {
                ++confirm_parse_fail_count_;
                return;
            }
            rtsc::proto::RdpGfxCapSet caps;
            if (rtsc::proto::ParseRdpGfxCapsConfirm(pdu.data(), pdu.size(),
                                                    caps) !=
                rtsc::proto::Status::Ok) {
                // A malformed confirm PDU leaves the channel unusable.
                ++confirm_parse_fail_count_;
                return;
            }
            // [MS-RDPEGFX] 3.3.5.19: a capability set whose version is not one of
            // the RDPGFX_CAPVERSION_* constants MUST be ignored.
            if (!rtsc::proto::IsKnownRdpGfxCapVersion(caps.version)) {
                ++confirm_parse_fail_count_;
                return;
            }
            caps_ = caps;
            ready_ = true;
            ++confirm_count_;
            at += header.pdu_length;
            continue;
        }
        DispatchWire(pdu);
        at += header.pdu_length;
    }
}

void RdpGfxClient::DispatchWire(const std::vector<uint8_t>& data) {
    rtsc::proto::RdpGfxHeader header;
    if (rtsc::proto::RdpGfxHeader::parse(data.data(), data.size(), header) !=
        rtsc::proto::Status::Ok) {
        ++pdu_parse_fail_count_;
        return;
    }
    switch (header.cmd_id) {
        case rtsc::proto::RdpGfxCmdId::kWireToSurface1: {
            if (!wire1_) return;
            rtsc::proto::RdpGfxWireToSurface1 w;
            if (rtsc::proto::ParseRdpGfxWireToSurface1(data.data(), data.size(),
                                                       w) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            wire1_(w);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kWireToSurface2: {
            if (!wire2_) return;
            rtsc::proto::RdpGfxWireToSurface2 w;
            if (rtsc::proto::ParseRdpGfxWireToSurface2(data.data(), data.size(),
                                                       w) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            wire2_(w);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kSolidFill: {
            if (!solid_fill_) return;
            rtsc::proto::RdpGfxSolidFill p;
            if (rtsc::proto::ParseRdpGfxSolidFill(data.data(), data.size(), p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            solid_fill_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kDeleteSurface: {
            if (!delete_surface_) return;
            rtsc::proto::RdpGfxDeleteSurface p;
            if (rtsc::proto::ParseRdpGfxDeleteSurface(data.data(), data.size(),
                                                      p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            delete_surface_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kResetGraphics: {
            if (!reset_graphics_) return;
            rtsc::proto::RdpGfxResetGraphics p;
            if (rtsc::proto::ParseRdpGfxResetGraphics(data.data(), data.size(),
                                                      p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            reset_graphics_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kEndFrame: {
            rtsc::proto::RdpGfxEndFrame p;
            if (rtsc::proto::ParseRdpGfxEndFrame(data.data(), data.size(), p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            OnEndFrame(p);
            if (end_frame_) end_frame_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kSurfaceToSurface: {
            if (!surface_to_surface_) return;
            rtsc::proto::RdpGfxSurfaceToSurface p;
            if (rtsc::proto::ParseRdpGfxSurfaceToSurface(data.data(), data.size(),
                                                         p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            surface_to_surface_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kCacheToSurface: {
            if (!cache_to_surface_) return;
            rtsc::proto::RdpGfxCacheToSurface p;
            if (rtsc::proto::ParseRdpGfxCacheToSurface(data.data(), data.size(),
                                                       p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            cache_to_surface_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kSurfaceToCache: {
            if (!surface_to_cache_) return;
            rtsc::proto::RdpGfxSurfaceToCache p;
            if (rtsc::proto::ParseRdpGfxSurfaceToCache(data.data(), data.size(),
                                                       p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            surface_to_cache_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kEvictCacheEntry: {
            if (!evict_cache_entry_) return;
            rtsc::proto::RdpGfxEvictCacheEntry p;
            if (rtsc::proto::ParseRdpGfxEvictCacheEntry(data.data(), data.size(),
                                                        p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            evict_cache_entry_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kCreateSurface: {
            if (!create_surface_) return;
            rtsc::proto::RdpGfxCreateSurface p;
            if (rtsc::proto::ParseRdpGfxCreateSurface(data.data(), data.size(),
                                                      p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            create_surface_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kMapSurfaceToOutput: {
            if (!map_surface_to_output_) return;
            rtsc::proto::RdpGfxMapSurfaceToOutput p;
            if (rtsc::proto::ParseRdpGfxMapSurfaceToOutput(data.data(), data.size(),
                                                           p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            map_surface_to_output_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kStartFrame: {
            rtsc::proto::RdpGfxStartFrame p;
            if (rtsc::proto::ParseRdpGfxStartFrame(data.data(), data.size(), p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            OnStartFrame(p);
            if (start_frame_) start_frame_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kCacheImportReply: {
            // Counted before the callback gate so the diagnostic reports a PDU the
            // server sent even when no consumer is wired.
            ++cache_import_reply_count_;
            if (!cache_import_reply_) return;
            rtsc::proto::RdpGfxCacheImportReply p;
            if (rtsc::proto::ParseRdpGfxCacheImportReply(data.data(), data.size(),
                                                         p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            cache_import_reply_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kMapSurfaceToWindow: {
            if (!map_surface_to_window_) return;
            rtsc::proto::RdpGfxMapSurfaceToWindow p;
            if (rtsc::proto::ParseRdpGfxMapSurfaceToWindow(data.data(), data.size(),
                                                           p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            map_surface_to_window_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kDeleteEncodingContext: {
            if (!delete_encoding_context_) return;
            rtsc::proto::RdpGfxDeleteEncodingContext p;
            if (rtsc::proto::ParseRdpGfxDeleteEncodingContext(
                    data.data(), data.size(), p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            delete_encoding_context_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kMapSurfaceToScaledOutput: {
            if (!map_surface_to_scaled_output_) return;
            rtsc::proto::RdpGfxMapSurfaceToScaledOutput p;
            if (rtsc::proto::ParseRdpGfxMapSurfaceToScaledOutput(
                    data.data(), data.size(), p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            map_surface_to_scaled_output_(p);
            return;
        }
        case rtsc::proto::RdpGfxCmdId::kMapSurfaceToScaledWindow: {
            if (!map_surface_to_scaled_window_) return;
            rtsc::proto::RdpGfxMapSurfaceToScaledWindow p;
            if (rtsc::proto::ParseRdpGfxMapSurfaceToScaledWindow(
                    data.data(), data.size(), p) !=
                rtsc::proto::Status::Ok) {
                ++pdu_parse_fail_count_;
                return;
            }
            map_surface_to_scaled_window_(p);
            return;
        }
        default:
            return;  // other graphics commands are not decoded yet
    }
}

void RdpGfxClient::OnChannelClosed(uint32_t channel_id) {
    if (channel_id != channel_id_) return;
    // Every per-session field of Reset() must be cleared here too: a reconnect
    // starts a new session, and the counters below are read by the operator
    // diagnostics. Leaving them behind attributed the dead session's totals to
    // the new one (D8: restart resets every flag, counter and marker).
    channel_id_ = 0;
    started_ = false;
    channel_opened_ = false;
    ready_ = false;
    caps_ = rtsc::proto::RdpGfxCapSet{};
    create_pending_ = false;
    // The per-session frame tracking belongs to the dead channel: a stale
    // `frame_open_` / `current_frame_id_` would let an END_FRAME on the next
    // session's channel match against the old id and be counted as decoded.
    // The frame totals restart with it too, exactly as Reset() and
    // ResendCapsAdvertise() already do, so the next session is not reported
    // as a continuation of the old one.
    current_frame_id_ = 0;
    frame_open_ = false;
    last_frame_id_ = 0;
    total_frames_decoded_ = 0;
    // CACHE_IMPORT_REPLY count is per-session too: a reply to an offer from
    // the dead session must not be attributed to the new one.
    // RDP_SEGMENTED_DATA history belongs to the channel session: a match in
    // the new session must not resolve against the previous one's bytes.
    cache_import_reply_count_ = 0;
    bulk_decompressor_ = rtsc::proto::BulkDecompressor();
    channel_data_count_ = 0;
    confirm_parse_fail_count_ = 0;
    segmented_decode_fail_count_ = 0;
    header_parse_fail_count_ = 0;
    pdu_parse_fail_count_ = 0;
    advertise_count_ = 0;
    frame_acknowledge_count_ = 0;
    cache_import_offer_count_ = 0;
    qoe_frame_acknowledge_count_ = 0;
    confirm_count_ = 0;
    transport_send_failed_ = false;
    transport_send_fail_count_ = 0;
}

void RdpGfxClient::MarkTransportSendFailure() {
    transport_send_failed_ = true;
    ++transport_send_fail_count_;
}

}  // namespace rtsc::channel

