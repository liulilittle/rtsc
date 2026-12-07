// Graphics pipeline: applies decoded RDP graphics updates to a UI surface.
//
// This is the seam between the protocol layer (rtsc_proto: parsed updates and
// bitmap decoders) and the UI layer (rtsc_ui: the Surface the window presents).
// The protocol layer says "a bitmap update landed here"; this class turns that
// into pixels on the surface, choosing the right decoder from the update flags.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "rtsc/client/view.h"
#include "rtsc/proto/bitmap.h"
#include "rtsc/proto/multimon.h"
#include "rtsc/proto/rdpgfx.h"
#include "rtsc/proto/output.h"
#include "rtsc/proto/rfx.h"
#include "rtsc/proto/rfx_progressive.h"
#include "rtsc/proto/h264.h"
#include "rtsc/proto/surface.h"
#include "rtsc/render/order_engine.h"
#include "rtsc/ui/surface.h"

namespace rtsc::client {

// Client memory bound for one desktop/monitor surface: 8192 x 8192 pixels
// (256 MiB as RGBA). A server-granted desktop size or monitor-layout union
// above this is rejected instead of allocated; the server's own desktop limit
// is the same 8192 x 8192, and the union cap leaves room for multi-monitor
// spans that trade one axis for the other.
inline constexpr uint64_t kMaxSurfacePixels = 8192ull * 8192ull;

// Largest representable value on either axis of a surface, monitor layout or
// mapping target: the budget above is 8192 x 8192, so no axis may exceed it.
// An origin or target past this cannot be placed anywhere the compositor can
// paint, and converting it to int would overflow.
inline constexpr uint32_t kMaxSurfaceDimension = 8192u;

// A half-open rectangle in surface coordinates: [left, right) x [top, bottom).
// `empty()` is true when nothing is covered, which is how the pipeline says
// "no pixel changed since the last clear_dirty()".
struct Rect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    bool empty() const noexcept { return right <= left || bottom <= top; }
    int width() const noexcept { return right - left; }
    int height() const noexcept { return bottom - top; }

    // Smallest rectangle covering both operands. An empty operand is the
    // identity, so unioning into a cleared region starts the region there.
    static Rect Union(const Rect& a, const Rect& b) noexcept {
        if (a.empty()) return b;
        if (b.empty()) return a;
        Rect r;
        r.left = a.left < b.left ? a.left : b.left;
        r.top = a.top < b.top ? a.top : b.top;
        r.right = a.right > b.right ? a.right : b.right;
        r.bottom = a.bottom > b.bottom ? a.bottom : b.bottom;
        return r;
    }
};

class GraphicsPipeline {
 public:
    GraphicsPipeline(uint16_t width, uint16_t height);

    ui::Surface& surface() noexcept { return surface_; }
    const ui::Surface& surface() const noexcept { return surface_; }

    uint16_t width() const noexcept { return surface_.width(); }
    uint16_t height() const noexcept { return surface_.height(); }

    // ---- Multi-monitor -----------------------------------------------------

    // Installs the server's monitor layout and rebuilds the pipeline for it:
    // `surface()` becomes the virtual desktop (the union of all monitors) and
    // one surface per monitor is created. An empty `monitors` restores the
    // single-surface path. Any already-painted pixels are lost, like Resize().
    void set_monitor_layout(std::vector<proto::MonitorDef> monitors);

    size_t monitor_count() const noexcept { return monitors_.size(); }
    const proto::MonitorDef* monitor(size_t index) const;
    // The surface for monitor `index`, or nullptr when out of range / no layout.
    ui::Surface* monitor_surface(size_t index);
    const ui::Surface* monitor_surface(size_t index) const;

    // The virtual desktop size (the union of all monitors) and the position of
    // its top-left corner in the virtual desktop coordinate space. With no
    // layout the origin is (0,0) and the size is the single surface's.
    int virtual_width() const noexcept;
    int virtual_height() const noexcept;
    int origin_x() const noexcept { return origin_x_; }
    int origin_y() const noexcept { return origin_y_; }

    // Copies monitor `index`'s rectangle of the virtual desktop into `dst` at
    // 1:1 (clipped to `dst`). This is what a per-monitor window presents.
    void RenderMonitorTo(size_t index, ui::Surface& dst) const;

    // Same 1:1 copy, restricted to the rows/columns the given virtual-desktop
    // rectangle covers on this monitor. Returns false when the dirty rectangle
    // does not intersect the monitor at all, so the caller can skip the
    // present entirely. `dirty` is in virtual-desktop coordinates.
    bool RenderMonitorTo(size_t index, ui::Surface& dst, const Rect& dirty,
                         Rect& dst_dirty) const;

    // Recreates the surface at a new size (used when the server's Demand Active
    // reveals a desktop size that differs from the one the window was created
    // with). Any already-painted pixels are lost; callers use this right after
    // Connect(), before the desktop has been painted.
    void Resize(uint16_t width, uint16_t height);

    // The bounding box of every surface pixel changed by an inbound update
    // since the last clear_dirty(), clipped to the surface. It starts as the
    // whole surface because the first frame must always be painted.
    //
    // A remote desktop is idle most of the time, and when it is not, the
    // server sends small rectangles (a caret, a highlight, one window being
    // dragged). Repainting and re-uploading the entire surface for each of
    // those is what makes a naive client flicker while mstsc does not: the
    // window only needs the changed rectangle, and a frame that changes
    // nothing needs no paint at all.
    //
    // batch942: the changed pixels are kept as a small set of rectangles
    // (dirty_regions()) instead of one box. Two small updates 1700 px apart
    // union into a box covering almost the whole desktop, so every frame
    // between them re-scales and re-uploads nearly a full screen. The box is
    // still reported for callers that only need "something changed and
    // roughly where"; the per-rectangle set is what keeps a far-apart pair of
    // carets cheap.
    static constexpr size_t kMaxDirtyRegions = 8;

