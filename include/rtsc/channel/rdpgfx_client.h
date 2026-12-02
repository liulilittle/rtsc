// RDPGFX dynamic virtual channel client ([MS-RDPEGFX] 2.2).
//
// Opens the "Microsoft::Windows::RDS::Graphics" dynamic virtual channel through
// an existing drdynvc transport, advertises the VERSION8 capability set with
// the THINCLIENT flag (RemoteFX codec), and waits for the server's
// RDPGFX_CAPS_CONFIRM_PDU before any graphics message is accepted.

#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/proto/bulk.h"
#include "rtsc/proto/rdpgfx.h"

namespace rtsc::channel {

class RdpGfxClient final : public IDrdynvcListener {
 public:
    // Receives a decoded WIRE_TO_SURFACE PDU. The bitmap_data pointer refers to
    // the channel buffer and is valid only for the duration of the call.
    using WireCallback = std::function<void(
        const rtsc::proto::RdpGfxWireToSurface1&)>;
    using Wire2Callback = std::function<void(
        const rtsc::proto::RdpGfxWireToSurface2&)>;

    // The transport must outlive this client.
    explicit RdpGfxClient(DrdynvcClient& transport);
    ~RdpGfxClient() override;

    RdpGfxClient(const RdpGfxClient&) = delete;
    RdpGfxClient& operator=(const RdpGfxClient&) = delete;

    // Sets the callbacks invoked for WIRE_TO_SURFACE_1 / _2 PDUs. Either may be
    // empty, in which case those PDUs are dropped.
    void set_wire_callback(WireCallback cb) { wire1_ = std::move(cb); }
    void set_wire2_callback(Wire2Callback cb) { wire2_ = std::move(cb); }

    // When true (the default), the client answers every END_FRAME PDU with a
    // FRAME_ACKNOWLEDGE PDU whose frameId is the ID of the most recently
    // processed frame ([MS-RDPEGFX] 2.2.2.13 / 3.3.5.13). A server that
    // receives no acknowledgement keeps its unacknowledged-frames list growing
    // and eventually throttles the frame rate. Set false to suppress the
    // response (the "opt out" path of 2.2.2.13).
    void set_auto_frame_acknowledge(bool enabled) {
        auto_frame_acknowledge_ = enabled;
    }
    bool auto_frame_acknowledge() const { return auto_frame_acknowledge_; }

    // Receives the decoded server PDUs that are not WIRE_TO_SURFACE. Each
    // callback may be empty, in which case that PDU type is dropped.
    using SolidFillCallback = std::function<void(
        const rtsc::proto::RdpGfxSolidFill&)>;
    using DeleteSurfaceCallback = std::function<void(
        const rtsc::proto::RdpGfxDeleteSurface&)>;
    using ResetGraphicsCallback = std::function<void(
        const rtsc::proto::RdpGfxResetGraphics&)>;
    using EndFrameCallback = std::function<void(
        const rtsc::proto::RdpGfxEndFrame&)>;

    void set_pdu_callback(SolidFillCallback solid_fill,
                          DeleteSurfaceCallback delete_surface,
                          ResetGraphicsCallback reset_graphics,
                          EndFrameCallback end_frame) {
        solid_fill_ = std::move(solid_fill);
        delete_surface_ = std::move(delete_surface);
        reset_graphics_ = std::move(reset_graphics);
        end_frame_ = std::move(end_frame);
    }

