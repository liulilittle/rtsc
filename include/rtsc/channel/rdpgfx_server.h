// RDPGFX dynamic virtual channel server ([MS-RDPEGFX] 2.2).
//
// The server-role mirror of rdpgfx_client.h. It opens the
// "Microsoft::Windows::RDS::Graphics" dynamic channel over an existing
// DrdynvcServer transport, confirms the client's capability sets, and streams
// frames:
//
//   CAPS_ADVERTISE (client) -> CAPS_CONFIRM (this class)
//   CREATE_SURFACE / MAP_SURFACE_TO_OUTPUT, then per frame:
//     START_FRAME / WIRE_TO_SURFACE_1 (uncompressed RGBA) / END_FRAME
//
// The pixel payload is UNCOMPRESSED XRGB_8888, which every RDPGFX client can
// decode; the codec negotiation therefore reduces to confirming a VERSION8
// capability set, the one both sides are guaranteed to share.
//
// One RdpGfxServer is created per session and used only from the session thread.
// Reference: [MS-RDPEGFX] 1.7 (capability exchange), 2.2.2, 3.3.5.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "rtsc/channel/drdynvc_server.h"
#include "rtsc/proto/rdpgfx.h"

namespace rtsc::channel {

class RdpGfxServer final : public DrdynvcServer::Listener {
 public:
    // Supplies one desktop frame as top-down RGBA8888 (4 bytes per pixel, R at
    // the lowest address). Returns false when the capture failed; the caller
    // then skips the frame.
    using CaptureFn = std::function<bool(uint16_t width, uint16_t height,
                                         std::vector<uint8_t>& rgba)>;

    // Receives a decoded inbound graphics PDU (the client's FRAME_ACKNOWLEDGE,
    // CACHE_IMPORT_OFFER or QOE_FRAME_ACKNOWLEDGE). Optional.
    //
    // The server itself maintains the Unacknowledged Frames ADM element and
    // applies backpressure through ShouldBackpressure(); this callback is the
    // observability hook for a consumer that wants the raw PDUs.
    using AckCallback =
        std::function<void(const rtsc::proto::RdpGfxHeader& header)>;

    // Supplies the Graphics Output Buffer size and monitor layout. Invoked when
    // the capability exchange completes ([MS-RDPEGFX] 2.2.2.14: RESET_GRAPHICS
    // announces them before any frame) and again by an explicit
    // SendResetGraphics call. The session owns the geometry, so it is injected
    // rather than carried as extra channel state.
    struct Geometry {
        uint16_t width = 0;
        uint16_t height = 0;
        std::vector<rtsc::proto::MonitorDef> monitors;
    };
    using GeometryProvider = std::function<Geometry()>;

    // Test hook: called for every outbound graphics PDU; returning false makes
    // the write fail. A test needs this to inject a transport failure at an
    // exact point (e.g. right after START_FRAME), which the real send path --
    // a void function -- cannot express.
    using SendHook = std::function<bool(const std::vector<uint8_t>& pdu)>;

    void set_geometry_provider(GeometryProvider provider) {
        geometry_provider_ = std::move(provider);
    }

    RdpGfxServer(DrdynvcServer& transport, CaptureFn capture);
    ~RdpGfxServer() override;

    RdpGfxServer(const RdpGfxServer&) = delete;
    RdpGfxServer& operator=(const RdpGfxServer&) = delete;

    // Starts the server half: registers as the transport's listener and opens
    // the Graphics channel. Returns false when the transport could not be
    // started or the channel id was exhausted; the caller then has no RDPGFX.
    bool Start();

    // Sends one frame. `width`/`height` are the negotiated Graphics Output
    // Buffer size; `capture` fills `rgba`. Returns false when the frame could
    // not be encoded or sent. Idempotent-safe: safe to call on a session that is
    // not ready (returns false without touching the wire).
    //
    // The primary surface (id 0) is created and mapped on the first call, so
    // [MS-RDPEGFX] 3.2.5.1's precondition ("the target surface identified in
    // the surfaceId field MUST exist on the client") holds before the first
    // WIRE_TO_SURFACE.
    bool SendFrame(uint16_t width, uint16_t height);

    // Sends RDPGFX_RESET_GRAPHICS ([MS-RDPEGFX] 2.2.2.14) announcing the new
    // Graphics Output Buffer size and monitor layout. The PDU is fixed at 340
    // bytes; `width`/`height` must be <= 32766 per the specification and
    // `monitors.size()` <= 16, so a value outside those bounds is refused (false)
    // rather than emitted as a malformed PDU the client would drop.
    //
    // Sending it resets the protocol on both sides: every surface this server
    // created before is gone (the client destroys its offscreen surfaces), so
    // the next frame re-creates and re-maps the primary surface.
    bool SendResetGraphics(
        uint16_t width, uint16_t height,
        const std::vector<rtsc::proto::MonitorDef>& monitors);

    void set_ack_callback(AckCallback cb) { ack_callback_ = std::move(cb); }

    // Test hook: invoked instead of the real wire write when set. A test that
    // needs a band to be refused (e.g. after START_FRAME) uses this, because the
    // transport's send function has no way to fail mid-frame.
    void set_send_hook(SendHook hook) { send_hook_ = std::move(hook); }

