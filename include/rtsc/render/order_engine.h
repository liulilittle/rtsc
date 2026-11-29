// Order engine: turns a parsed Orders Update into drawing on a ui::Surface.
//
// The Orders Update framing is decoded by rtsc::proto (FastPathOutputPdu /
// OrdersUpdate). This layer owns the per-PDU order parser state (orderType and
// bounds, which persist across PDUs) and dispatches each primary drawing order
// to its renderer.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/proto/orders.h"
#include "rtsc/render/orders_apply.h"
#include "rtsc/ui/surface.h"

namespace rtsc::render {

// A half-open rectangle in surface coordinates: [left, right) x [top, bottom).
// This is the render layer's own value type so it does not depend on the client
// layer's rtsc::client::Rect (the dependency must stay render -> ui/proto only).
struct Rect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    bool empty() const noexcept { return right <= left || bottom <= top; }
};

// TS_UPDATE_ORDERS_PDU_DATA minus its share data header: updateType + padA +
// numberOrders + padB + orderData ([MS-RDPEGDI] 2.2.2.2.1.1.2).
struct OrdersUpdate {
    uint16_t number_orders = 0;
    std::vector<uint8_t> order_data;
};

// Parses the orderData update payload. `data` starts at updateType (i.e. the
// payload after the share data header). updateType must be UPDATETYPE_ORDERS;
// the two pad words are ignored; numberOrders is bounded to reject a hostile
// oversized value. A numberOrders/order_data length mismatch is NOT an error
// here: orderData may be longer or shorter than declared, and the truncation is
// surfaced by OrderEngine::Apply.
proto::Status ParseOrdersUpdate(const uint8_t* data, size_t size,
                                OrdersUpdate& out);

// Parses the body that follows updateType: pad2OctetsA(2B) + numberOrders(2B)
// + pad2OctetsB(2B) + orderData. Used by the slow-path update, whose
// SlowPathGraphicsUpdate::parse already consumed updateType. It shares the
// field parsing and the numberOrders bound with ParseOrdersUpdate, which reads
// off updateType and then delegates here. A size below the 6-byte fixed body
// header is NeedMoreData; an empty or short orderData is not an error, it is
// surfaced as truncation by OrderEngine::Apply.
proto::Status ParseOrdersUpdateBody(const uint8_t* data, size_t size,
                                    OrdersUpdate& out);

// Parses the body of a Fast-Path Orders Update ([MS-RDPEGDI] 2.2.2.2):
// numberOrders(2) + orderData, with NO pad words (the fast-path updateHeader
// and size were already consumed by the Fast-Path Update parser). Used by the
// fast-path dispatch; a size below the 2-byte fixed header is NeedMoreData.
proto::Status ParseFastPathOrdersUpdate(const uint8_t* data, size_t size,
                                        OrdersUpdate& out);

// Outcome of applying one Orders Update.
struct OrderEngineResult {
    // All counters are ORDER counts, not rectangle/pixel counts. `applied`
    // counts primary orders that were parsed and actually drew; `noop` counts
    // ones that parsed but drew nothing (BS_NULL, zero/negative size);
    // `unsupported` counts a known orderType with an unimplemented variant
    // (e.g. a cached brush style) that is safely skipped.
    int applied = 0;
    int noop = 0;
    int unsupported = 0;
    // Secondary drawing orders (TS_STANDARD|TS_SECONDARY): `secondary_cached`
    // counts CACHE_BRUSH orders stored into the brush cache, `secondary_skipped`
    // counts the other secondary orders skipped by their explicit length. Both
    // are ORDER counts.
    int secondary_cached = 0;
    int secondary_skipped = 0;
    int failed = 0;         // parse-failure count (loop aborts)
    bool truncated = false; // orderData ran out before numberOrders were read
    // True only for an unknown orderType, whose encoded length is unknowable
    // (OrderTypeFieldCount returns 0); the loop must stop. A known orderType
    // never sets this, even when it is unimplemented.
    bool unknown_order_type = false;

