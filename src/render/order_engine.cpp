// Order engine: turns a parsed Orders Update into drawing on a ui::Surface.

#include "rtsc/render/order_engine.h"

#include <algorithm>

#include "rtsc/proto/bitmap.h"
#include "rtsc/proto/rdp6.h"
#include "rtsc/proto/rop.h"
#include "rtsc/proto/secondary.h"

namespace rtsc::render {

namespace {

// Defence against a hostile numberOrders: the largest update is a few hundred
// orders, so anything above this is malformed.
constexpr uint16_t kMaxNumberOrders = 4096;

// pad2OctetsA (2) + numberOrders (2) + pad2OctetsB (2): the fixed body header
// that follows updateType in TS_UPDATE_ORDERS_PDU_DATA ([MS-RDPEGDI] 2.2.2.2.1.1.2).
constexpr size_t kBodyHeaderSize = 6;

// numberOrders (2) is the whole fixed header of a Fast-Path Orders Update
// ([MS-RDPEGDI] 2.2.2.2: TS_FP_UPDATE_ORDERS = updateHeader + size +
// numberOrders + orderData, and the fast-path updateHeader/size were already
// consumed by the Fast-Path Update parser). There are no pad words.
constexpr size_t kFastPathHeaderSize = 2;

}  // namespace

namespace {

// SRCCOPY (0xCC) is the bRop index whose ROP3 code is 0xF0: the result is the
// source bits. It is the only operation a raw surface.Blit can honour.
constexpr uint8_t kRopSRCCopy = 0xCC;

uint32_t PackRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

}  // namespace

namespace {

// Clips an order's destination rectangle to the surface and folds it into the
// running dirty union. Mirrors Surface::Blit / ApplyDstBlt clipping so the
// reported rectangle covers exactly the pixels that could have been written.
// A zero/negative size or a rectangle entirely outside contributes nothing.
void AccumulateDirty(const ui::Surface& surface, int left, int top, int width,
                     int height, Rect& dirty, int origin_x, int origin_y) {
    if (width <= 0 || height <= 0) return;
    const int gob_left = left - origin_x;
    const int gob_top = top - origin_y;
    const int x0 = std::max(0, gob_left);
    const int y0 = std::max(0, gob_top);
    const int x1 = std::min(static_cast<int>(surface.width()), gob_left + width);
    const int y1 = std::min(static_cast<int>(surface.height()), gob_top + height);
    if (x0 >= x1 || y0 >= y1) return;
    Rect r{x0, y0, x1, y1};
    if (dirty.empty()) {
        dirty = r;
        return;
    }
    dirty.left = std::min(dirty.left, r.left);
    dirty.top = std::min(dirty.top, r.top);
    dirty.right = std::max(dirty.right, r.right);
    dirty.bottom = std::max(dirty.bottom, r.bottom);
}

}  // namespace

namespace {

// Blits an RGBA8888 source onto the surface with a ternary raster operation
// ([MS-RDPEGDI] 2.2.2.2.1.1.1.7). The destination rectangle is clipped to the
// surface; out-of-range pixels are ignored.
void BlitWithRop(rtsc::ui::Surface& surface, const std::vector<uint8_t>& src,
                 int w, int h, int dst_x, int dst_y, uint8_t b_rop) {
    for (int y = 0; y < h; ++y) {
        const int dy = dst_y + y;
        if (dy < 0 || dy >= static_cast<int>(surface.height())) continue;
        for (int x = 0; x < w; ++x) {
            const int dx = dst_x + x;
            if (dx < 0 || dx >= static_cast<int>(surface.width())) continue;
            const size_t off = (static_cast<size_t>(y) * w + x) * 4;
            const uint32_t s = PackRgba(src[off], src[off + 1], src[off + 2],
                                        src[off + 3]);
            uint8_t dr = 0, dg = 0, db = 0, da = 0;
            if (!surface.GetPixel(dx, dy, dr, dg, db, da)) continue;
            const uint32_t d = PackRgba(dr, dg, db, da);
            const uint32_t out =
                rtsc::proto::rop3_apply_per_channel(b_rop, s, d, 0);
            surface.SetPixel(dx, dy, static_cast<uint8_t>(out >> 16),
                             static_cast<uint8_t>(out >> 8),
                             static_cast<uint8_t>(out),
                             static_cast<uint8_t>(out >> 24));
        }
    }
}

}  // namespace

proto::Status ParseOrdersUpdateBody(const uint8_t* data, size_t size,
                                    OrdersUpdate& out) {
    out = OrdersUpdate{};
    if (data == nullptr || size < kBodyHeaderSize) {
        return proto::Status::NeedMoreData;
    }

    // pad2OctetsA (2B) at offset 0 and pad2OctetsB (2B) at offset 4 are ignored;
    // numberOrders is the u16le at offset 2.
    const uint16_t number_orders = static_cast<uint16_t>(
        data[2] | (static_cast<uint16_t>(data[3]) << 8));
    if (number_orders > kMaxNumberOrders) return proto::Status::InvalidField;

    out.number_orders = number_orders;
    out.order_data.assign(data + kBodyHeaderSize, data + size);
    return proto::Status::Ok;
}

proto::Status ParseOrdersUpdate(const uint8_t* data, size_t size,
                                OrdersUpdate& out) {
    out = OrdersUpdate{};
    // updateType (2) + pad2OctetsA (2) + numberOrders (2) + pad2OctetsB (2).
    if (data == nullptr || size < 8) return proto::Status::NeedMoreData;

    const uint16_t update_type =
        static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
    // UPDATETYPE_ORDERS is 0x0000.
    if (update_type != 0x0000) return proto::Status::InvalidField;

    return ParseOrdersUpdateBody(data + 2, size - 2, out);
}

// Parses the body of a Fast-Path Orders Update ([MS-RDPEGDI] 2.2.2.2):
// numberOrders(2) + orderData, with NO pad words. The Fast-Path Update parser
// has already consumed updateHeader and size, so `data` points at numberOrders.
proto::Status ParseFastPathOrdersUpdate(const uint8_t* data, size_t size,
                                        OrdersUpdate& out) {
    out = OrdersUpdate{};
    if (data == nullptr || size < kFastPathHeaderSize) {
        return proto::Status::NeedMoreData;
    }
    const uint16_t number_orders = static_cast<uint16_t>(
        data[0] | (static_cast<uint16_t>(data[1]) << 8));
    if (number_orders > kMaxNumberOrders) return proto::Status::InvalidField;
    out.number_orders = number_orders;
    out.order_data.assign(data + kFastPathHeaderSize, data + size);
    return proto::Status::Ok;
}

OrderEngineResult OrderEngine::Apply(const OrdersUpdate& update,
                                     ui::Surface& surface) {
    OrderEngineResult result;
    // Running dirty union over the pixels applied orders actually changed.
    // Painted only into `result` when the update is complete, so an early stop
    // never reports a rectangle the caller could mistake for full coverage.
    Rect dirty;
    bool has_dirty = false;
    const uint8_t* data = update.order_data.data();
    const size_t size = update.order_data.size();
    size_t pos = 0;

    for (uint16_t i = 0; i < update.number_orders; ++i) {
        if (pos >= size) {
            result.truncated = true;
            break;
        }

        const uint8_t control_flags = data[pos];
        if ((control_flags & proto::TS_SECONDARY) != 0) {
            // Secondary order: it carries an explicit length, so it can be
            // skipped without decoding. ParseOrderHeader would reject
            // TS_SECONDARY, so this must be handled before it.
            proto::SecondaryOrderHeader secondary;
            size_t used = 0;
            proto::Status st = proto::ParseSecondaryOrderHeader(
                data + pos, size - pos, secondary, used);
            size_t actual = 0;
            if (st == proto::Status::Ok) {
                // [MS-RDPEGDI] 2.2.2.2.1.2.1: actual = orderLength + 13.
                actual = static_cast<size_t>(secondary.order_length) + 13;
            } else if (st == proto::Status::NeedMoreData) {
                result.truncated = true;
                break;
            } else {
                // An alternate secondary order (IsAlternateSecondaryOrder: only
                // TS_SECONDARY, no TS_STANDARD) or a malformed header. The ALTSEC
                // header has no length field ([MS-RDPEGDI] 2.2.2.2.1.3.1.1), so
                // it cannot be skipped without decoding it. Fail closed rather
                // than guess a length and desync the stream.
                ++result.failed;
                break;
            }
            if (actual < 6 || pos + actual > size) {
                result.truncated = true;
                break;
            }

            if (st == proto::Status::Ok &&
                secondary.order_type == proto::kCacheBrushOrder) {
                proto::CacheBrushOrder brush;
                size_t brush_used = 0;
                st = proto::ParseCacheBrushOrder(data + pos + 6, actual - 6,
                                                 brush, brush_used);
                if (st != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }
                // Store the raw brushData (wire order) for every defined brush
                // form; the render layer classifies and decodes it.
                if (brush.cache_entry < 64) {
                    CachedBrush& e = brush_cache_[brush.cache_entry];
                    e.valid = true;
                    e.format = brush.bitmap_format;
                    e.length = static_cast<uint8_t>(brush.brush_data.size());
                    for (size_t k = 0;
                         k < brush.brush_data.size() && k < sizeof(e.data); ++k) {
                        e.data[k] = brush.brush_data[k];
                    }
                }
                ++result.secondary_cached;
            } else if (st == proto::Status::Ok &&
                       (secondary.order_type ==
                            proto::kCacheBitmapUncompressedRev2 ||
                        secondary.order_type ==
                            proto::kCacheBitmapCompressedRev2)) {
                // Cache Bitmap - Revision 2 ([MS-RDPEGDI] 2.2.2.2.1.2.3):
                // optional key1/key2, bitmapWidth/Height/Length, cacheIndex,
                // then the bitmap data. The tile is decoded into the cell so a
                // later MemBlt can replay it without the server resending the
                // bitmap.
                proto::CacheBitmapRev2Order rev2;
                st = proto::CacheBitmapRev2Order::parse(
                    secondary.extra_flags, data + pos + 6, actual - 6, rev2);
                if (st != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }
                rev2.compressed =
                    secondary.order_type ==
                    proto::kCacheBitmapCompressedRev2;
                std::vector<uint8_t> rgba;
                if (DecodeCacheBitmapTile(rev2, rgba)) {
CachedBitmap tile;
                    tile.valid = true;
                    tile.width = rev2.bitmap_width;
                    tile.height = rev2.bitmap_height;
                    // Only a CBR2_PERSISTENT_KEY_PRESENT order carries a key; the
                    // flags bit is the authority, not "key1/key2 are non-zero".
                    if ((rev2.flags & proto::kCbr2PersistentKeyPresent) != 0) {
                        tile.key1 = rev2.key1;
                        tile.key2 = rev2.key2;
                    }
                    tile.rgba = std::move(rgba);
                    const uint16_t cell = rev2.cache_id;
                    if (cell < kCellCount) {
                        auto& slots = bitmap_cells_[cell];
                        if (slots.empty()) {
                            slots.resize(kCellEntries + 1);  // + waiting-list slot
                        }
                        // CBR2_DO_NOT_CACHE stores into the LAST entry, named by
                        // BITMAPCACHE_WAITING_LIST_INDEX ([MS-RDPEGDI]
                        // 2.2.2.2.1.2.3).
                        const size_t idx =
                            rev2.cache_index == proto::kBitmapCacheWaitingListIndex
                                ? slots.size() - 1
                                : static_cast<size_t>(rev2.cache_index);
                        if (idx < slots.size()) slots[idx] = std::move(tile);
                    }
                    ++result.secondary_cached;
                } else {
                    ++result.secondary_skipped;
                }
            } else if (st == proto::Status::Ok &&
                       secondary.order_type ==
                           proto::kCacheBitmapCompressedRev3) {
                // Cache Bitmap - Revision 3 ([MS-RDPEGDI] 2.2.2.2.1.2.8):
                // cacheIndex(2) + key1(4) + key2(4) + TS_BITMAP_DATA_EX. The tile
                // is decoded into the cell so a later MemBlt can replay it.
                proto::CacheBitmapRev3Order rev3;
                st = proto::CacheBitmapRev3Order::parse(
                    secondary.extra_flags, data + pos + 6, actual - 6, rev3);
                if (st != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }
                std::vector<uint8_t> rgba;
                if (DecodeCacheBitmapRev3Tile(rev3, rgba)) {
                    CachedBitmap tile;
                    tile.valid = true;
                    // The width/height live inside the TS_BITMAP_DATA_EX; the
                    // decode helper leaves them out, so re-read the header.
                    if (rev3.bitmap_data.size() >= 8) {
                        tile.width = static_cast<uint16_t>(rev3.bitmap_data[4]) |
                                     static_cast<uint16_t>(rev3.bitmap_data[5]
                                                           << 8);
                        tile.height =
                            static_cast<uint16_t>(rev3.bitmap_data[6]) |
                            static_cast<uint16_t>(rev3.bitmap_data[7] << 8);
                    } else {
                        tile.width = 0;
                        tile.height = 0;
                    }
                    tile.rgba = std::move(rgba);
                    const uint16_t cell = rev3.cache_id;
                    if (cell < kCellCount) {
                        auto& slots = bitmap_cells_[cell];
                        if (slots.empty()) {
                            slots.resize(kCellEntries + 1);
                        }
                        // CBR3_DO_NOT_CACHE stores into the LAST entry, named by
                        // BITMAPCACHE_WAITING_LIST_INDEX ([MS-RDPEGDI]
                        // 2.2.2.2.1.2.8).
                        const size_t idx =
                            rev3.cache_index == proto::kBitmapCacheWaitingListIndex
                                ? slots.size() - 1
                                : static_cast<size_t>(rev3.cache_index);
                        if (idx < slots.size()) slots[idx] = std::move(tile);
                    }
                    ++result.secondary_cached;
                } else {
                    ++result.secondary_skipped;
                }
            } else {
                ++result.secondary_skipped;
            }
            pos += actual;
            if (result.truncated || result.failed > 0) break;
            continue;
        }

        proto::OrderHeader header;
        size_t consumed = 0;
        proto::Status status = proto::ParseOrderHeader(data + pos, size - pos,
                                                       state_, header, consumed);
        if (status == proto::Status::NeedMoreData) {
            result.truncated = true;
            break;
        }
        if (status != proto::Status::Ok) {
            ++result.failed;
            break;
        }
        if (consumed == 0) {
            // A zero advance would loop forever; treat it as a parse failure.
            ++result.failed;
            break;
        }
        pos += consumed;

        switch (header.order_type) {
            case proto::TS_ENC_DSTBLT_ORDER: {
                proto::DstBltOrder order;
                size_t used = 0;
                status = proto::ParseDstBltBody(header, data + pos, size - pos,
                                                body_state_, order, used);
                if (status == proto::Status::NeedMoreData) {
                    result.truncated = true;
                    break;
                }
                if (status != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }

                pos += used;
                ApplyDstBlt(surface, order, origin_x_, origin_y_);
                AccumulateDirty(surface, order.n_left, order.n_top,
                                order.n_width, order.n_height, dirty, origin_x_, origin_y_);
                has_dirty = !dirty.empty();
                ++result.applied;
                break;
            }
            case proto::TS_ENC_MEMBLT_ORDER: {
                // MemBlt copies a cached tile onto the surface. Without the
                // cache populated this would be a silent no-op; with it the
                // server can replay a bitmap it sent once instead of resending
                // the pixels.
                proto::MemBltOrder order;
                size_t used = 0;
                status = proto::ParseMemBltBody(header, data + pos, size - pos,
                                                body_state_, order, used);
                if (status == proto::Status::NeedMoreData) {
                    result.truncated = true;
                    break;
                }
                if (status != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }
                pos += used;
                const CachedBitmap* tile = nullptr;
                const bool applied = [&] {
                    // [MS-RDPEGDI] 2.2.2.2.1.1.2.9: cacheId's HIGH byte is the
                    // Color Table Cache entry (0..5), LOW byte is the bitmap cache
                    // ID. The two were conflated here.
                    const uint8_t cell =
                        static_cast<uint8_t>(order.cache_id & 0x00FF);
                    if (cell >= kCellCount) return false;
                    const auto& slots = bitmap_cells_[cell];
                    // BITMAPCACHE_WAITING_LIST_INDEX (32767) names the LAST
                    // entry of the cell ([MS-RDPEGDI] 2.2.2.2.1.1.2.9).
                    const size_t idx =
                        order.cache_index == proto::kBitmapCacheWaitingListIndex
                            ? slots.size() - 1
                            : static_cast<size_t>(order.cache_index);
                    if (slots.empty() || idx >= slots.size() ||
                        !slots[idx].valid) {
                        return false;
                    }
                    tile = &slots[idx];
                    ApplyMemBlt(*tile, order, surface);
                    return true;
                }();
                if (applied) {
                    // The destination rectangle is clipped by the tile size and
                    // the source-origin adjustment inside ApplyMemBlt, so report
                    // that same intersection rather than the declared bounds.
                    int w = order.n_width;
                    int h = order.n_height;
                    if (w > static_cast<int>(tile->width))
                        w = static_cast<int>(tile->width);
                    if (h > static_cast<int>(tile->height))
                        h = static_cast<int>(tile->height);
                    const int src_x = std::max(0, order.n_x_src);
                    const int src_y =
                        std::max(0, (static_cast<int>(tile->height) - h) -
                                    order.n_y_src);
                    if (src_x + w > static_cast<int>(tile->width))
                        w = static_cast<int>(tile->width) - src_x;
                    if (src_y + h > static_cast<int>(tile->height))
                        h = static_cast<int>(tile->height) - src_y;
                    AccumulateDirty(surface, order.n_left, order.n_top, w, h,
dirty, origin_x_, origin_y_);
                    has_dirty = !dirty.empty();
                    ++result.applied;
                } else {
                    ++result.unsupported;
                }
                break;
            }
            case proto::TS_ENC_MEM3BLT_ORDER: {
                // Mem3Blt renders a bitmap-cache entry with a brush. The tile is
                // looked up the same way as MemBlt; the brush adds a ForeColor
                // fill for BS_SOLID (the only style this client can honour).
                proto::Mem3BltOrder order;
                size_t used = 0;
                status = proto::ParseMem3BltBody(header, data + pos, size - pos,
                                                 body_state_, order, used);
                if (status == proto::Status::NeedMoreData) {
                    result.truncated = true;
                    break;
                }
                if (status != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }
                pos += used;
                const CachedBitmap* tile = nullptr;
                const bool applied = [&] {
                    // [MS-RDPEGDI] 2.2.2.2.1.1.2.10: same cacheId split as MemBlt.
                    const uint8_t cell =
                        static_cast<uint8_t>(order.cache_id & 0x00FF);
                    if (cell >= kCellCount) return false;
                    const auto& slots = bitmap_cells_[cell];
                    const size_t idx =
                        order.cache_index == proto::kBitmapCacheWaitingListIndex
                            ? slots.size() - 1
                            : static_cast<size_t>(order.cache_index);
                    if (slots.empty() || idx >= slots.size() ||
                        !slots[idx].valid) {
                        return false;
                    }
                    tile = &slots[idx];
                    return ApplyMem3Blt(*tile, order, surface);
                }();
                if (applied) {
                    // Same intersection as ApplyMemBlt: the tile/source-origin
                    // clipping bounds both the brush fill and the copied pixels.
                    int w = order.n_width;
                    int h = order.n_height;
                    if (w > static_cast<int>(tile->width))
                        w = static_cast<int>(tile->width);
                    if (h > static_cast<int>(tile->height))
                        h = static_cast<int>(tile->height);
                    const int src_x = std::max(0, order.n_x_src);
                    const int src_y =
                        std::max(0, (static_cast<int>(tile->height) - h) -
                                    order.n_y_src);
                    if (src_x + w > static_cast<int>(tile->width))
                        w = static_cast<int>(tile->width) - src_x;
                    if (src_y + h > static_cast<int>(tile->height))
                        h = static_cast<int>(tile->height) - src_y;
                    AccumulateDirty(surface, order.n_left, order.n_top, w, h,
dirty, origin_x_, origin_y_);
                    has_dirty = !dirty.empty();
                    ++result.applied;
                } else {
                    ++result.unsupported;
                }
                break;
            }
            case proto::TS_ENC_PATBLT_ORDER: {
                proto::PatBltOrder order;
                size_t used = 0;
                status = proto::ParsePatBltBody(header, data + pos, size - pos,
                                                body_state_, order, used);
                if (status == proto::Status::NeedMoreData) {
                    result.truncated = true;
                    break;
                }
                if (status != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }

                pos += used;
                {
                    PatBltResult pr = ApplyPatBlt(surface, order, *this, origin_x_, origin_y_);
                    if (pr == PatBltResult::kUnsupported) {
                        ++result.unsupported;
                    } else if (pr == PatBltResult::kNoOp) {
                        ++result.noop;
                    } else {
                        AccumulateDirty(surface, order.n_left, order.n_top,
                                        order.n_width, order.n_height, dirty, origin_x_, origin_y_);
                        has_dirty = !dirty.empty();
                        ++result.applied;
                    }
                }
                break;
            }
            case proto::TS_ENC_SCRBLT_ORDER: {
                proto::ScrBltOrder order;
                size_t used = 0;
                status = proto::ParseScrBltBody(header, data + pos, size - pos,
                                                body_state_, order, used);
                if (status == proto::Status::NeedMoreData) {
                    result.truncated = true;
                    break;
                }
                if (status != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }

                pos += used;
                ApplyScrBlt(surface, order, origin_x_, origin_y_);
                AccumulateDirty(surface, order.n_left, order.n_top,
                                order.n_width, order.n_height, dirty, origin_x_, origin_y_);
                has_dirty = !dirty.empty();
                ++result.applied;
                break;
            }
            case proto::TS_ENC_OPAQUERECT_ORDER: {
                proto::OpaqueRectOrder order;
                size_t used = 0;
                status = proto::ParseOpaqueRectBody(header, data + pos,
                                                    size - pos, body_state_, order, used);
                if (status == proto::Status::NeedMoreData) {
                    result.truncated = true;
                    break;
                }
                if (status != proto::Status::Ok) {
                    ++result.failed;
                    break;
                }

                pos += used;
                ApplyOpaqueRect(surface, order, origin_x_, origin_y_);
                AccumulateDirty(surface, order.n_left, order.n_top,
                                order.n_width, order.n_height, dirty, origin_x_, origin_y_);
                has_dirty = !dirty.empty();
                ++result.applied;
                break;
            }
            default:
                // Unknown / unimplemented orderType. OrderTypeFieldCount returns 0
                // for it, so its encoded length is unknowable and it cannot be
                // skipped safely. Mark it and stop rather than guess a length.
                // (A known orderType never reaches here; its unimplemented
                // variants are counted as `unsupported` above and skipped.)
                result.unknown_order_type = true;
                break;
        }

        if (result.truncated || result.failed > 0 || result.unknown_order_type) break;
    }

    // Publish the rectangle only when the update was consumed in full: an early
    // stop leaves an unknown remainder, and a caller that trusted a partial
    // bounding box would repaint too little.
    if (!result.truncated && result.failed == 0 &&
        !result.unknown_order_type) {
        result.has_dirty = has_dirty;
        result.dirty = dirty;
    }
    return result;
}

void OrderEngine::Reset() {
    // [MS-RDPEGDI] 2.2.2.2.1.1.2: the orderType agreed by server and client
    // starts at TS_ENC_PATBLT_ORDER and only changes on TS_TYPE_CHANGE. A new
    // session must start from that initial value; carrying the previous
    // session's orderType makes the first type-less order parse as the wrong
    // type. The bounds and the per-order body fields (delta coordinates,
    // cacheId/cacheIndex) are session state by the same reasoning.
    state_ = proto::OrderParserState{};
    body_state_ = proto::OrderBodyState{};
    // The brush cache ([MS-RDPEGDI] 3.1.1.1.4) is populated by CACHE_BRUSH
    // orders of one session; a TS_CACHED_BRUSH PatBlt in the next session
    // must miss rather than reuse a brush the new server never sent.
    for (CachedBrush& brush : brush_cache_) brush = CachedBrush{};
}

const uint8_t* OrderEngine::Lookup(uint8_t index, uint8_t& format,
                                   uint8_t& length) const {
    if (index >= 64) return nullptr;
    const CachedBrush& e = brush_cache_[index];
    if (!e.valid) return nullptr;
    format = e.format;
    length = e.length;
    return e.data;
}

size_t OrderEngine::CollectPersistentKeys(std::vector<uint32_t>& key1,
                                          std::vector<uint32_t>& key2) const {
    // Deduplicate on the 64-bit key: a tile may have been re-sent with several
    // cache indices, and the Persistent Key List must name each bitmap once.
    std::vector<uint64_t> seen;
    size_t added = 0;
    for (size_t cell = 0; cell < kCellCount; ++cell) {
        for (const CachedBitmap& t : bitmap_cells_[cell]) {
            if (!t.valid || t.key1 == 0 || t.key2 == 0) continue;
            const uint64_t k =
                (static_cast<uint64_t>(t.key1) << 32) | t.key2;
            bool dup = false;
            for (uint64_t s : seen) {
                if (s == k) { dup = true; break; }
            }
            if (dup) continue;
            seen.push_back(k);
            key1.push_back(t.key1);
            key2.push_back(t.key2);
            ++added;
        }
    }
    return added;
}

std::vector<uint8_t> OrderEngine::SavePersistentTiles() const {
    std::vector<uint8_t> out;
    static const char kMagic[8] = {'R', 'D', 'P', '8', 'b', 'm', 'p', '\0'};
    for (char c : kMagic) out.push_back(static_cast<uint8_t>(c));
    out.push_back(0); out.push_back(0); out.push_back(0); out.push_back(0);
    // Deduplicate on the 64-bit key, matching CollectPersistentKeys.
    std::vector<uint64_t> seen;
    for (size_t cell = 0; cell < kCellCount; ++cell) {
        for (const CachedBitmap& t : bitmap_cells_[cell]) {
            if (!t.valid || t.key1 == 0 || t.key2 == 0) continue;
            const uint64_t k =
                (static_cast<uint64_t>(t.key1) << 32) | t.key2;
            bool dup = false;
            for (uint64_t s : seen) {
                if (s == k) { dup = true; break; }
            }
            if (dup) continue;
            seen.push_back(k);
            const auto write_u32 = [&out](uint32_t v) {
                out.push_back(static_cast<uint8_t>(v & 0xFF));
                out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
                out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
                out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
            };
            write_u32(t.key1);
            write_u32(t.key2);
            out.push_back(static_cast<uint8_t>(t.width & 0xFF));
            out.push_back(static_cast<uint8_t>((t.width >> 8) & 0xFF));
            out.push_back(static_cast<uint8_t>(t.height & 0xFF));
            out.push_back(static_cast<uint8_t>((t.height >> 8) & 0xFF));
            // RGBA -> BGRX (swap bytes 0 and 2 of each pixel).
            for (size_t i = 0; i + 3 < t.rgba.size(); i += 4) {
                out.push_back(t.rgba[i + 2]);
                out.push_back(t.rgba[i + 1]);
                out.push_back(t.rgba[i]);
                out.push_back(t.rgba[i + 3]);
            }
        }
    }
    return out;
}

size_t OrderEngine::LoadPersistentTiles(const uint8_t* data, size_t size,
                                        uint8_t cell_id) {
    static const char kMagic[8] = {'R', 'D', 'P', '8', 'b', 'm', 'p', '\0'};
    if (data == nullptr || size < 12) return 0;
    if (std::memcmp(data, kMagic, 8) != 0) return 0;
    if (cell_id >= kCellCount) return 0;
    auto& slots = bitmap_cells_[cell_id];
    if (slots.empty()) slots.resize(kCellEntries + 1);

    size_t pos = 12;  // magic(8) + version(4)
    size_t loaded = 0;
    while (pos + 12 <= size) {
        const uint32_t k1 = static_cast<uint32_t>(data[pos]) |
                            (static_cast<uint32_t>(data[pos + 1]) << 8) |
                            (static_cast<uint32_t>(data[pos + 2]) << 16) |
                            (static_cast<uint32_t>(data[pos + 3]) << 24);
        const uint32_t k2 = static_cast<uint32_t>(data[pos + 4]) |
                            (static_cast<uint32_t>(data[pos + 5]) << 8) |
                            (static_cast<uint32_t>(data[pos + 6]) << 16) |
                            (static_cast<uint32_t>(data[pos + 7]) << 24);
        const uint16_t w = static_cast<uint16_t>(data[pos + 8]) |
                           static_cast<uint16_t>(data[pos + 9] << 8);
        const uint16_t h = static_cast<uint16_t>(data[pos + 10]) |
                           static_cast<uint16_t>(data[pos + 11] << 8);
        pos += 12;
        if (w == 0 || h == 0) break;
        const size_t pixels = static_cast<size_t>(w) * h * 4;
        if (pos + pixels > size) break;

        CachedBitmap t;
        t.valid = true;
        t.width = w;
        t.height = h;
        t.key1 = k1;
        t.key2 = k2;
        t.rgba.assign(data + pos, data + pos + pixels);
        // The disk format is BGRX; Surface wants RGBA with R in byte 0.
        for (size_t i = 0; i + 3 < t.rgba.size(); i += 4) {
            const uint8_t b = t.rgba[i];
            t.rgba[i] = t.rgba[i + 2];
            t.rgba[i + 2] = b;
        }
        pos += pixels;
        // A later record for the same key replaces an earlier one.
        size_t slot = 0;
        bool found = false;
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slots[i].valid && slots[i].key1 == k1 && slots[i].key2 == k2) {
                slot = i;
                found = true;
                break;
            }
        }
        if (!found) {
            for (size_t i = 0; i < slots.size(); ++i) {
                if (!slots[i].valid) { slot = i; break; }
            }
        }
        if (slot < slots.size()) {
            slots[slot] = std::move(t);
            ++loaded;
        }
    }
    return loaded;
}