    const Rect& dirty_region() const noexcept { return dirty_region_; }
    // The merged, clipped update rectangles (never more than
    // kMaxDirtyRegions). Empty when nothing changed.
    const std::vector<Rect>& dirty_regions() const noexcept {
        return dirty_regions_;
    }
    bool dirty() const noexcept { return !dirty_region_.empty(); }
    void clear_dirty() noexcept {
        dirty_regions_.clear();
        dirty_region_ = Rect();
    }

    // True while a server frame is open: a Frame Marker with
    // SURFACECMD_FRAMEACTION_BEGIN arrived and its END has not. A frame is one
    // logical picture split across several Set Surface Bits commands, and
    // presenting a rectangle from the middle of it shows a half-updated
    // desktop -- the horizontal tear you see in a game without vertical sync.
    // A consumer that paints must wait while this is true; the pipeline also
    // refuses to publish dirty rectangles until the frame closes, so a caller
    // that only looks at dirty_region() is protected even if it never polls.
    bool frame_open() const noexcept { return frame_open_; }

    // Opens a frame for a graphics pipeline that carries its own boundary
    // PDUs. RDPGFX reports the same split picture through START_FRAME and
    // END_FRAME ([MS-RDPEGFX] 2.2.2.11/2.2.2.12): every command between them
    // is one logical frame, exactly like the fast-path Frame Marker's
    // BEGIN/END. Both protocols drive the same hold, because a session runs
    // one graphics pipeline at a time.
    void OpenFrame();

    // Closes an open frame and publishes the rectangle it accumulated.
    // Returns false and counts a rejection when no frame was open: an END with
    // no BEGIN is out of order, and honouring it would flush whatever an
    // unrelated earlier frame left behind.
    bool CloseFrame();
    // Frames closed by their END boundary, and boundaries rejected as out of
    // order. A server that never closes a frame would otherwise stall the
    // picture forever with no diagnostic.
    uint64_t frames_completed() const noexcept { return frames_completed_; }

    uint64_t frame_marker_reject_count() const noexcept {
        return frame_marker_reject_count_;
    }

    // frameIDs of Frame Markers this pipeline closed that the front-end has not
    // acknowledged yet, oldest first. [MS-RDPRFX] 2.2.3.1: the client MUST
    // acknowledge each completed frame once it has presented it, and the server
    // uses those acknowledgements as a window to pace in-flight frames. Without
    // them the server can only throttle the session as a whole.
    //
    // This is a queue, not a single slot: one drain can complete several frames
    // (the server pipelines up to the window its capability set advertised, and
    // PumpDrain reads until the socket goes quiet). Keeping only the newest id
    // drops the earlier acknowledgements, the window never drains, and the
    // server slows the frame rate or stops -- the stutter the acknowledgement
    // exists to prevent. The bound matches the ack window the pipeline
    // advertises (FrameAcknowledgeCapabilitySet), so a peer that respects the
    // hint can never overflow it; a peer that ignores it loses only the oldest
    // ids, and 0xFFFFFFFF covers those when the queue overflows.
    static constexpr size_t kPendingFrameAckCapacity = 8;
    size_t pending_frame_ack_count() const noexcept {
        return pending_frame_acks_.size();
    }
    // The id at the head of the queue, or 0 when nothing is pending.
    uint32_t last_completed_frame_id() const noexcept {
        return pending_frame_acks_.empty() ? 0 : pending_frame_acks_.front();
    }
    // Pops the oldest id, so each frame is acknowledged exactly once. Returns 0
    // when nothing is pending.
    uint32_t TakeCompletedFrameId() noexcept;
    // True when completed ids were dropped because the queue was full. The
    // front-end acknowledges 0xFFFFFFFF once to cover them.
    bool frame_ack_overflow() const noexcept { return frame_ack_overflow_; }
    void ClearFrameAckOverflow() noexcept { frame_ack_overflow_ = false; }

    // Marks the whole surface dirty (a fresh surface has unknown contents).
    void mark_all_dirty() noexcept {
        MarkDirtyRect(Rect{0, 0, surface_.width(), surface_.height()});
    }

    // Applies one parsed fast-path output PDU (bitmap / palette / synchronize /
    // pointer / orders updates). Returns the number of visible updates applied:
    // blitted rectangles, orders, and a pointer-position move that repainted
    // pixels (an order count, not a rectangle/pixel count).
    int ApplyFastPathOutput(const proto::FastPathOutputPdu& pdu);

    // Applies one parsed slow-path graphics update (bitmap / orders / palette /
    // synchronize). Returns the number of drawing operations applied: for a
    // bitmap update that is the number of blitted rectangles, for an orders
    // update it is the number of orders applied (an order count, not a
    // rectangle/pixel count). Unimplemented update types are dropped and
    // return 0.
    int ApplySlowPathUpdate(const proto::SlowPathGraphicsUpdate& update);

    // Applies one decoded RDPGFX WIRE_TO_SURFACE PDU. WIRE_TO_SURFACE_1 carries
    // the bitmap in `bitmap_data`; WIRE_TO_SURFACE_2 (progressive) is not
    // decoded yet and is dropped. A CAVIDEO (RemoteFX) PDU is decoded through
    // the RemoteFX pipeline and blitted at destRect; an UNCOMPRESSED PDU is
    // blitted raw. Returns the number of tiles blitted.
    int ApplyRdpGfxWireToSurface(const proto::RdpGfxWireToSurface1& pdu);
    int ApplyRdpGfxWireToSurface(const proto::RdpGfxWireToSurface2& pdu);

    // Applies one decoded RDPGFX_SOLIDFILL_PDU: fills every fillRect with the
    // solid colour. Returns the number of rectangles filled.
    int ApplyRdpGfxSolidFill(const proto::RdpGfxSolidFill& pdu);