    // ---- state -------------------------------------------------------------
    bool channel_opened() const { return channel_opened_; }
    bool ready() const { return ready_; }
    uint32_t channel_id() const { return channel_id_; }
    // The capability set confirmed by the client, if any.
    const rtsc::proto::RdpGfxCapSet& caps() const { return caps_; }
    unsigned advertise_count() const { return advertise_count_; }
    unsigned confirm_count() const { return confirm_count_; }
    unsigned frame_send_count() const { return frame_send_count_; }
    // RESET_GRAPHICS sent for this channel session ([MS-RDPEGFX] 2.2.2.14: it
    // resets the protocol to the initial state, so every surface the server
    // created before it is gone and must be re-created).
    unsigned reset_graphics_count() const { return reset_graphics_count_; }
    // ---- flow control ([MS-RDPEGFX] 3.2.1.2 Unacknowledged Frames) --------
    // Frames sent since the last acknowledgement, and how many of them were
    // acknowledged in total. A client that never acknowledges leaves
    // frames_in_flight growing without bound.
    uint32_t frames_in_flight() const { return frames_in_flight_; }
    unsigned frame_acknowledge_count() const {
        return frame_acknowledge_count_;
    }
    unsigned qoe_frame_acknowledge_count() const {
        return qoe_frame_acknowledge_count_;
    }
    unsigned cache_import_offer_count() const {
        return cache_import_offer_count_;
    }
    // CACHE_IMPORT_REPLY PDUs sent in answer to those offers.
    unsigned cache_import_reply_count() const {
        return cache_import_reply_count_;
    }
    // Last queueDepth the client reported: 0 = unavailable,
    // kRdpGfxSuspendFrameAcknowledgement = it stopped acknowledging.
    uint32_t client_queue_depth() const { return client_queue_depth_; }
    bool acknowledgements_suspended() const {
        return acks_suspended_;
    }
    // True when the server should hold back new frames: the peer is lagging and
    // the window is full. `max_in_flight` 0 means "no limit".
    bool ShouldBackpressure(uint32_t max_in_flight) const {
        return !acks_suspended_ && max_in_flight != 0 &&
               frames_in_flight_ >= max_in_flight;
    }
    // CREATE_SURFACE / MAP_SURFACE_TO_OUTPUT PDUs sent for the primary surface.
    // Zero until the first frame; a client that never received them drops every
    // WIRE_TO_SURFACE ([MS-RDPEGFX] 3.2.5.1).
    unsigned create_surface_count() const { return create_surface_count_; }
    unsigned map_surface_count() const { return map_surface_count_; }
    unsigned malformed_pdu_count() const { return malformed_pdu_count_; }

 private:
    // DrdynvcServer::Listener
    void OnDvcData(uint32_t channel_id,
                   const std::vector<uint8_t>& message) override;
    void OnDvcClosed(uint32_t channel_id) override;

    void HandleMessage(const std::vector<uint8_t>& message);
    // Sends the WIRE_TO_SURFACE bands of one frame body. Returns false when a
    // band could not be written; the caller still closes the frame.
    bool SendFrameBody(uint32_t frame_id, uint16_t width, uint16_t height,
                       const std::vector<uint8_t>& rgba);
    bool SendPdu(const std::vector<uint8_t>& pdu);
    DrdynvcServer& transport_;
    // Unacknowledged Frames element ([MS-RDPEGFX] 3.2.1.2): clears on RESET_
    // GRAPHICS / SUSPEND / channel close, and drops one id per FRAME_ACKNOWLEDGE.
    void ClearInFlightFrames();
    void RemoveInFlightFrame(uint32_t frame_id);
    void TrackInFlightFrame(uint32_t frame_id);
    CaptureFn capture_;
    AckCallback ack_callback_;
    SendHook send_hook_;
    GeometryProvider geometry_provider_;
    uint32_t channel_id_ = 0;
    bool channel_opened_ = false;
    bool ready_ = false;
    // The primary surface has been announced (CREATE_SURFACE + MAP_SURFACE_TO_
    // OUTPUT sent). Reset with the channel, like ready_.
    bool surface_ready_ = false;
    rtsc::proto::RdpGfxCapSet caps_;
    uint32_t next_frame_id_ = 1;
    unsigned advertise_count_ = 0;
    unsigned confirm_count_ = 0;
    unsigned frame_send_count_ = 0;
    unsigned create_surface_count_ = 0;
    unsigned map_surface_count_ = 0;
    unsigned reset_graphics_count_ = 0;
    // Flow-control state: frames sent but not yet acknowledged, the ack totals,
    // and the client's reported queue depth.
    uint32_t frames_in_flight_ = 0;
    uint32_t client_queue_depth_ = 0;
    bool acks_suspended_ = false;
    // The Unacknowledged Frames element ([MS-RDPEGFX] 3.2.1.2) is a set of
    // frame ids, so an acknowledgement removes one id and only that id. A bare
    // counter cannot tell a replay from a genuine ack and would let a repeated
    // FRAME_ACKNOWLEDGE widen the backpressure window. The window is bounded by
    // the caller's max_in_flight (8 in server.cpp), but acknowledgements may be
    // suspended, which lifts the bound; the ring keeps at least the most recent
    // ids so a late ack still resolves, and drops the oldest entry once full
    // (a frame older than the whole ring was already outside any window).
    static constexpr size_t kTrackedFrames = 64;
    uint32_t tracked_ids_[kTrackedFrames] = {};
    size_t tracked_count_ = 0;
    unsigned frame_acknowledge_count_ = 0;
    unsigned qoe_frame_acknowledge_count_ = 0;
    unsigned cache_import_offer_count_ = 0;
    unsigned cache_import_reply_count_ = 0;
    unsigned malformed_pdu_count_ = 0;
};

}  // namespace rtsc::channel