bool OrderEngine::DecodeCacheBitmapTile(const proto::CacheBitmapRev2Order& order,
                                        std::vector<uint8_t>& out_rgba) const {
    if (order.bitmap_width == 0 || order.bitmap_height == 0) return false;
    // The compression is named by the order type, not a body flag:
    // kCacheBitmapUncompressedRev2 (0x04) carries a raw stream, Rev2 compressed
    // (0x05) carries interleaved RLE -- EXCEPT 32 bpp, which carries an
    // RDP6_BITMAP_STREAM ([MS-RDPEGDI] 2.2.2.5.1; same rule as bitmap updates,
    // see GraphicsPipeline::ApplyBitmapRect).
    const bool compressed = order.compressed;
    const uint16_t bpp = order.bits_per_pixel();
    if (bpp == 0) return false;
    // [MS-RDPEGDI] 2.2.2.2.1.2.3: bitmapLength covers bitmapComprHdr (8 bytes)
    // followed by bitmapDataStream; bitmapComprHdr MUST be present for a
    // non-32bpp compressed tile unless CBR2_NO_BITMAP_COMPRESSION_HDR is set.
    // A 32bpp compressed tile carries the RDP6 stream directly: the 8-byte
    // TS_CD_HEADER is never part of it ([MS-RDPBCGR] 2.2.9.1.1.3.1.2.2/3).
    size_t hdr = 0;
    if (compressed && bpp != 32 &&
        (order.flags & proto::kCbr2NoBitmapCompressionHdr) == 0) {
        hdr = proto::BitmapCompressedHeader::kSize;
    }
    if (order.bitmap_data.size() < hdr) return false;
    proto::DecodedBitmap decoded;
    proto::Status st = proto::Status::InvalidField;
    if (!compressed) {
        st = proto::DecodeRawBitmap(order.bitmap_data.data(),
                                    order.bitmap_data.size(), order.bitmap_width,
                                    order.bitmap_height, bpp, decoded);
    } else if (bpp == 32) {
        st = proto::DecodeRdp6Bitmap(order.bitmap_data.data(),
                                     order.bitmap_data.size(), order.bitmap_width,
                                     order.bitmap_height, decoded);
    } else {
        st = proto::DecodeRleBitmap(order.bitmap_data.data() + hdr,
                                    order.bitmap_data.size() - hdr,
                                    order.bitmap_width, order.bitmap_height, bpp,
                                    decoded);
    }
    if (st != proto::Status::Ok) return false;
    if (decoded.pixels.size() !=
        static_cast<size_t>(order.bitmap_width) * order.bitmap_height * 4) {
        return false;
    }
    out_rgba = std::move(decoded.pixels);
    return true;
}