    // Surface management ([MS-RDPEGFX] 3.3.1.6 Offscreen Surface ADM element).
    // CREATE_SURFACE creates an offscreen surface of the given size; a repeated
    // surfaceId replaces the previous surface. DELETE_SURFACE drops it.
    void ApplyRdpGfxCreateSurface(const proto::RdpGfxCreateSurface& pdu);
    void ApplyRdpGfxDeleteSurface(const proto::RdpGfxDeleteSurface& pdu);

    // Applies one decoded RDPGFX_SURFACE_TO_SURFACE_PDU: copies the source
    // rectangle to every destination point. Returns the number of copies made.
    int ApplyRdpGfxSurfaceToSurface(const proto::RdpGfxSurfaceToSurface& pdu);

    // Bitmap cache management ([MS-RDPEGFX] 3.3.1.4): SURFACE_TO_CACHE stores
    // the source rectangle into cacheSlot; CACHE_TO_SURFACE copies a cached
    // bitmap to every destination point; EVICT_CACHE_ENTRY drops a slot.
    int ApplyRdpGfxSurfaceToCache(const proto::RdpGfxSurfaceToCache& pdu);
    int ApplyRdpGfxCacheToSurface(const proto::RdpGfxCacheToSurface& pdu);
    void ApplyRdpGfxEvictCacheEntry(const proto::RdpGfxEvictCacheEntry& pdu);

    // Maps an offscreen surface to a rectangle of the output buffer
    // ([MS-RDPEGFX] 3.3.1.7). Returns true when the surface was found.
    bool ApplyRdpGfxMapSurfaceToOutput(
        const proto::RdpGfxMapSurfaceToOutput& pdu);

    // Maps a surface to a scaled rectangle of the Graphics Output Buffer
    // ([MS-RDPEGFX] 2.2.2.22 / 3.3.1.7): like MAP_SURFACE_TO_OUTPUT plus a
    // targetWidth/targetHeight the surface is scaled to. Returns true when the
    // surface was found.
    bool ApplyRdpGfxMapSurfaceToScaledOutput(
        const proto::RdpGfxMapSurfaceToScaledOutput& pdu);

    // Maps a surface to a RAIL window ([MS-RDPEGFX] 3.3.1.15 Surface to Window
    // Mapping ADM). The mappedWidth/mappedHeight rectangle on the surface is
    // associated with the window. Returns true when the surface was found.
    bool ApplyRdpGfxMapSurfaceToWindow(
        const proto::RdpGfxMapSurfaceToWindow& pdu);

    // Maps a surface to a RAIL window with a target size ([MS-RDPEGFX]
    // 2.2.2.23): like MAP_SURFACE_TO_WINDOW plus targetWidth/targetHeight the
    // surface is scaled to. Returns true when the surface was found.
    bool ApplyRdpGfxMapSurfaceToScaledWindow(
        const proto::RdpGfxMapSurfaceToScaledWindow& pdu);

    // Deletes a compression context used by WIRE_TO_SURFACE_2 ([MS-RDPEGFX]
    // 3.3.5.3). Both the codec context and the surface must exist; an unknown
    // surface is rejected. Returns true when the deletion was recorded.
    bool ApplyRdpGfxDeleteEncodingContext(
        const proto::RdpGfxDeleteEncodingContext& pdu);

    // Rebuilds the Graphics Output Buffer at the new size and installs the
    // server's monitor layout ([MS-RDPEGFX] 2.2.2.14). Any already-painted
    // pixels are lost, like Resize(). Returns false when the new size exceeds
    // the surface memory budget.
    bool ApplyRdpGfxResetGraphics(const proto::RdpGfxResetGraphics& pdu);

    // The current output mapping (for tests / diagnostics).
    uint16_t output_surface_id() const { return output_mapping_.surface_id; }
    uint32_t output_origin_x() const { return output_mapping_.origin_x; }
    uint32_t output_origin_y() const { return output_mapping_.origin_y; }
    uint32_t output_target_width() const { return output_mapping_.target_width; }
    uint32_t output_target_height() const {
        return output_mapping_.target_height;
    }

    // Test hook (batch499): loads persistent tiles into the order engine so a
    // SavePersistentBitmapCache round-trip can be exercised without a full RDP
    // session. Mirrors what the real loader does at connect time.
    size_t LoadPersistentTilesForTest(const uint8_t* data, size_t size,
                                      uint8_t cell_id) {
        return order_engine_.LoadPersistentTiles(data, size, cell_id);
    }

    // Test hook (batch499): collects the persistent keys the order engine holds,
    // so a save/load round-trip can assert the keys survived.
    std::pair<std::vector<uint32_t>, std::vector<uint32_t>>
    CollectPersistentKeysForTest() const {
        std::vector<uint32_t> k1, k2;
        order_engine_.CollectPersistentKeys(k1, k2);
        return {std::move(k1), std::move(k2)};
    }

    // The Surface to Window Mapping ADM element ([MS-RDPEGFX] 3.3.1.15): one
    // entry per mapped surface, in insertion order.
    size_t window_mapping_count() const { return window_mappings_.size(); }
    // Test hook: the pixels an offscreen surface currently holds. Delivery to
    // an offscreen surface is otherwise unobservable (only RenderTo composites),
    // so the RDPGFX write path cannot be asserted without it.
    bool offscreen_pixel(uint16_t surface_id, int x, int y, uint8_t& r,
                         uint8_t& g, uint8_t& b, uint8_t& a) const {
        for (const auto& entry : offscreen_surfaces_) {
            if (entry.first == surface_id) {
                return entry.second.GetPixel(x, y, r, g, b, a);
            }
        }
        return false;
    }
    uint16_t window_surface_id(size_t index) const {
        return window_mappings_[index].surface_id;
    }
    uint64_t window_id(size_t index) const {
        return window_mappings_[index].window_id;
    }
    uint32_t window_mapped_width(size_t index) const {
        return window_mappings_[index].mapped_width;
    }
    uint32_t window_mapped_height(size_t index) const {
        return window_mappings_[index].mapped_height;
    }
    uint32_t window_target_width(size_t index) const {
        return window_mappings_[index].target_width;
    }
    uint32_t window_target_height(size_t index) const {
        return window_mappings_[index].target_height;
    }