    // Per-PDU callbacks for the remaining server graphics commands. Each may be
    // empty, in which case that PDU type is dropped.
    using SurfaceToSurfaceCallback = std::function<void(
        const rtsc::proto::RdpGfxSurfaceToSurface&)>;
    using CacheToSurfaceCallback = std::function<void(
        const rtsc::proto::RdpGfxCacheToSurface&)>;
    using SurfaceToCacheCallback = std::function<void(
        const rtsc::proto::RdpGfxSurfaceToCache&)>;
    using EvictCacheEntryCallback = std::function<void(
        const rtsc::proto::RdpGfxEvictCacheEntry&)>;
    using CreateSurfaceCallback = std::function<void(
        const rtsc::proto::RdpGfxCreateSurface&)>;
    using MapSurfaceToOutputCallback = std::function<void(
        const rtsc::proto::RdpGfxMapSurfaceToOutput&)>;
    using StartFrameCallback = std::function<void(
        const rtsc::proto::RdpGfxStartFrame&)>;
    using CacheImportReplyCallback = std::function<void(
        const rtsc::proto::RdpGfxCacheImportReply&)>;
    using MapSurfaceToWindowCallback = std::function<void(
        const rtsc::proto::RdpGfxMapSurfaceToWindow&)>;
    using DeleteEncodingContextCallback = std::function<void(
        const rtsc::proto::RdpGfxDeleteEncodingContext&)>;
    using MapSurfaceToScaledOutputCallback = std::function<void(
        const rtsc::proto::RdpGfxMapSurfaceToScaledOutput&)>;
    using MapSurfaceToScaledWindowCallback = std::function<void(
        const rtsc::proto::RdpGfxMapSurfaceToScaledWindow&)>;

    void set_surface_to_surface_callback(SurfaceToSurfaceCallback cb) {
        surface_to_surface_ = std::move(cb);
    }
    void set_cache_to_surface_callback(CacheToSurfaceCallback cb) {
        cache_to_surface_ = std::move(cb);
    }
    void set_surface_to_cache_callback(SurfaceToCacheCallback cb) {
        surface_to_cache_ = std::move(cb);
    }
    void set_evict_cache_entry_callback(EvictCacheEntryCallback cb) {
        evict_cache_entry_ = std::move(cb);
    }
    void set_create_surface_callback(CreateSurfaceCallback cb) {
        create_surface_ = std::move(cb);
    }
    void set_map_surface_to_output_callback(MapSurfaceToOutputCallback cb) {
        map_surface_to_output_ = std::move(cb);
    }
    void set_start_frame_callback(StartFrameCallback cb) {
        start_frame_ = std::move(cb);
    }
    void set_cache_import_reply_callback(CacheImportReplyCallback cb) {
        cache_import_reply_ = std::move(cb);
    }
    void set_map_surface_to_window_callback(MapSurfaceToWindowCallback cb) {
        map_surface_to_window_ = std::move(cb);
    }
    void set_delete_encoding_context_callback(
        DeleteEncodingContextCallback cb) {
        delete_encoding_context_ = std::move(cb);
    }
    void set_map_surface_to_scaled_output_callback(
        MapSurfaceToScaledOutputCallback cb) {
        map_surface_to_scaled_output_ = std::move(cb);
    }
    void set_map_surface_to_scaled_window_callback(
        MapSurfaceToScaledWindowCallback cb) {
        map_surface_to_scaled_window_ = std::move(cb);
    }

    // Makes CAPS_ADVERTISE offer only the minimal VERSION8 + VERSION81 sets
    // instead of the full 10-capset list (A/B against a real server, 批379).
    // MUST be set before the first SendCapsAdvertise, i.e. before the channel
    // is adopted.
    void set_advertise_minimal(bool minimal) {
        advertise_minimal_ = minimal;
    }
    bool advertise_minimal() const { return advertise_minimal_; }

    // The VERSION10.x flags the full-list CAPS_ADVERTISE offers (批379 A/B:
    // 0x00 = FreeRDP h264 default, AVC enabled; 0x20 = current default).
    // MUST be set before the first SendCapsAdvertise.
    void set_advertise_v10_flags(uint32_t flags) { v10_flags_ = flags; }
    uint32_t advertise_v10_flags() const { return v10_flags_; }