bool OrderEngine::DecodeCacheBitmapRev3Tile(
    const proto::CacheBitmapRev3Order& order,
    std::vector<uint8_t>& out_rgba) const {
    // TS_BITMAP_DATA_EX fixed part: bpp(1) + flags(1) + reserved(1) +
    // codecID(1) + width(2) + height(2) + bitmapDataLength(4).
    if (order.bitmap_data.size() < 12) return false;
    const uint8_t* ex = order.bitmap_data.data();
    const uint8_t bpp_id = ex[0];
    const uint8_t flags = ex[1];
    const uint8_t codec = ex[3];
    const uint16_t width = static_cast<uint16_t>(ex[4]) |
                          static_cast<uint16_t>(ex[5] << 8);
    const uint16_t height = static_cast<uint16_t>(ex[6]) |
                           static_cast<uint16_t>(ex[7] << 8);
    const uint32_t data_len = static_cast<uint32_t>(ex[8]) |
                              (static_cast<uint32_t>(ex[9]) << 8) |
                              (static_cast<uint32_t>(ex[10]) << 16) |
                              (static_cast<uint32_t>(ex[11]) << 24);
    size_t off = 12;
    if ((flags & 0x01) != 0) {
        // TS_COMPRESSED_BITMAP_HEADER_EX: 24 bytes, ignored for decoding.
        if (off + 24 > order.bitmap_data.size()) return false;
        off += 24;
    }
    if (width == 0 || height == 0 || off + data_len > order.bitmap_data.size())
        return false;
    // Only codecID 0 (raw/RLE) is supported; the other codecs (RemoteFX, H.264)
    // need a decoder the client does not have.
    if (codec != 0x00) return false;
    // The bppId of Rev3 is a color-depth identifier: 0x08 -> 8, 0x10 -> 16,
    // 0x18 -> 24, 0x20 -> 32 ([MS-RDPEGDI] 2.2.2.2.1.2.8 CBR23_*BPP).
    uint16_t bpp = 0;
    switch (bpp_id) {
        case 0x08: bpp = 8; break;
        case 0x10: bpp = 16; break;
        case 0x18: bpp = 24; break;
        case 0x20: bpp = 32; break;
        default: return false;
    }
    proto::DecodedBitmap decoded;
    proto::Status st = proto::Status::InvalidField;
    // CBR3_UNCOMPRESSED flag (0x01 in TS_BITMAP_DATA_EX flags) means raw;
    // otherwise the payload is interleaved RLE.
    if ((flags & 0x01) == 0) {
        st = proto::DecodeRawBitmap(ex + off, data_len, width, height, bpp,
                                    decoded);
    } else {
        st = proto::DecodeRleBitmap(ex + off, data_len, width, height, bpp,
                                    decoded);
    }
    if (st != proto::Status::Ok) return false;
    if (decoded.pixels.size() != static_cast<size_t>(width) * height * 4)
        return false;
    out_rgba = std::move(decoded.pixels);
    return true;
}