    // The deleted-encoding-context log (for tests / diagnostics): one entry per
    // DELETE_ENCODING_CONTEXT that named a known surface.
    size_t deleted_encoding_context_count() const {
        return deleted_encoding_contexts_.size();
    }
    uint32_t deleted_encoding_context_id(size_t index) const {
        return deleted_encoding_contexts_[index].codec_context_id;
    }
    uint16_t deleted_encoding_surface_id(size_t index) const {
        return deleted_encoding_contexts_[index].surface_id;
    }

    // Pointer position from the last pointer-position update, if any.
    bool has_pointer() const noexcept { return has_pointer_; }
    uint16_t pointer_x() const noexcept { return pointer_x_; }
    uint16_t pointer_y() const noexcept { return pointer_y_; }

    // batch469: drops all session-scoped pointer state (the cached shape, the
    // 32-entry cache and the style/position). A reconnect reuses the pipeline,
    // and a kCachedPointer PDU that arrives before any full colour-pointer
    // update in the new session would otherwise composite the previous
    // session's shape ([MS-RDPBCGR] 2.2.7.1.5).
    void ResetPointerState() noexcept;

    // batch655: drops the session-scoped primary-order state (the persistent
    // orderType/bounds/body fields and the brush cache). A reconnect reuses
    // the pipeline, and the new session starts from the initial orderType
    // ([MS-RDPEGDI] 2.2.2.2.1.1.2); a first type-less order would otherwise
    // be parsed as the previous session's last order. The persistent bitmap
    // cache is deliberately kept (cross-session, [MS-RDPBCGR] 3.1.1.13).
    void ResetOrderState();

    // Drops the RDPGFX session state that RESET_GRAPHICS resets to its initial
    // value ([MS-RDPEGFX] 3.3.5.14): the Offscreen Surface / Bitmap Cache /
    // Surface to Window Mapping / Graphics Output Buffer ADM elements, the H.264
    // decoder contexts, the ClearCodec sequence counter and the progressive tile
    // grid. A reconnect replaces the whole session and this Client owns the
    // pipeline, so a front-end that does not receive a RESET_GRAPHICS for the new
    // session would otherwise paint onto the old session's surfaces (a surfaceId
    // the new server never created) and reject its first ClearCodec stream.
    //
    // Deliberately NOT reset here: the persistent bitmap cache (it belongs to
    // the connection, [MS-RDPBCGR] 3.1.1.13), the zoom/fit view state, and the
    // pointer / primary-order state (ResetPointerState / ResetOrderState).
    void ResetRdpGfxSessionState();

    // Test hook: the orderType the primary-order parser currently holds.
    uint8_t order_type_for_test() const noexcept {
        return order_engine_.state().order_type;
    }
    // Test hook: forces a non-initial orderType so a reconnect test can tell
    // "the reset cleared it" from "it was never set".
    void set_order_type_for_test(uint8_t type) {
        order_engine_.set_order_type_for_test(type);
    }

    // batch499: writes every valid bitmap-cache tile that carries a persistent
    // key back to `dir` as Cache0000.bin / Cache0001.bin / Cache0002.bin (one
    // file per Revision 2 cache cell, RDP8bmp layout). The caller invokes this
    // when the session ends so the next connection advertises the keys in its
    // Persistent Key List PDU and the server can skip re-sending those tiles.
    // Returns false when `dir` is empty or a write fails; returns true (with 0
    // tiles) when there was nothing to persist.
    bool SavePersistentBitmapCache(const std::string& dir);

    // ---- batch462: update triage counters ----------------------------------
    // Client counts only PDU-level successes (fastpath_pdu_count_ etc.) and
    // accumulates applied operations. A malformed bitmap/orders/palette update
    // inside ApplyFastPathOutput is a silent `break`/`return 0`, so a server
    // sending corrupt graphics updates would produce an unchanged surface with
    // zero diagnostics -- indistinguishable from "the remote desktop really is
    // static". These counters separate the outcomes at the update level.
    uint64_t bitmap_update_count() const noexcept {
        return bitmap_update_count_;
    }
    uint64_t bitmap_reject_count() const noexcept {
        return bitmap_reject_count_;
    }
    uint64_t orders_update_count() const noexcept {
        return orders_update_count_;
    }
    uint64_t orders_parse_fail_count() const noexcept {
        return orders_parse_fail_count_;
    }
    // batch794: primary orders that parsed but whose variant is unimplemented
    // (e.g. a MEMBLT with no cache entry). They draw nothing and report no dirty
    // rectangle, so their block stays stale on screen -- without this counter
    // the outcome is indistinguishable from "the remote desktop is static".
    uint64_t unsupported_order_count() const noexcept {
        return unsupported_order_count_;
    }
    uint64_t palette_update_count() const noexcept {
        return palette_update_count_;
    }
    uint64_t palette_reject_count() const noexcept {
        return palette_reject_count_;
    }
    uint64_t pointer_update_count() const noexcept {
        return pointer_update_count_;
    }
    uint64_t pointer_decode_fail_count() const noexcept {
        return pointer_decode_fail_count_;
    }
    // batch557: AVC access units the H.264 decoder could not handle. The
    // decoder implements I/IDR slices only, so a real server's P/B frames land
    // here; without this counter the drop is invisible on every diagnostic
    // line and the picture simply stops updating.
    uint64_t avc_decode_fail_count() const noexcept {
        return avc_decode_fail_count_;
    }
    // batch559: SET/STREAM_SURFACE_BITS commands dropped because the command
    // could not be decoded -- an unknown codecID, a truncated header, or a
    // decode failure. A server that switched to a codec the client never
    // advertised otherwise produces a frozen picture with a clean diagnostic.
    uint64_t surface_command_reject_count() const noexcept {
        return surface_command_reject_count_;
    }