    // Sends an RDPGFX_FRAME_ACKNOWLEDGE_PDU on the channel ([MS-RDPEGFX]
    // 2.2.2.13), normally in response to an RDPGFX_END_FRAME_PDU. Returns true
    // only when the PDU was handed to the transport.
    bool SendFrameAcknowledge(uint32_t queue_depth, uint32_t frame_id,
                             uint32_t total_frames_decoded);

    // Sends an RDPGFX_CACHE_IMPORT_OFFER_PDU on the channel ([MS-RDPEGFX]
    // 2.2.2.16) to inform the server of bitmap data present in the client's
    // persistent bitmap cache. Returns true only when the PDU was handed to the
    // transport.
    bool SendCacheImportOffer(
        const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata>& entries);

    // Sends an RDPGFX_QOE_FRAME_ACKNOWLEDGE_PDU on the channel ([MS-RDPEGFX]
    // 2.2.2.21) for Quality-of-Experience metrics. Returns true only when the
    // PDU was handed to the transport.
    bool SendQoeFrameAcknowledge(uint32_t frame_id, uint32_t timestamp,
                                 uint16_t time_diff_se, uint16_t time_diff_edr);

    // Sends an RDPGFX_CAPS_ADVERTISE_PDU on the channel ([MS-RDPEGFX]
    // 2.2.2.18) to advertise the client's capability sets. Returns true only
    // when the PDU was handed to the transport.
    bool SendCapsAdvertise();

    // Resends the RDPGFX_CAPS_ADVERTISE_PDU to reset the protocol ([MS-RDPEGFX]
    // 3.3.5.19). Allowed only when the confirmed capability set is VERSION103
    // or later; the channel state is reset (not ready, caps cleared) and server
    // messages are ignored until the next CAPS_CONFIRM. Returns true only when
    // the PDU was handed to the transport.
    bool ResendCapsAdvertise();

    // Opens the dynamic channel and starts listening. Returns false when the
    // channel was already opened (idempotent true) or the id is exhausted.
    bool Start();

    // Drops the per-session state after the transport was replaced
    // (auto-reconnect, [MS-RDPBCGR] 1.3.5). The listener registration is kept;
    // the confirmed caps and the old channel id are not. A later Start() opens
    // a fresh dynamic channel.
    void Reset();