void OrderEngine::ApplyMemBlt(const CachedBitmap& tile,
                              const proto::MemBltOrder& order,
                              ui::Surface& surface) {
    // nWidth/nHeight name the destination rectangle of the blit
    // ([MS-RDPEGDI] 2.2.2.2.1.1.2.9). When they are smaller than the cached
    // tile the copy is a sub-rectangle, not the whole tile.
    int w = order.n_width;
    int h = order.n_height;
    if (w <= 0 || h <= 0) return;
    if (w > static_cast<int>(tile.width)) w = static_cast<int>(tile.width);
    if (h > static_cast<int>(tile.height)) h = static_cast<int>(tile.height);
    if (w <= 0 || h <= 0) return;
    // [MS-RDPEGDI] 2.2.2.2.1.1.2.9: the source rectangle starts at (nXSrc,
    // ActualYSrc) where ActualYSrc = (SourceBitmapHeight - nHeight) - nYSrc and
    // nYSrc is an INVERTED y-coordinate. Ignoring the source origin blits the
    // wrong part of the tile whenever the server names a sub-rectangle.
    const int src_x = std::max(0, order.n_x_src);
    const int src_y =
        std::max(0, (static_cast<int>(tile.height) - h) - order.n_y_src);
    if (src_x + w > static_cast<int>(tile.width)) w = static_cast<int>(tile.width) - src_x;
    if (src_y + h > static_cast<int>(tile.height)) h = static_cast<int>(tile.height) - src_y;
if (w <= 0 || h <= 0) return;
    std::vector<uint8_t> sub(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const size_t src_off =
            (static_cast<size_t>(src_y + y) * tile.width + src_x) * 4;
        const size_t dst_off = static_cast<size_t>(y) * w * 4;
        std::memcpy(sub.data() + dst_off, tile.rgba.data() + src_off,
                    static_cast<size_t>(w) * 4);
}
    // [MS-RDPEGDI] 2.2.2.2.1.1.2.9: the bRop of a MemBlt MUST combine the source
    // (tile) and destination bits; a raw copy is only correct for SRCCOPY.
    if (order.b_rop == kRopSRCCopy) {
        surface.Blit(sub.data(), static_cast<uint16_t>(w),
                     static_cast<uint16_t>(h), order.n_left - origin_x_, order.n_top - origin_y_);
        return;
    }
    BlitWithRop(surface, sub, w, h, order.n_left - origin_x_,
                      order.n_top - origin_y_, order.b_rop);
}