    // True when the pointer is actually composited over the desktop: a visible
    // style (kPtrDefault received and not revoked by kPtrNull) AND a position
    // to draw it at. Both halves are required because the answer is consumed by
    // the window backend as "the session is drawing a cursor, so the system
    // arrow may be hidden" (SetCursor(NULL) removes it outright).
    //
    // Report the style alone and a server that sends the shape before the first
    // position leaves the client area with no cursor at all: the local arrow is
    // gone and DrawCursor, which needs a position, has painted nothing.
    bool cursor_visible() const noexcept {
        return cursor_style_ == kArrow && has_pointer_;
    }

    // The 8-bit palette (768 bytes) used by palette-indexed bitmaps.
    const std::vector<uint8_t>& palette() const noexcept { return palette_; }

    // View scaling (mstsc smart sizing). zoom 1.0 == 1:1; fit stretches the whole
    // remote desktop into the viewport with one factor per axis
    // (scale_x = view_w/desktop_w, scale_y = view_h/desktop_h), so the aspect
    // ratio is not preserved.
    void set_zoom(double zoom) { zoom_ = ClampZoom(zoom); }
    double zoom() const noexcept { return zoom_; }
    void set_fit(bool fit) noexcept { fit_ = fit; }
    bool fit() const noexcept { return fit_; }

    // batch942 (H2/R15): pan the zoomed view. Ignored in fit mode (the whole
    // image is always visible). Clamped inside ComputeViewTransform.
    void set_pan(int x, int y) noexcept {
        pan_x_ = x;
        pan_y_ = y;
    }
    int pan_x() const noexcept { return pan_x_; }
    int pan_y() const noexcept { return pan_y_; }

    // The destination rectangle for a viewport of view_w x view_h.
    ViewTransform view_transform(int view_w, int view_h) const;

    // Scales the remote surface into `dst` according to the current zoom / fit
    // state. Bars outside the image are black; fit fills the viewport exactly, so
    // it leaves none.
    void RenderTo(ui::Surface& dst) const;

    // batch942 (R14): RenderTo splits the scale pass into destination-row bands
    // and resamples them on parallel threads (each band writes disjoint rows;
    // the resampler's scratch buffers are thread_local, so the output is
    // bit-identical to one band). `bands` 0 selects the automatic count:
    // clamp(hardware_concurrency, 4, 16). A dirty rectangle below the parallel
    // threshold still runs single-threaded, because the wake-up cost exceeds
    // the work. Tests set 1 to compare against a single-threaded reference.
    static void set_render_band_count_for_test(unsigned bands) noexcept {
        render_band_count_for_test_ = bands;
    }

    // Same compositing, restricted to the destination pixels that the given
    // surface rectangle maps onto. Callers pass dirty_region() so a caret or a
    // dragged window repaints only its own area instead of the whole viewport.
    // Pixels outside the mapped area are left untouched (including any bars,
    // which only change when the view geometry changes).
    // `present_out`, when non-null, receives the destination-space rectangle
    // that was actually (re)painted -- the source dirty rect mapped through the
    // view transform. One coordinate space, one presenter: PresentRect is a
    // destination-space operation, so handing it the source dirty rect was off
    // by the view scale.
    void RenderTo(ui::Surface& dst, const Rect& dirty,
                  Rect* present_out = nullptr) const;

    private:
    // Composites the active Surface to Output mapping onto `dst`, whose
    // pixel (0,0) corresponds to virtual-desktop (monitor_x, monitor_y).
    // Shared by RenderTo and RenderMonitorTo so a mapped-surface server
    // shows the same thing in single- and multi-monitor sessions.
    //
    // `out_rect`, when non-null, receives the destination-space rectangle the
    // composite actually painted (clipped to `dst`). Callers that present only
    // a sub-rectangle need it: the composite covers the mapping, not the dirty
    // rectangle that triggered the frame.
    void CompositeMappedSurface(ui::Surface& dst, int monitor_x, int monitor_y,
                                Rect* out_rect) const;

       // Records that a source rectangle landed at (dst_x, dst_y) on the
    // surface, clipped to the surface bounds. Marking only the landed pixels
    // is what lets the render loop repaint a window drag without touching
    // the rest of the desktop.
    void MarkSurfaceRectDirty(int dst_x, int dst_y, int w, int h);

    // Marks the surface rectangle the composited pointer currently occupies
    // (pointer position minus virtual-desktop origin minus hotspot, sized by
    // the cached colour shape or the fallback arrow). A pointer shape change
    // repaints only that sprite; it is NOT a whole-surface change.
    void MarkPointerSpriteDirty();

    // The single publishing choke point for "these pixels changed".
    //
    // While a frame is open the rectangle is accumulated into frame_dirty_
    // instead of published, so no update type -- surface bits, orders, pointer,
    // RDPGFX solid fill -- can leak a half-finished picture to a presenter.
    // Every other dirty marker routes through here, which is what makes the
    // frame rule hold without each caller having to know about frames.
    void MarkDirtyRect(const Rect& r);

    // Merges one clamped, non-empty rectangle into the published set: folds it
    // into an existing entry when they intersect or when the union grows the
    // covered area by less than the merge threshold, appends it otherwise, and
    // collapses the cheapest pair when the set is full. A rectangle covering
    // the whole surface collapses the set to that one.
    void PublishDirtyRect(const Rect& r);