    // ---- state -------------------------------------------------------------
    bool ready() const { return ready_; }
    bool channel_opened() const { return channel_opened_; }
    uint32_t channel_id() const { return channel_id_; }
    bool transport_send_failed() const { return transport_send_failed_; }
    unsigned transport_send_fail_count() const {
        return transport_send_fail_count_;
    }
    // The capability set confirmed by the server, if any.
    const rtsc::proto::RdpGfxCapSet& caps() const { return caps_; }
    unsigned advertise_count() const { return advertise_count_; }
    unsigned confirm_count() const { return confirm_count_; }
    unsigned frame_acknowledge_count() const { return frame_acknowledge_count_; }
    // The frameId of the most recently processed frame, used to populate
    // FRAME_ACKNOWLEDGE ([MS-RDPEGFX] 3.3.5.13).
    uint32_t last_frame_id() const { return last_frame_id_; }
    // The frameId announced by the most recent START_FRAME PDU, and whether a
    // frame is currently open ([MS-RDPEGFX] 2.2.2.11).
    uint32_t current_frame_id() const { return current_frame_id_; }
    bool frame_open() const { return frame_open_; }
    // Number of frames decoded since the connection was initiated, used for
    // totalFramesDecoded in FRAME_ACKNOWLEDGE.
    uint32_t total_frames_decoded() const { return total_frames_decoded_; }
    unsigned cache_import_offer_count() const {
        return cache_import_offer_count_;
    }
    // CACHE_IMPORT_REPLY PDUs received (2.2.2.15). Counted before the callback
    // gate: an operator needs to see the server sent one even when no consumer
    // is wired, otherwise the missing consumer looks like a missing server.
    unsigned cache_import_reply_count() const {
        return cache_import_reply_count_;
    }
    unsigned qoe_frame_acknowledge_count() const {
        return qoe_frame_acknowledge_count_;
    }
    // Total channel-data messages delivered to OnChannelData on the adopted
    // channel, before any version gate (diagnostics, 批378).
    unsigned channel_data_count() const { return channel_data_count_; }
    // Channel-data messages that failed CAPS_CONFIRM parsing or version
    // validation while the channel was not ready (diagnostics, 批378).
    unsigned confirm_parse_fail_count() const {
        return confirm_parse_fail_count_;
    }
    // RDP_SEGMENTED_DATA structures ([MS-RDPEGFX] 2.1) the bulk decompressor
    // rejected. Distinct from a CAPS_CONFIRM failure: this one says the wire
    // framing/segment history is corrupt, not that the peer's capability set was
    // unacceptable, and the two have opposite remedies.
    unsigned segmented_decode_fail_count() const {
        return segmented_decode_fail_count_;
    }
    // Graphics PDUs this client subscribed to but could not decode: a payload
    // whose declared length disagrees with its body. Distinct from both counters
    // above -- the channel framing and the capability exchange were fine, so the
    // peer sent an RDPGFX PDU that cannot be parsed (batch742).
    unsigned pdu_parse_fail_count() const { return pdu_parse_fail_count_; }
    // RDPGFX headers this channel could not even identify: an unknown command id
    // or a pduLength that contradicts the buffer. Distinct from pdu_parse_fail:
    // there is no PDU to hand to the payload parser at all, so the walk stops and
    // any PDUs packed behind it in the same message are never dispatched.
    unsigned header_parse_fail_count() const {
        return header_parse_fail_count_;
    }
    // Uncompressed bytes the RDP_SEGMENTED_DATA context has produced. Non-zero
    // means a back-reference window is populated; a protocol reset must return it
    // to zero ([MS-RDPEGFX] 3.3.5.19 MUST reset the channel state).
    size_t segmented_bytes_decoded() const {
        return bulk_decompressor_.written();
    }

    // ---- IDrdynvcListener --------------------------------------------------
    void OnChannelCreated(uint32_t channel_id) override;
    void OnChannelData(uint32_t channel_id,
                       const std::vector<uint8_t>& data) override;
    void OnChannelClosed(uint32_t channel_id) override;
    // DVC caps exchange just completed ([MS-RDPEDYC] 2.2.1): the DVC manager
    // now accepts channel creation, so a Start() that was waiting on caps
    // issues its CREATE_REQ here.
    void OnCapsResponse(uint16_t version) override;
    // The server initiated a DVC channel creation ([MS-RDPEDYC] 2.2.2.1):
    // accept only the Graphics channel name and reject the others so the
    // server keeps graphics on RDPGFX instead of switching to a codec the
    // client cannot render.
    bool OnChannelCreateRequest(const std::string& name) override;
    // The DVC manager accepted the server's CREATE_REQ: adopt the server-
    // chosen channel id and arm the channel, then advertise capabilities.
    void OnChannelCreateAccepted(uint32_t channel_id,
                                 const std::string& name) override;

 private:
    // One reassembled channel buffer may hold several RDPGFX PDUs back to
    // back ([MS-RDPEGFX] 2.1: decoding one RDP_SEGMENTED_DATA yields one or
    // more graphics messages); each is dispatched on its own pduLength.