    // Bounding box of every pixel an APPLIED primary order actually changed on
    // the surface, already clipped to the surface ([left,right) x [top,bottom)).
    //
    // has_dirty is false in three cases, and the caller must then fall back to a
    // whole-surface repaint rather than trusting a rectangle:
    //   * nothing was drawn (all orders were kNoOp / kUnsupported);
    //   * the update ended early (truncated / failed / unknown orderType), so the
    //     remainder of the update is unknown -- it may name pixels anywhere;
    //   * an applied order's extent could not be bounded conservatively.
    // A secondary drawing order (cache bitmap / brush) writes no pixel directly,
    // so it contributes nothing either way.
    bool has_dirty = false;
    Rect dirty;  // valid only when has_dirty
};

// Holds the cross-PDU order parser state and applies orders to a surface.
class OrderEngine : public BrushCacheView {
 public:
    // Applies every declared order. On the first unknown orderType, parse error
    // or truncation the loop stops; `unsupported`/`failed`/`truncated` record why.
    OrderEngineResult Apply(const OrdersUpdate& update,
                            ui::Surface& surface);

    // The persistent parser state (orderType, bounds, per-order body fields).
    const proto::OrderParserState& state() const noexcept { return state_; }

    // The offset that maps primary-monitor-relative order coordinates into the
    // surface buffer ([MS-RDPBCGR] 2.2.9.1.1.4.1 uses the same coordinate space
    // as bitmap destLeft/destTop). Zero for a plain surface that is already
    // primary-aligned; the graphics pipeline sets it to the virtual-desktop
    // origin on a multi-monitor session so DstBlt/PatBlt/OpaqueRect/ScrBlt/
    // MemBlt land on the correct GOB pixels.
    void SetSurfaceOrigin(int x, int y) noexcept {
        origin_x_ = x;
        origin_y_ = y;
    }

    // Discards every session-scoped order state: the persistent parser state
    // (orderType / bounds / body fields) and the brush cache. The bitmap
    // caches are deliberately kept -- the persistent bitmap cache is a
    // cross-session cache ([MS-RDPBCGR] 3.1.1.13) repopulated on connect.
    void Reset();

    // Test hook: forces a non-initial orderType so a caller-level test can
    // distinguish "the reset cleared it" from "it was never set".
    void set_order_type_for_test(uint8_t type) { state_.order_type = type; }

    // BrushCacheView: resolves a TS_CACHED_BRUSH PatBlt's cache index.
    const uint8_t* Lookup(uint8_t index, uint8_t& format,
                          uint8_t& length) const override;

    // Number of Revision 2 bitmap cache cells ([MS-RDPBCGR] 2.2.7.1.4.2 caps
    // NumCellCaches). Public so the persistent-cache loader can iterate them.
    static constexpr size_t kCellCount = 3;

    // ---- Persistent bitmap cache (on-disk) --------------------------------
    // The RDP 8 disk format ([MS-RDPBCGR] 3.1.1.13 / observed layout): a file
    // starts with the 8-byte magic "RDP8bmp\0" and a u32 version, followed by
    // back-to-back records of key1(4) + key2(4) + width(2) + height(2) +
    // width*height*4 bytes of BGRX pixels in top-down row order.
    //
    // Collects every valid tile that carries a persistent key into `key1`/`key2`
    // for the caller to hand to the Persistent Key List PDU. Returns the number
    // of distinct keys queued. Caller owns the vectors' contents afterwards.
    size_t CollectPersistentKeys(std::vector<uint32_t>& key1,
                                 std::vector<uint32_t>& key2) const;

    // Serialises every valid tile that carries a persistent key into one
    // RDP8bmp blob (magic + version + records). The caller owns the bytes.
    std::vector<uint8_t> SavePersistentTiles() const;

    // Replaces the in-memory bitmap cells with the tiles read from one cache
    // file. Each record's key is stored on the tile so a later Cache Bitmap
    // Order with the same key can reuse it. Returns the number of tiles loaded.
    size_t LoadPersistentTiles(const uint8_t* data, size_t size,
                               uint8_t cell_id);