    // Same, for a write into an offscreen surface that the current Surface to
    // Output mapping displays. The rectangle is given in that surface's own
    // coordinates and is translated into output-buffer coordinates before it
    // reaches dirty_region_, because RenderTo interprets the dirty rectangle in
    // the primary surface's coordinate space. Without the translation the two
    // spaces differ by the mapping origin and a repaint clipped to the reported
    // rectangle never intersects the pixels that actually changed.
    void MarkOffscreenRectDirty(uint16_t surface_id, int x, int y, int w,
                                int h);

    // Routes a landed rectangle to the right coordinate space: a write into the
    // primary surface is already in output-buffer space, a write into an
    // offscreen surface has to be translated by the mapping origin. The surface
    // id is derived from `target` rather than taken from the caller, so a write
    // path cannot pass an id that disagrees with the surface it just modified.
    void MarkTargetRectDirty(const ui::Surface* target, int x, int y, int w,
                             int h);

    // Offset that translates an RDPGFX PDU coordinate into a buffer coordinate
    // for `target`. [MS-RDPEGFX] 2.2.1.1/2.2.1.2: every RDPGFX coordinate is
    // relative to the origin of the *target surface*. For a mapped offscreen
    // surface (an independent buffer) that is its own local (0,0): no shift.
    // Only the primary surface (id 0, our GOB-sized `surface_`) still needs the
    // virtual-desktop origin subtracted to find its buffer offset.
    int TargetOriginX(const ui::Surface* target) const noexcept {
        return target == &surface_ ? origin_x_ : 0;
    }
    int TargetOriginY(const ui::Surface* target) const noexcept {
        return target == &surface_ ? origin_y_ : 0;
    }

    // Decodes one TS_BITMAP_DATA rectangle and blits it onto the surface.
    bool ApplyBitmapRect(const proto::BitmapData& rect);

    // Applies the parsed Surface Commands of a fast-path SURFCMDS update:
    // Set Surface Bits / Stream Surface Bits blit their TS_BITMAP_DATA_EX
    // bitmap; Frame Marker opens or closes a logical frame. Returns the number
    // of commands that landed pixels.
    //
    // A Frame Marker bounds one logical picture that the server splits across
    // several Set Surface Bits commands. The pixels are blitted as they arrive
    // (the surface is the accumulation buffer), but the dirty rectangle is NOT
    // published until the END marker lands: a presenter that repaints mid-frame
    // shows a half-updated desktop, which is the horizontal tear of a game
    // without vertical sync. Callers that poll frame_open() can additionally
    // hold off presenting, but the pipeline already withholds the dirty region
    // so a caller that only looks at dirty_region() is safe.
    int ApplySurfaceCommands(const std::vector<proto::SurfaceCommand>& cmds);

    // Decodes and blits one Set/Stream Surface Bits command. Returns 1 when the
    // bitmap landed, 0 when it was rejected.
    int ApplyOneSurfaceCommand(const proto::SurfaceCommand& cmd);

    // Decodes one RemoteFX encode-message stream (TS_RFX blocks) carried by a
    // WIRE_TO_SURFACE_1 PDU and blits every decoded tile onto `target` at its
    // position relative to `dest`. Returns the number of tiles blitted.
    int ApplyRemoteFxStream(const uint8_t* data, size_t size,
                            const proto::RdpGfxRect16& dest,
                            ui::Surface* target);

    // The Offscreen Surface ADM element ([MS-RDPEGFX] 3.3.1.6): a surfaceId ->
    // RGBA8888 surface map. The primary surface (surface_) is id 0; the
    // offscreen surfaces the server creates are keyed by their surfaceId.
    std::vector<std::pair<uint16_t, ui::Surface>> offscreen_surfaces_;

    // Finds the offscreen surface with the given id, or nullptr.
    ui::Surface* FindOffscreenSurface(uint16_t surface_id);

    // Resolves the destination surface named by an RDPGFX command
    // ([MS-RDPEGFX] 3.3.5.1: surfaceId MUST identify a valid offscreen surface,
    // and id 0 is the primary surface). Returns nullptr when the id names no
    // live surface, which the callers treat as "reject the PDU" -- writing the
    // pixels to the primary surface instead would silently paint the wrong
    // surface and still report success.
    ui::Surface* ResolveRdpGfxTargetSurface(uint16_t surface_id);

    // The Bitmap Cache ADM element ([MS-RDPEGFX] 3.3.1.4): cacheSlot ->
    // cached bitmap. Each entry is an RGBA8888 surface holding one cache slot's
    // bitmap, plus the 64-bit cache key the server associated with it.
    struct CacheEntry {
        uint64_t key = 0;
        ui::Surface surface{0, 0};
    };
    std::vector<std::pair<uint16_t, CacheEntry>> bitmap_cache_;

    // Finds the cached bitmap for cacheSlot, or nullptr.
    CacheEntry* FindCacheEntry(uint16_t cache_slot);

    // The ClearCodec V-Bar Storage and Short V-Bar Storage ADM elements
    // ([MS-RDPEGFX] 3.3.1.10 / 3.3.1.12) plus their cursors (3.3.1.11 /
    // 3.3.1.13). A V-Bar is one column of a band; a Short V-Bar is the
    // non-background run inside it. Both storages are circular: the cursor
    // advances by one per stored entry and wraps at the storage size.
    struct VBarEntry {
        std::vector<uint8_t> pixels;  // RGBA8888, one pixel per band row
        bool used = false;
    };
    static constexpr size_t kClearCodecVBarStorageSize = 32768;
    static constexpr size_t kClearCodecShortVBarStorageSize = 16384;
    std::vector<VBarEntry> vbar_storage_;
    std::vector<VBarEntry> short_vbar_storage_;
    size_t vbar_cursor_ = 0;
    size_t short_vbar_cursor_ = 0;