    // Dispatches the graphics messages of one (already unwrapped) buffer.
    void OnDvcMessage(const std::vector<uint8_t>& data);
    void DispatchWire(const std::vector<uint8_t>& data);
    // Handles exactly one PDU (its whole buffer).
    // Records the most recently processed frame and, when auto-acknowledge is
    // enabled, sends FRAME_ACKNOWLEDGE in response to an END_FRAME.
    void OnEndFrame(const rtsc::proto::RdpGfxEndFrame& pdu);
    // Opens a frame: records the frameId announced by START_FRAME. An END_FRAME
    // whose frameId does not match the open frame is ignored.
    void OnStartFrame(const rtsc::proto::RdpGfxStartFrame& pdu);
    // Issues the DVC CREATE_REQ when the DVC caps exchange is complete. When
    // Start() is called before caps complete, the request is deferred
    // (create_pending_) and fired from OnCapsResponse instead, because a DVC
    // manager that has not finished its caps exchange ignores CREATE_REQ
    // ([MS-RDPEDYC] 2.2.2) and the server would never open the Graphics
    // channel, leaving the RDPGFX surface black.
    void EnsureChannel();
    void MarkTransportSendFailure();

    DrdynvcClient& transport_;
    // Defer the DVC CREATE_REQ until the DVC caps exchange completed (批377):
    // set when Start() ran before the transport reported caps-ready.
    bool create_pending_ = false;
    uint32_t channel_id_ = 0;
    bool started_ = false;
    bool channel_opened_ = false;
    bool ready_ = false;
    // RDP_SEGMENTED_DATA history for the messages this channel carries
    // ([MS-RDPEGFX] 3.1.9.1): segment bodies may reference bytes produced by
    // earlier segments, so one context lives for the channel session.
    rtsc::proto::BulkDecompressor bulk_decompressor_;
    rtsc::proto::RdpGfxCapSet caps_;
    unsigned advertise_count_ = 0;
    bool transport_send_failed_ = false;
    unsigned transport_send_fail_count_ = 0;
    unsigned confirm_count_ = 0;
    unsigned frame_acknowledge_count_ = 0;
    unsigned cache_import_offer_count_ = 0;
    unsigned qoe_frame_acknowledge_count_ = 0;
    unsigned channel_data_count_ = 0;
    unsigned confirm_parse_fail_count_ = 0;
    unsigned segmented_decode_fail_count_ = 0;
    unsigned pdu_parse_fail_count_ = 0;
    unsigned header_parse_fail_count_ = 0;
    // CAPS_ADVERTISE offers only VERSION8 + VERSION81 when set (批379 A/B).
    bool advertise_minimal_ = false;
    // VERSION10.x flags for the full-list advertise (批379 A/B).
    uint32_t v10_flags_ = 0x00000020;  // kRdpGfxCapsFlagAvcDisabled default
    // Auto-answer END_FRAME with FRAME_ACKNOWLEDGE ([MS-RDPEGFX] 2.2.2.13).
    bool auto_frame_acknowledge_ = true;
    uint32_t last_frame_id_ = 0;
    uint32_t total_frames_decoded_ = 0;
    // The frameId announced by the most recent START_FRAME, and whether a
    // frame is currently open ([MS-RDPEGFX] 2.2.2.11).
    uint32_t current_frame_id_ = 0;
    bool frame_open_ = false;
    WireCallback wire1_;
    Wire2Callback wire2_;
    SolidFillCallback solid_fill_;
    DeleteSurfaceCallback delete_surface_;
    ResetGraphicsCallback reset_graphics_;
    EndFrameCallback end_frame_;
    SurfaceToSurfaceCallback surface_to_surface_;
    CacheToSurfaceCallback cache_to_surface_;
    SurfaceToCacheCallback surface_to_cache_;
    EvictCacheEntryCallback evict_cache_entry_;
    CreateSurfaceCallback create_surface_;
    MapSurfaceToOutputCallback map_surface_to_output_;
    StartFrameCallback start_frame_;
    CacheImportReplyCallback cache_import_reply_;
    unsigned cache_import_reply_count_ = 0;
    MapSurfaceToWindowCallback map_surface_to_window_;
    DeleteEncodingContextCallback delete_encoding_context_;
    MapSurfaceToScaledOutputCallback map_surface_to_scaled_output_;
    MapSurfaceToScaledWindowCallback map_surface_to_scaled_window_;
};

}  // namespace rtsc::channel