 private:
    proto::OrderParserState state_;
    // Primary-monitor-relative offset into the surface (SetSurfaceOrigin).
    int origin_x_ = 0;
    int origin_y_ = 0;
    // Per-order body-field values persist across PDUs (absent fields reuse the
    // last value sent for that order type).
    proto::OrderBodyState body_state_;
    // Brush cache, 64 entries: [MS-RDPEGDI] 3.1.1.1.4 "Each cache can hold 64
    // brush entries"; CACHE_BRUSH_ORDER.cacheEntry MUST be 0..63 (2.2.2.2.1.2.7).
    // `data` holds the raw brushData bytes in wire order (rows bottom-first,
    // [MS-RDPEGDI] 2.2.2.2.1.2.7) for every defined brush form, so the render
    // layer can classify and decode mono / 4-color compressed / uncompressed.
    // iBytes is one byte, hence the 256-byte capacity.
    struct CachedBrush {
        bool valid = false;
        uint8_t format = 0;
        uint8_t length = 0;
        uint8_t data[256] = {};
    };
    CachedBrush brush_cache_[64];

    // ---- Bitmap cache (Revision 2) ---------------------------------------
    // [MS-RDPEGDI] 3.1.1.1.1: Cache Bitmap - Revision 2 Secondary Drawing
    // Orders populate these caches; MemBlt / Mem3Blt replay them. Without the
    // storage the server has to resend every bitmap in full on each repaint,
    // which is a large part of the bandwidth mstsc avoids.
    struct CachedBitmap {
        bool valid = false;
        std::vector<uint8_t> rgba;  // width*height*4, rows top-down as Blit wants
        uint16_t width = 0;
        uint16_t height = 0;
        // Persistent cache key ([MS-RDPEGDI] 2.2.2.2.1.2.3 CBR2_PERSISTENT_KEY_PRESENT).
        // Zero means the tile was not sent with a persistent key and cannot be
        // written to or looked up in the on-disk cache.
        uint32_t key1 = 0;
        uint32_t key2 = 0;
    };
    // One cell per advertised cache id; RTSC advertises three cells of 100
    // entries each (see BuildDefaultClientCapabilities). The waiting-list slot
    // (index == numEntries) is stored too so CBR2_DO_NOT_CACHE bitmaps can be
    // promoted later, matching FreeRDP's +1 overallocation.
    static constexpr uint16_t kCellEntries = 100;
    std::vector<CachedBitmap> bitmap_cells_[kCellCount];

    // Decodes one CacheBitmap payload (raw/interleaved RLE/compressed) into an
    // RGBA tile. Returns false when the encoding is not supported; the order is
    // then skipped without aborting the stream (the server keeps the tile).
    bool DecodeCacheBitmapTile(const proto::CacheBitmapRev2Order& order,
                               std::vector<uint8_t>& out_rgba) const;

    // Decodes a CacheBitmap Rev3 TS_BITMAP_DATA_EX payload into an RGBA tile.
    // The fixed 12-byte header carries bpp/flags/codecID/width/height/dataLength;
    // flags bit 0 signals an optional 24-byte compressed header, and codecID 0
    // selects the raw/RLE bitmap decoders. Returns false when the encoding is
    // not supported.
    bool DecodeCacheBitmapRev3Tile(const proto::CacheBitmapRev3Order& order,
                                   std::vector<uint8_t>& out_rgba) const;

    // Applies a MemBlt: copies the cached tile at its full size onto the
    // surface at (nLeft,nTop). A missing cache entry is a no-op that marks the
    // destination dirty-free (the server will resend the bitmap).
    void ApplyMemBlt(const CachedBitmap& tile, const proto::MemBltOrder& order,
                     ui::Surface& surface);

    // Applies a Mem3Blt: same as MemBlt but with a brush. BS_SOLID fills the
    // destination rectangle with ForeColor before the tile is copied; BS_NULL
    // skips the fill (the tile alone is the output).
    bool ApplyMem3Blt(const CachedBitmap& tile, const proto::Mem3BltOrder& order,
                      ui::Surface& surface);
};

}  // namespace rtsc::render