    // The retained progressive tile state ([MS-RDPEGFX] 3.3.8.2): one entry per
    // tile grid position, holding the DecDwtQ coefficients and DAS signs that
    // a TILE_UPGRADE accumulates into. Indexed by y_idx * tiles_wide + x_idx.
    struct ProgressiveTileEntry {
        proto::RfxProgressiveTileState state;
        bool used = false;
    };
    std::vector<ProgressiveTileEntry> progressive_tiles_;
    uint16_t progressive_tiles_wide_ = 0;
    uint16_t progressive_tiles_high_ = 0;

    // The ClearCodec sequence number ([MS-RDPEGFX] 2.2.4.1): the first
    // ClearCodec message in the session MUST carry 0x00; every subsequent
    // message MUST carry the previous value plus one, wrapping 0xFF -> 0x00.
    // kNoClearCodecSeq means "no ClearCodec message seen yet", so the first
    // message is accepted whatever its seqNumber (a server may start
    // anywhere). RESET_GRAPHICS restores this same sentinel rather than 0,
    // so the post-reset contract matches the freshly constructed one.
    static constexpr uint8_t kNoClearCodecSeq = 0xFF;
    uint8_t clearcodec_seq_ = kNoClearCodecSeq;

    // One H.264 decoder per RDPGFX codec context ([MS-RDPEGFX]
    // 2.2.2.2 codecContextId / 3.3.5.3 DELETE_ENCODING_CONTEXT). Keyed by
    // codec_context_id so a server that reuses a context keeps its SPS/PPS
    // state across WIRE_TO_SURFACE_2 PDUs; DELETE_ENCODING_CONTEXT drops it.
    std::map<uint32_t, proto::H264Decoder> avc_decoders_;

    // The Decompressor Glyph Storage ADM element ([MS-RDPEGFX] 3.3.1.9):
    // 4000 slots, each holding a bitmap of at most 1024 square pixels.
    // A stream with CLEARCODEC_FLAG_GLYPH_INDEX but not GLYPH_HIT stores
    // its decoded payload at glyphIndex; a stream with both flags replays
    // the stored glyph and MUST NOT carry a composite payload.
    static constexpr size_t kClearCodecGlyphStorageSize = 4000;
    static constexpr size_t kClearCodecMaxGlyphPixels = 1024;
    struct GlyphEntry {
        std::vector<uint8_t> pixels;  // RGBA8888, width * height * 4
        uint16_t width = 0;
        uint16_t height = 0;
        bool used = false;
    };
    std::vector<GlyphEntry> glyph_storage_;

    // The Graphics Output Buffer mapping ([MS-RDPEGFX] 3.3.1.7): the
    // surfaceId currently mapped to the output and the origin at which its
    // top-left corner sits. A surfaceId of 0 means "the primary surface".
    struct OutputMapping {
        uint16_t surface_id = 0;
        uint32_t origin_x = 0;
        uint32_t origin_y = 0;
        // Target size from MAP_SURFACE_TO_SCALED_OUTPUT (0 = not scaled).
        uint32_t target_width = 0;
        uint32_t target_height = 0;
    };
    OutputMapping output_mapping_;

    // The Surface to Window Mapping ADM element ([MS-RDPEGFX] 3.3.1.15): one
    // entry per mapped surface. Re-mapping the same surfaceId replaces the
    // previous entry.
    struct WindowMapping {
        uint16_t surface_id = 0;
        uint64_t window_id = 0;
        uint32_t mapped_width = 0;
        uint32_t mapped_height = 0;
        // Target size from MAP_SURFACE_TO_SCALED_WINDOW (0 = not scaled).
        uint32_t target_width = 0;
        uint32_t target_height = 0;
    };
    std::vector<WindowMapping> window_mappings_;

    // Deleted compression contexts ([MS-RDPEGFX] 3.3.5.3): each entry records a
    // DELETE_ENCODING_CONTEXT whose surface exists. The codec contexts
    // themselves are not retained by this pipeline (WIRE_TO_SURFACE_2 is not
    // decoded yet), so the log is the observable effect.
    struct DeletedEncodingContext {
        uint16_t surface_id = 0;
        uint32_t codec_context_id = 0;
    };
    std::vector<DeletedEncodingContext> deleted_encoding_contexts_;

    // Cached color pointer image ([MS-RDPBCGR] 2.2.9.1.1.4.4). Stored as RGBA
    // with the hotspot in surface pixels; valid_shape_ is set when a
    // TS_COLORPOINTERATTRIBUTE or TS_POINTERATTRIBUTE update was decoded.
    struct CachedPointer {
        bool valid_shape = false;
        std::vector<uint8_t> rgba;
        // Per-pixel inversion flag from the AND mask ([MS-RDPBCGR] T.128 8.14.3:
        // and_bit == 1 && white XOR pixel -> inverted). Stored as one bit per
        // pixel, MSB first within each byte, same order as rgba.
        std::vector<uint8_t> invert;
        int width = 0;
        int height = 0;
        int hot_x = 0;
        int hot_y = 0;
    };

    // Dimensions of the fallback arrow cursor drawn by DrawCursor, also used to
    // size the dirty rectangle a pointer-position move must repaint.
    static constexpr int kArrowWidth = 12;
    static constexpr int kArrowHeight = 19;

    // Composites the remote pointer over the rendered viewport when visible.
    // Only pixels inside `clip` are written: RenderTo presents exactly the
    // rectangle it reports, and a cursor drawn outside that rectangle would
    // either never reach the window (leaving the arrow missing) or, worse,
    // modify a front buffer region the caller was told was untouched.
    // `painted_out`, when non-null, receives the destination rectangle the
    // cursor actually wrote (the clip-intersected extent). A caller that
    // reports "I painted exactly R" must union this in, or an arrow outside
    // the region it reports is drawn into the buffer but never presented.
    void DrawCursor(ui::Surface& dst, const ViewTransform& vt,
                    const Rect& clip, Rect* painted_out = nullptr) const;