bool OrderEngine::ApplyMem3Blt(const CachedBitmap& tile,
                               const proto::Mem3BltOrder& order,
                               ui::Surface& surface) {
    // [MS-RDPEGDI] 2.2.2.2.1.1.2.10: same source-rectangle semantics as MemBlt
    // (nXSrc + inverted nYSrc). The brush decides the fill behind the cached
    // tile; reuse the PatBlt brush renderers so Mem3Blt gets the same treatment.
    int w = order.n_width;
    int h = order.n_height;
    if (w <= 0 || h <= 0) return false;
    if (w > static_cast<int>(tile.width)) w = static_cast<int>(tile.width);
    if (h > static_cast<int>(tile.height)) h = static_cast<int>(tile.height);
    if (w <= 0 || h <= 0) return false;
    const int src_x = std::max(0, order.n_x_src);
    const int src_y =
        std::max(0, (static_cast<int>(tile.height) - h) - order.n_y_src);
    if (src_x + w > static_cast<int>(tile.width)) w = static_cast<int>(tile.width) - src_x;
    if (src_y + h > static_cast<int>(tile.height)) h = static_cast<int>(tile.height) - src_y;
    if (w <= 0 || h <= 0) return false;
    if (order.brush_style == proto::BS_NULL) {
        // BS_NULL: the brush paints nothing; the tile alone is the output.
        std::vector<uint8_t> sub(static_cast<size_t>(w) * h * 4);
        for (int y = 0; y < h; ++y) {
            const size_t src_off =
                (static_cast<size_t>(src_y + y) * tile.width + src_x) * 4;
            const size_t dst_off = static_cast<size_t>(y) * w * 4;
            std::memcpy(sub.data() + dst_off, tile.rgba.data() + src_off,
                        static_cast<size_t>(w) * 4);
        }
        if (order.b_rop == kRopSRCCopy) {
            surface.Blit(sub.data(), static_cast<uint16_t>(w),
                         static_cast<uint16_t>(h), order.n_left - origin_x_, order.n_top - origin_y_);
            return true;
        }
        BlitWithRop(surface, sub, w, h, order.n_left - origin_x_,
                      order.n_top - origin_y_, order.b_rop);
        return true;
    }
    // Build a PatBltOrder view over the Mem3Blt fields so the existing brush
    // code can be reused. Only the fields PatBlt reads are filled.
    proto::PatBltOrder pb{};
    pb.n_left = order.n_left;
    pb.n_top = order.n_top;
    pb.n_width = order.n_width;
    pb.n_height = order.n_height;
    pb.b_rop = order.b_rop;
    pb.back_red = order.back_red;
    pb.back_green = order.back_green;
    pb.back_blue = order.back_blue;
    pb.fore_red = order.fore_red;
    pb.fore_green = order.fore_green;
    pb.fore_blue = order.fore_blue;
    pb.brush_org_x = order.brush_org_x;
    pb.brush_org_y = order.brush_org_y;
    pb.brush_style = order.brush_style;
    pb.brush_hatch = order.brush_hatch;
    for (size_t i = 0; i < 7; ++i) pb.brush_extra[i] = order.brush_extra[i];
ApplyPatBlt(surface, pb, origin_x_, origin_y_);
    std::vector<uint8_t> sub(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const size_t src_off =
            (static_cast<size_t>(src_y + y) * tile.width + src_x) * 4;
        const size_t dst_off = static_cast<size_t>(y) * w * 4;
        std::memcpy(sub.data() + dst_off, tile.rgba.data() + src_off,
                    static_cast<size_t>(w) * 4);
    }
    if (order.b_rop == kRopSRCCopy) {
        surface.Blit(sub.data(), static_cast<uint16_t>(w),
                     static_cast<uint16_t>(h), order.n_left - origin_x_, order.n_top - origin_y_);
        return true;
    }
    BlitWithRop(surface, sub, w, h, order.n_left - origin_x_,
                      order.n_top - origin_y_, order.b_rop);
    return true;
}

}  // namespace rtsc::render









