// Graphics pipeline: applies decoded RDP graphics updates to a UI surface.

#include "rtsc/client/graphics.h"
#include "graphics_detail.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

#include "rtsc/proto/bitmap.h"
#include "rtsc/proto/nsc.h"
#include "rtsc/proto/rdp6.h"
#include "rtsc/proto/rdpgfx.h"
#include "rtsc/proto/rfx.h"
#include "rtsc/proto/rfx_progressive.h"
#include "rtsc/proto/surface.h"

namespace rtsc::client {

// R14: 0 = automatic band count (see set_render_band_count_for_test).
unsigned GraphicsPipeline::render_band_count_for_test_ = 0;

namespace {

// A default 8-bit palette (grayscale ramp) so palette-indexed bitmaps still
// render sensibly before the server sends a real palette.
std::vector<uint8_t> DefaultPalette() {
    std::vector<uint8_t> p(768, 0);
    for (int i = 0; i < 256; ++i) {
        p[i * 3 + 0] = static_cast<uint8_t>(i);
        p[i * 3 + 1] = static_cast<uint8_t>(i);
        p[i * 3 + 2] = static_cast<uint8_t>(i);
    }
    return p;
}

// True when a destination pixel lies inside `r`. DrawCursor uses it to keep the
// pointer inside the rectangle RenderTo reports as painted, because the front-
// end uploads exactly that rectangle.
bool ClipContains(const Rect& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

// originX/originY place a mapped surface inside the Graphics Output Buffer
// ([MS-RDPEGFX] 2.2.2.15 / 2.2.2.22). Both are uint32 on the wire and every
// consumer converts them to int before adding a view or monitor offset
// (RenderTo, MarkOffscreenRectDirty, CompositeMappedSurface), so a value past
// int is not a placement this client can honour: it only overflows the signed
// arithmetic. Reject it at the PDU instead. An origin equal to the output edge
// stays legal -- that placement simply shows nothing.
}  // namespace

namespace detail {

bool OutputOriginRepresentable(uint32_t x, uint32_t y) {
    return x <= kMaxSurfaceDimension && y <= kMaxSurfaceDimension;
}

}  // namespace detail


GraphicsPipeline::GraphicsPipeline(uint16_t width, uint16_t height)
    : surface_(width, height), palette_(DefaultPalette()) {
    vbar_storage_.resize(kClearCodecVBarStorageSize);
    short_vbar_storage_.resize(kClearCodecShortVBarStorageSize);
    glyph_storage_.resize(kClearCodecGlyphStorageSize);
    // The first frame has no presented predecessor, so every pixel counts as
    mark_all_dirty();  // the fresh surface has unknown contents
}

void GraphicsPipeline::Resize(uint16_t width, uint16_t height) {
    if (width == 0 || height == 0) return;
    // The size comes from the server's Demand Active bitmap capability. An
    // unchecked uint16 pair can ask for 65535 x 65535 x 4 bytes (~17 GiB);
    // reject it and keep the old surface instead of terminating on bad_alloc.
    if (static_cast<uint64_t>(width) * height > kMaxSurfacePixels) return;
    if (width == surface_.width() && height == surface_.height()) return;
    surface_ = ui::Surface(width, height);
    // A resize is how a Deactivation-Reactivation adopts the replayed Demand
    // Active's desktop ([MS-RDPBCGR] 1.3.1.3): 3.2.5.5.1 requires the graphics
    // handler to be closed on Deactivate All, and the layout belongs to the
    // session it describes. Keeping the previous session's monitors would paint
    // the new desktop onto the old per-monitor surfaces.
    monitors_.clear();
    monitor_surfaces_.clear();
    origin_x_ = 0;
    origin_y_ = 0;
    // The retained progressive tile grid is derived from the surface it
    // describes ([MS-RDPEGFX] 3.3.8.2 keeps one DecDwtQ state per tile grid
    // position). The previous surface is gone, so a TILE_UPGRADE on the new
    // one has nothing to refine: keeping the entries would paint the old
    // surface coefficients onto the new surface.
    progressive_tiles_.clear();
    progressive_tiles_wide_ = 0;
    progressive_tiles_high_ = 0;
    mark_all_dirty();  // the fresh surface has unknown contents
}

void GraphicsPipeline::set_monitor_layout(
    std::vector<proto::MonitorDef> monitors) {
    monitors_ = std::move(monitors);
    monitor_surfaces_.clear();
    if (monitors_.empty()) {
        // Single-monitor path: the surface is the whole desktop and the virtual
        // desktop origin is (0,0).
        origin_x_ = 0;
        origin_y_ = 0;
        return;
    }

    // The surface dimensions are uint16: a layout whose union does not fit
    // must be dropped instead of truncated (a truncated width with an
    // unchanged monitor origin makes render copies read past the surface).
    if (!proto::MonitorLayoutRepresentable(monitors_)) {
        monitors_.clear();
    monitor_surfaces_.clear();
        origin_x_ = 0;
        origin_y_ = 0;
        return;
    }

    int min_l = 0, min_t = 0, max_r = 0, max_b = 0;
    bool first = true;
    for (const auto& m : monitors_) {
        if (first) {
            min_l = m.left;
            min_t = m.top;
            max_r = m.right;
            max_b = m.bottom;
            first = false;
        } else {
            min_l = std::min(min_l, m.left);
            min_t = std::min(min_t, m.top);
            max_r = std::max(max_r, m.right);
            max_b = std::max(max_b, m.bottom);
        }
    }
    origin_x_ = min_l;
    origin_y_ = min_t;
    const int vw = max_r - min_l + 1;
    const int vh = max_b - min_t + 1;
    if (vw <= 0 || vh <= 0 ||
        static_cast<uint64_t>(vw) * static_cast<uint64_t>(vh) >
            kMaxSurfacePixels) {
        // A degenerate layout (no usable monitor) or one whose union exceeds
        // the surface memory budget is treated as no layout.
        monitors_.clear();
    monitor_surfaces_.clear();
        monitor_surfaces_.clear();
        origin_x_ = 0;
        origin_y_ = 0;
        return;
    }
    surface_ = ui::Surface(static_cast<uint16_t>(vw), static_cast<uint16_t>(vh));
    // Same reasoning as Resize(): the virtual desktop surface is replaced, so
    // the retained progressive tile grid no longer describes anything.
    progressive_tiles_.clear();
    progressive_tiles_wide_ = 0;
    progressive_tiles_high_ = 0;
    monitor_surfaces_.reserve(monitors_.size());
    for (const auto& m : monitors_) {
        monitor_surfaces_.emplace_back(static_cast<uint16_t>(m.width()),
                                       static_cast<uint16_t>(m.height()));
    }
    mark_all_dirty();  // the fresh virtual desktop must be painted
}

const proto::MonitorDef* GraphicsPipeline::monitor(size_t index) const {
    if (index >= monitors_.size()) return nullptr;
    return &monitors_[index];
}

ui::Surface* GraphicsPipeline::monitor_surface(size_t index) {
    if (index >= monitor_surfaces_.size()) return nullptr;
    return &monitor_surfaces_[index];
}

const ui::Surface* GraphicsPipeline::monitor_surface(size_t index) const {
    if (index >= monitor_surfaces_.size()) return nullptr;
    return &monitor_surfaces_[index];
}

int GraphicsPipeline::virtual_width() const noexcept {
    return surface_.width();
}

int GraphicsPipeline::virtual_height() const noexcept {
    return surface_.height();
}

void GraphicsPipeline::RenderMonitorTo(size_t index, ui::Surface& dst) const {
    if (index >= monitors_.size()) return;
    const proto::MonitorDef& m = monitors_[index];
    const int sx = m.left - origin_x_;
    const int sy = m.top - origin_y_;
    // The monitor is always inside the virtual desktop, so the source rectangle
    // is in range; only `dst` is clipped.
    if (sx < 0 || sy < 0) return;
    const int copy_w = std::min(static_cast<int>(dst.width()), m.width());
    const int copy_h = std::min(static_cast<int>(dst.height()), m.height());
    for (int y = 0; y < copy_h; ++y) {
        const int srow = sy + y;
        if (srow >= surface_.height()) break;
        const uint8_t* s = surface_.data() +
                           (static_cast<size_t>(srow) * surface_.width() + sx) * 4;
        uint8_t* d = dst.data() + static_cast<size_t>(y) * dst.width() * 4;
        std::memcpy(d, s, static_cast<size_t>(copy_w) * 4);
    }
    CompositeMappedSurface(dst, sx, sy, nullptr);
    // 1:1 monitor copy: the pointer maps directly (minus the monitor origin).
    if (cursor_style_ == kArrow && has_pointer_) {
        ViewTransform vt;
        vt.x = -sx;
        vt.y = -sy;
        vt.width = surface_.width();
        vt.height = surface_.height();
        DrawCursor(dst, vt, Rect{0, 0, dst.width(), dst.height()});
    }
}

bool GraphicsPipeline::RenderMonitorTo(size_t index, ui::Surface& dst,
                                      const Rect& dirty,
                                      Rect& dst_dirty) const {
    if (index >= monitors_.size()) return false;
    const proto::MonitorDef& m = monitors_[index];
    const int sx = m.left - origin_x_;
    const int sy = m.top - origin_y_;
    if (sx < 0 || sy < 0) return false;
    // Intersect the virtual-desktop dirty rectangle with this monitor, then
    // translate into monitor-local coordinates (the source of the copy).
    const int mx0 = std::max(dirty.left, sx);
    const int my0 = std::max(dirty.top, sy);
    const int mx1 = std::min(dirty.right, sx + static_cast<int>(m.width()));
    const int my1 = std::min(dirty.bottom, sy + static_cast<int>(m.height()));
    if (mx0 >= mx1 || my0 >= my1) return false;  // not on this monitor
    const int lx0 = mx0 - sx;
    const int ly0 = my0 - sy;
    const int lx1 = std::min(mx1 - sx, static_cast<int>(dst.width()));
    const int ly1 = std::min(my1 - sy, static_cast<int>(dst.height()));
    if (lx0 >= lx1 || ly0 >= ly1) return false;
    for (int y = ly0; y < ly1; ++y) {
        const int srow = sy + y;
        if (srow >= surface_.height()) break;
        const uint8_t* s =
            surface_.data() +
            (static_cast<size_t>(srow) * surface_.width() + sx + lx0) * 4;
        uint8_t* d = dst.data() + static_cast<size_t>(y) * dst.width() * 4 +
                     static_cast<size_t>(lx0) * 4;
        std::memcpy(d, s, static_cast<size_t>(lx1 - lx0) * 4);
    }
    Rect composite_rect;
    CompositeMappedSurface(dst, sx, sy, &composite_rect);
    Rect cursor_rect;
    if (cursor_style_ == kArrow && has_pointer_) {
        ViewTransform vt;
        vt.x = -sx;
        vt.y = -sy;
        vt.width = surface_.width();
        vt.height = surface_.height();
        DrawCursor(dst, vt, Rect{0, 0, dst.width(), dst.height()}, &cursor_rect);
    }
    // The GUI presents exactly `dst_dirty`, so it has to cover everything this
    // call repainted: the memcpy'd band, the mapping composite and the pointer
    // overlay. DrawCursor paints anywhere in the destination the pointer
    // reached, and reporting only the first two left the arrow unuploaded
    // whenever it fell outside the band -- an invisible cursor with a stale
    // copy still showing from an earlier frame.
    dst_dirty = Rect::Union(Rect::Union(Rect{lx0, ly0, lx1, ly1},
                                        composite_rect),
                            cursor_rect);
    return true;
}

void GraphicsPipeline::CompositeMappedSurface(ui::Surface& dst, int monitor_x,
                                              int monitor_y,
                                              Rect* out_rect) const {
    // [MS-RDPEGFX] 3.3.1.8 / 2.2.2.15: when a Surface to Output mapping is
    // active, the mapped surface -- not the primary -- is what the output
    // buffer shows. RenderTo honours that; RenderMonitorTo used to ignore it,
    // so a multi-monitor session displayed nothing a mapped-surface server
    // drew. The mapping's origin is in output-buffer coordinates, which for a
    // monitor window means virtual-desktop coordinates minus this monitor's
    // own origin.
    if (output_mapping_.surface_id == 0) return;
    const ui::Surface* mapped = nullptr;
    for (const auto& entry : offscreen_surfaces_) {
        if (entry.first == output_mapping_.surface_id) {
            mapped = &entry.second;
            break;
        }
    }
    if (mapped == nullptr || mapped->width() == 0 || mapped->height() == 0) {
        return;
    }
    const int target_w = output_mapping_.target_width != 0
                             ? static_cast<int>(output_mapping_.target_width)
                             : static_cast<int>(mapped->width());
    const int target_h = output_mapping_.target_height != 0
                             ? static_cast<int>(output_mapping_.target_height)
                             : static_cast<int>(mapped->height());
    if (target_w <= 0 || target_h <= 0) return;
    // Destination rectangle of the mapping in this monitor's local pixels.
    ViewTransform mv;
    mv.x = static_cast<int>(output_mapping_.origin_x) - monitor_x;
    mv.y = static_cast<int>(output_mapping_.origin_y) - monitor_y;
    mv.width = target_w;
    mv.height = target_h;
    mv.scale = 1.0;
    mv.scale_x = static_cast<double>(target_w) / mapped->width();
    mv.scale_y = static_cast<double>(target_h) / mapped->height();
    ScaleSurfaceClipped(*mapped, dst, mv, 0, 0, dst.width(), dst.height());
    if (out_rect != nullptr) {
        // The painted area, clipped exactly like ScaleSurfaceClipped does it.
        const int x0 = std::max(mv.x, 0);
        const int y0 = std::max(mv.y, 0);
        const int x1 = std::min(mv.x + mv.width, static_cast<int>(dst.width()));
        const int y1 = std::min(mv.y + mv.height, static_cast<int>(dst.height()));
        *out_rect = x0 < x1 && y0 < y1 ? Rect{x0, y0, x1, y1} : Rect{};
    }
}

int GraphicsPipeline::ApplyFastPathOutput(const proto::FastPathOutputPdu& pdu) {
    int drawn = 0;
    // True once an update that is not rectangle-addressed changed the
    // surface; only those need the whole-surface fallback.
    bool coarse_dirty = false;
    for (const auto& update : pdu.updates) {
        switch (update.code) {
            case proto::FastPathUpdateCode::kBitmap: {
                // The fast-path bitmap body starts with the 2-byte updateType
                // (FreeRDP fastpath_recv_update_common reads it the same way);
                // TS_UPDATE_BITMAP_DATA follows it.
                if (update.data.size() < 2) break;
                ++bitmap_update_count_;  // batch462
                proto::UpdateBitmapData bm;
                if (proto::UpdateBitmapData::parse(
                        update.data.data() + 2, update.data.size() - 2,
                        bm) != proto::Status::Ok) {
                    ++bitmap_reject_count_;  // batch462
                    break;
                }
                for (const auto& rect : bm.rectangles) {
                    if (ApplyBitmapRect(rect)) ++drawn;
                }
                break;
            }
            case proto::FastPathUpdateCode::kPalette: {
                ++palette_update_count_;  // batch462
                proto::UpdatePaletteData pal;
                if (proto::UpdatePaletteData::parse(
                        update.data.data(), update.data.size(), pal) ==
                        proto::Status::Ok &&
                    pal.entries.size() == 768) {
                    palette_ = pal.entries;
                    coarse_dirty = true;
                    ++drawn;  // a new palette repaints palette-indexed bitmaps
                } else {
                    ++palette_reject_count_;  // batch462
                }
                break;
            }
            case proto::FastPathUpdateCode::kPtrPosition: {
                ++pointer_update_count_;  // batch462
                // TS_PTRPOSATTRIBUTE ([MS-RDPBCGR] 2.2.9.1.1.4.1): the cursor is
                // a composited overlay, so moving it changes pixels at BOTH the
                // old and the new position. The previous position's rectangle
                // must be repainted (the desktop shows through again) and the
                // new one must draw the arrow; without marking dirty here the
                // GUI's render gate never fires and the stale arrow stays on
                // screen. The rectangles are the same union shape a later
                // DrawCursor would touch, clipped to the surface.
                if (update.data.size() >= 4) {
                    const uint16_t nx = static_cast<uint16_t>(
                        update.data[0] | (update.data[1] << 8));
                    const uint16_t ny = static_cast<uint16_t>(
                        update.data[2] | (update.data[3] << 8));
                    // Only an actual change repaints: a redundant position PDU
                    // (the server can resend the current location after a
                    // surface command) must not force a frame. The FIRST
                    // position always repaints, though: pointer_x_/y_ start at
                    // (0,0), which is a legal place for the remote pointer to
                    // be, so comparing against that default made a first
                    // position of exactly (0,0) look redundant -- no dirty
                    // rectangle, no applied operation, so the GUI's render gate
                    // never fired and the arrow was never composited.
                    if (!has_pointer_ || nx != pointer_x_ || ny != pointer_y_) {
                        const int cw = cached_pointer_.valid_shape
                                           ? cached_pointer_.width
                                           : kArrowWidth;
                        const int ch = cached_pointer_.valid_shape
                                           ? cached_pointer_.height
                                           : kArrowHeight;
                        // The pointer is drawn by DrawCursor at
                        // (pointer - origin - hotspot), so the dirty rectangle
                        // must use that same draw-space origin. Marking the
                        // raw primary-relative position skipped the virtual-
                        // desktop origin and the hotspot, and the old
                        // `coarse_dirty = true` below hid it behind a whole-
                        // surface repaint.
                        const int hot_x = cached_pointer_.valid_shape
                                              ? cached_pointer_.hot_x
                                              : 0;
                        const int hot_y = cached_pointer_.valid_shape
                                              ? cached_pointer_.hot_y
                                              : 0;
                        MarkSurfaceRectDirty(
                            static_cast<int>(pointer_x_) - origin_x_ - hot_x,
                            static_cast<int>(pointer_y_) - origin_y_ - hot_y, cw,
                            ch);
                        MarkSurfaceRectDirty(
                            static_cast<int>(nx) - origin_x_ - hot_x,
                            static_cast<int>(ny) - origin_y_ - hot_y, cw, ch);
                        ++drawn;  // the move is a visible pixel change
                    }
                    pointer_x_ = nx;
                    pointer_y_ = ny;
                    has_pointer_ = true;
                }
                break;
            }
            case proto::FastPathUpdateCode::kPtrDefault: {
                // TS_PTR_DEFAULT_ATTR (0x6, no payload): show the system arrow.
                // The OLD sprite box must be repainted too (it may have been a
                // different size or hotspot), so mark it before swapping state.
                MarkPointerSpriteDirty();
                cursor_style_ = kArrow;
                cached_pointer_.valid_shape = false;  // fall back to the arrow
                MarkPointerSpriteDirty();
                ++drawn;  // the style change must repaint
                break;
            }
            case proto::FastPathUpdateCode::kColorPointer:
            case proto::FastPathUpdateCode::kPointer: {
                ++pointer_update_count_;  // batch462
                // TS_COLORPOINTERATTRIBUTE / TS_POINTERATTRIBUTE
                // ([MS-RDPBCGR] 2.2.9.1.1.4.4/.5). The update carries a full
                // color pointer image; cache it and draw that instead of the
                // arrow. A malformed or unsupported depth is dropped.
                //
                // batch463: the two structures differ by one field. The color
                // pointer starts with cacheIndex (u16); only the new-pointer
                // form (code 11) prepends xorBpp (docs/spec/share-data.md
                // 3.9.7/3.9.8). Decoding both through one path read the color
                // pointer's cacheIndex as xorBpp, so a real server's cursor
                // update was rejected unless its cache slot happened to be 24
                // -- the real-machine counter exposed ptr_decode_fail=2.
                CachedPointer decoded;
                const bool has_bpp =
                    update.code == proto::FastPathUpdateCode::kPointer;
                if (DecodeColorPointerUpdate(update.data, decoded,
                                             /*has_xor_bpp=*/has_bpp)) {
                    // Repaint the shape being replaced, then the new one.
                    MarkPointerSpriteDirty();
                    cursor_style_ = kArrow;
                    cached_pointer_ = decoded;
                    // Store into the pointer cache at the index carried by the update, so a later
                    // cached-pointer update can reference it. The index offset
                    // depends on the structure: TS_COLORPOINTERATTRIBUTE starts
                    // with cacheIndex(2); TS_POINTERATTRIBUTE prepends xorBpp(2)
                    // and the cacheIndex follows (docs/spec/share-data.md 3.9.7/
                    // 3.9.8). Reading bytes 0-1 for the new-pointer form stored
                    // the slot under the xorBpp value instead.
                    const size_t idx_off = has_bpp ? 2u : 0u;
                    if (update.data.size() >= idx_off + 2) {
                        const uint16_t idx = static_cast<uint16_t>(
                            update.data[idx_off] |
                            (update.data[idx_off + 1] << 8));
                        if (idx < 32) {
                            if (pointer_cache_.size() < 32)
                                pointer_cache_.resize(32);
                            pointer_cache_[idx] = decoded;
                        }
                    }
                    MarkPointerSpriteDirty();
                    ++drawn;
                } else {
                    ++pointer_decode_fail_count_;  // batch462
                }
                break;
            }
            case proto::FastPathUpdateCode::kCachedPointer: {
                // TS_CACHEDPOINTERATTRIBUTE ([MS-RDPBCGR] 2.2.9.1.1.4.6):
                // cacheIndex(2) references an image stored by an earlier
                // color/new pointer update. A hit swaps in the cached shape; a
                // miss is dropped (the server will resend the full image).
                if (update.data.size() >= 2) {
                    const uint16_t idx = static_cast<uint16_t>(
                        update.data[0] | (update.data[1] << 8));
                    if (idx < pointer_cache_.size() &&
                        pointer_cache_[idx].valid_shape) {
                        MarkPointerSpriteDirty();
                        cached_pointer_ = pointer_cache_[idx];
                        cursor_style_ = kArrow;
                        MarkPointerSpriteDirty();
                        ++drawn;
                    }
                }
                break;
            }
            case proto::FastPathUpdateCode::kLargePointer: {
                ++pointer_update_count_;  // batch462
                // TS_LARGEPOINTERATTRIBUTE ([MS-RDPBCGR] 2.2.9.1.2.1.11):
                // xorBpp(2) + cacheIndex(2) + hotSpot(4) + width(2) +
                // height(2) + lengthAndMask(4) + lengthXorMask(4) + masks.
                // Same decode path as the color pointer, but the length fields
                // are 4 bytes wide.
                if (DecodeLargePointerUpdate(update.data, cached_pointer_)) {
                    MarkPointerSpriteDirty();
                    cursor_style_ = kArrow;
                    MarkPointerSpriteDirty();
                    ++drawn;
                } else {
                    // batch476: a rejected large pointer must be counted like
                    // the other pointer forms, so an oversized/malformed PDU is
                    // visible in the diagnostics instead of silently dropped.
                    ++pointer_decode_fail_count_;  // batch462
                }
                break;
            }
            case proto::FastPathUpdateCode::kPtrNull: {
                ++pointer_update_count_;  // batch462
                // TS_PTR_NULL_ATTR (0x5, no payload): the server hides the
                // pointer (e.g. over a hidden-cursor surface). The sprite that
                // is on screen must be repainted away, so mark its box BEFORE
                // the style becomes kHidden (which paints nothing).
                MarkPointerSpriteDirty();
                cursor_style_ = kHidden;
                ++drawn;
                break;
            }
            case proto::FastPathUpdateCode::kOrders: {
                ++orders_update_count_;  // batch462
                render::OrdersUpdate orders;
                // [MS-RDPEGDI] 2.2.2.2: a Fast-Path Orders Update body is
                // numberOrders(2) + orderData with no pad words (the fast-path
                // updateHeader/size were consumed by the Fast-Path parser). The
                // slow-path ParseOrdersUpdate expects updateType+padA+... and
                // would read garbage here.
                if (render::ParseFastPathOrdersUpdate(
                        update.data.data(), update.data.size(), orders) ==
                    proto::Status::Ok) {
                    order_engine_.SetSurfaceOrigin(origin_x_, origin_y_);
                    const render::OrderEngineResult r =
                        order_engine_.Apply(orders, surface_);
                    drawn += r.applied;
                    // batch794: an unimplemented variant draws nothing and
                    // reports no dirty rectangle, so its block stays stale.
                    // Count it separately from a parse failure (which the
                    // coarse fallback below already covers).
                    unsupported_order_count_ +=
                        static_cast<uint64_t>(r.unsupported);
                    // An applied order is rectangle-addressed, so it dirties only
                    // its own (clipped) destination rectangle. A parse failure,
                    // truncation or unknown orderType leaves an unknown remainder,
                    // and the engine reports no rectangle in that case: fall back
                    // to the whole surface rather than repaint too little.
                    if (r.has_dirty) {
                        MarkSurfaceRectDirty(r.dirty.left, r.dirty.top,
                                             r.dirty.right - r.dirty.left,
                                             r.dirty.bottom - r.dirty.top);
                    } else if (r.applied > 0 || r.failed > 0 ||
                               r.truncated || r.unknown_order_type) {
                        coarse_dirty = true;
                    }
                } else {
                    ++orders_parse_fail_count_;  // batch462
                }
                break;
            }
            case proto::FastPathUpdateCode::kSurfaceCommands: {
                std::vector<proto::SurfaceCommand> cmds;
                if (proto::ParseSurfaceCommands(
                        update.data.data(), update.data.size(), cmds) ==
                    proto::Status::Ok) {
                    drawn += ApplySurfaceCommands(cmds);
                } else {
                    // A SURFCMDS body the parser rejects (truncated rectangle,
                    // unknown command type, TS_BITMAP_DATA_EX past the payload)
                    // line stayed clean.
                    ++surface_command_reject_count_;
                }
                break;
            }
            default:
                // Unimplemented update codes (large pointer, synchronize, ...)
                // are dropped.
                break;
        }
    }
    if (coarse_dirty) {
        // Not every update is rectangle-addressed: a palette change can affect any
        // palette-indexed pixel, pointer style/position affects the composited
        // overlay, and an orders update whose remainder is unknown (parse failure,
        // truncation, unsupported/unknown orderType) may have changed pixels
        // anywhere. Those fall back to the whole surface. A plain bitmap update
        // does NOT: it already unioned its own landed rectangle.
        mark_all_dirty();  // coarse updates are not rectangle-addressed
    }
    return drawn;
}

int GraphicsPipeline::ApplySlowPathUpdate(
    const proto::SlowPathGraphicsUpdate& update) {
    switch (update.update_type) {
        case proto::kUpdateBitmap: {
            ++bitmap_update_count_;  // batch462
            proto::UpdateBitmapData bm;
            if (proto::UpdateBitmapData::parse(update.update_data.data(),
                                               update.update_data.size(),
                                               bm) != proto::Status::Ok) {
                ++bitmap_reject_count_;  // batch462
                return 0;
            }
            int drawn = 0;
            for (const auto& rect : bm.rectangles) {
                if (ApplyBitmapRect(rect)) ++drawn;
            }
            if (drawn > 0) {
                // ApplyBitmapRect already unioned each landed rectangle; the
                // slow path needs nothing further here (unlike orders).
            }
            return drawn;
        }
        case proto::kUpdateOrders: {
            ++orders_update_count_;  // batch462
            // SlowPathGraphicsUpdate::parse already consumed updateType, so
            // update_data starts at pad2OctetsA. ParseOrdersUpdateBody shares
            // the same field parsing and bound as the fast-path
            // ParseOrdersUpdate, and both paths feed the same order_engine_
            // member so the per-PDU parser state (orderType, bounds, brush
            // cache) is shared across fast and slow updates.
            render::OrdersUpdate orders;
            if (render::ParseOrdersUpdateBody(update.update_data.data(),
                                              update.update_data.size(),
                                              orders) != proto::Status::Ok) {
                ++orders_parse_fail_count_;  // batch462
                return 0;
            }
            order_engine_.SetSurfaceOrigin(origin_x_, origin_y_);
            const render::OrderEngineResult r =
                order_engine_.Apply(orders, surface_);
            if (r.has_dirty) {
                // Rectangle-addressed: only the orders' own clipped destination
                // pixels changed.
                MarkSurfaceRectDirty(r.dirty.left, r.dirty.top,
                                     r.dirty.right - r.dirty.left,
                                     r.dirty.bottom - r.dirty.top);
            } else if (r.applied > 0 || r.failed > 0 || r.truncated ||
                       r.unknown_order_type) {
                mark_all_dirty();  // unknown remainder: cannot bound the change
            }
            return r.applied;
        }
        case proto::kUpdatePalette: {
            ++palette_update_count_;  // batch462
            // [MS-RDPBCGR] 2.2.9.1.1.3.1.2.3: TS_UPDATE_PALETTE_DATA. The slow
            // path dispatcher has already consumed the 2-byte updateType, so
            // update_data starts at pad2OctetsA; UpdatePaletteData::parse
            // expects the updateType inline (its fast-path caller passes data
            // that still carries it), hence the explicit re-parse here.
            if (update.update_data.size() < 6) {
                ++palette_reject_count_;  // batch462
                return 0;
            }
            proto::ByteReader r(update.update_data.data(),
                                update.update_data.size());
            uint16_t pad = 0;
            r.u16le(pad);
            uint32_t number_colors = 0;
            if (!r.u32le(number_colors)) {
                ++palette_reject_count_;  // batch462
                return 0;
            }
            const size_t need = static_cast<size_t>(number_colors) * 3;
            if (r.remaining() < need || number_colors != 256) {
                ++palette_reject_count_;  // batch462
                return 0;
            }
            palette_.assign(r.cursor(), r.cursor() + need);
            mark_all_dirty();  // a palette change affects any indexed pixel
            return 1;
        }
        default:
            // Unimplemented update types (synchronize, ...) are dropped.
            return 0;
    }
}

void GraphicsPipeline::MarkDirtyRect(const Rect& r) {
    if (r.empty()) return;
    // The frame gate. One logical picture arrives as several updates, and
    // publishing any of them before the picture is complete is what a presenter
    // turns into a half-updated desktop -- the horizontal tear of a game without
    // vertical sync. Every dirty marker routes through here, so holding the
    // rectangle here covers surface bits, orders, pointer updates and RDPGFX
    // fill commands alike.
    if (frame_open_) {
        frame_dirty_ = Rect::Union(frame_dirty_, r);
        return;
    }
    PublishDirtyRect(r);
}

void GraphicsPipeline::PublishDirtyRect(const Rect& r) {
    if (r.empty()) return;
    // A rectangle covering the whole surface makes every other entry
    // redundant: keeping them would only re-scale the same pixels.
    const Rect full{0, 0, surface_.width(), surface_.height()};
    if (r.left <= full.left && r.top <= full.top && r.right >= full.right &&
        r.bottom >= full.bottom) {
        dirty_regions_.assign(1, full);
        dirty_region_ = full;
        return;
    }
    // Try to absorb the new rectangle into existing entries: intersect or
    // "union grows the covered area by less than a quarter". The loop is
    // bounded by the entry count: each pass either consumes an entry into the
    // accumulator or stops, and an absorbed entry is removed from the set.
    Rect acc = r;
    const long long merge_slack = 1;  // guards the exact-quarter boundary
    for (size_t i = 0; i < dirty_regions_.size();) {
        const Rect a = dirty_regions_[i];
        const Rect u = Rect::Union(a, acc);
        const long long a_area = static_cast<long long>(a.width()) *
                                 static_cast<long long>(a.height());
        const long long r_area = static_cast<long long>(acc.width()) *
                                 static_cast<long long>(acc.height());
        const long long u_area = static_cast<long long>(u.width()) *
                                 static_cast<long long>(u.height());
        const bool intersects =
            a.left < acc.right && acc.left < a.right && a.top < acc.bottom &&
            acc.top < a.bottom;
        // Fold in when the union stays within 25% of the sum of the two areas:
        // the covered-area amplification of two far-apart rectangles must stay
        // below 3x (contract R5/R12), and a strictly local cluster of updates
        // is cheaper as one present. `u_area == a_area` means `a` already
        // contains `r`; there is nothing to do and no entry to consume.
        const bool cheap = u_area * 4 <= (a_area + r_area) * 5 + merge_slack;
        if (u_area == a_area) {
            ++i;  // `r` is inside `a`; keep the entry and move on
            continue;
        }
        if (intersects || cheap) {
            acc = u;
            // Remove the absorbed entry (swap-pop; order is irrelevant).
            dirty_regions_[i] = dirty_regions_.back();
            dirty_regions_.pop_back();
            continue;  // re-test the entry swapped into slot i
        }
        ++i;
    }
    if (dirty_regions_.size() < kMaxDirtyRegions) {
        dirty_regions_.push_back(acc);
        dirty_region_ = Rect::Union(dirty_region_, acc);
        return;
    }
    // A full set must absorb `acc` somewhere: pick the cheapest union over all
    // entries (if the loop above did not already fold it in).
    size_t best = 0;
    long long best_growth = 0;
    bool have_best = false;
    for (size_t i = 0; i < dirty_regions_.size(); ++i) {
        const Rect u = Rect::Union(dirty_regions_[i], acc);
        const long long ai = static_cast<long long>(dirty_regions_[i].width()) *
                             static_cast<long long>(dirty_regions_[i].height());
        const long long growth =
            static_cast<long long>(u.width()) *
                static_cast<long long>(u.height()) -
            ai;
        if (!have_best || growth < best_growth) {
            have_best = true;
            best_growth = growth;
            best = i;
        }
    }
    size_t pa = 0;
    size_t pb = 1;
    long long pair_cost = 0;
    bool have_pair = false;
    for (size_t i = 0; i < dirty_regions_.size(); ++i) {
        for (size_t j = i + 1; j < dirty_regions_.size(); ++j) {
            const Rect u = Rect::Union(dirty_regions_[i], dirty_regions_[j]);
            const long long ai =
                static_cast<long long>(dirty_regions_[i].width()) *
                static_cast<long long>(dirty_regions_[i].height());
            const long long aj =
                static_cast<long long>(dirty_regions_[j].width()) *
                static_cast<long long>(dirty_regions_[j].height());
            const long long growth =
                static_cast<long long>(u.width()) *
                    static_cast<long long>(u.height()) - ai - aj;
            if (!have_pair || growth < pair_cost) {
                have_pair = true;
                pair_cost = growth;
                pa = i;
                pb = j;
            }
        }
    }
    // Compare the cheapest old pair with merging the newcomer into `best`.
    if (have_best && have_pair && pair_cost <= best_growth) {
        dirty_regions_[pa] = Rect::Union(dirty_regions_[pa], dirty_regions_[pb]);
        dirty_regions_[pb] = acc;
    } else if (have_best) {
        dirty_regions_[best] = Rect::Union(dirty_regions_[best], acc);
    }
    dirty_region_ = Rect();
    for (const Rect& d : dirty_regions_) dirty_region_ = Rect::Union(dirty_region_, d);
}

void GraphicsPipeline::MarkSurfaceRectDirty(int dst_x, int dst_y, int w,
                                            int h) {
    if (w <= 0 || h <= 0) return;
    // Clip exactly like Surface::Blit so a bitmap that falls off the edge
    // (or entirely outside) does not widen the dirty region past the pixels
    // that actually changed.
    const int x0 = dst_x > 0 ? dst_x : 0;
    const int y0 = dst_y > 0 ? dst_y : 0;
    const int x1 = dst_x + w < surface_.width() ? dst_x + w
                                               : surface_.width();
    const int y1 = dst_y + h < surface_.height() ? dst_y + h
                                                : surface_.height();
    if (x0 >= x1 || y0 >= y1) return;  // nothing landed
    MarkDirtyRect(Rect{x0, y0, x1, y1});
}

// Marks the surface rectangle the composited pointer occupies right now. A
// pointer SHAPE change alters only the sprite painted under the pointer, not
// every pixel of the desktop, so marking it as a rectangle is what keeps a
// drag inside a remote session from re-scaling the whole frame every time the
// server alternates the cursor between the arrow, the sizing cursors and the
// text I-beam. The sprite is drawn at (pointer - origin - hotspot) in surface
// coordinates by DrawCursor, so this uses the same origin subtraction; the
// extent falls back to the built-in arrow when no colour shape is cached.
void GraphicsPipeline::MarkPointerSpriteDirty() {
    if (!has_pointer_) return;
    // A hidden pointer paints nothing, so a shape change under it changes no
    // pixel. Only a visible sprite has a box to repaint.
    if (cursor_style_ != kArrow) return;
    const int sprite_w = cached_pointer_.valid_shape ? cached_pointer_.width
                                                     : kArrowWidth;
    const int sprite_h = cached_pointer_.valid_shape ? cached_pointer_.height
                                                      : kArrowHeight;
    const int hot_x = cached_pointer_.valid_shape ? cached_pointer_.hot_x : 0;
    const int hot_y = cached_pointer_.valid_shape ? cached_pointer_.hot_y : 0;
    MarkSurfaceRectDirty(static_cast<int>(pointer_x_) - origin_x_ - hot_x,
                         static_cast<int>(pointer_y_) - origin_y_ - hot_y,
                         sprite_w, sprite_h);
}

void GraphicsPipeline::MarkOffscreenRectDirty(uint16_t surface_id, int x, int y,
                                              int w, int h) {
    // Only a surface the current mapping displays can change a pixel on screen.
    if (output_mapping_.surface_id != surface_id) return;
    if (w <= 0 || h <= 0) return;
    // Translate into output-buffer coordinates: the mapping places the
    // surface's local (0,0) at (origin_x, origin_y) of the output buffer, and
    // RenderTo clips against that space.
    //
    // A scaled mapping additionally stretches the surface into target_width x
    // target_height, so a surface-local rectangle covers a proportionally
    // larger output rectangle ([MS-RDPEGFX] 2.2.2.22). Adding only the origin
    // made the dirty rectangle too small whenever target != surface size, and
    // RenderTo -- which clips its composite to this rectangle -- dropped the
    // right/bottom part of every change.
    const ui::Surface* mapped = nullptr;
    for (const auto& entry : offscreen_surfaces_) {
        if (entry.first == surface_id) {
            mapped = &entry.second;
            break;
        }
    }
    if (mapped == nullptr || mapped->width() == 0 || mapped->height() == 0) {
        return;
    }
    const int target_w = output_mapping_.target_width != 0
                             ? static_cast<int>(output_mapping_.target_width)
                             : static_cast<int>(mapped->width());
    const int target_h = output_mapping_.target_height != 0
                             ? static_cast<int>(output_mapping_.target_height)
                             : static_cast<int>(mapped->height());
    const double sx = static_cast<double>(target_w) / mapped->width();
    const double sy = static_cast<double>(target_h) / mapped->height();
    const int ox = static_cast<int>(output_mapping_.origin_x);
    const int oy = static_cast<int>(output_mapping_.origin_y);
    const int x0 = std::max(ox + static_cast<int>(std::floor(x * sx)), 0);
    const int y0 = std::max(oy + static_cast<int>(std::floor(y * sy)), 0);
    const int x1 = std::min(
        ox + static_cast<int>(std::ceil((x + w) * sx)),
        static_cast<int>(surface_.width()));
    const int y1 = std::min(
        oy + static_cast<int>(std::ceil((y + h) * sy)),
        static_cast<int>(surface_.height()));
    if (x0 >= x1 || y0 >= y1) return;  // landed outside the output buffer
    MarkDirtyRect(Rect{x0, y0, x1, y1});
}

void GraphicsPipeline::MarkTargetRectDirty(const ui::Surface* target, int x,
                                           int y, int w, int h) {
    if (target == &surface_) {
        MarkSurfaceRectDirty(x, y, w, h);
        return;
    }
    // Derive the id from the pointer: a caller that passed the wrong id would
    // silently record the rectangle in the wrong coordinate space.
    uint16_t surface_id = 0;
    bool found = false;
    for (const auto& entry : offscreen_surfaces_) {
        if (&entry.second == target) {
            surface_id = entry.first;
            found = true;
            break;
        }
    }
    if (!found) return;
    MarkOffscreenRectDirty(surface_id, x, y, w, h);
}

bool GraphicsPipeline::ApplyBitmapRect(const proto::BitmapData& rect) {
    if (rect.width == 0 || rect.height == 0) return false;
    // A rectangle wider/taller than the whole desktop cannot be a valid update
    // for it. Reject before the decoder: RLE/planar payloads are compressed, so
    // a few bytes could otherwise force a width*height allocation larger than
    // the surface itself.
    if (rect.width > surface_.width() || rect.height > surface_.height()) {
        return false;
    }

    // The wire payload is bitmapComprHdr? + bitmapDataStream.
    const uint8_t* stream = rect.bitmap_data.data();
    size_t stream_size = rect.bitmap_data.size();

    // Reuse the member buffer: this function runs once per rectangle and a full
    // repaint is hundreds of them (see decoded_scratch_ in the header).
    proto::DecodedBitmap& decoded = decoded_scratch_;
    proto::Status st = proto::Status::InvalidField;

    if ((rect.flags & proto::kBitmapCompression) == 0) {
        st = proto::DecodeRawBitmap(stream, stream_size, rect.width, rect.height,
                                    rect.bits_per_pixel, decoded, &palette_);
    } else if (rect.bits_per_pixel == 32) {
        // A 32-bpp compressed bitmapDataStream IS an RDP6_BITMAP_STREAM, which
        // starts at the format header: the 8-byte TS_CD_HEADER is never
        // present, regardless of NO_BITMAP_COMPRESSION_HDR ([MS-RDPBCGR]
        // 2.2.9.1.1.3.1.2.2 / 2.2.9.1.1.3.1.2.3 閳?32-bpp compressed bitmaps use
        // RDP 6.0 Bitmap Compression, not the Interleaved RLE +
        // RLE_BITMAP_STREAM framing the TS_CD_HEADER belongs to). The planar
        // probe must therefore run before any header strip; stripping 8 bytes
        // here would eat the format header and fail the decode.
        st = proto::DecodeRdp6Bitmap(stream, stream_size, rect.width, rect.height,
                                     decoded);
    } else {
        if ((rect.flags & proto::kNoBitmapCompressionHdr) == 0) {
            // The 8-byte Compressed Data Header precedes the stream.
            if (stream_size < proto::BitmapCompressedHeader::kSize) return false;
            stream += proto::BitmapCompressedHeader::kSize;
            stream_size -= proto::BitmapCompressedHeader::kSize;
        }
        st = proto::DecodeRleBitmap(stream, stream_size, rect.width,
                                    rect.height, rect.bits_per_pixel,
                                    decoded, &palette_);
    }
    if (st != proto::Status::Ok) return false;

    // destLeft/destTop are virtual-desktop coordinates (relative to the primary
    // monitor's top-left), so they are translated by the union origin before the
    // blit. With no monitor layout the origin is (0,0) and this is a no-op.
    const int dst_x = rect.dest_left - origin_x_;
    const int dst_y = rect.dest_top - origin_y_;
    surface_.Blit(decoded.pixels.data(), decoded.width, decoded.height, dst_x,
                  dst_y);
    MarkSurfaceRectDirty(dst_x, dst_y, decoded.width, decoded.height);
    return true;
}

int GraphicsPipeline::ApplySurfaceCommands(
    const std::vector<proto::SurfaceCommand>& cmds) {
    int landed = 0;
    for (const auto& cmd : cmds) {
        if (cmd.cmd_type == proto::kFrameMarker) {
            // Frame Marker carries frameAction(2) + frameId(4). One logical
            // frame spans several Set Surface Bits commands, and publishing a
            // rectangle from the middle of it shows a half-updated desktop --
            // the horizontal tear of a game without vertical sync. The
            // rectangles of an open frame are held back and merged at END.
            //
            // [MS-RDPBCGR] 2.2.9.2.3 assigns exactly two actions: 0x0000 BEGIN
            // and 0x0001 END. Any other value is not a boundary, so it must be
            // counted as a rejection rather than guessed at -- treating an
            // unknown action as BEGIN leaves the frame open forever (nothing is
            // ever published again), and treating one as END publishes a
            // picture whose boundary never arrived.
            const uint16_t action = static_cast<uint16_t>(cmd.data[0]) |
                                    (static_cast<uint16_t>(cmd.data[1]) << 8);
            // frameId follows frameAction: frameAction(2) + frameId(4).
            const uint32_t frame_id =
                static_cast<uint32_t>(cmd.data[2]) |
                (static_cast<uint32_t>(cmd.data[3]) << 8) |
                (static_cast<uint32_t>(cmd.data[4]) << 16) |
                (static_cast<uint32_t>(cmd.data[5]) << 24);
            if (action == proto::kFrameActionBegin) {
                OpenFrame();
            } else if (action == proto::kFrameActionEnd) {
                if (CloseFrame()) PushCompletedFrameId(frame_id);
            } else {
                ++frame_marker_reject_count_;
            }
            continue;
        }
        if (cmd.cmd_type != proto::kSetSurfaceBits &&
            cmd.cmd_type != proto::kStreamSurfaceBits) {
            continue;  // an unassigned command type: nothing to blit
        }
        landed += ApplyOneSurfaceCommand(cmd);
    }
    return landed;
}

void GraphicsPipeline::OpenFrame() {
    // A BEGIN while a frame is already open means the previous END was lost.
    // Publishing what accumulated keeps those pixels visible instead of
    // discarding them; the new frame then starts with a clean accumulator.
    if (frame_open_) CloseFrame();
    frame_open_ = true;
    frame_dirty_ = Rect();
}

void GraphicsPipeline::PushCompletedFrameId(uint32_t frame_id) noexcept {
    // frameID 0 is not a valid frame: [MS-RDPRFX] 2.2.3.1 says the id names the
    // frame the server is waiting for, and a marker that carried no id has
    // nothing to acknowledge. 0xFFFFFFFF is the protocol's "all in-flight"
    // value, so it must never be queued as a real id either -- it would
    // acknowledge frames this client has not presented.
    if (frame_id == 0 || frame_id == 0xFFFFFFFFu) return;
    if (pending_frame_acks_.size() >= kPendingFrameAckCapacity) {
        // Dropping the oldest is the honest loss: the frames it named are the
        // ones the server has been waiting longest for. The overflow flag makes
        // the front-end cover them with one 0xFFFFFFFF acknowledgement.
        pending_frame_acks_.pop_front();
        frame_ack_overflow_ = true;
    }
    pending_frame_acks_.push_back(frame_id);
}

uint32_t GraphicsPipeline::TakeCompletedFrameId() noexcept {
    if (pending_frame_acks_.empty()) return 0;
    const uint32_t id = pending_frame_acks_.front();
    pending_frame_acks_.pop_front();
    return id;
}

bool GraphicsPipeline::CloseFrame() {
    if (!frame_open_) {
        // An END without a BEGIN is out of order: honouring it would publish
        // whatever an earlier, unrelated frame left behind.
        ++frame_marker_reject_count_;
        return false;
    }
    frame_open_ = false;
    ++frames_completed_;
    // Publish after clearing the flag so PublishDirtyRect really publishes; a
    // frame covering the surface collapses to one entry like any other update.
    const Rect accumulated = frame_dirty_;
    frame_dirty_ = Rect();
    PublishDirtyRect(accumulated);
    return true;
}

int GraphicsPipeline::ApplyOneSurfaceCommand(
    const proto::SurfaceCommand& cmd) {
    // cmdData is a TS_BITMAP_DATA_EX: bpp(1) + flags(1) + reserved(1) +
    // codecID(1) + width(2) + height(2) + bitmapDataLength(4), then the
    // optional 24-byte TS_COMPRESSED_BITMAP_HEADER_EX, then bitmapData.
    const auto& ex = cmd.data;
    if (ex.size() < 12) {
        ++surface_command_reject_count_;
        return 0;
    }
    const uint8_t bpp = ex[0];
    const uint8_t flags = ex[1];
    const uint8_t codec = ex[3];
    const uint16_t w =
        static_cast<uint16_t>(ex[4] | (static_cast<uint16_t>(ex[5]) << 8));
    const uint16_t h =
        static_cast<uint16_t>(ex[6] | (static_cast<uint16_t>(ex[7]) << 8));
    const uint32_t data_len =
        static_cast<uint32_t>(ex[8]) |
        (static_cast<uint32_t>(ex[9]) << 8) |
        (static_cast<uint32_t>(ex[10]) << 16) |
        (static_cast<uint32_t>(ex[11]) << 24);
    size_t off = 12;
    if ((flags & 0x01) != 0) {
        if (off + 24 > ex.size()) {
            ++surface_command_reject_count_;
            return 0;
        }
        off += 24;
    }
    if (off + data_len > ex.size()) {
        ++surface_command_reject_count_;
        return 0;
    }
    const int dst_x = cmd.dest_left - origin_x_;
    const int dst_y = cmd.dest_top - origin_y_;
    proto::DecodedBitmap decoded;
    proto::Status st = proto::Status::InvalidField;
    if (codec == 0x00) {
        if (bpp == 32) {
            st = proto::DecodeRawBitmap(ex.data() + off, data_len, w, h,
                                        bpp, decoded);
        } else {
            st = proto::DecodeRleBitmap(ex.data() + off, data_len, w, h,
                                        bpp, decoded, &palette_);
        }
    } else if (codec == 0x01) {
        st = proto::NscDecodeBitmap(ex.data() + off, data_len, w, h,
                                    decoded);
    }
    if (st != proto::Status::Ok) {
        // An unknown codecID leaves `st` at InvalidField, so this single
        // counter covers both "we do not know that codec" and "the decoder
        // rejected the payload" -- the two cases where the picture silently
        // stops updating.
        ++surface_command_reject_count_;
        return 0;
    }

    surface_.Blit(decoded.pixels.data(), decoded.width, decoded.height,
                  dst_x, dst_y);
    // The blit already landed (the surface is the accumulation buffer); the
    // dirty marker holds it while a frame is open.
    MarkSurfaceRectDirty(dst_x, dst_y, decoded.width, decoded.height);
    return 1;
}

int GraphicsPipeline::ApplyRdpGfxWireToSurface(
    const proto::RdpGfxWireToSurface1& pdu) {
    // RDPGFX_PIXELFORMAT ([MS-RDPEGFX] 2.2.1.4) defines exactly two
    // layouts: XRGB_8888 (0x20) and ARGB_8888 (0x21). Any other value would
    // make the bitmapData layout undefined, so the PDU is rejected before any
    // decoder sees it.
    if (pdu.pixel_format != proto::kRdpGfxPixelFormatXrgb8888 &&
        pdu.pixel_format != proto::kRdpGfxPixelFormatArgb8888) {
        return 0;
    }
    // [MS-RDPEGFX] 3.3.5.1: surfaceId MUST identify a valid offscreen surface
    // (id 0 is the primary surface). Painting the primary surface for any id
    // would make a server that draws into an offscreen buffer show nothing,
    // and would report success for a PDU naming a destroyed surface.
    ui::Surface* target = ResolveRdpGfxTargetSurface(pdu.surface_id);
    if (target == nullptr) return 0;
    // destRect corners: left/top and right/bottom are opposite corners
    // ([MS-RDPEGFX] 2.2.1.4), so an inverted rect is malformed. Every branch
    // below derives the size as an unsigned difference; when left-right or
    // top-bottom is exactly 65535 that wraps to a 1-pixel dimension, slips past
    // all the length checks and reports success for a PDU that paints nothing.
    if (pdu.dest_rect.right < pdu.dest_rect.left ||
        pdu.dest_rect.bottom < pdu.dest_rect.top) {
        return 0;
    }
    if (pdu.codec_id == proto::RdpGfxCodecId::kCaVideo) {
        return ApplyRemoteFxStream(pdu.bitmap_data, pdu.bitmap_data_length,
                                   pdu.dest_rect, target);
    }
    if (pdu.codec_id == proto::RdpGfxCodecId::kUncompressed) {
        // Uncompressed pixels are left-to-right, top-to-bottom RGBA.
        const uint16_t w = pdu.dest_rect.right - pdu.dest_rect.left;
        const uint16_t h = pdu.dest_rect.bottom - pdu.dest_rect.top;
        if (w == 0 || h == 0) return 0;
        if (static_cast<size_t>(w) * h * 4 > pdu.bitmap_data_length) return 0;
        const int dst_x = pdu.dest_rect.left - TargetOriginX(target);
        const int dst_y = pdu.dest_rect.top - TargetOriginY(target);
        target->Blit(pdu.bitmap_data, w, h, dst_x, dst_y);
        MarkTargetRectDirty(target, dst_x, dst_y, w, h);
        return 1;
    }
    if (pdu.codec_id == proto::RdpGfxCodecId::kPlanar) {        // RDPGFX_CODECID_PLANAR (0x000A) carries an RDP6_BITMAP_STREAM
        // ([MS-RDPEGDI] 2.2.2.5.1), the same structure the 32-bpp fast-path
        // bitmap route decodes. destRect gives the exact dimensions (it is only
        // a bounding rectangle for the AVC codecs).
        const uint16_t w = pdu.dest_rect.right - pdu.dest_rect.left;
        const uint16_t h = pdu.dest_rect.bottom - pdu.dest_rect.top;
        if (w == 0 || h == 0) return 0;
        proto::DecodedBitmap decoded;
        if (proto::DecodeRdp6Bitmap(pdu.bitmap_data, pdu.bitmap_data_length, w,
                                    h, decoded) != proto::Status::Ok) {
            return 0;
        }
        const int dst_x = pdu.dest_rect.left - TargetOriginX(target);
        const int dst_y = pdu.dest_rect.top - TargetOriginY(target);
        target->Blit(decoded.pixels.data(), decoded.width, decoded.height,
                      dst_x, dst_y);
        MarkTargetRectDirty(target, dst_x, dst_y, w, h);
        return 1;
    }
    if (pdu.codec_id == proto::RdpGfxCodecId::kAlpha) {
        // RDPGFX_CODECID_ALPHA (0x000C) carries an ALPHACODEC_BITMAP_STREAM
        // ([MS-RDPEGFX] 2.2.4.3). Only the alpha channel of the target surface
        // is updated; the RGB channels MUST NOT be changed (3.3.5.1).
        if (pdu.bitmap_data == nullptr || pdu.bitmap_data_length < 4) return 0;
        const uint16_t sig = static_cast<uint16_t>(pdu.bitmap_data[0]) |
                              (static_cast<uint16_t>(pdu.bitmap_data[1]) << 8);
        if (sig != proto::kAlphaCodecSignature) return 0;
        const uint16_t compressed =
            static_cast<uint16_t>(pdu.bitmap_data[2]) |
            (static_cast<uint16_t>(pdu.bitmap_data[3]) << 8);
        const uint16_t w = pdu.dest_rect.right - pdu.dest_rect.left;
        const uint16_t h = pdu.dest_rect.bottom - pdu.dest_rect.top;
        if (w == 0 || h == 0) return 0;
        // The area decides the `alphas` allocation and the paint loop below.
        // The raw path is bounded by the declared stream length, but the RLE
        // path is not: a single run may legally cover the whole area, so six
        // PDU bytes could ask for w*h bytes. Every other codec applies this
        // budget before allocating (bitmap.cpp:176, nsc.cpp:109, rdp6.cpp:168).
        if (static_cast<uint64_t>(w) * h > proto::kMaxBitmapPixels) {
            return 0;
        }
        const size_t count = static_cast<size_t>(w) * h;
        std::vector<uint8_t> alphas;
        if (compressed == 0) {
            if (pdu.bitmap_data_length - 4 < count) return 0;
            alphas.assign(pdu.bitmap_data + 4,
                          pdu.bitmap_data + 4 + count);
        } else {
            // CLEARCODEC_ALPHA_RLE_SEGMENT ([MS-RDPEGFX] 2.2.4.3.1): a run is
            // runValue(1) + runLengthFactor1(1); a factor of 255 promotes to
            // factor2(2), 65535 promotes to factor3(4). The runs must decode to
            // exactly the surface area.
            const uint8_t* p = pdu.bitmap_data + 4;
            const uint8_t* end = pdu.bitmap_data + pdu.bitmap_data_length;
            while (alphas.size() < count) {
                if (p + 2 > end) return 0;
                const uint8_t value = *p++;
                uint32_t run = *p++;
                if (run == 0xFF) {
                    if (p + 2 > end) return 0;
                    run = static_cast<uint16_t>(p[0]) |
                          (static_cast<uint16_t>(p[1]) << 8);
                    p += 2;
                    if (run == 0xFFFF) {
                        if (p + 4 > end) return 0;
                        run = static_cast<uint32_t>(p[0]) |
                              (static_cast<uint32_t>(p[1]) << 8) |
                              (static_cast<uint32_t>(p[2]) << 16) |
                              (static_cast<uint32_t>(p[3]) << 24);
                        p += 4;
                    }
                }
                // A run that would decode past the destination area is
                // rejected: [MS-RDPEGFX] 2.2.4.3 requires the decoded pixel
                // count to equal the area exactly.
                if (run == 0 || alphas.size() + run > count) return 0;
                alphas.insert(alphas.end(), static_cast<size_t>(run), value);
            }
            if (alphas.size() != count) return 0;
        }
        const uint8_t* alpha_data = alphas.data();
        const int dst_x = pdu.dest_rect.left - TargetOriginX(target);
        const int dst_y = pdu.dest_rect.top - TargetOriginY(target);
        for (uint16_t row = 0; row < h; ++row) {
            for (uint16_t col = 0; col < w; ++col) {
                const int x = dst_x + col;
                const int y = dst_y + row;
                if (x < 0 || y < 0 || x >= target->width() ||
                    y >= target->height()) {
                    continue;
                }
                uint8_t r = 0, g = 0, b = 0, a = 0;
                if (target->GetPixel(x, y, r, g, b, a)) {
                    target->SetPixel(
                        x, y, r, g, b,
                        alpha_data[static_cast<size_t>(row) * w + col]);
                }
            }
        }
        MarkTargetRectDirty(target, dst_x, dst_y, w, h);
        return 1;
    }
    if (pdu.codec_id == proto::RdpGfxCodecId::kClearCodec) {
        // RDPGFX_CODECID_CLEARCODEC (0x0008) carries a
        // CLEARCODEC_BITMAP_STREAM ([MS-RDPEGFX] 2.2.4.1). This implementation
        // decodes the residual layer (2.2.4.1.1.1): a sequence of
        // CLEARCODEC_RGB_RUN_SEGMENT runs that must cover the destination
        // exactly. The bands and subcodec layers are composited on top by the
        // server only when present; a residual-only stream is a complete image.
        if (pdu.bitmap_data == nullptr || pdu.bitmap_data_length < 2) return 0;
        const uint8_t flags = pdu.bitmap_data[0];
        const uint8_t seq = pdu.bitmap_data[1];
        // CLEARCODEC_BITMAP_STREAM.seqNumber ([MS-RDPEGFX] 2.2.4.1): the
        // first message in the session MUST be 0x00; each subsequent message
        // MUST be the previous value plus one, wrapping 0xFF -> 0x00.
        if (clearcodec_seq_ != kNoClearCodecSeq && seq != clearcodec_seq_) {
            return 0;
        }
        clearcodec_seq_ = static_cast<uint8_t>(seq + 1);
        // CLEARCODEC_FLAG_CACHE_RESET ([MS-RDPEGFX] 2.2.4.1): both the
        // V-Bar Storage Cursor and the Short V-Bar Storage Cursor MUST be
        // reset to 0 before decoding the stream. The storage entries
        // themselves are not cleared; a cache hit naming an entry that was
        // stored before the reset must fail because the cursor now points
        // elsewhere and the entry may be overwritten.
        if ((flags & 0x04) != 0) {
            vbar_cursor_ = 0;
            short_vbar_cursor_ = 0;
            for (VBarEntry& e : vbar_storage_) e.used = false;
            for (VBarEntry& e : short_vbar_storage_) e.used = false;
        }
        // CLEARCODEC_FLAG_GLYPH_HIT MUST NOT be present if
        // CLEARCODEC_FLAG_GLYPH_INDEX is not present ([MS-RDPEGFX] 2.2.4.1).
        if ((flags & 0x02) != 0 && (flags & 0x01) == 0) return 0;
        size_t at = 2;
        uint16_t glyph_index = 0;
        if ((flags & 0x01) != 0) {
            if (at + 2 > pdu.bitmap_data_length) return 0;
            glyph_index = static_cast<uint16_t>(pdu.bitmap_data[at]) |
                          (static_cast<uint16_t>(pdu.bitmap_data[at + 1])
                           << 8);
            at += 2;
            // glyphIndex MUST be in the range 0..3999 inclusive.
            if (glyph_index >= kClearCodecGlyphStorageSize) return 0;
        }
        // GLYPH_HIT: the glyph data is already present in the Decompressor
        // Glyph Storage at glyphIndex; the compositePayload MUST NOT be
        // present. Replay the stored glyph at the destination rectangle.
        if ((flags & 0x02) != 0) {
            if (at != pdu.bitmap_data_length) return 0;
            GlyphEntry& glyph = glyph_storage_[glyph_index];
            if (!glyph.used) return 0;
            const int dst_x = pdu.dest_rect.left - TargetOriginX(target);
            const int dst_y = pdu.dest_rect.top - TargetOriginY(target);
            target->Blit(glyph.pixels.data(), glyph.width, glyph.height,
                          dst_x, dst_y);
            MarkTargetRectDirty(target, dst_x, dst_y, glyph.width, glyph.height);
            return 1;
        }
        // A stream with no composite payload is legal: the three byte counts
        // are all zero, and a CACHE_RESET-only message carries none at all.
        if (at + 12 > pdu.bitmap_data_length) {
            if (at == 2 && (flags & 0x01) == 0) return 1;
            return 0;
        }
        auto read32 = [&pdu, &at]() -> uint32_t {
            const uint32_t v = static_cast<uint32_t>(pdu.bitmap_data[at]) |
                               (static_cast<uint32_t>(pdu.bitmap_data[at + 1])
                                << 8) |
                               (static_cast<uint32_t>(pdu.bitmap_data[at + 2])
                                << 16) |
                               (static_cast<uint32_t>(pdu.bitmap_data[at + 3])
                                << 24);
            at += 4;
            return v;
        };
        const uint32_t residual_bytes = read32();
        const uint32_t bands_bytes = read32();
        const uint32_t subcodec_bytes = read32();
        // The three counts describe consecutive layers of one composite
        // payload. Only the residual layer bounded itself against the PDU
        // (see the `at + residual_bytes` check below): bands and subcodec
        // formed `seg_end = seg + n` from the declared count alone, so every
        // `seg + k > seg_end` test inside those loops was satisfied by
        // construction and the decoder walked past the end of bitmap_data.
        // Bound the whole composite payload here, once ([MS-RDPEGFX] 2.2.4.1
        // places the three layers back to back inside bitmapData).
        if (static_cast<uint64_t>(at) + residual_bytes + bands_bytes +
                subcodec_bytes >
            pdu.bitmap_data_length) {
            return 0;
        }
        const uint16_t w = pdu.dest_rect.right - pdu.dest_rect.left;
        const uint16_t h = pdu.dest_rect.bottom - pdu.dest_rect.top;
        if (w == 0 || h == 0) return 0;
        // CLEARCODEC_FLAG_GLYPH_INDEX MUST NOT be used with a bitmap whose
        // area exceeds 1024 square pixels ([MS-RDPEGFX] 2.2.4.1).
        if ((flags & 0x01) != 0 &&
            static_cast<uint32_t>(w) * h > kClearCodecMaxGlyphPixels) {
            return 0;
        }
        // DestRect is two uint16 pairs and can describe 65535x65535. The glyph
        // check above only bounds the GLYPH_INDEX form; a residual-only stream
        // has no other limit, so a few PDU bytes could ask for a quarter of a
        // gigabyte. Every other codec applies the same budget before
        // allocating (bitmap.cpp:176, nsc.cpp:109, rdp6.cpp:168).
        if (static_cast<uint64_t>(w) * h > proto::kMaxBitmapPixels) {
            return 0;
        }
        const size_t count = static_cast<size_t>(w) * h;
        std::vector<uint8_t> pixels(count * 4, 0xFF);  // opaque by default
        size_t painted = 0;
        if (residual_bytes != 0) {
            if (at + residual_bytes > pdu.bitmap_data_length) return 0;
            const uint8_t* seg = pdu.bitmap_data + at;
            const uint8_t* seg_end = seg + residual_bytes;
            at += residual_bytes;
            while (painted < count) {
                if (seg + 4 > seg_end) return 0;
                const uint8_t blue = *seg++;
                const uint8_t green = *seg++;
                const uint8_t red = *seg++;
                uint32_t run = *seg++;
                if (run == 0xFF) {
                    if (seg + 2 > seg_end) return 0;
                    run = static_cast<uint16_t>(seg[0]) |
                          (static_cast<uint16_t>(seg[1]) << 8);
                    seg += 2;
                    if (run == 0xFFFF) {
                        if (seg + 4 > seg_end) return 0;
                        run = static_cast<uint32_t>(seg[0]) |
                              (static_cast<uint32_t>(seg[1]) << 8) |
                              (static_cast<uint32_t>(seg[2]) << 16) |
                              (static_cast<uint32_t>(seg[3]) << 24);
                        seg += 4;
                    }
                }
                // A run that would decode past the destination area is
                // rejected: [MS-RDPEGFX] 2.2.4.3 requires the decoded pixel
                // count to equal the area exactly.
                if (run == 0 || painted + run > count) return 0;
                for (uint32_t i = 0; i < run; ++i) {
                    const size_t o = (painted + i) * 4;
                    pixels[o + 0] = red;
                    pixels[o + 1] = green;
                    pixels[o + 2] = blue;
                    pixels[o + 3] = 0xFF;
                }
                painted += run;
            }
            if (painted != count) return 0;
        }
        if (bands_bytes != 0) {
            // CLEARCODEC_BANDS_DATA ([MS-RDPEGFX] 2.2.4.1.1.2): a succession
            // of bands, each a horizontal run of V-Bars (columns). The V-Bar
            // header selects a cache hit or a SHORT_VBAR_CACHE_MISS carrying
            // raw pixels; the miss is the only form decoded here.
            const uint8_t* seg = pdu.bitmap_data + at;
            const uint8_t* seg_end = seg + bands_bytes;
            size_t consumed = 0;
            while (consumed < bands_bytes) {
                if (seg + 11 > seg_end) return 0;
                auto rd16 = [&seg]() -> uint16_t {
                    const uint16_t v = static_cast<uint16_t>(seg[0]) |
                                       (static_cast<uint16_t>(seg[1]) << 8);
                    seg += 2;
                    return v;
                };
                const uint16_t x_start = rd16();
                const uint16_t x_end = rd16();
                const uint16_t y_start = rd16();
                const uint16_t y_end = rd16();
                const uint8_t bkg_b = *seg++;
                const uint8_t bkg_g = *seg++;
                const uint8_t bkg_r = *seg++;
                consumed += 11;
                if (x_end < x_start || y_end < y_start) return 0;
                if (x_end >= w || y_end >= h) return 0;
                const uint16_t band_h = static_cast<uint16_t>(y_end - y_start + 1);
                if (band_h > 52) return 0;
                for (uint16_t x = x_start; x <= x_end; ++x) {
                    if (seg + 2 > seg_end) return 0;
                    const uint16_t header = static_cast<uint16_t>(seg[0]) |
                                            (static_cast<uint16_t>(seg[1]) << 8);
                    seg += 2;
                    consumed += 2;
                    std::vector<uint8_t> column(band_h * 4);
                    for (uint16_t y = 0; y < band_h; ++y) {
                        column[y * 4 + 0] = bkg_r;
                        column[y * 4 + 1] = bkg_g;
                        column[y * 4 + 2] = bkg_b;
                        column[y * 4 + 3] = 0xFF;
                    }
                    if ((header & 0xC000) == 0x4000) {
                        // SHORT_VBAR_CACHE_HIT ([MS-RDPEGFX]
                        // 2.2.4.1.1.2.1.1.2): the short V-bar was stored in
                        // an earlier frame; only its yOn offset follows the
                        // 2-byte header.
                        if (seg + 1 > seg_end) return 0;
                        const uint16_t y_on = *seg++;
                        consumed += 1;
                        VBarEntry& entry =
                            short_vbar_storage_[header & 0x3FFF];
                        if (!entry.used) return 0;
                        if (y_on > band_h ||
                            entry.pixels.size() / 4 >
                                band_h - y_on) {
                            return 0;
                        }
                        for (uint16_t y = 0; y < band_h; ++y) {
                            if (y >= y_on &&
                                y < y_on + entry.pixels.size() / 4) {
                                const uint16_t sy =
                                    static_cast<uint16_t>(y - y_on);
                                column[y * 4 + 0] = entry.pixels[sy * 4 + 0];
                                column[y * 4 + 1] = entry.pixels[sy * 4 + 1];
                                column[y * 4 + 2] = entry.pixels[sy * 4 + 2];
                            }
                        }
                        VBarEntry& vbar = vbar_storage_[vbar_cursor_];
                        vbar.pixels = column;
                        vbar.used = true;
                        vbar_cursor_ =
                            (vbar_cursor_ + 1) % kClearCodecVBarStorageSize;
                    } else if ((header & 0x8000) == 0x8000) {
                        // VBAR_CACHE_HIT ([MS-RDPEGFX] 2.2.4.1.1.2.1.1.1):
                        // the whole column was stored earlier; no payload.
                        VBarEntry& entry =
                            vbar_storage_[header & 0x7FFF];
                        if (!entry.used) return 0;
                        if (entry.pixels.size() !=
                            static_cast<size_t>(band_h) * 4) {
                            return 0;
                        }
                        column = entry.pixels;
                    } else {
                        // SHORT_VBAR_CACHE_MISS: yOn in the low byte, yOff in
                        // the next 6 bits; the band's V-Bar is background with
                        // the raw pixels at [yOn, yOff).
                        const uint16_t y_on = header & 0xFF;
                        const uint16_t y_off = (header >> 8) & 0x3F;
                        if (y_off < y_on || y_off > band_h) return 0;
                        const uint16_t short_count =
                            static_cast<uint16_t>(y_off - y_on);
                        if (seg + static_cast<size_t>(short_count) * 3 >
                            seg_end) {
                            return 0;
                        }
                        VBarEntry& short_entry =
                            short_vbar_storage_[short_vbar_cursor_];
                        short_entry.pixels.assign(
                            static_cast<size_t>(short_count) * 4, 0);
                        for (uint16_t i = 0; i < short_count; ++i) {
                            const uint8_t b = *seg++;
                            const uint8_t g = *seg++;
                            const uint8_t r = *seg++;
                            short_entry.pixels[i * 4 + 0] = r;
                            short_entry.pixels[i * 4 + 1] = g;
                            short_entry.pixels[i * 4 + 2] = b;
                            short_entry.pixels[i * 4 + 3] = 0xFF;
                            const uint16_t y =
                                static_cast<uint16_t>(y_on + i);
                            column[y * 4 + 0] = r;
                            column[y * 4 + 1] = g;
                            column[y * 4 + 2] = b;
                        }
                        short_entry.used = true;
                        short_vbar_cursor_ =
                            (short_vbar_cursor_ + 1) %
                            kClearCodecShortVBarStorageSize;
                        consumed += static_cast<size_t>(short_count) * 3;
                        VBarEntry& vbar = vbar_storage_[vbar_cursor_];
                        vbar.pixels = column;
                        vbar.used = true;
                        vbar_cursor_ =
                            (vbar_cursor_ + 1) % kClearCodecVBarStorageSize;
                    }
                    for (uint16_t y = 0; y < band_h; ++y) {
                        const size_t o =
                            (static_cast<size_t>(y_start + y) * w + x) * 4;
                        pixels[o + 0] = column[y * 4 + 0];
                        pixels[o + 1] = column[y * 4 + 1];
                        pixels[o + 2] = column[y * 4 + 2];
                        pixels[o + 3] = 0xFF;
                    }
                }
            }
        }
        if (subcodec_bytes != 0) {
            // CLEARCODEC_SUBCODECS_DATA ([MS-RDPEGFX] 2.2.4.1.1.3): a
            // succession of subcodecs, each a rectangle placed on top of the
            // previous layers. Only the uncompressed form (subCodecId 0x00)
            // is decoded here; NSCodec (0x01) and RLEX (0x02) are rejected.
            const uint8_t* seg = pdu.bitmap_data + at + bands_bytes;
            const uint8_t* seg_end = seg + subcodec_bytes;
            size_t consumed = 0;
            while (consumed < subcodec_bytes) {
                if (seg + 13 > seg_end) return 0;
                auto rd16 = [&seg]() -> uint16_t {
                    const uint16_t v = static_cast<uint16_t>(seg[0]) |
                                       (static_cast<uint16_t>(seg[1]) << 8);
                    seg += 2;
                    return v;
                };
                const uint16_t x_start = rd16();
                const uint16_t y_start = rd16();
                const uint16_t sub_w = rd16();
                const uint16_t sub_h = rd16();
                const uint32_t byte_count = static_cast<uint32_t>(seg[0]) |
                                            (static_cast<uint32_t>(seg[1])
                                             << 8) |
                                            (static_cast<uint32_t>(seg[2])
                                             << 16) |
                                            (static_cast<uint32_t>(seg[3])
                                             << 24);
                seg += 4;
                const uint8_t sub_id = *seg++;
                consumed += 13;
                if (x_start + sub_w > w || y_start + sub_h > h) {
                    return 0;
                }
                // [MS-RDPEGFX] 2.2.4.1.1.3.1: bitmapDataByteCount MUST NOT
                // exceed 3*width*height. That bound is meaningful for the
                // uncompressed form; a compressed NSCodec/RLEX stream is
                // validated by its own decoder (NscDecodeBitmap has its own
                // dimension and plane bounds).
                if (sub_id == 0x00 &&
                    byte_count > static_cast<uint32_t>(sub_w) * sub_h * 3) {
                    return 0;
                }
                if (seg + byte_count > seg_end) {
                    return 0;
                }
                if (sub_id != 0x00 && sub_id != 0x01 && sub_id != 0x02) {
                    return 0;
                }
                if (sub_id == 0x01) {
                    // CLEARCODEC_SUBCODEC with subCodecId 0x01 carries an
                    // NSCodec stream ([MS-RDPNSC] 2.2.2); reuse the existing
                    // decoder.
                    proto::DecodedBitmap decoded;
                    if (proto::NscDecodeBitmap(seg, byte_count, sub_w, sub_h,
                                               decoded) != proto::Status::Ok) {
                        return 0;
                    }
                    for (uint16_t y = 0; y < sub_h; ++y) {
                        for (uint16_t x = 0; x < sub_w; ++x) {
                            const size_t o =
                                (static_cast<size_t>(y_start + y) * w +
                                 (x_start + x)) *
                                4;
                            const size_t s =
                                (static_cast<size_t>(y) * sub_w + x) * 4;
                            pixels[o + 0] = decoded.pixels[s + 0];
                            pixels[o + 1] = decoded.pixels[s + 1];
                            pixels[o + 2] = decoded.pixels[s + 2];
                            pixels[o + 3] = decoded.pixels[s + 3];
                        }
                    }
                    seg += byte_count;
                } else if (sub_id == 0x00) {
                    if (byte_count !=
                        static_cast<uint32_t>(sub_w) * sub_h * 3) {
                        return 0;
                    }
                    for (uint16_t y = 0; y < sub_h; ++y) {
                        for (uint16_t x = 0; x < sub_w; ++x) {
                            const uint8_t b = *seg++;
                            const uint8_t g = *seg++;
                            const uint8_t r = *seg++;
                            const size_t o =
                                (static_cast<size_t>(y_start + y) * w +
                                 (x_start + x)) *
                                4;
                            pixels[o + 0] = r;
                            pixels[o + 1] = g;
                            pixels[o + 2] = b;
                            pixels[o + 3] = 0xFF;
                        }
                    }
                } else {
                    // CLEARCODEC_SUBCODEC_RLEX ([MS-RDPEGFX]
                    // 2.2.4.1.1.3.1.1): a palette plus segments of palette
                    // indexes. The segments must cover the sub-rectangle
                    // exactly.
                    const uint8_t* rp = seg;
                    const uint8_t* rp_end = seg + byte_count;
                    if (rp + 1 > rp_end) return 0;
                    const uint8_t palette_count = *rp++;
                    if (palette_count == 0 || palette_count > 0x7F) return 0;
                    std::vector<std::array<uint8_t, 3>> palette;
                    palette.reserve(palette_count);
                    for (uint8_t i = 0; i < palette_count; ++i) {
                        if (rp + 3 > rp_end) return 0;
                        const uint8_t b = *rp++;
                        const uint8_t g = *rp++;
                        const uint8_t r = *rp++;
                        palette.push_back({r, g, b});
                    }
                    unsigned index_bits = 0;
                    while (index_bits < 7 &&
                           (1u << index_bits) < palette_count) {
                        ++index_bits;
                    }
                    const uint32_t sub_pixels =
                        static_cast<uint32_t>(sub_w) * sub_h;
                    uint32_t painted_sub = 0;
                    while (painted_sub < sub_pixels) {
                        if (rp + 1 > rp_end) return 0;
                        const uint8_t packed = *rp++;
                        uint32_t run = *rp++;
                        if (run == 0xFF) {
                            if (rp + 2 > rp_end) return 0;
                            run = static_cast<uint16_t>(rp[0]) |
                                  (static_cast<uint16_t>(rp[1]) << 8);
                            rp += 2;
                            if (run == 0xFFFF) {
                                if (rp + 4 > rp_end) return 0;
                                run = static_cast<uint32_t>(rp[0]) |
                                      (static_cast<uint32_t>(rp[1]) << 8) |
                                      (static_cast<uint32_t>(rp[2]) << 16) |
                                      (static_cast<uint32_t>(rp[3]) << 24);
                                rp += 4;
                            }
                        }
                        const uint8_t stop =
                            packed & ((1u << index_bits) - 1u);
                        const uint8_t depth = packed >> index_bits;
                        if (stop >= palette_count || depth > stop) return 0;
                        if (run == 0 || painted_sub + run > sub_pixels) {
                            return 0;
                        }
                        const uint8_t start =
                            static_cast<uint8_t>(stop - depth);
                        for (uint32_t i = 0; i < run; ++i) {
                            const uint32_t p =
                                painted_sub + i;
                            const uint32_t sx = p % sub_w;
                            const uint32_t sy = p / sub_w;
                            const size_t o =
                                (static_cast<size_t>(y_start + sy) * w +
                                 (x_start + sx)) *
                                4;
                            pixels[o + 0] = palette[start][0];
                            pixels[o + 1] = palette[start][1];
                            pixels[o + 2] = palette[start][2];
                            pixels[o + 3] = 0xFF;
                        }
                        painted_sub += run;
                        for (uint8_t index = start; index <= stop; ++index) {
                            if (painted_sub >= sub_pixels) return 0;
                            const uint32_t p = painted_sub;
                            const uint32_t sx = p % sub_w;
                            const uint32_t sy = p / sub_w;
                            const size_t o =
                                (static_cast<size_t>(y_start + sy) * w +
                                 (x_start + sx)) *
                                4;
                            pixels[o + 0] = palette[index][0];
                            pixels[o + 1] = palette[index][1];
                            pixels[o + 2] = palette[index][2];
                            pixels[o + 3] = 0xFF;
                            ++painted_sub;
                        }
                    }
                    seg = rp;
                }
                consumed += byte_count;
            }
        }
        const int dst_x = pdu.dest_rect.left - TargetOriginX(target);
        const int dst_y = pdu.dest_rect.top - TargetOriginY(target);
        target->Blit(pixels.data(), w, h, dst_x, dst_y);
        MarkTargetRectDirty(target, dst_x, dst_y, w, h);
        // CLEARCODEC_FLAG_GLYPH_INDEX without GLYPH_HIT: the decompressed
        // payload MUST be placed in the Decompressor Glyph Storage at
        // glyphIndex ([MS-RDPEGFX] 2.2.4.1).
        if ((flags & 0x01) != 0) {
            GlyphEntry& glyph = glyph_storage_[glyph_index];
            glyph.pixels = pixels;
            glyph.width = w;
            glyph.height = h;
            glyph.used = true;
        }
        return 1;
    }
    return 0;
}

int GraphicsPipeline::ApplyRdpGfxWireToSurface(
    const proto::RdpGfxWireToSurface2& pdu) {
    // RDPGFX_WIRE_TO_SURFACE_PDU_2 ([MS-RDPEGFX] 2.2.2.1) carries the
    // progressive and AVC codecs. CAPROGRESSIVE (0x0009) is decoded through
    // the RemoteFX Progressive pipeline; AVC420/AVC444/AVC444v2 (0x000B/
    // 0x000E/0x000F) are decoded through the H.264 decoder bound to the
    // codec context. RDPGFX_PIXELFORMAT only allows XRGB/ARGB
    // ([MS-RDPEGFX] 2.2.1.4); anything else is rejected before any decoder.
    if (pdu.bitmap_data == nullptr || pdu.bitmap_data_length == 0) return 0;
    if (pdu.pixel_format != proto::kRdpGfxPixelFormatXrgb8888 &&
        pdu.pixel_format != proto::kRdpGfxPixelFormatArgb8888) {
        return 0;
    }
    if (pdu.codec_id != proto::RdpGfxCodecId::kCaprogressive &&
        pdu.codec_id != proto::RdpGfxCodecId::kAvc420 &&
        pdu.codec_id != proto::RdpGfxCodecId::kAvc444 &&
        pdu.codec_id != proto::RdpGfxCodecId::kAvc444v2) {
        return 0;
    }
    // Same target rule as WIRE_TO_SURFACE_1: the decoded bitmap belongs to the
    // surface named by surfaceId ([MS-RDPEGFX] 3.3.5.2).
    ui::Surface* target = ResolveRdpGfxTargetSurface(pdu.surface_id);
    if (target == nullptr) return 0;
    if (pdu.codec_id == proto::RdpGfxCodecId::kCaprogressive) {
        std::vector<proto::ProgressiveBlock> blocks;
        if (proto::DecodeRfxProgressive(pdu.bitmap_data, pdu.bitmap_data_length,
                                        blocks) != proto::Status::Ok) {
            return 0;
        }
        // The retained tile state is keyed by the tile grid position; the grid is
        // sized from the surface. A TILE_FIRST initializes a tile, a TILE_UPGRADE
        // refines one ([MS-RDPEGFX] 3.3.8.2).
        const uint16_t tiles_wide =
            static_cast<uint16_t>((target->width() + 63) / 64);
        const uint16_t tiles_high =
            static_cast<uint16_t>((target->height() + 63) / 64);
        if (tiles_wide != progressive_tiles_wide_ ||
            tiles_high != progressive_tiles_high_) {
            progressive_tiles_wide_ = tiles_wide;
            progressive_tiles_high_ = tiles_high;
            progressive_tiles_.assign(
                static_cast<size_t>(tiles_wide) * tiles_high, {});
        }
        int landed = 0;
        for (const auto& block : blocks) {
            if (block.type != proto::ProgressiveBlockType::kRegion) continue;
            // quantVals: numQuant * 5 bytes, each a progressive-band-order
            // RFX_COMPONENT_CODEC_QUANT. A tile may only reference an index the
            // server actually sent.
            if (block.num_quant == 0) continue;
            for (const auto& tile : block.tiles) {
                if (tile.quant_idx_y >= block.num_quant ||
                    tile.quant_idx_cb >= block.num_quant ||
                    tile.quant_idx_cr >= block.num_quant) {
                    continue;
                }
                const proto::RfxQuant quant_y = proto::RfxParseProgressiveQuant(
                    block.quant_data.data() +
                        static_cast<size_t>(tile.quant_idx_y) * 5,
                    block.quant_data.size() -
                        static_cast<size_t>(tile.quant_idx_y) * 5);
                const proto::RfxQuant quant_cb = proto::RfxParseProgressiveQuant(
                    block.quant_data.data() +
                        static_cast<size_t>(tile.quant_idx_cb) * 5,
                    block.quant_data.size() -
                        static_cast<size_t>(tile.quant_idx_cb) * 5);
                const proto::RfxQuant quant_cr = proto::RfxParseProgressiveQuant(
                    block.quant_data.data() +
                        static_cast<size_t>(tile.quant_idx_cr) * 5,
                    block.quant_data.size() -
                        static_cast<size_t>(tile.quant_idx_cr) * 5);

                if (tile.type == proto::ProgressiveBlockType::kTileSimple) {
                    std::vector<uint8_t> out(
                        static_cast<size_t>(proto::kRfxTilePixels) * 4, 0);
                    if (proto::RfxDecodeProgressiveTileSimple(
                            tile, quant_y, quant_cb, quant_cr, out.data()) ==
                        proto::Status::Ok) {
                        const int dst_x =
                            static_cast<int>(tile.x_idx) * 64 - TargetOriginX(target);
                        const int dst_y =
                            static_cast<int>(tile.y_idx) * 64 - TargetOriginY(target);
                        target->Blit(out.data(), 64, 64, dst_x, dst_y);
                        MarkTargetRectDirty(target, dst_x, dst_y, 64, 64);
                        ++landed;
                    }
                    continue;
                }
                if (tile.type == proto::ProgressiveBlockType::kTileFirst) {
                    // A TILE_FIRST carries a progressive quality level: the
                    // quality byte indexes quantProgVals.
                    if (block.num_prog_quant == 0) continue;
                    if (tile.quality >= block.num_prog_quant) continue;
                    const size_t prog_off =
                        static_cast<size_t>(tile.quality) * 16;
                    if (block.prog_quant_data.size() < prog_off + 16) continue;
                    const uint8_t* prog =
                        block.prog_quant_data.data() + prog_off;
                    // quality(1) + yQuantValues(5) + cbQuantValues(5) +
                    // crQuantValues(5). Each 5-byte table holds ten 4-bit BitPos
                    // values in progressive band order.
                    uint8_t y_bit_pos[10];
                    for (int b = 0; b < 10; ++b) {
                        const uint8_t byte = prog[1 + b / 2];
                        y_bit_pos[b] = (b % 2 == 0) ? (byte & 0x0F) : (byte >> 4);
                    }
                    const size_t grid_idx =
                        static_cast<size_t>(tile.y_idx) * tiles_wide +
                        tile.x_idx;
                    if (tile.y_idx >= tiles_high || tile.x_idx >= tiles_wide) {
                        continue;
                    }
                    ProgressiveTileEntry& entry = progressive_tiles_[grid_idx];
                    if (proto::RfxDecodeProgressiveTileFirst(tile, y_bit_pos,
                                                             entry.state) ==
                        proto::Status::Ok) {
                        entry.used = true;
                        std::vector<uint8_t> out(
                            static_cast<size_t>(proto::kRfxTilePixels) * 4,
                            0);
                        proto::RfxProgressiveReconstruct(entry.state, quant_y,
                                                         quant_cb, quant_cr,
                                                         out.data());
                        const int dst_x =
                            static_cast<int>(tile.x_idx) * 64 - TargetOriginX(target);
                        const int dst_y =
                            static_cast<int>(tile.y_idx) * 64 - TargetOriginY(target);
                        target->Blit(out.data(), 64, 64, dst_x, dst_y);
                        MarkTargetRectDirty(target, dst_x, dst_y, 64, 64);
                        ++landed;
                    }
                    continue;
                }
                if (tile.type == proto::ProgressiveBlockType::kTileUpgrade) {
                    // A TILE_UPGRADE refines a retained tile.
                    if (tile.y_idx >= tiles_high || tile.x_idx >= tiles_wide) {
                        continue;
                    }
                    const size_t grid_idx =
                        static_cast<size_t>(tile.y_idx) * tiles_wide +
                        tile.x_idx;
                    ProgressiveTileEntry& entry = progressive_tiles_[grid_idx];
                    if (!entry.used) continue;
                    if (block.num_prog_quant == 0) continue;
                    if (tile.quality >= block.num_prog_quant) continue;
                    const size_t prog_off =
                        static_cast<size_t>(tile.quality) * 16;
                    if (block.prog_quant_data.size() < prog_off + 16) continue;
                    const uint8_t* prog =
                        block.prog_quant_data.data() + prog_off;
                    uint8_t y_bit_pos[10];
                    for (int b = 0; b < 10; ++b) {
                        const uint8_t byte = prog[1 + b / 2];
                        y_bit_pos[b] = (b % 2 == 0) ? (byte & 0x0F) : (byte >> 4);
                    }
                    const uint8_t* prev = entry.state.prog_bit_pos;
                    uint8_t curr[10];
                    for (int b = 0; b < 10; ++b) {
                        curr[b] = y_bit_pos[b];
                    }
                    // Only Y is refined here (the Cb/Cr streams are empty in this
                    // test); a failed component leaves the tile unchanged.
                    const proto::Status st_y =
                        proto::RfxProgressiveUpgradeComponent(
                            tile.y_srl_data.data(), tile.y_srl_data.size(),
                            tile.y_raw_data.data(), tile.y_raw_data.size(),
                            prev, curr, entry.state.y);
                    if (st_y != proto::Status::Ok) continue;
                    const proto::Status st_cb =
                        proto::RfxProgressiveUpgradeComponent(
                            tile.cb_srl_data.data(), tile.cb_srl_data.size(),
                            tile.cb_raw_data.data(), tile.cb_raw_data.size(),
                            prev, curr, entry.state.cb);
                    if (st_cb != proto::Status::Ok) continue;
                    const proto::Status st_cr =
                        proto::RfxProgressiveUpgradeComponent(
                            tile.cr_srl_data.data(), tile.cr_srl_data.size(),
                            tile.cr_raw_data.data(), tile.cr_raw_data.size(),
                            prev, curr, entry.state.cr);
                    if (st_cr != proto::Status::Ok) continue;
                    for (int b = 0; b < 10; ++b) {
                        entry.state.prog_bit_pos[b] = curr[b];
                    }
                    std::vector<uint8_t> out(
                        static_cast<size_t>(proto::kRfxTilePixels) * 4, 0);
                    proto::RfxProgressiveReconstruct(entry.state, quant_y,
                                                     quant_cb, quant_cr,
                                                     out.data());
                    const int dst_x =
                        static_cast<int>(tile.x_idx) * 64 - TargetOriginX(target);
                    const int dst_y =
                        static_cast<int>(tile.y_idx) * 64 - TargetOriginY(target);
                    target->Blit(out.data(), 64, 64, dst_x, dst_y);
                    MarkTargetRectDirty(target, dst_x, dst_y, 64, 64);
                    ++landed;
                    continue;
                }
            }
        }
        return landed;
    } else {
        // AVC420 / AVC444 / AVC444v2: decode the H.264 access unit through the
        // per-codecContextId decoder and blit the reconstructed frame at
        // (0,0). RDPGFX_WIRE_TO_SURFACE_PDU_2 carries no destRect, so the whole
        // decoded frame is painted at the surface origin.
        proto::H264Decoder& decoder =
            avc_decoders_[pdu.codec_context_id];
        proto::H264Frame frame;
        if (decoder.Decode(pdu.bitmap_data, pdu.bitmap_data_length,
                           frame) != proto::Status::Ok) {
            // The decoder handles I/IDR slices only; a P/B frame from a real
            // server fails here. Counting it is the only way the operator can
            // tell "the stream stopped" from "the decoder refused this frame".
            ++avc_decode_fail_count_;
            return 0;
        }
        target->Blit(frame.rgba.data(), static_cast<uint16_t>(frame.width),
                      static_cast<uint16_t>(frame.height), 0, 0);
        MarkTargetRectDirty(target, 0, 0,
                             static_cast<int>(frame.width),
                             static_cast<int>(frame.height));

        return 1;
    }
}

int GraphicsPipeline::ApplyRdpGfxSolidFill(
    const proto::RdpGfxSolidFill& pdu) {
    // [MS-RDPEGFX] 3.3.5.4: surfaceId names the surface the rectangles are
    // filled on; an unknown id (other than the primary 0) is not a valid PDU.
    ui::Surface* target = ResolveRdpGfxTargetSurface(pdu.surface_id);
    if (target == nullptr) return 0;
    int landed = 0;
    for (const auto& r : pdu.fill_rects) {
        const int x = static_cast<int>(r.left) - TargetOriginX(target);
        const int y = static_cast<int>(r.top) - TargetOriginY(target);
        const int w = static_cast<int>(r.right) - static_cast<int>(r.left);
        const int h = static_cast<int>(r.bottom) - static_cast<int>(r.top);
        if (w <= 0 || h <= 0) continue;
        target->FillRect(x, y, w, h, pdu.fill_pixel.r, pdu.fill_pixel.g,
                         pdu.fill_pixel.b, pdu.fill_pixel.xa);
        // Either the primary surface is what the output shows, or `target` is
        // the surface the current mapping displays. Painting an unrelated
        // offscreen surface changes no pixel on screen, so it must not force a
        // repaint; the two cases that do reach the screen must.
        if (target == &surface_ || output_mapping_.surface_id == pdu.surface_id) {
            MarkTargetRectDirty(target, x, y, w, h);
        }
        ++landed;
    }
    return landed;
}

ui::Surface* GraphicsPipeline::FindOffscreenSurface(uint16_t surface_id) {
    for (auto& entry : offscreen_surfaces_) {
        if (entry.first == surface_id) return &entry.second;
    }
    return nullptr;
}

ui::Surface* GraphicsPipeline::ResolveRdpGfxTargetSurface(uint16_t surface_id) {
    if (surface_id == 0) return &surface_;
    return FindOffscreenSurface(surface_id);
}

void GraphicsPipeline::ApplyRdpGfxCreateSurface(
    const proto::RdpGfxCreateSurface& pdu) {
    // A repeated surfaceId replaces the previous surface ([MS-RDPEGFX]
    // 2.2.2.9: the server MUST NOT reuse a live id, but a replaced one is
    // harmless to handle).
    //
    // A dimension pair past the pixel budget is rejected rather than stored as
    // the empty Surface ui::Surface would clamp it to: an empty surface accepts
    // every later WIRE_TO_SURFACE and reports success while painting nothing,
    // so the server would believe the frame landed. Leaving no surface behind
    // makes those writes fail like any other unknown id.
    if (static_cast<uint64_t>(pdu.width) * pdu.height > kMaxSurfacePixels) {
        // Replace-with-invalid drops the old surface too: keeping it would let
        // updates keep landing on a surface the server believes it recreated.
        for (size_t i = 0; i < offscreen_surfaces_.size(); ++i) {
            if (offscreen_surfaces_[i].first == pdu.surface_id) {
                offscreen_surfaces_.erase(
                    offscreen_surfaces_.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        // Every ADM element keyed by this id goes with the surface, exactly as
        // ApplyRdpGfxDeleteSurface does: a Surface to Window entry that outlived
        // its surface would hand the next CREATE under the same id the old
        // window geometry ([MS-RDPEGFX] 3.3.1.15).
        window_mappings_.erase(
            std::remove_if(window_mappings_.begin(), window_mappings_.end(),
                           [&pdu](const WindowMapping& m) {
                               return m.surface_id == pdu.surface_id;
                           }),
            window_mappings_.end());
        if (output_mapping_.surface_id == pdu.surface_id) {
            output_mapping_ = OutputMapping{};
            mark_all_dirty();
        }
        return;
    }
    if (ui::Surface* existing = FindOffscreenSurface(pdu.surface_id)) {
        *existing = ui::Surface(pdu.width, pdu.height);
        // The replacement starts blank, which is a visible change whenever this
        // id is what the output currently shows. Nothing else marks it: no
        // update PDU arrives, so an idle session would keep the pre-recreate
        // pixels on screen indefinitely.
        if (output_mapping_.surface_id == pdu.surface_id) mark_all_dirty();
        return;
    }
    offscreen_surfaces_.emplace_back(pdu.surface_id,
                                     ui::Surface(pdu.width, pdu.height));
}

void GraphicsPipeline::ApplyRdpGfxDeleteSurface(
    const proto::RdpGfxDeleteSurface& pdu) {
    for (size_t i = 0; i < offscreen_surfaces_.size(); ++i) {
        if (offscreen_surfaces_[i].first == pdu.surface_id) {
            offscreen_surfaces_.erase(offscreen_surfaces_.begin() +
                                      static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    // [MS-RDPEGFX] 3.3.1.8 / 3.3.1.15: the Surface to Output and Surface to
    // Window mappings are separate ADM elements keyed by surfaceId. Deleting
    // the surface must drop every entry that names it, otherwise the mapping
    // outlives its surface and the server's next CREATE under the same id
    // (the Windows Protocol Test Suite's reuse case) inherits the destroyed
    // surface's output origin and window geometry.
    window_mappings_.erase(
        std::remove_if(window_mappings_.begin(), window_mappings_.end(),
                       [&pdu](const WindowMapping& m) {
                           return m.surface_id == pdu.surface_id;
                       }),
        window_mappings_.end());
    if (output_mapping_.surface_id == pdu.surface_id) {
        // Falling back to the primary surface is the only sane target once the
        // mapped surface is gone; the id 0 entry is implicit, not a table row.
        output_mapping_ = OutputMapping{};
        // The visible placement just reverted to the primary surface; repaint
        // without waiting for an unrelated update (see
        // ApplyRdpGfxMapSurfaceToOutput).
        mark_all_dirty();
    }
}

int GraphicsPipeline::ApplyRdpGfxSurfaceToSurface(
    const proto::RdpGfxSurfaceToSurface& pdu) {
    ui::Surface* src = FindOffscreenSurface(pdu.surface_id_src);
    ui::Surface* dst = FindOffscreenSurface(pdu.surface_id_dest);
    if (src == nullptr || dst == nullptr) return 0;
    const int w = static_cast<int>(pdu.rect_src.right) -
                  static_cast<int>(pdu.rect_src.left);
    const int h = static_cast<int>(pdu.rect_src.bottom) -
                  static_cast<int>(pdu.rect_src.top);
    if (w <= 0 || h <= 0) return 0;
    // The scratch copy below indexes the source with rectSrc and a raw memcpy,
    // so a rectangle that leaves the surface would read past its buffer
    // ([MS-RDPEGFX] 3.3.5.5: rectSrc lies inside the source surface).
    if (pdu.rect_src.left < 0 || pdu.rect_src.top < 0 ||
        static_cast<int>(pdu.rect_src.right) > src->width() ||
        static_cast<int>(pdu.rect_src.bottom) > src->height()) {
        return 0;
    }
    // Copy the source rectangle into a scratch buffer, then blit it to every
    // destination point (the source and destination may be the same surface).
    std::vector<uint8_t> scratch(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const int sy = static_cast<int>(pdu.rect_src.top) + y;
        const int sx = static_cast<int>(pdu.rect_src.left);
        std::memcpy(scratch.data() + static_cast<size_t>(y) * w * 4,
                    src->data() + (static_cast<size_t>(sy) * src->width() + sx) * 4,
                    static_cast<size_t>(w) * 4);
    }
    int landed = 0;
    for (const auto& pt : pdu.dest_pts) {
        dst->Blit(scratch.data(), static_cast<uint16_t>(w),
                  static_cast<uint16_t>(h), pt.x, pt.y);
        MarkTargetRectDirty(dst, pt.x, pt.y, w, h);
        ++landed;
    }
    return landed;
}

GraphicsPipeline::CacheEntry* GraphicsPipeline::FindCacheEntry(
    uint16_t cache_slot) {
    for (auto& entry : bitmap_cache_) {
        if (entry.first == cache_slot) return &entry.second;
    }
    return nullptr;
}

int GraphicsPipeline::ApplyRdpGfxSurfaceToCache(
    const proto::RdpGfxSurfaceToCache& pdu) {
    ui::Surface* src = FindOffscreenSurface(pdu.surface_id);
    if (src == nullptr) return 0;
    const int w = static_cast<int>(pdu.rect_src.right) -
                  static_cast<int>(pdu.rect_src.left);
    const int h = static_cast<int>(pdu.rect_src.bottom) -
                  static_cast<int>(pdu.rect_src.top);
    if (w <= 0 || h <= 0) return 0;
    // See ApplyRdpGfxSurfaceToSurface: the row copy indexes the source with
    // rectSrc, so the rectangle must lie inside the surface ([MS-RDPEGFX]
    // 3.3.5.6).
    if (pdu.rect_src.left < 0 || pdu.rect_src.top < 0 ||
        static_cast<int>(pdu.rect_src.right) > src->width() ||
        static_cast<int>(pdu.rect_src.bottom) > src->height()) {
        return 0;
    }
    CacheEntry entry;
    entry.key = pdu.cache_key;
    entry.surface = ui::Surface(static_cast<uint16_t>(w),
                                static_cast<uint16_t>(h));
    for (int y = 0; y < h; ++y) {
        const int sy = static_cast<int>(pdu.rect_src.top) + y;
        const int sx = static_cast<int>(pdu.rect_src.left);
        std::memcpy(entry.surface.data() + static_cast<size_t>(y) * w * 4,
                    src->data() + (static_cast<size_t>(sy) * src->width() + sx) * 4,
                    static_cast<size_t>(w) * 4);
    }
    if (CacheEntry* existing = FindCacheEntry(pdu.cache_slot)) {
        *existing = std::move(entry);
        return 1;
    }
    bitmap_cache_.emplace_back(pdu.cache_slot, std::move(entry));
    return 1;
}

int GraphicsPipeline::ApplyRdpGfxCacheToSurface(
    const proto::RdpGfxCacheToSurface& pdu) {
    CacheEntry* entry = FindCacheEntry(pdu.cache_slot);
    if (entry == nullptr) return 0;
    ui::Surface* dst = FindOffscreenSurface(pdu.surface_id);
    if (dst == nullptr) return 0;
    int landed = 0;
    for (const auto& pt : pdu.dest_pts) {
        dst->Blit(entry->surface.data(), entry->surface.width(),
                  entry->surface.height(), pt.x, pt.y);
        MarkTargetRectDirty(dst, pt.x, pt.y, entry->surface.width(),
                             entry->surface.height());
        ++landed;
    }
    return landed;
}

void GraphicsPipeline::ApplyRdpGfxEvictCacheEntry(
    const proto::RdpGfxEvictCacheEntry& pdu) {
    for (size_t i = 0; i < bitmap_cache_.size(); ++i) {
        if (bitmap_cache_[i].first == pdu.cache_slot) {
            bitmap_cache_.erase(bitmap_cache_.begin() +
                                static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

bool GraphicsPipeline::ApplyRdpGfxMapSurfaceToOutput(
    const proto::RdpGfxMapSurfaceToOutput& pdu) {
    // A surfaceId of 0 maps the primary surface; any other id must exist.
    if (pdu.surface_id != 0 && FindOffscreenSurface(pdu.surface_id) == nullptr) {
        return false;
    }
    if (!detail::OutputOriginRepresentable(pdu.output_origin_x, pdu.output_origin_y)) {
        return false;
    }
    output_mapping_.surface_id = pdu.surface_id;
    output_mapping_.origin_x = pdu.output_origin_x;
    output_mapping_.origin_y = pdu.output_origin_y;
    // MAP_SURFACE_TO_OUTPUT has no target size: a later scaled mapping must
    // not leave a stale target behind.
    output_mapping_.target_width = 0;
    output_mapping_.target_height = 0;
    // The mapping decides what the next frame shows, so it changes pixels the
    // update stream never touched: without this the GUI (which repaints only
    // while dirty()) keeps the previous placement until some unrelated update
    // arrives, and on an idle session that never happens.
    mark_all_dirty();
    return true;
}

bool GraphicsPipeline::ApplyRdpGfxMapSurfaceToScaledOutput(
    const proto::RdpGfxMapSurfaceToScaledOutput& pdu) {
    if (pdu.surface_id != 0 && FindOffscreenSurface(pdu.surface_id) == nullptr) {
        return false;
    }
    // targetWidth/targetHeight describe a rectangle of the Graphics Output
    // Buffer and arrive unbounded from the server. RenderTo() feeds them to the
    // resampler, whose per-destination-pixel tables are sized from them, so a
    // value past the surface budget would ask for a multi-gigabyte allocation.
    //
    // Each axis is checked on its own: a zero axis makes the product zero no
    // matter how large the other one is, and the zero axis then falls back to
    // the surface size in every consumer, so the huge axis really does reach
    // the resampler as a destination width.
    if (pdu.target_width > kMaxSurfaceDimension ||
        pdu.target_height > kMaxSurfaceDimension) {
        return false;
    }
    if (static_cast<uint64_t>(pdu.target_width) *
            static_cast<uint64_t>(pdu.target_height) >
        kMaxSurfacePixels) {
        return false;
    }
    if (!detail::OutputOriginRepresentable(pdu.output_origin_x, pdu.output_origin_y)) {
        return false;
    }
    output_mapping_.surface_id = pdu.surface_id;
    output_mapping_.origin_x = pdu.output_origin_x;
    output_mapping_.origin_y = pdu.output_origin_y;
    output_mapping_.target_width = pdu.target_width;
    output_mapping_.target_height = pdu.target_height;
    // See ApplyRdpGfxMapSurfaceToOutput: the mapping is part of what the frame
    // shows, so a change has to repaint on its own.
    mark_all_dirty();
    return true;
}

bool GraphicsPipeline::ApplyRdpGfxMapSurfaceToWindow(
    const proto::RdpGfxMapSurfaceToWindow& pdu) {
    // [MS-RDPEGFX] 3.3.1.15: the surfaceId must identify a valid surface in
    // the Offscreen Surface ADM element (id 0 is the primary surface).
    if (pdu.surface_id != 0 && FindOffscreenSurface(pdu.surface_id) == nullptr) {
        return false;
    }
    // Re-mapping the same surfaceId replaces the previous entry.
    for (auto& m : window_mappings_) {
        if (m.surface_id == pdu.surface_id) {
            m.window_id = pdu.window_id;
            m.mapped_width = pdu.mapped_width;
            m.mapped_height = pdu.mapped_height;
            m.target_width = 0;
            m.target_height = 0;
            return true;
        }
    }
    WindowMapping m;
    m.surface_id = pdu.surface_id;
    m.window_id = pdu.window_id;
    m.mapped_width = pdu.mapped_width;
    m.mapped_height = pdu.mapped_height;
    m.target_width = 0;
    m.target_height = 0;
    window_mappings_.push_back(m);
    return true;
}

bool GraphicsPipeline::ApplyRdpGfxMapSurfaceToScaledWindow(
    const proto::RdpGfxMapSurfaceToScaledWindow& pdu) {
    if (pdu.surface_id != 0 && FindOffscreenSurface(pdu.surface_id) == nullptr) {
        return false;
    }
    for (auto& m : window_mappings_) {
        if (m.surface_id == pdu.surface_id) {
            m.window_id = pdu.window_id;
            m.mapped_width = pdu.mapped_width;
            m.mapped_height = pdu.mapped_height;
            m.target_width = pdu.target_width;
            m.target_height = pdu.target_height;
            return true;
        }
    }
    WindowMapping m;
    m.surface_id = pdu.surface_id;
    m.window_id = pdu.window_id;
    m.mapped_width = pdu.mapped_width;
    m.mapped_height = pdu.mapped_height;
    m.target_width = pdu.target_width;
    m.target_height = pdu.target_height;
    window_mappings_.push_back(m);
    return true;
}

bool GraphicsPipeline::ApplyRdpGfxDeleteEncodingContext(
    const proto::RdpGfxDeleteEncodingContext& pdu) {
    // [MS-RDPEGFX] 3.3.5.3: both the codec context and the surface must exist.
    if (pdu.surface_id != 0 && FindOffscreenSurface(pdu.surface_id) == nullptr) {
        return false;
    }
    DeletedEncodingContext d;
    d.surface_id = pdu.surface_id;
    d.codec_context_id = pdu.codec_context_id;
    deleted_encoding_contexts_.push_back(d);
    // Drop the H.264 decoder bound to this codec context ([MS-RDPEGFX]
    // 3.3.5.3 DELETE_ENCODING_CONTEXT).
    avc_decoders_.erase(pdu.codec_context_id);
    return true;
}

bool GraphicsPipeline::ApplyRdpGfxResetGraphics(
    const proto::RdpGfxResetGraphics& pdu) {
    // The size is uint32 on the wire but the surface is uint16; a size beyond
    // the representable range or the memory budget is rejected, keeping the
    // old surface (Resize() applies the same guard).
    if (pdu.width == 0 || pdu.height == 0) return false;
    if (pdu.width > 0xFFFF || pdu.height > 0xFFFF) return false;
    if (static_cast<uint64_t>(pdu.width) * pdu.height > kMaxSurfacePixels) {
        return false;
    }
    Resize(static_cast<uint16_t>(pdu.width),
           static_cast<uint16_t>(pdu.height));
    // Install the monitor layout. An empty layout restores the single-surface
    // path; a degenerate one is dropped by set_monitor_layout().
    set_monitor_layout(pdu.monitors);
    // [MS-RDPEGFX] 3.3.5.14: RESET_GRAPHICS resets the protocol to the initial
    // state, which includes the Surface to Window Mapping ADM element, the
    // Graphics Output Buffer mapping and the codec contexts. It also
    // implicitly destroys every offscreen surface ([MS-RDPEGFX] 3.3.1.6:
    // "The server MUST destroy all surfaces ... before sending
    // RDPGFX_RESET_GRAPHICS_PDU"); a client that kept them would accept
    // updates naming surfaces the server no longer knows about.
    window_mappings_.clear();
    output_mapping_ = OutputMapping{};
    deleted_encoding_contexts_.clear();
    offscreen_surfaces_.clear();
    // The Bitmap Cache ADM element is keyed by cacheSlot, which the server
    // re-uses after a reset; a stale entry would let a later
    // RDPGFX_CACHE_TO_SURFACE_PDU paint pixels the server never stored.
    bitmap_cache_.clear();
    // Drop all H.264 decoder instances bound to codec contexts
    // ([MS-RDPEGFX] 3.3.5.14 RESET_GRAPHICS).
    avc_decoders_.clear();
    // The initial protocol state also covers the ClearCodec sequence. 2.2.4.1
    // says the first message in a session MUST carry seqNumber 0 and each
    // subsequent one the previous value plus one, so after a reset the server
    // starts a fresh sequence: keeping our counter makes the new session's
    // first stream look out of order and every frame is rejected. The value is
    // kNoClearCodecMessage yet, not 0: that is the state a freshly constructed
    // pipeline is in, and it accepts any first seqNumber (graphics.h:487-492).
    // Resetting to 0 would quietly narrow that contract and reject a server
    // whose new sequence does not happen to start at zero.
    clearcodec_seq_ = kNoClearCodecSeq;
    // The Progressive Codec tile grid holds DecDwtQ state accumulated by the
    // previous session's TILE_FIRST/TILE_UPGRADE pairs ([MS-RDPEGFX]
    // 3.3.8.2). Initial protocol state means no tile has been sent yet, so a
    // TILE_UPGRADE after the reset must be rejected rather than refine a tile
    // the server never sent in this session. The cached grid dimensions are
    // cleared with the vector so the next TILE_FIRST re-sizes it.
    progressive_tiles_.clear();
    progressive_tiles_wide_ = 0;
    progressive_tiles_high_ = 0;
    // The ClearCodec caches are part of the same initial state. CLEARCODEC_
    // FLAG_CACHE_RESET resets only the cursors ([MS-RDPEGFX] 2.2.4.1), so
    // before this comment the storage entries were deliberately kept; but a
    // reset starts a new decode period, and an entry left used would answer a
    // later VBAR_CACHE_HIT / GLYPH_HIT that this session never stored
    // ([MS-RDPEGFX] 2.2.4.1: a hit implies the data "is already present" in
    // this session). Marking every entry unused is the observable equivalent of
    // an empty storage; the pixels themselves stay allocated.
    //
    // Scope note: [MS-RDPEGFX] 3.3.5.14 only requires resizing the Graphics
    // Output Buffer here, and IronRDP keeps its ClearCodec/progressive decoders
    // across a reset for that reason. This stricter reset is deliberate for our
    // own server (it sends RESET_GRAPHICS once per session, before any frame),
    // and it matches what a reconnect needs; a third-party server that keeps one
    // codec context across a mid-session reset would have to re-send the
    // sequence, which the kNoClearCodecSeq contract below still accepts.
    for (VBarEntry& e : vbar_storage_) e.used = false;
    for (VBarEntry& e : short_vbar_storage_) e.used = false;
    for (GlyphEntry& e : glyph_storage_) e.used = false;
    return true;
}

int GraphicsPipeline::ApplyRemoteFxStream(const uint8_t* data, size_t size,
                                          const proto::RdpGfxRect16& dest,
                                          ui::Surface* target) {
    if (target == nullptr) return 0;
    std::vector<proto::RfxBlock> blocks;
    if (proto::DecodeRfxMessages(data, size, blocks) != proto::Status::Ok) {
        return 0;
    }
    int landed = 0;
    for (const auto& block : blocks) {
        if (block.type != proto::RfxBlockType::kTileset) continue;
        if (block.tiles_data.empty()) continue;
        // The tile's quantIdxY/Cb/Cr index into the TILESET's quant table; a
        // tile may only reference an index the server actually sent.
        if (block.quant_data.size() <
            static_cast<size_t>(block.num_quant) * 5) {
            continue;
        }
        size_t at = 0;
        const uint8_t* tiles = block.tiles_data.data();
        const size_t tiles_size = block.tiles_data.size();
        while (at < tiles_size) {
            proto::RfxTile tile;
            if (proto::RfxParseTile(tiles + at, tiles_size - at, tile) !=
                proto::Status::Ok) {
                break;
            }
            // Each tile is 64x64; its position is relative to destRect's
            // top-left corner ([MS-RDPEGFX] 2.2.2.1).
            const int dst_x = dest.left - TargetOriginX(target) +
                              static_cast<int>(tile.x_idx) * 64;
            const int dst_y = dest.top - TargetOriginY(target) +
                              static_cast<int>(tile.y_idx) * 64;
            // quantIdxY/Cb/Cr index the TILESET quant table ([MS-RDPRFX]
            // 2.2.2.1.2). RfxParseQuantAt() answers an all-zero table for an
            // index the server never sent, and decoding with that fabricated
            // table still succeeds -- the tile would be painted with wrong
            // coefficients instead of being rejected. Drop the whole tile.
            if (tile.quant_idx_y >= block.num_quant ||
                tile.quant_idx_cb >= block.num_quant ||
                tile.quant_idx_cr >= block.num_quant) {
                break;
            }
            std::vector<uint8_t> out(static_cast<size_t>(proto::kRfxTilePixels) * 4,
                                     0);
            const proto::RfxQuant quant_y =
                proto::RfxParseQuantAt(block.quant_data.data(),
                                       block.quant_data.size(),
                                       tile.quant_idx_y);
            const proto::RfxQuant quant_cb =
                proto::RfxParseQuantAt(block.quant_data.data(),
                                       block.quant_data.size(),
                                       tile.quant_idx_cb);
            const proto::RfxQuant quant_cr =
                proto::RfxParseQuantAt(block.quant_data.data(),
                                       block.quant_data.size(),
                                       tile.quant_idx_cr);
            if (proto::RfxDecodeTile(tile, quant_y, quant_cb, quant_cr,
                                     out.data()) == proto::Status::Ok) {
                target->Blit(out.data(), 64, 64, dst_x, dst_y);
                MarkTargetRectDirty(target, dst_x, dst_y, 64, 64);
                ++landed;
            }
            // Advance past this tile: RfxParseTile does not report the consumed
            // size, so recompute it from the header.
            at += 19 + tile.y_data.size() + tile.cb_data.size() +
                  tile.cr_data.size();
        }
    }
    return landed;
}

ViewTransform GraphicsPipeline::view_transform(int view_w, int view_h) const {
    return ComputeViewTransform(surface_.width(), surface_.height(), view_w,
                                view_h, zoom_, fit_, pan_x_, pan_y_);
}

void GraphicsPipeline::RenderTo(ui::Surface& dst) const {
    RenderTo(dst, Rect{0, 0, dst.width(), dst.height()});
}

// First destination pixel whose sampled source pixel is >= `v`, for a
// `src_len` -> `dst_len` axis. This is the exact inverse of the centre-phase
// rule the resampler samples with (src/client/resample.cpp NearestIndex):
//
//     src(d) = ((2*d + 1) * S - 1) / (2*D)          [integer division]
//
// Solving src(d) >= v for the smallest integer d:
//
//     ((2*d + 1) * S - 1) / (2*D) >= v
//     (2*d + 1) * S - 1 >= v * 2*D
//     2*d + 1 >= ceil((v * 2*D + 1) / S)
//     d >= ceil((ceil((v * 2*D + 1) / S) - 1) / 2) = c / 2
//
// where c = ceil((v * 2*D + 1) / S). Using the approximation d ~ v*D/S
// instead is off by one on non-integer scales, which leaves the last row or
// column of a changed block unpainted on screen.
namespace detail {

// The source pixel the centre-phase rules read at destination index `d`.
// kNearest mirrors resample.cpp NearestIndex; kBilinear mirrors the tap index
// ResampleBilinear builds (make_tap), including its clamping.
int CentrePhaseSource(int d, int src_len, int dst_len, bool bilinear) {
    if (src_len <= 0 || dst_len <= 0 || d < 0) return 0;
    long long q;
    if (bilinear) {
        const long long n = (2LL * d + 1) * src_len - dst_len;
        const long long den = 2LL * dst_len;
        q = n / den;
        if (n - q * den < 0) --q;
    } else {
        q = ((2LL * d + 1) * src_len - 1) / (2LL * dst_len);
    }
    if (q < 0) q = 0;
    if (q > src_len - 1) q = src_len - 1;
    return static_cast<int>(q);
}

// First destination index whose source index is >= `v`, and the last whose
// source index is <= `v`. The source index is monotone in `d`, so both are
// binary searches; `src_len`/`dst_len` are positive.
int LowerBoundSource(int v, int src_len, int dst_len, bool bilinear) {
    int lo = 0;
    int hi = dst_len;  // exclusive
    while (lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        if (CentrePhaseSource(mid, src_len, dst_len, bilinear) < v) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

int FirstDestShowingSource(int v, int src_len, int dst_len) {
    if (v <= 0) return 0;
    if (v >= src_len) return dst_len;
    const long long t = static_cast<long long>(v) * 2LL * dst_len + 1;
    const long long c = (t + src_len - 1) / src_len;  // ceil(t / S)
    const long long d = c / 2;                        // ceil((c - 1) / 2)
    if (d > dst_len) return dst_len;
    return static_cast<int>(d);
}

void DestShowingSourceRange(int v, int src_len, int dst_len, AxisRule rule,
                            int* first, int* last) {
    if (first == nullptr || last == nullptr) return;
    if (src_len <= 0 || dst_len <= 0) {
        *first = 0;
        *last = -1;
        return;
    }
    if (v < 0) {
        *first = 0;
        *last = -1;
        return;
    }
    if (v >= src_len) {
        *first = dst_len;
        *last = dst_len - 1;
        return;
    }

    switch (rule) {
        case AxisRule::kIdentity:
            *first = v;
            *last = v;
            return;
        case AxisRule::kCoverage: {
            // resample.cpp BuildAxis, shrinking axis: destination d averages
            // the source box [floor(d*S/D), floor(((d+1)*S-1)/D)]. Pixel v is
            // covered by d when that box contains it:
            //   d >= ceil((v*D + 1)/S) - 1     (box end reaches v)
            //   d <= ceil((v+1)*D/S) - 1       (box start does not pass v)
            // Two adjacent destinations can share it on a non-integer scale.
            const long long lo_num = static_cast<long long>(v) * dst_len + 1;
            const long long lo_den = src_len;
            int f = static_cast<int>((lo_num + lo_den - 1) / lo_den) - 1;
            const long long hi_num =
                static_cast<long long>(v + 1) * dst_len;
            int l = static_cast<int>((hi_num + lo_den - 1) / lo_den) - 1;
            if (f < 0) f = 0;
            if (l < 0) l = -1;
            if (f > dst_len) f = dst_len;
            if (l >= dst_len) l = dst_len - 1;
            *first = f;
            *last = l;
            return;
        }
        case AxisRule::kNearest: {
            // Exactly the destinations that sample v: from the first one that
            // reaches v to the one before the first that passes it.
            const int f = LowerBoundSource(v, src_len, dst_len, false);
            const int after = LowerBoundSource(v + 1, src_len, dst_len, false);
            *first = f;
            *last = after - 1;
            return;
        }
        case AxisRule::kBilinear: {
            // The kernel reads v as its lower tap (i0 == v) and as the upper
            // tap of the destination whose i0 == v-1. Including every such
            // destination is conservative in the right direction: repainting
            // one pixel too many is invisible, missing one is the smear.
            const int f = LowerBoundSource(v - 1, src_len, dst_len, true);
            const int after = LowerBoundSource(v + 1, src_len, dst_len, true);
            *first = f;
            *last = after - 1;
            return;
        }
    }
}
}  // namespace detail

void GraphicsPipeline::RenderTo(ui::Surface& dst, const Rect& dirty,
                                Rect* present_out) const {
    // Every exit that paints nothing must say so. A caller starts from the
    // source-space rectangle it passed in; leaving present_out untouched makes
    // it present that rectangle as a destination one, i.e. upload a region this
    // call never touched. The "cx0 >= cx1" exit below already did this.
    if (dst.width() == 0 || dst.height() == 0) {
        if (present_out != nullptr) *present_out = Rect{};
        return;
    }
    const ViewTransform vt = view_transform(dst.width(), dst.height());
    if (vt.width <= 0 || vt.height <= 0) {
        dst.Fill(0, 0, 0, 255);
        if (present_out != nullptr) *present_out = Rect{};
        return;
    }
    // `dirty` is in REMOTE-DESKTOP (source) coordinates, because that is the
    // space the protocol reports updates in (destLeft/destTop/width/height).
    // The surface and the window are in DESTINATION coordinates. At 1:1 the
    // two spaces coincide, which is why treating them as one worked until the
    // view started scaling by default -- and then it repainted a destination
    // rectangle taken from source coordinates, leaving the changed area stale
    // and painting an unrelated block: torn, misplaced fragments.
    //
    // The mapping must follow the sampler the transform actually uses on each
    // axis (detail::DestShowingSourceRange): an area-average shrink covers a
    // BOX of source pixels per destination pixel, so one changed source column
    // can reach two destination columns; a bilinear enlargement reads a pair.
    // The old code used the growing-axis centre-phase rule for both, which
    // mapped a one-pixel change to an empty interval (cx0 == cx1 -> early
    // return -> the change was never uploaded: the drag smear).
    const Resample kResample = ChooseResample(vt, surface_.width(),
                                             surface_.height());
    const bool shrinking_x = vt.width < surface_.width();
    const bool shrinking_y = vt.height < surface_.height();
    // kArea is chosen whenever either axis shrinks, and it averages on BOTH
    // axes: a non-shrinking axis then uses its single-tap index, an enlarging
    // one is handled by the same average path (BuildAxis grows with one tap).
    const detail::AxisRule rule_x =
        kResample == Resample::kExact
            ? detail::AxisRule::kIdentity
            : (kResample == Resample::kArea && shrinking_x)
                  ? detail::AxisRule::kCoverage
                  : (kResample == Resample::kBilinear
                         ? detail::AxisRule::kBilinear
                         : detail::AxisRule::kNearest);
    const detail::AxisRule rule_y =
        kResample == Resample::kExact
            ? detail::AxisRule::kIdentity
            : (kResample == Resample::kArea && shrinking_y)
                  ? detail::AxisRule::kCoverage
                  : (kResample == Resample::kBilinear
                         ? detail::AxisRule::kBilinear
                         : detail::AxisRule::kNearest);
    int dx0 = 0, dx1 = -1, dy0 = 0, dy1 = -1;
    detail::DestShowingSourceRange(dirty.left, surface_.width(), vt.width,
                                   rule_x, &dx0, &dx1);
    detail::DestShowingSourceRange(dirty.top, surface_.height(), vt.height,
                                   rule_y, &dy0, &dy1);
    int ex0 = 0, ex1 = -1, ey0 = 0, ey1 = -1;
    detail::DestShowingSourceRange(std::max(dirty.right - 1, dirty.left),
                                   surface_.width(), vt.width, rule_x, &ex0,
                                   &ex1);
    detail::DestShowingSourceRange(std::max(dirty.bottom - 1, dirty.top),
                                   surface_.height(), vt.height, rule_y, &ey0,
                                   &ey1);
    const int cx0 = vt.x + dx0;
    const int cy0 = vt.y + dy0;
    const int cx1 = vt.x + ex1 + 1;
    const int cy1 = vt.y + ey1 + 1;
    if (cx0 >= cx1 || cy0 >= cy1) {
        // Nothing landed on screen. The caller must still be told so: leaving
        // `present_out` untouched made it present the SOURCE rectangle it had
        // passed in, i.e. a destination rectangle nothing had painted.
        if (present_out != nullptr) *present_out = Rect{};
        return;
    }

    // Image destination rectangle inside the viewport. Bars are the viewport
    // minus this rectangle.
    const int ix0 = std::max(0, vt.x);
    const int iy0 = std::max(0, vt.y);
    const int ix1 = std::min<int>(dst.width(), vt.x + vt.width);
    const int iy1 = std::min<int>(dst.height(), vt.y + vt.height);

    // Clear the bars outside the scaled image. The four bars lie outside the
    // image rectangle by construction -- a left bar is [0,ix0) x full height,
    // a top bar is the centred column band above the image -- so intersecting
    // each one with the image destination rectangle (as the old helper did)
    // always yielded an empty rectangle and cleared nothing. A bar only
    // changes when the view geometry changes, and a change of geometry is a
    // full-source repaint, so it is correct to clear them all whenever a frame
    // is drawn at all.
    //
    // A full-source frame paints every bar and the image; a partial frame
    // repaints the mapped dirty rectangle only and leaves the bars (which do
    // not change for an update) alone.
    const bool full_source_frame =
        dirty.left <= 0 && dirty.top <= 0 && dirty.right >= surface_.width() &&
        dirty.bottom >= surface_.height();
    if (full_source_frame) {
        if (ix0 > 0) dst.FillRect(0, 0, ix0, dst.height(), 0, 0, 0, 255);
        if (ix1 < dst.width()) {
            dst.FillRect(ix1, 0, dst.width() - ix1, dst.height(), 0, 0, 0, 255);
        }
        if (iy0 > 0) dst.FillRect(ix0, 0, ix1 - ix0, iy0, 0, 0, 0, 255);
        if (iy1 < dst.height()) {
            dst.FillRect(ix0, iy1, ix1 - ix0, dst.height() - iy1, 0, 0, 0, 255);
        }
    }
    // R14: resample the destination rows of the dirty band in parallel. Each
    // band owns a disjoint destination-row range, so no two threads write the
    // same pixel; the resampler's scratch buffers are thread_local (see
    // resample.cpp), so the per-band output is bit-identical to one call.
    // A small dirty rectangle stays single-threaded: waking threads for a
    // caret-sized repaint costs more than the resample.
    const long long dirty_pixels =
        static_cast<long long>(cx1 - cx0) * static_cast<long long>(cy1 - cy0);
    constexpr long long kParallelMinPixels = 128 * 128;
    unsigned bands = render_band_count_for_test_;
    if (bands == 0) {
        const unsigned hw = std::thread::hardware_concurrency();
        bands = hw < 4u ? 4u : (hw > 16u ? 16u : hw);
    }
    if (dirty_pixels < kParallelMinPixels) bands = 1;
    // batch965: a band must own enough rows to pay for its own thread. Clamping
    // the count to the row count alone let a wide, short repaint (a toolbar
    // strip, a horizontal scroll band) launch one thread per ROW -- 40 threads
    // doing 40 rows each measured about 1.7x SLOWER than the serial path
    // (0.83 ms serial vs 1.51 ms automatic on a 1920x40 strip), because thread
    // creation dominated the resample. Require a minimum rows-per-band so the
    // hand-off cost is amortised; below that the serial path wins.
    constexpr int kMinRowsPerBand = 16;
    const int band_rows = cy1 - cy0;
    if (bands > 1) {
        const unsigned max_bands =
            static_cast<unsigned>(band_rows / kMinRowsPerBand);
        if (max_bands <= 1) {
            bands = 1;
        } else if (bands > max_bands) {
            bands = max_bands;
        }
    }
    if (bands <= 1) {
        ScaleSurfaceClipped(surface_, dst, vt, cx0, cy0, cx1, cy1);
    } else {
        std::vector<std::thread> workers;
        workers.reserve(bands);
        const int rows = cy1 - cy0;
        for (unsigned b = 0; b < bands; ++b) {
            const int y0 = cy0 + rows * static_cast<int>(b) / static_cast<int>(bands);
            const int y1 = cy0 + rows * static_cast<int>(b + 1) /
                                    static_cast<int>(bands);
            workers.emplace_back([&, y0, y1] {
                ScaleSurfaceClipped(surface_, dst, vt, cx0, y0, cx1, y1);
            });
        }
        for (std::thread& t : workers) t.join();
    }
    // [MS-RDPEGFX] 3.3.1.8 / 2.2.2.15: when the server mapped an offscreen
    // surface onto the Graphics Output Buffer, that surface -- not the primary
    // -- is what the output shows, placed at the mapping's origin. Rendering
    // only `surface_` made every byte written to an offscreen surface invisible.
    if (output_mapping_.surface_id != 0) {
        const ui::Surface* mapped = nullptr;
        for (const auto& entry : offscreen_surfaces_) {
            if (entry.first == output_mapping_.surface_id) {
                mapped = &entry.second;
                break;
            }
        }
        if (mapped != nullptr) {
            // The mapping is expressed in Graphics Output Buffer coordinates,
            // which are the view's SOURCE coordinates, so it has to travel
            // through the same per-axis view ratios as the primary surface.
            // Skipping the composite whenever the view scaled made a mapped
            // surface vanish at any zoom other than 1:1.
            const int target_w = output_mapping_.target_width != 0
                                     ? static_cast<int>(output_mapping_.target_width)
                                     : static_cast<int>(mapped->width());
            const int target_h = output_mapping_.target_height != 0
                                     ? static_cast<int>(output_mapping_.target_height)
                                     : static_cast<int>(mapped->height());
            if (target_w > 0 && target_h > 0) {
                ViewTransform mv;
                mv.x = vt.x +
                       static_cast<int>(std::lround(
                           output_mapping_.origin_x * vt.scale_x));
                mv.y = vt.y +
                       static_cast<int>(std::lround(
                           output_mapping_.origin_y * vt.scale_y));
                mv.width = static_cast<int>(std::lround(target_w * vt.scale_x));
                mv.height = static_cast<int>(std::lround(target_h * vt.scale_y));
                if (mv.width < 1) mv.width = 1;
                if (mv.height < 1) mv.height = 1;
                // `scale` is the uniform factor only when fit is false; in fit it
                // is the smaller axis ratio and does not describe mv either.
                mv.scale = vt.scale;
                mv.scale_x = static_cast<double>(mv.width) / mapped->width();
                mv.scale_y = static_cast<double>(mv.height) / mapped->height();
                ScaleSurfaceClipped(*mapped, dst, mv, cx0, cy0, cx1, cy1);
            }
        }
    }
    // The pointer is an overlay: it must be redrawn whenever any part of
    // the frame is, because it sits on top of whatever was just painted.
    // Clipped to the rectangle this call actually presents: RenderTo reports
    // that rectangle as present_out, and a cursor pixel outside it is never
    // uploaded (a missing arrow) or lands on a front-buffer area the caller
    // was told is untouched. On a full-source frame the bars are painted too,
    // so the presentation -- and the cursor's room -- is the whole viewport.
    const Rect painted{cx0, cy0, cx1, cy1};
    const Rect presented = full_source_frame
                               ? Rect{0, 0, dst.width(), dst.height()}
                               : painted;
    DrawCursor(dst, vt, presented);
    // Report the destination rectangle actually painted so the front-end can
    // present exactly that -- the source dirty rect mapped through the view
    // transform, not the raw source rect. Off by the view scale, the latter
    // left the trailing edge stale under zoom/fit. A full-source frame also
    // cleared the letterbox bars, so the presented rectangle is the whole
    // viewport: presenting only the image mapping left stale bar pixels on
    // screen after a resize (A-2).
    if (present_out != nullptr) {
        *present_out = presented;
    }
}

void GraphicsPipeline::ResetPointerState() noexcept {
    cached_pointer_ = CachedPointer{};
    pointer_cache_.clear();
    cursor_style_ = kNone;
    has_pointer_ = false;
    pointer_x_ = 0;
    pointer_y_ = 0;
}

void GraphicsPipeline::ResetOrderState() {
    order_engine_.Reset();
}

void GraphicsPipeline::ResetRdpGfxSessionState() {
    // The same reset RESET_GRAPHICS performs ([MS-RDPEGFX] 3.3.5.14): the
    // protocol returns to its initial state, which is what a reconnect needs.
    // Kept separate from ApplyRdpGfxResetGraphics because that function also
    // installs the announced geometry; a reconnect has no RESET_GRAPHICS to
    // install and must not invent one (the surface keeps its size).
    window_mappings_.clear();
    output_mapping_ = OutputMapping{};
    deleted_encoding_contexts_.clear();
    offscreen_surfaces_.clear();
    // The Bitmap Cache ADM element is keyed by cacheSlot, which the server
    // re-uses in the new session; a stale entry would let a later
    // RDPGFX_CACHE_TO_SURFACE_PDU paint pixels the server never stored.
    bitmap_cache_.clear();
    avc_decoders_.clear();
    // The ClearCodec sequence counter: [MS-RDPEGFX] 2.2.4.1 makes it follow the
    // session's own stream, so the value a freshly constructed pipeline holds is
    // the right one -- resetting it to 0 would narrow the contract and reject a
    // server whose new sequence does not happen to start at zero (graphics.h).
    clearcodec_seq_ = kNoClearCodecSeq;
    progressive_tiles_.clear();
    progressive_tiles_wide_ = 0;
    progressive_tiles_high_ = 0;
    // The ClearCodec caches are channel-session state too: a VBAR_CACHE_HIT /
    // GLYPH_HIT implies the entry was stored in THIS session ([MS-RDPEGFX]
    // 2.2.4.1). A reconnect rebuilds the RDPGFX channel, so an entry left "used"
    // would let the new session replay the old one's pixels. Only the used flags
    // are cleared -- the cursors keep their value, because every hit now fails on
    // the unused entry regardless of where the cursor points, and
    // CLEARCODEC_FLAG_CACHE_RESET still resets them explicitly.
    for (VBarEntry& e : vbar_storage_) e.used = false;
    for (VBarEntry& e : short_vbar_storage_) e.used = false;
    for (GlyphEntry& e : glyph_storage_) e.used = false;
}

bool GraphicsPipeline::SavePersistentBitmapCache(const std::string& dir) {
    if (dir.empty()) return false;
    // SavePersistentTiles() serialises every Revision 2 cache cell into one
    // RDP8bmp blob; the loader (session_setup.cpp) scans Cache*.bin and reads
    // the records, so a single merged file is sufficient. Naming it Cache0000.bin
    // keeps the per-cell convention and makes the on-disk set discoverable.
    std::vector<uint8_t> blob = order_engine_.SavePersistentTiles();
    if (blob.empty()) return true;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string path =
        (std::filesystem::path(dir) / "Cache0000.bin").string();
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") != 0 || f == nullptr) return false;
    const size_t wrote = std::fwrite(blob.data(), 1, blob.size(), f);
    std::fclose(f);
    return wrote == blob.size();
}

bool GraphicsPipeline::DecodeColorPointerUpdate(
    const std::vector<uint8_t>& data, CachedPointer& out,
    bool has_xor_bpp) {
    // TS_COLORPOINTERATTRIBUTE ([MS-RDPBCGR] 2.2.9.1.1.4.4):
    //   cacheIndex(2) + hotSpot(4) + width(2) + height(2) +
    //   lengthAndMask(2) + lengthXorMask(2) + xorMaskData + andMaskData
    // TS_POINTERATTRIBUTE (2.2.9.1.1.4.5) prepends xorBpp(2) and the same body.
    //
    // batch463: the field offsets below were written for the xorBpp-prefixed
    // form only, so a colour pointer's width/height/lengths/hotSpot were read
    // two bytes early. `base` separates the optional prefix from the body so
    // both forms share one layout (docs/spec/share-data.md 3.9.7).
    size_t base = 0;
    size_t pos = 0;  // advanced past the fixed header once the layout is known
    uint16_t xor_bpp = 24;
    if (has_xor_bpp) {
        if (data.size() < 2) return false;
        xor_bpp = static_cast<uint16_t>(data[0] | (data[1] << 8));
        base = 2;
    }
    // Only 16, 24 and 32 bpp XOR data are supported by this decoder; other depths
    // (1/4/8 bpp) need a palette the pipeline does not carry and are dropped
    // rather than mis-rendered. 32 bpp is the BGRA form Windows servers send
    // (the real-machine sample carries xorBpp=0x0020 with a 164-byte padded row
    // for a 41px cursor); 16bpp RGB565 covers low-color sessions.
    if (xor_bpp != 16 && xor_bpp != 24 && xor_bpp != 32) return false;
    const size_t bytes_per_pixel = xor_bpp == 32 ? 4 : (xor_bpp == 24 ? 3 : 2);
    if (base + 12 > data.size()) return false;
    // Offsets relative to the start of TS_COLORPOINTERATTRIBUTE:
    // cacheIndex(base+0) hotSpot(base+2..5) width(base+6) height(base+8)
    // lengthAndMask(base+10) lengthXorMask(base+12); masks follow at base+14.
    const size_t p = base + 2;  // first field after the optional xorBpp AND cacheIndex
    const uint16_t width =
        static_cast<uint16_t>(data[p + 4] | (data[p + 5] << 8));
    const uint16_t height =
        static_cast<uint16_t>(data[p + 6] | (data[p + 7] << 8));
    const uint16_t and_mask_len =
        static_cast<uint16_t>(data[p + 8] | (data[p + 9] << 8));
    const uint16_t xor_mask_len =
        static_cast<uint16_t>(data[p + 10] | (data[p + 11] << 8));
    const int hot_x = static_cast<int16_t>(data[p] | (data[p + 1] << 8));
    const int hot_y = static_cast<int16_t>(data[p + 2] | (data[p + 3] << 8));
    pos = p + 12;
    if (width == 0 || height == 0) return false;
    // batch464: FreeRDP enforces the per-mask stride exactly (s_update_read_pointer_color:
    // scanlineSize = align2((7 + xorBpp*width)/8); scanlineSize * height MUST equal the
    // declared length). Without this a peer could declare a length that fits the PDU but
    // does not match its own width/height, and the decoder would stride through the masks
    // with the wrong row size -- reading pixels from the wrong offsets.
    const size_t xor_stride =
        (((static_cast<size_t>(xor_bpp) * width + 7) / 8) + 1) &
        ~static_cast<size_t>(1);
    const size_t and_stride = ((((width + 7) / 8) + 1) & ~static_cast<size_t>(1));
    const size_t need_xor = xor_stride * height;
    const size_t need_and = and_stride * height;
    // A zero-length AND mask is legal (FreeRDP tolerates it; the AND mask then
    // gates nothing). A zero-length XOR mask is not: the pixel loop below would
    // index past the PDU buffer (batch477, same fix as the large-pointer path).
    if ((xor_mask_len != 0 && static_cast<size_t>(xor_mask_len) != need_xor) ||
        (and_mask_len != 0 && static_cast<size_t>(and_mask_len) != need_and)) {
        return false;
    }
    if (xor_mask_len == 0) return false;
    if (pos + and_mask_len + xor_mask_len > data.size()) return false;
    // The masks are bottom-up on the wire; the output RGBA is top-down.
    // share-data.md 3.9.7: xorMaskData comes FIRST at offset 14, then
    // andMaskData. The old code read the AND mask from the start of the region
    // and placed XOR after it, i.e. swapped -- a real server's cursor was drawn
    // with inverted transparency (batch463).
    out.rgba.assign(static_cast<size_t>(width) * height * 4, 0);
    out.invert.assign((static_cast<size_t>(width) * height + 7) / 8, 0);
    for (uint16_t y = 0; y < height; ++y) {
        const size_t src_row =
            (static_cast<size_t>(height) - 1 - y) * and_stride;
        const size_t src_xor =
            (static_cast<size_t>(height) - 1 - y) *
            ((width * bytes_per_pixel + 1) & ~static_cast<size_t>(1));
        for (uint16_t x = 0; x < width; ++x) {
            const size_t bit = src_row + x / 8;
            // A zero-length AND mask means "no transparency gating": FreeRDP leaves the
            // buffer empty and the draw treats every pixel as opaque. Reading it would
            // consume the XOR region's first bytes as mask bits.
            const bool and_bit =
                and_mask_len != 0 &&
                (data[pos + xor_mask_len + bit] & (0x80 >> (x % 8))) != 0;
            const size_t xor_off =
                pos + src_xor + static_cast<size_t>(x) * bytes_per_pixel;
            uint8_t r;
            uint8_t g;
            uint8_t b;
            uint8_t a;
            if (bytes_per_pixel == 4) {
                // 32bpp BGRA. FreeRDP treats this as BGRX32 for pointer data
                // (issue #4474: 'not using PIXEL_FORMAT_BGRX32 for 32bpp ...
                // may cause problems with the xorPixel checks later for
                // transparent or inverted pixels'), i.e. the wire alpha byte is
                // ignored and transparency comes from the AND mask alone. The
                // previous code honoured the wire alpha, so a server that sends
                // alpha=0 in the XOR data (which xrdp does) rendered the whole
                // cursor invisible ([MS-RDPBCGR] T.128 8.14.3; ironrdp
                // decode_pointer compares against [0,0,0,0xff]).
                b = data[xor_off + 0];
                g = data[xor_off + 1];
                r = data[xor_off + 2];
                if (and_bit && r == 0 && g == 0 && b == 0) {
                    a = 0;
                } else {
                    a = 255;
                }
            } else if (bytes_per_pixel == 2) {
                // 16bpp RGB565 (MS-RDPBCGR 2.2.9.1.1.4.5 allows 1/4/8/16/24/32;
                // ironrdp's SUPPORTED_COLOR_BPP is [1,4,8,16,24,32]).
                const uint16_t v = static_cast<uint16_t>(data[xor_off] |
                                                         (data[xor_off + 1] << 8));
                r = proto::Scale5(static_cast<uint8_t>((v >> 11) & 0x1F));
                g = proto::Scale6(static_cast<uint8_t>((v >> 5) & 0x3F));
                b = proto::Scale5(static_cast<uint8_t>(v & 0x1F));
                // batch467: the AND bit is a transparency/inversion flag, not an
                // opacity flag ([MS-RDPBCGR] T.128 8.14.3; ironrdp pointer.rs):
                //   and_bit == 0 -> opaque pixel from the XOR mask
                //   and_bit == 1 && black -> transparent
                //   and_bit == 1 && white -> inverted
                //   and_bit == 1 && other colour -> keep the XOR colour
                // The old code had `and_bit ? 0 : 255`, i.e. exactly inverted:
                // every AND-masked pixel was dropped and every unmasked one kept,
                // so a colour cursor's shape appeared as its own inverse.
                if (and_bit && r == 0 && g == 0 && b == 0) {
                    a = 0;
                } else {
                    a = 255;
                }
            } else {
                r = data[xor_off + 2];
                g = data[xor_off + 1];
                b = data[xor_off + 0];
                // batch467: see the 16bpp branch above for the AND-bit semantics.
                if (and_bit && r == 0 && g == 0 && b == 0) {
                    a = 0;
                } else {
                    a = 255;
                }
            }
            const size_t i = (static_cast<size_t>(y) * width + x) * 4;
            out.rgba[i + 0] = r;
            out.rgba[i + 1] = g;
            out.rgba[i + 2] = b;
            out.rgba[i + 3] = a;
            // batch468: and_bit == 1 && white XOR pixel -> the pixel is inverted
            // at draw time ([MS-RDPBCGR] T.128 8.14.3). Recorded as a per-pixel
            // flag because inversion needs the destination colour.
            if (and_bit && r == 255 && g == 255 && b == 255 && a != 0) {
                const size_t px = static_cast<size_t>(y) * width + x;
                out.invert[px / 8] |= static_cast<uint8_t>(0x80 >> (px % 8));
            }
        }
    }
    out.width = width;
    out.height = height;
    out.hot_x = hot_x;
    out.hot_y = hot_y;
    out.valid_shape = true;
    return true;
}

bool GraphicsPipeline::DecodeLargePointerUpdate(
    const std::vector<uint8_t>& data, CachedPointer& out) {
    // TS_LARGEPOINTERATTRIBUTE ([MS-RDPBCGR] 2.2.9.1.2.1.11):
    //   xorBpp(2) + cacheIndex(2) + hotSpot(4) + width(2) + height(2) +
    //   lengthAndMask(4) + lengthXorMask(4) + masks.
    if (data.size() < 20) return false;
    const uint16_t xor_bpp = static_cast<uint16_t>(data[0] | (data[1] << 8));
    // batch463: accept the 32bpp BGRA form as well; the colour-pointer decoder
    // supports both and the same server sends both. batch465 adds 16bpp RGB555/565,
    // which Windows servers send on low-color sessions.
    if (xor_bpp != 16 && xor_bpp != 24 && xor_bpp != 32) return false;
    const size_t bytes_per_pixel = xor_bpp == 32 ? 4 : (xor_bpp == 24 ? 3 : 2);
    const uint16_t width =
        static_cast<uint16_t>(data[8] | (data[9] << 8));
    const uint16_t height =
        static_cast<uint16_t>(data[10] | (data[11] << 8));
    const uint32_t and_mask_len = static_cast<uint32_t>(
        data[12] | (data[13] << 8) | (data[14] << 16) | (data[15] << 24));
    const uint32_t xor_mask_len = static_cast<uint32_t>(
        data[16] | (data[17] << 8) | (data[18] << 16) | (data[19] << 24));
    const int hot_x = static_cast<int16_t>(data[4] | (data[5] << 8));
    const int hot_y = static_cast<int16_t>(data[6] | (data[7] << 8));
    size_t pos = 20;
    if (width == 0 || height == 0) return false;
    // batch476: [MS-RDPBCGR] 2.2.9.1.2.1.11 caps a large pointer at 384 x 384
    // (docs/spec/share-data.md 3.9.11). The mask lengths are u32 here, so
    // without this bound a malformed PDU can declare a huge width/height with
    // a small payload and still pass the length check below -- then
    // `out.rgba.assign(width * height * 4)` allocates up to ~2.4 GiB from a few
    // hundred bytes of input.
    if (width > 384 || height > 384) return false;
    // batch476: a zero-length XOR mask leaves nothing to read for the pixels,
    // but the loop below still indexes `data[pos + src_xor + x * bpp]`. FreeRDP
    // only allocates xorMaskData when lengthXorMask > 0 and would hand a null
    // buffer to its decoder; reading past the PDU end here is a memory-safety
    // bug, so reject instead.
    if (xor_mask_len == 0) return false;
    // batch464: same per-mask stride consistency check as the colour-pointer decoder
    // (FreeRDP s_update_read_pointer_large). A declared length that fits the PDU but
    // contradicts width/height would stride through the masks incorrectly.
    const size_t xor_stride =
        (((static_cast<size_t>(xor_bpp) * width + 7) / 8) + 1) &
        ~static_cast<size_t>(1);
    const size_t and_stride = ((((width + 7) / 8) + 1) & ~static_cast<size_t>(1));
    const size_t need_xor = xor_stride * height;
    const size_t need_and = and_stride * height;
    if ((xor_mask_len != 0 && static_cast<size_t>(xor_mask_len) != need_xor) ||
        (and_mask_len != 0 && static_cast<size_t>(and_mask_len) != need_and)) {
        return false;
    }
    // batch477: same zero-length XOR mask guard as the colour-pointer path.
    if (xor_mask_len == 0) return false;
    if (pos + and_mask_len + xor_mask_len > data.size()) return false;
    out.rgba.assign(static_cast<size_t>(width) * height * 4, 0);
    out.invert.assign((static_cast<size_t>(width) * height + 7) / 8, 0);
    for (uint16_t y = 0; y < height; ++y) {
        const size_t src_row =
            (static_cast<size_t>(height) - 1 - y) * and_stride;
        const size_t src_xor =
            (static_cast<size_t>(height) - 1 - y) *
            ((width * bytes_per_pixel + 1) & ~static_cast<size_t>(1));
        for (uint16_t x = 0; x < width; ++x) {
            const size_t bit = src_row + x / 8;
            // share-data.md 3.9.11: xorMaskData precedes andMaskData.
            const bool and_bit =
                and_mask_len != 0 &&
                (data[pos + xor_mask_len + bit] & (0x80 >> (x % 8))) != 0;
            const size_t xor_off =
                pos + src_xor + static_cast<size_t>(x) * bytes_per_pixel;
            uint8_t r;
            uint8_t g;
            uint8_t b;
            uint8_t a;
            if (bytes_per_pixel == 4) {
                // 32bpp BGRA, same BGRX32 treatment as the colour-pointer path:
                // the wire alpha byte is ignored and the AND mask gates.
                b = data[xor_off + 0];
                g = data[xor_off + 1];
                r = data[xor_off + 2];
                if (and_bit && r == 0 && g == 0 && b == 0) {
                    a = 0;
                } else {
                    a = 255;
                }
            } else if (bytes_per_pixel == 2) {
                // 16bpp RGB565, same shared conversion as the colour-pointer path.
                const uint16_t v = static_cast<uint16_t>(data[xor_off] |
                                                         (data[xor_off + 1] << 8));
                r = proto::Scale5(static_cast<uint8_t>((v >> 11) & 0x1F));
                g = proto::Scale6(static_cast<uint8_t>((v >> 5) & 0x3F));
                b = proto::Scale5(static_cast<uint8_t>(v & 0x1F));
                // batch467: the AND bit is a transparency/inversion flag, not an
                // opacity flag ([MS-RDPBCGR] T.128 8.14.3; ironrdp pointer.rs):
                //   and_bit == 0 -> opaque pixel from the XOR mask
                //   and_bit == 1 && black -> transparent
                //   and_bit == 1 && white -> inverted
                //   and_bit == 1 && other colour -> keep the XOR colour
                // The old code had `and_bit ? 0 : 255`, i.e. exactly inverted:
                // every AND-masked pixel was dropped and every unmasked one kept,
                // so a colour cursor's shape appeared as its own inverse.
                if (and_bit && r == 0 && g == 0 && b == 0) {
                    a = 0;
                } else {
                    a = 255;
                }
            } else {
                r = data[xor_off + 2];
                g = data[xor_off + 1];
                b = data[xor_off + 0];
                // batch467: same AND-bit semantics as the colour-pointer path.
                if (and_bit && r == 0 && g == 0 && b == 0) {
                    a = 0;
                } else {
                    a = 255;
                }
            }
            const size_t i = (static_cast<size_t>(y) * width + x) * 4;
            out.rgba[i + 0] = r;
            out.rgba[i + 1] = g;
            out.rgba[i + 2] = b;
            out.rgba[i + 3] = a;
            // batch468: same inversion flag as the colour-pointer path.
            if (and_bit && r == 255 && g == 255 && b == 255 && a != 0) {
                const size_t px = static_cast<size_t>(y) * width + x;
                out.invert[px / 8] |= static_cast<uint8_t>(0x80 >> (px % 8));
            }
        }
    }
    out.width = width;
    out.height = height;
    out.hot_x = hot_x;
    out.hot_y = hot_y;
    out.valid_shape = true;
    return true;
}

void GraphicsPipeline::DrawCursor(ui::Surface& dst,
                                  const ViewTransform& vt,
                                  const Rect& clip,
                                  Rect* painted_out) const {
    if (cursor_style_ != kArrow || !has_pointer_) return;
    // The pointer position uses the same primary-monitor-relative coordinates
    // as bitmap destLeft/destTop ([MS-RDPBCGR] 2.2.9.1.1.4.1), so it is
    // translated by the union origin exactly like ApplyBitmapRect.
    const int px = static_cast<int>(pointer_x_) - origin_x_;
    const int py = static_cast<int>(pointer_y_) - origin_y_;
    // Map the virtual-desktop pointer position into the viewport with the same
    // centre-phase rule ScaleSurface applies to the desktop pixels
    // (resample.cpp NearestIndex / docs/spec/scaling-evidence.md E8): the cursor
    // must land on the destination pixel that shows the source pixel under the
    // pointer. The old left-edge mapping (vt.x + px*vt.width/surface_.width())
    // drifted a whole pixel off the rendered pixel on non-integer scalings, and
    // disagreed with MapViewportPoint (the inverse mapping), which already uses
    // the centre phase.
    const int cx = vt.x + static_cast<int>(
        ((2LL * px + 1) * vt.width - 1) / (2LL * surface_.width()));
    const int cy = vt.y + static_cast<int>(
        ((2LL * py + 1) * vt.height - 1) / (2LL * surface_.height()));
    // A cached color pointer is drawn at its hotspot; the arrow fallback uses
    // the top-left corner of its 12x19 bitmap.
    // Track the intersection of the sprite box with the clip so the caller can
    // report it; a nullptr means the caller does not need it.
    Rect written;
    if (cached_pointer_.valid_shape) {
        const int ox = cx - cached_pointer_.hot_x;
        const int oy = cy - cached_pointer_.hot_y;
        written.left = std::max(clip.left, ox);
        written.top = std::max(clip.top, oy);
        written.right = std::min(clip.right, ox + cached_pointer_.width);
        written.bottom = std::min(clip.bottom, oy + cached_pointer_.height);
        for (int y = 0; y < cached_pointer_.height; ++y) {
            for (int x = 0; x < cached_pointer_.width; ++x) {
                const size_t i = (static_cast<size_t>(y) *
                                  cached_pointer_.width + x) * 4;
                const uint8_t a = cached_pointer_.rgba[i + 3];
                if (a == 0) continue;
                if (!ClipContains(clip, ox + x, oy + y)) continue;
                // batch468: an AND-masked white pixel is inverted against the
                // destination ([MS-RDPBCGR] T.128 8.14.3). Read the existing
                // pixel, flip its colour channels, keep the source alpha.
                const size_t pix = static_cast<size_t>(y) * cached_pointer_.width + x;
                const bool invert =
                    pix / 8 < cached_pointer_.invert.size() &&
                    (cached_pointer_.invert[pix / 8] & (0x80 >> (pix % 8))) != 0;
                if (!invert) {
                    dst.SetPixel(ox + x, oy + y, cached_pointer_.rgba[i],
                                 cached_pointer_.rgba[i + 1],
                                 cached_pointer_.rgba[i + 2], a);
                    continue;
                }
                uint8_t dr = 0, dg = 0, db = 0, da = 0;
                if (!dst.GetPixel(ox + x, oy + y, dr, dg, db, da)) {
                    continue;  // Out of bounds: nothing to invert against.
                }
                dst.SetPixel(ox + x, oy + y,
                             static_cast<uint8_t>(255 - dr),
                             static_cast<uint8_t>(255 - dg),
                             static_cast<uint8_t>(255 - db), a);
            }
        }
        if (painted_out != nullptr) *painted_out = written;
        return;
    }
    // Standard Windows arrow, 12x19: '#' = black outline, 'o' = white fill.
    static const char* kArrow[] = {
        "#...........",
        "##..........",
        "#o#.........",
        "#oo#........",
        "#ooo#.......",
        "#oooo#......",
        "#ooooo#.....",
        "#oooooo#....",
        "#ooooooo#...",
        "#oooooooo#..",
        "#ooooo#####.",
        "#oo#oo#.....",
        "#o#.#oo#....",
        "##..#oo#....",
        "#....#oo#...",
        ".....#oo#...",
        "......#oo#..",
        "......#oo#..",
        ".......#....",
    };
    constexpr int kArrowW = kArrowWidth;
    constexpr int kArrowH = kArrowHeight;
    written.left = std::max(clip.left, cx);
    written.top = std::max(clip.top, cy);
    written.right = std::min(clip.right, cx + kArrowW);
    written.bottom = std::min(clip.bottom, cy + kArrowH);
    for (int y = 0; y < kArrowH; ++y) {
        for (int x = 0; x < kArrowW; ++x) {
            const char c = kArrow[y][x];
            if (c == '.') continue;
            if (!ClipContains(clip, cx + x, cy + y)) continue;
            if (c == '#') {
                dst.SetPixel(cx + x, cy + y, 0, 0, 0, 255);
            } else {
                dst.SetPixel(cx + x, cy + y, 255, 255, 255, 255);
            }
        }
    }
    if (painted_out != nullptr) *painted_out = written;
}

}  // namespace rtsc::client