    // Decodes a TS_COLORPOINTERATTRIBUTE / TS_POINTERATTRIBUTE update into
    // cached_pointer_. `has_xor_bpp` distinguishes the two structures: the color
    // pointer (code 9) starts with cacheIndex, only the new-pointer form (code
    // 11) prepends xorBpp. Returns false for an unsupported color depth or a
    // truncated payload; the caller then drops the update.
    bool DecodeColorPointerUpdate(const std::vector<uint8_t>& data,
                                  CachedPointer& out, bool has_xor_bpp);

    // Decodes a TS_LARGEPOINTERATTRIBUTE update ([MS-RDPBCGR] 2.2.9.1.2.1.11)
    // into cached_pointer_. Same mask layout as the color pointer but with
    // 4-byte length fields and a cacheIndex prefix.
    bool DecodeLargePointerUpdate(const std::vector<uint8_t>& data,
                                  CachedPointer& out);

    // Draws primary orders from a fast-path or slow-path orders update. One
    // shared instance keeps the cross-PDU parser state (orderType, bounds,
    // brush cache) coherent across both update paths.
    render::OrderEngine order_engine_;

    ui::Surface surface_;
    // Multi-monitor state. Empty for a single-monitor session; then
    // monitor_surfaces_ is empty too and surface_ is the only surface.
    std::vector<proto::MonitorDef> monitors_;
    std::vector<ui::Surface> monitor_surfaces_;
    int origin_x_ = 0;
    int origin_y_ = 0;
    std::vector<uint8_t> palette_;
    // batch462: update-level triage counters (monotonic for one session).
    uint64_t bitmap_update_count_ = 0;
    uint64_t bitmap_reject_count_ = 0;
    uint64_t orders_update_count_ = 0;
    uint64_t orders_parse_fail_count_ = 0;
    uint64_t unsupported_order_count_ = 0;
    uint64_t palette_update_count_ = 0;
    uint64_t palette_reject_count_ = 0;
    uint64_t pointer_update_count_ = 0;
    uint64_t pointer_decode_fail_count_ = 0;
    uint64_t avc_decode_fail_count_ = 0;
    uint64_t surface_command_reject_count_ = 0;
    // Bounding box of pixels changed since clear_dirty(). Empty == idle.
    // The constructor marks the whole surface (see GraphicsPipeline::GraphicsPipeline).
    Rect dirty_region_;
    // The merged update rectangles the box bounds. Always a subset of the
    // surface and never more than kMaxDirtyRegions; empty when clean.
    std::vector<Rect> dirty_regions_;
    // Frame Marker state ([MS-RDPBCGR] 2.2.9.2.3). One server frame may span
    // several Set Surface Bits commands; publishing a rectangle from the middle
    // of it shows a half-updated desktop (the horizontal tear of an unvsynced
    // game). A frame is open between FRAMEACTION_BEGIN and FRAMEACTION_END;
    // while it is open the rectangles are accumulated in frame_dirty_ and only
    // merged into dirty_regions_ when the END marker lands.
    // Scratch output for one bitmap rectangle. A full-desktop repaint arrives
    // as hundreds of single-row rectangles (the server tiles each frame to fit
    // an MCS Send Data), so decoding allocated and freed a vector per row:
    // measured 93 microseconds per decode on 1024x768, where the 4 KB row itself
    // costs about 2. Holding the buffer across decodes lets resize() keep its
    // capacity and the per-row allocation disappears.
    proto::DecodedBitmap decoded_scratch_;
    bool frame_open_ = false;
    Rect frame_dirty_;
    uint64_t frames_completed_ = 0;
    uint64_t frame_marker_reject_count_ = 0;
    // frameIDs of completed Frame Markers, oldest first. [MS-RDPRFX] 2.2.3.1
    // obliges the client to acknowledge each one once it has presented the
    // frame. Keeping them here rather than in the front-end means the marker
    // parser stays the only place that reads the wire.
    std::deque<uint32_t> pending_frame_acks_;
    bool frame_ack_overflow_ = false;
    // Appends one completed frame id, dropping the oldest when the queue is
    // full and remembering that an id was lost.
    void PushCompletedFrameId(uint32_t frame_id) noexcept;
    bool has_pointer_ = false;
    uint16_t pointer_x_ = 0;
    uint16_t pointer_y_ = 0;
    // Remote pointer visibility: kNone until the first pointer-style update,
    // kArrow after TS_PTR_DEFAULT_ATTR, kHidden after TS_PTR_NULL_ATTR.
    enum PointerStyle { kNone, kHidden, kArrow };
    PointerStyle cursor_style_ = kNone;
    CachedPointer cached_pointer_;
    // Pointer cache ([MS-RDPBCGR] 2.2.7.1.5): TS_COLORPOINTERATTRIBUTE stores
    // its image by cacheIndex; TS_CACHEDPOINTERATTRIBUTE references it back.
    std::vector<CachedPointer> pointer_cache_;
    double zoom_ = 1.0;
    // Smart sizing (fit to window) is off by default: the default view is 1:1
    // (contract view.h:86-87 / tools/rtsc_gui/main.cpp:304-306).
    bool fit_ = false;
    // R15 pan offset (zoom mode only; fit ignores it).
    int pan_x_ = 0;
    int pan_y_ = 0;
    // R14: 0 = automatic band count; tests pin 1 for a single-threaded
    // reference and >=2 to exercise the parallel path deterministically.
    static unsigned render_band_count_for_test_;
};

}  // namespace rtsc::client
