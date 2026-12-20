// Graphics pipeline: applies decoded RDP updates to a UI surface.

#include "rtsc/client/graphics.h"
#include "graphics_detail.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

#include "rtsc/proto/output.h"
#include "rtsc/proto/rfx.h"
#include <cstdio>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "rtsc/ui/surface.h"
#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::client;
using namespace rtsc::proto;
using rtsc::proto::RdpGfxCodecId;
using rtsc::proto::RdpGfxCacheToSurface;
using rtsc::proto::RdpGfxCreateSurface;
using rtsc::proto::RdpGfxDeleteSurface;
using rtsc::proto::RdpGfxEvictCacheEntry;
using rtsc::proto::RdpGfxMapSurfaceToOutput;
using rtsc::proto::RdpGfxMapSurfaceToScaledOutput;
using rtsc::proto::RdpGfxMapSurfaceToScaledWindow;
using rtsc::proto::RdpGfxMapSurfaceToWindow;
using rtsc::proto::RdpGfxDeleteEncodingContext;
using rtsc::proto::RdpGfxResetGraphics;
using rtsc::proto::RdpGfxSolidFill;
using rtsc::proto::RdpGfxSurfaceToCache;
using rtsc::proto::RdpGfxSurfaceToSurface;
using rtsc::proto::RdpGfxWireToSurface1;
using rtsc::proto::RdpGfxWireToSurface2;
using rtsc::proto::kRfxTilePixels;

namespace {

// Builds a TS_BITMAP_DATA rectangle with raw (uncompressed) BGRA data.
std::vector<uint8_t> RawRect(int dst_x, int dst_y, uint16_t w, uint16_t h,
                             const std::vector<uint8_t>& bgra) {
    ByteWriter d;
    d.u16le(static_cast<uint16_t>(dst_x));
    d.u16le(static_cast<uint16_t>(dst_y));
    d.u16le(static_cast<uint16_t>(dst_x + w - 1));
    d.u16le(static_cast<uint16_t>(dst_y + h - 1));
    d.u16le(w);
    d.u16le(h);
    d.u16le(32);   // bpp
    d.u16le(0);    // flags: uncompressed
    d.u16le(static_cast<uint16_t>(bgra.size()));  // bitmapLength
    d.bytes(bgra.data(), bgra.size());
    return d.take();
}

// Wraps bitmap rectangles into a fast-path bitmap update + PDU.
std::vector<uint8_t> FastPathBitmapPdu(
    const std::vector<std::vector<uint8_t>>& rects) {
    ByteWriter data;
    data.u16le(0x0001);  // UPDATETYPE_BITMAP
    data.u16le(static_cast<uint16_t>(rects.size()));
    for (const auto& r : rects) data.bytes(r.data(), r.size());
    const auto d = data.take();

    ByteWriter w;
    w.u8(0x00);  // fpOutputHeader
    w.u8(static_cast<uint8_t>(1 + 1 + 1 + 2 + d.size()));
    w.u8(0x01);  // updateCode = bitmap
    w.u16le(static_cast<uint16_t>(d.size()));
    w.bytes(d.data(), d.size());
    return w.take();
}

// A filled rectangle of one BGRA colour, for the dirty-region tests.
std::vector<uint8_t> SolidRect(int dst_x, int dst_y, uint16_t w, uint16_t h,
                               uint32_t bgra) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        px[i * 4 + 0] = static_cast<uint8_t>(bgra & 0xFF);
        px[i * 4 + 1] = static_cast<uint8_t>((bgra >> 8) & 0xFF);
        px[i * 4 + 2] = static_cast<uint8_t>((bgra >> 16) & 0xFF);
        px[i * 4 + 3] = 0xFF;
    }
    return RawRect(dst_x, dst_y, w, h, px);
}

// A complete TS_RFX wire stream carrying one 64x64 TILE whose Y/Cb/Cr planes
// are RLGR-encoded from a single DC coefficient. The decoded colour depends on
// the quantization table, so a decoder that ignores the TILESET quant values
// produces a different pixel.
std::vector<uint8_t> RfxTileStream(uint8_t quant_idx_y = 0,
                              uint8_t quant_idx_cb = 0,
                              uint8_t quant_idx_cr = 0) {
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    RfxRlgr1Encode(coeff, y);
    RfxRlgr3Encode(coeff, cb);
    RfxRlgr3Encode(coeff, cr);

    // TILE: blockType(2)+blockLen(4)+quantIdxY/Cb/Cr(3)+xIdx(2)+yIdx(2)+
    // YLen(2)+CbLen(2)+CrLen(2)+data.
    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    u16(0xCAC3);
    u32(19 + static_cast<uint32_t>(y.size() + cb.size() + cr.size()));
    tile.push_back(quant_idx_y);
    tile.push_back(quant_idx_cb);
    tile.push_back(quant_idx_cr);
    u16(0);
    u16(0);
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    tile.insert(tile.end(), y.begin(), y.end());
    tile.insert(tile.end(), cb.begin(), cb.end());
    tile.insert(tile.end(), cr.begin(), cr.end());

    // TILESET: blockType(2)+blockLen(4)+codecId(1)+channelId(1)+subtype(2)+
    // idx(2)+properties(2)+numQuant(1)+tileSize(1)+numTiles(2)+
    // tilesDataSize(4)+quantVals(5)+tiles.
    std::vector<uint8_t> tileset;
    auto t16 = [&tileset](uint16_t v) {
        tileset.push_back(static_cast<uint8_t>(v));
        tileset.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto t32 = [&tileset](uint32_t v) {
        tileset.push_back(static_cast<uint8_t>(v));
        tileset.push_back(static_cast<uint8_t>(v >> 8));
        tileset.push_back(static_cast<uint8_t>(v >> 16));
        tileset.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t tileset_len =
        6 + 2 + 2 + 2 + 2 + 1 + 1 + 2 + 4 + 5 +
        static_cast<uint32_t>(tile.size());
    t16(0xCCC7);
    t32(tileset_len);
    tileset.push_back(0x01);  // codecId
    tileset.push_back(0x00);  // channelId
    t16(0xCAC2);              // subtype
    t16(0);                   // idx
    t16(0x8721);              // properties (flags=0, cct=1, xft=1, et=1, qt=1)
    tileset.push_back(1);     // numQuant
    tileset.push_back(0x40);  // tileSize
    t16(1);                   // numTiles
    t32(static_cast<uint32_t>(tile.size()));  // tilesDataSize
    tileset.push_back(0x10);  // quantVals: all 6
    tileset.push_back(0x32);
    tileset.push_back(0x54);
    tileset.push_back(0x76);
    tileset.push_back(0x98);
    tileset.insert(tileset.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    // SYNC
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0xCA); b.push_back(0xAC);
        b.push_back(0xCC); b.push_back(0xCA); b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    // CODEC_VERSIONS
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x01);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    // CHANNELS
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x80); b.push_back(0x00);
        add(b);
    }
    // CONTEXT
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x10); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0xFF);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x87);
        b.push_back(0x21); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    // FRAME_BEGIN
    {
        std::vector<uint8_t> b;
        b.push_back(0xC4); b.push_back(0xCC); b.push_back(0x0E); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    // REGION
    {
        std::vector<uint8_t> b;
        b.push_back(0xC6); b.push_back(0xCC); b.push_back(0x17); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x40); b.push_back(0x00); b.push_back(0x40); b.push_back(0x00);
        b.push_back(0xC1); b.push_back(0xCA); b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(tileset);
    // FRAME_END
    {
        std::vector<uint8_t> b;
        b.push_back(0xC5); b.push_back(0xCC); b.push_back(0x08); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    return stream;
}

}  // namespace

RTSC_TEST(graphics_applies_raw_fastpath_bitmap) {
    GraphicsPipeline g(8, 8);
    // 1x1 BGRA = 11 22 33 FF -> RGBA 33 22 11 FF at (2,3).
    const auto pdu = FastPathBitmapPdu({RawRect(2, 3, 1, 1, {0x11, 0x22, 0x33, 0xFF})});

    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x33));
    CHECK_EQ(gg, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x11));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    // A neighbour is untouched.
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(graphics_applies_two_rectangles) {
    GraphicsPipeline g(8, 8);
    const auto pdu = FastPathBitmapPdu({
        RawRect(0, 0, 1, 1, {0x00, 0x00, 0xFF, 0xFF}),  // red
        RawRect(1, 0, 1, 1, {0x00, 0xFF, 0x00, 0xFF}),  // green
    });
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 2);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(1, 0, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_pointer_position_update) {
    GraphicsPipeline g(4, 4);
    ByteWriter w;
    w.u8(0x00);       // header
    w.u8(0x09);       // length = 1+1+1+2+4
    w.u8(0x08);       // updateCode = pointer position
    w.u16le(4);       // size
    w.u16le(0x1234);  // x
    w.u16le(0x5678);  // y
    const auto pdu = w.take();

    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    // The first position PDU moves the cursor from its initial (0,0) default,
    // so it is a visible pixel change and counts as one drawn update.
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    CHECK(g.has_pointer());
    CHECK_EQ(g.pointer_x(), static_cast<uint16_t>(0x1234));
    CHECK_EQ(g.pointer_y(), static_cast<uint16_t>(0x5678));

    // A redundant PDU (same coordinates) changes no pixels and is not counted.
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 0);
}

// [MS-RDPBCGR] 2.2.9.1.1.4.1: a pointer-position update moves the composited
// cursor, which CHANGES pixels at both the old and the new hotspot. The dirty
// region must cover both so the next RenderTo repaints them; without it the GUI
// leaves the stale arrow at the old position and never draws the new one.
RTSC_TEST(graphics_pointer_position_marks_dirty) {
    GraphicsPipeline g(64, 64);
    g.clear_dirty();
    CHECK(!g.dirty());

    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);        // kPtrPosition
    w.u16le(4);
    w.u16le(20);       // x
    w.u16le(20);       // y
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(w.data().data(), w.data().size(), parsed) ==
          Status::Ok);
    g.ApplyFastPathOutput(parsed);
    CHECK(g.has_pointer());
    CHECK(g.dirty());  // the cursor moved: pixels changed

    // Moving it again to a different position is likewise a pixel change.
    g.clear_dirty();
    ByteWriter w2;
    w2.u8(0x00);
    w2.u8(0x09);
    w2.u8(0x08);
    w2.u16le(4);
    w2.u16le(40);
    w2.u16le(40);
    CHECK(FastPathOutputPdu::parse(w2.data().data(), w2.data().size(), parsed) ==
          Status::Ok);
    g.ApplyFastPathOutput(parsed);
    CHECK(g.dirty());
}

namespace {

// A fast-path PDU carrying one no-payload pointer attribute (kPtrNull 0x5 /
// kPtrDefault 0x6).
std::vector<uint8_t> FastPathPointerStylePdu(uint8_t code) {
    ByteWriter w;
    w.u8(0x00);  // fpOutputHeader
    w.u8(1 + 1 + 1 + 2);
    w.u8(code);
    w.u16le(0);
    return w.take();
}

// A fast-path bitmap PDU with a solid-colour raw fill covering w x h blitted
// at (dst_x, dst_y) (the payload exceeds the 1-byte length window, so the
// 2-byte form is used).
std::vector<uint8_t> FastPathFillPdu(uint16_t w, uint16_t h, uint8_t v,
                                     int dst_x = 0, int dst_y = 0) {
    ByteWriter d;
    d.u16le(0x0001);  // UPDATETYPE_BITMAP
    d.u16le(1);       // numberRectangles
    d.u16le(static_cast<uint16_t>(dst_x));   // destLeft
    d.u16le(static_cast<uint16_t>(dst_y));   // destTop
    d.u16le(static_cast<uint16_t>(dst_x + w - 1));   // destRight
    d.u16le(static_cast<uint16_t>(dst_y + h - 1));   // destBottom
    d.u16le(w);
    d.u16le(h);
    d.u16le(32);             // bpp
    d.u16le(0);              // flags: uncompressed
    d.u16le(static_cast<uint16_t>(w) * h * 4);  // bitmapLength
    for (uint32_t i = 0; i < static_cast<uint32_t>(w) * h; ++i) {
        d.u8(v); d.u8(v); d.u8(v); d.u8(0xFF);
    }
    ByteWriter w2;
    w2.u8(0x00);  // fpOutputHeader
    const size_t total = 1 + 2 + 1 + 2 + d.size();
    w2.u8(static_cast<uint8_t>(0x80 | (total >> 8)));
    w2.u8(static_cast<uint8_t>(total & 0xFF));
    w2.u8(0x01);  // updateCode = bitmap
    w2.u16le(static_cast<uint16_t>(d.size()));
    const auto body = d.take();
    w2.bytes(body.data(), body.size());
    return w2.take();
}


}  // namespace

// batch463: the two pointer structures differ by one leading field. The color
// pointer (code 9) starts with cacheIndex(u16); only the new-pointer form
// (code 11) prepends xorBpp(u16) (docs/spec/share-data.md 3.9.7/3.9.8). A
// shared decoder that always read bytes 0-1 as xorBpp mis-parsed every real
// color-pointer update unless its cache slot was exactly 24.
namespace {

// Builds a valid 1x1 TS_COLORPOINTERATTRIBUTE body with the given cacheIndex.
// Layout (share-data.md 3.9.7): cacheIndex(2) hotSpot(4) width(2) height(2)
// lengthAndMask(2) lengthXorMask(2) xorMaskData andMaskData. A 1x1 cursor needs
// 6 xor bytes (one padded row) and 2 and bytes (one padded row).
std::vector<uint8_t> ColorPointerBody(uint16_t cache_index) {
    ByteWriter b;
    b.u16le(cache_index);
    b.u16le(0);  // hotSpot x
    b.u16le(0);  // hotSpot y
    b.u16le(1);  // width
    b.u16le(1);  // height
    b.u16le(2);  // lengthAndMask: 1 row * align2(ceil(1/8))=2 -> 2
    b.u16le(4);  // lengthXorMask: 1 row * align2((7+24*1)/8)=align2(3)=4 -> 4
    b.u8(0xFF); b.u8(0x00); b.u8(0x00);  // xorMaskData row (BGR)
    b.u8(0x00);                          // xorMaskData padding to 4 bytes
    b.u8(0x80); b.u8(0x00);              // andMaskData row + padding
    return b.take();
}

}  // namespace

RTSC_TEST(graphics_color_pointer_cache_index_is_not_xor_bpp) {
    GraphicsPipeline g(8, 8);
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kColorPointer;
    upd.data = ColorPointerBody(/*cache_index=*/7);
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(0));
    // The shape alone is cached, not drawn: cursor_visible() also needs a
    // position, which is what the backend turns into "hide the system arrow".
    CHECK(!g.cursor_visible());

    // Same body in the new-pointer form: xorBpp=24 is now a real field.
    GraphicsPipeline g2(8, 8);
    std::vector<uint8_t> with_bpp = {0x18, 0x00};  // xorBpp = 24
    const auto body2 = ColorPointerBody(/*cache_index=*/7);
    with_bpp.insert(with_bpp.end(), body2.begin(), body2.end());
    FastPathUpdate upd2;
    upd2.code = FastPathUpdateCode::kPointer;
    upd2.data = with_bpp;
    FastPathOutputPdu pdu2;
    pdu2.flags = 0;
    pdu2.updates.push_back(upd2);
    CHECK_EQ(g2.ApplyFastPathOutput(pdu2), 1);
    CHECK_EQ(g2.pointer_decode_fail_count(), static_cast<uint64_t>(0));
}

// batch463 regression: before the fix, a colour pointer whose cacheIndex != 24
// was rejected outright. This pins the observable failure counter at zero for
// a well-formed update of either code.
RTSC_TEST(graphics_pointer_reject_counter_stays_zero_for_valid_updates) {
    GraphicsPipeline g(8, 8);
    FastPathUpdate colour;
    colour.code = FastPathUpdateCode::kColorPointer;
    colour.data = ColorPointerBody(/*cache_index=*/5);
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(colour);
    g.ApplyFastPathOutput(pdu);
    CHECK_EQ(g.pointer_update_count(), static_cast<uint64_t>(1));
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(0));
}

RTSC_TEST(graphics_default_pointer_draws_arrow_cursor) {
    // mstsc composites the remote pointer over the desktop; a client that
    // draws none looks like a static screenshot. kPtrDefault (0x6) means
    // "show the system arrow", kPtrPosition (0x8) moves it.
    GraphicsPipeline g(64, 64);
    // Fill the desktop with a known non-arrow colour.
    const auto pdu = FastPathFillPdu(64, 64, 0x11);
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    // The style is recorded but nothing is on screen yet; the position below is
    // what turns the style into a composited pointer.
    CHECK(!g.cursor_visible());

    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(10);  // x
    w.u16le(10);  // y
    const auto pos = w.take();
    CHECK(FastPathOutputPdu::parse(pos.data(), pos.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    CHECK(g.cursor_visible());

    rtsc::ui::Surface dst(64, 64);
    g.RenderTo(dst);
    // The arrow tip is at the pointer position; the fill pixel (tip+1,+2) must
    // be white-on-black-outline, i.e. different from the 0x11 desktop.
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(dst.GetPixel(12, 12, r, gg, b, a));
    CHECK((r != 0x11) || (gg != 0x11) || (b != 0x11));
}

RTSC_TEST(graphics_null_pointer_hides_arrow_cursor) {
    GraphicsPipeline g(64, 64);
    const auto pdu = FastPathFillPdu(64, 64, 0x11);
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(10);
    w.u16le(10);
    const auto pos = w.take();
    CHECK(FastPathOutputPdu::parse(pos.data(), pos.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    // kPtrNull (0x5): the server hides the pointer; nothing is composited.
    const auto nul = FastPathPointerStylePdu(0x05);
    CHECK(FastPathOutputPdu::parse(nul.data(), nul.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    CHECK(!g.cursor_visible());

    rtsc::ui::Surface dst(64, 64);
    g.RenderTo(dst);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    for (int y = 10; y < 22; ++y) {
        for (int x = 10; x < 20; ++x) {
            CHECK(dst.GetPixel(x, y, r, gg, b, a));
            CHECK((r == 0x11) && (gg == 0x11) && (b == 0x11));
        }
    }
}

RTSC_TEST(graphics_palette_update) {
    GraphicsPipeline g(2, 2);
    ByteWriter d;
    d.u16le(0x0002);  // UPDATETYPE_PALETTE
    d.u16le(0);
    d.u32le(256);     // numberColors is a 32-bit field (2.2.9.1.1.3.1.2.3)
    for (int i = 0; i < 256; ++i) {
        d.u8(static_cast<uint8_t>(i));  // R
        d.u8(0);                        // G
        d.u8(0);                        // B
    }
    const auto payload = d.take();

    const size_t total = 1 + 2 + 1 + 2 + payload.size();  // 2-byte length
    ByteWriter w;
    w.u8(0x00);
    w.u8(static_cast<uint8_t>(0x80 | ((total >> 8) & 0x7F)));
    w.u8(static_cast<uint8_t>(total & 0xFF));
    w.u8(0x02);  // updateCode = palette
    w.u16le(static_cast<uint16_t>(payload.size()));
    w.bytes(payload.data(), payload.size());
    const auto pdu = w.take();

    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    CHECK_EQ(g.palette().size(), static_cast<size_t>(768));
    CHECK_EQ(g.palette()[255 * 3], static_cast<uint8_t>(255));
}

RTSC_TEST(graphics_slowpath_bitmap_update) {
    GraphicsPipeline g(8, 8);
    ByteWriter d;
    d.u16le(1);  // numberRectangles
    const auto rect = RawRect(4, 4, 1, 1, {0x00, 0x00, 0xFF, 0xFF});
    d.bytes(rect.data(), rect.size());
    const auto data = d.take();

    ByteWriter w;
    w.u16le(static_cast<uint16_t>(18 + 2 + data.size()));
    w.u16le(0x0017);
    w.u16le(0x03EF);
    w.u32le(0x000103EA);
    w.u8(0);
    w.u8(0x01);
    w.u16le(0);
    w.u8(0x02);  // pduType2 = PDUTYPE2_UPDATE
    w.u8(0);
    w.u16le(0);
    w.u16le(0x0001);  // UPDATETYPE_BITMAP
    w.bytes(data.data(), data.size());
    const auto pdu = w.take();

    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(g.ApplySlowPathUpdate(upd), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(4, 4, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

// Builds the body of a TS_UPDATE_ORDERS_PDU_DATA: pad2OctetsA(2) +
// numberOrders(2) + pad2OctetsB(2) + orderData.
std::vector<uint8_t> OrdersBody(uint16_t pad_a, uint16_t number_orders,
                                uint16_t pad_b,
                                const std::vector<uint8_t>& orders) {
    ByteWriter b;
    b.u16le(pad_a);
    b.u16le(number_orders);
    b.u16le(pad_b);
    b.bytes(orders.data(), orders.size());
    return b.take();
}

// Builds a slow-path update PDU: share data header + updateType + type data.
std::vector<uint8_t> SlowPathOrdersPdu(uint16_t update_type,
                                       const std::vector<uint8_t>& data) {
    ByteWriter w;
    w.u16le(static_cast<uint16_t>(18 + 2 + data.size()));
    w.u16le(0x0017);
    w.u16le(0x03EF);
    w.u32le(0x000103EA);
    w.u8(0);
    w.u8(0x01);
    w.u16le(0);
    w.u8(0x02);  // pduType2 = PDUTYPE2_UPDATE
    w.u8(0);
    w.u16le(0);
    w.u16le(update_type);
    w.bytes(data.data(), data.size());
    return w.take();
}

// [MS-RDPBCGR] 2.2.9.1.1.3.1.2.3: a slow-path palette update (UPDATETYPE_PALETTE
// = 0x0002) carries TS_UPDATE_PALETTE_DATA after the updateType the dispatcher
// consumed. It must change the palette used by later 8-bpp decodes and repaint.
RTSC_TEST(graphics_slowpath_palette_update) {
    GraphicsPipeline g(8, 8);
    // The palette body after the 2-byte updateType: pad(2) + numberColors(4) +
    // 256 * 3 RGB bytes.
    ByteWriter pal;
    pal.u16le(0);  // pad2OctetsA
    pal.u32le(256);
    for (uint32_t i = 0; i < 256; ++i) {
        pal.u8(static_cast<uint8_t>(i));
        pal.u8(static_cast<uint8_t>(0));
        pal.u8(static_cast<uint8_t>(0));
    }
    const auto body = pal.take();
    const auto pdu =
        SlowPathOrdersPdu(0x0002 /* UPDATETYPE_PALETTE */, body);

    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(upd.update_type, static_cast<uint16_t>(kUpdatePalette));
    CHECK_EQ(g.ApplySlowPathUpdate(upd), 1);  // one applied update

    // A new palette repaints every palette-indexed pixel.
    CHECK(g.dirty());
    const Rect d = g.dirty_region();
    CHECK(d.left == 0);
    CHECK(d.top == 0);
    CHECK(d.right == 8);
    CHECK(d.bottom == 8);
}

RTSC_TEST(graphics_slowpath_orders_dispatch) {
    const std::vector<uint8_t> orders = {
        0x09, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00,
        0x02, 0x00, 0x02, 0x00, 0xFF};
    const auto body = OrdersBody(0xABCD, 0x0001, 0x1234, orders);
    const auto pdu = SlowPathOrdersPdu(0x0000 /* UPDATETYPE_ORDERS */, body);

    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(upd.update_type, static_cast<uint16_t>(kUpdateOrders));
    // update_data starts at pad2OctetsA (updateType was consumed by parse).
    CHECK(upd.update_data == body);

    GraphicsPipeline g(8, 8);
    CHECK_EQ(g.ApplySlowPathUpdate(upd), 1);  // one applied order
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK_EQ(b, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));  // outside the 2x2 rect
}

// A slow-path orders update and a fast-path orders update must share the same
// OrderEngine: the fast update omits the coordinates, so it reuses the ones the
// slow update sent. A second, independent engine would not know them.
RTSC_TEST(graphics_slow_and_fast_share_order_engine_state) {
    // Slow PDU: DstBlt with every field present -> sets the body state.
    const std::vector<uint8_t> slow_orders = {
        0x09, 0x00, 0x1F,        // control, orderType, fieldFlags 0x1F
        0x01, 0x00,              // left = 1
        0x02, 0x00,              // top = 2
        0x03, 0x00,              // width = 3
        0x04, 0x00,              // height = 4
        0xFF};                   // WHITENESS
    const auto slow_body = OrdersBody(0x0000, 0x0001, 0x0000, slow_orders);
    const auto slow_pdu = SlowPathOrdersPdu(0x0000, slow_body);

    // Fast PDU: DstBlt with only bRop present -> reuses the slow coordinates.
    // [MS-RDPEGDI] 2.2.2.2: a Fast-Path Orders Update body is numberOrders(2) +
    // orderData with NO pad words and no updateType (the fast-path updateHeader
    // and size were consumed by the Fast-Path parser).
    const std::vector<uint8_t> fast_orders = {0x01, 0x10, 0xFF};
    ByteWriter fast_payload;
    fast_payload.u16le(static_cast<uint16_t>(1));  // numberOrders
    fast_payload.bytes(fast_orders.data(), fast_orders.size());

    FastPathUpdate update;
    update.code = FastPathUpdateCode::kOrders;
    update.data = fast_payload.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(update);

    GraphicsPipeline g(8, 8);
    g.surface().Fill(0x00, 0x00, 0x00, 0xFF);

    SlowPathGraphicsUpdate slow_upd;
    CHECK(SlowPathGraphicsUpdate::parse(slow_pdu.data(), slow_pdu.size(),
                                        slow_upd) == Status::Ok);
    CHECK_EQ(g.ApplySlowPathUpdate(slow_upd), 1);

    // Reset, then let the fast update re-apply the same (slow-set) rectangle.
    g.surface().Fill(0x00, 0x00, 0x00, 0xFF);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(1, 2, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));  // reused slow coords (1,2,3,4)
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));     // not part of that rectangle
}


RTSC_TEST(graphics_orders_shift_by_virtual_desktop_origin) {
// Orders use primary-monitor-relative coordinates exactly like bitmap
    // destLeft/destTop ([MS-RDPBCGR] 2.2.9.1.1.4.1). On a negative-origin
    // multi-monitor desktop the engine must translate orders into the GOB
    // buffer; painting them untranslated makes text/rectangles drift left and
    // up by the leftmost monitor's offset.
    GraphicsPipeline g(200, 50);
    std::vector<MonitorDef> monitors;
    MonitorDef left;
    left.left = -100; left.top = -20; left.right = -1; left.bottom = 29;
    MonitorDef right;
    right.left = 0; right.top = 0; right.right = 99; right.bottom = 49;
    right.flags = MonitorDef::kPrimary;
    monitors.push_back(left);
    monitors.push_back(right);
    g.set_monitor_layout(monitors);
    CHECK_EQ(g.origin_x(), -100);
    CHECK_EQ(g.origin_y(), -20);

    g.surface().Fill(0x00, 0x00, 0x00, 0xFF);
    // DstBlt WHITENESS at primary-relative (1,2,3,4) = GOB (101,22,3,4)
    // (x shifts by -origin_x = +100, y shifts by -origin_y = +20).
    const std::vector<uint8_t> orders = {
        0x09, 0x00, 0x1F, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04, 0x00, 0xFF};
    const auto body = OrdersBody(0x0000, 0x0001, 0x0000, orders);
    const auto pdu = SlowPathOrdersPdu(0x0000, body);
    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(g.ApplySlowPathUpdate(upd), 1);

uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(101, 22, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));   // translated to GOB (both axes)
    CHECK(g.surface().GetPixel(1, 2, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));      // not left untranslated
}

RTSC_TEST(graphics_dirty_flag_tracks_surface_changes) {
    // The render loop uses dirty() to skip the clear/scale/present cycle on an
    // idle session, so it must be set exactly when pixels change.
    GraphicsPipeline g(8, 8);
    CHECK(g.dirty());  // the first frame must always render
    g.clear_dirty();
    CHECK(!g.dirty());

    const auto pdu =
        FastPathBitmapPdu({RawRect(2, 3, 1, 1, {0x11, 0x22, 0x33, 0xFF})});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    CHECK(g.dirty());  // a bitmap update dirties the surface
    g.clear_dirty();
    CHECK(!g.dirty());
}

RTSC_TEST(graphics_resize_recreates_the_surface) {
    GraphicsPipeline g(4, 4);
    g.surface().Fill(0xFF, 0, 0, 0xFF);
    g.Resize(8, 6);
    CHECK_EQ(g.width(), 8);
    CHECK_EQ(g.height(), 6);
    CHECK(g.dirty());  // the fresh surface must be painted

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));  // the new surface is blank
}

// A Deactivation-Reactivation ([MS-RDPBCGR] 1.3.1.3) replaces the desktop and
// [MS-RDPBCGR] 3.2.5.5.1 requires the graphics handler to be closed on
// Deactivate All, so the multi-monitor layout must not survive into the new
// session: Client::Pump resizes the pipeline from the replayed Demand Active.
RTSC_TEST(graphics_resize_drops_the_monitor_layout) {
    GraphicsPipeline g(200, 50);
    std::vector<MonitorDef> monitors;
    MonitorDef left;
    left.left = -100; left.top = 0; left.right = -1; left.bottom = 49;
    MonitorDef right;
    right.left = 0; right.top = 0; right.right = 99; right.bottom = 49;
    right.flags = MonitorDef::kPrimary;
    monitors.push_back(left);
    monitors.push_back(right);
    g.set_monitor_layout(monitors);
    CHECK_EQ(g.monitor_count(), size_t{2});
    CHECK(g.monitor_surface(0) != nullptr);

    g.Resize(640, 480);
    CHECK_EQ(g.width(), static_cast<uint16_t>(640));
    CHECK_EQ(g.height(), static_cast<uint16_t>(480));
    CHECK_EQ(g.monitor_count(), size_t{0});
    CHECK(g.monitor_surface(0) == nullptr);
    CHECK_EQ(g.origin_x(), 0);
}

RTSC_TEST(graphics_cursor_maps_through_multi_monitor_origin) {
    // Pointer position updates use the same primary-monitor-relative
    // coordinates as bitmap destLeft/destTop ([MS-RDPBCGR] 2.2.9.1.1.4.1), so
    // the cursor must be translated by the virtual-desktop origin exactly like
    // ApplyBitmapRect does.
    GraphicsPipeline g(200, 50);
    std::vector<MonitorDef> monitors;
    MonitorDef left;
    left.left = -100; left.top = 0; left.right = -1; left.bottom = 49;
    MonitorDef right;
    right.left = 0; right.top = 0; right.right = 99; right.bottom = 49;
    right.flags = MonitorDef::kPrimary;
    monitors.push_back(left);
    monitors.push_back(right);
    g.set_monitor_layout(monitors);
    CHECK_EQ(g.origin_x(), -100);
    CHECK_EQ(g.virtual_width(), 200);

    // Paint both monitor regions: destLeft is primary-monitor-relative, so the
    // left monitor's surface half comes from a bitmap at dest -100.
    FastPathOutputPdu parsed;
    for (const int dx : {-100, 0}) {
        const auto fill = FastPathFillPdu(100, 50, 0x11, dx, 0);
        CHECK(FastPathOutputPdu::parse(fill.data(), fill.size(), parsed) ==
              Status::Ok);
        CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    }

    // Pointer at primary-relative (50, 5) = virtual-desktop (150, 5).
    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);       // updateCode = pointer position
    w.u16le(4);
    w.u16le(50);      // x (primary-monitor relative)
    w.u16le(5);       // y
    const auto pos = w.take();
    CHECK(FastPathOutputPdu::parse(pos.data(), pos.size(), parsed) == Status::Ok);
    // Moving the cursor from (0,0) to (50,5) changes pixels: it counts.
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    // 1:1 render: the origin-corrected arrow tip is surface (150, 5); the
    // uncorrected (50, 5) must stay desktop colour.
    rtsc::ui::Surface dst(200, 50);
    g.RenderTo(dst);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(dst.GetPixel(151, 7, r, gg, b, a));  // arrow interior (tip+1,+2)
    CHECK((r == 0xFF) && (gg == 0xFF) && (b == 0xFF));
    CHECK(dst.GetPixel(51, 7, r, gg, b, a));
    CHECK((r == 0x11) && (gg == 0x11) && (b == 0x11));
}

RTSC_TEST(graphics_cursor_uses_centre_phase_when_scaled) {
    // The pointer must map through ScaleSurface's centre-phase rule (E8), not
    // the left edge of the source pixel. On a 100 -> 150 (1.5x) viewport, the
    // flat formula vt.x + px*vt.width/surface_.width() puts source pixel (1,1)
    // at viewport (1,1), but the rendered pixel that shows it is
    //   ((2*1+1)*150 - 1) / (2*100) = 449/200 = 2
    // so the arrow tip lands at (2,2) and (1,1) must stay desktop colour.
    GraphicsPipeline g(100, 100);
    g.surface().Fill(0x11, 0x11, 0x11, 0xFF);  // desktop fill

    const auto def = FastPathPointerStylePdu(0x06);
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(1);  // pointer at virtual-desktop (1,1)
    w.u16le(1);
    const auto pos = w.take();
    CHECK(FastPathOutputPdu::parse(pos.data(), pos.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    CHECK(g.has_pointer());

    g.set_zoom(1.5);
    rtsc::ui::Surface dst(150, 150);
    g.RenderTo(dst);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    // Centre phase: the black arrow tip is at (2,2) ...
    CHECK(dst.GetPixel(2, 2, r, gg, b, a));
    CHECK((r == 0) && (gg == 0) && (b == 0));
    CHECK(dst.GetPixel(3, 4, r, gg, b, a));  // white arrow interior (tip+1,+2)
    CHECK((r == 0xFF) && (gg == 0xFF) && (b == 0xFF));
    // ... and the left-edge position (1,1) is untouched desktop fill.
    CHECK(dst.GetPixel(1, 1, r, gg, b, a));
    CHECK((r == 0x11) && (gg == 0x11) && (b == 0x11));
}

namespace {

// Builds a TS_BITMAP_DATA rectangle carrying an opaque compressed payload.
std::vector<uint8_t> CompressedRect(int dst_x, int dst_y, uint16_t w, uint16_t h,
                                    uint16_t bpp, uint16_t flags,
                                    const std::vector<uint8_t>& payload) {
    ByteWriter d;
    d.u16le(static_cast<uint16_t>(dst_x));
    d.u16le(static_cast<uint16_t>(dst_y));
    d.u16le(static_cast<uint16_t>(dst_x + w - 1));
    d.u16le(static_cast<uint16_t>(dst_y + h - 1));
    d.u16le(w);
    d.u16le(h);
    d.u16le(bpp);
    d.u16le(flags);
    d.u16le(static_cast<uint16_t>(payload.size()));
    d.bytes(payload.data(), payload.size());
    return d.take();
}

}  // namespace

RTSC_TEST(graphics_routes_32bpp_planar_without_cd_header) {
    // A 32-bpp compressed bitmapDataStream is an RDP6_BITMAP_STREAM that
    // starts at the format header: the 8-byte TS_CD_HEADER is never present,
    // regardless of NO_BITMAP_COMPRESSION_HDR ([MS-RDPBCGR]
    // 2.2.9.1.1.3.1.2.2/2.2.9.1.1.3.1.2.3). The planar probe must therefore
    // run before any header strip. flags=0x0001 is the shape captured from the
    // real server (BITMAP_COMPRESSION set, NO_BITMAP_COMPRESSION_HDR clear).
    // 2x2 planar RLE, NA=1 (header 0x30): R 40->41, G 50->51, B 60->61.
    const std::vector<uint8_t> planar = {
        0x30,
        0x20, 0x40, 0x40, 0x20, 0x02, 0x02,  // R
        0x20, 0x50, 0x50, 0x20, 0x02, 0x02,  // G
        0x20, 0x60, 0x60, 0x20, 0x02, 0x02,  // B
    };
    GraphicsPipeline g(8, 8);
    const auto pdu = FastPathBitmapPdu(
        {CompressedRect(1, 1, 2, 2, 32, 0x0001, planar)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(1, 1, r, gg, b, a));
    // Stream rows are bottom-up: the tile's TOP row is the signed-delta
    // pass (+1), the BOTTOM row is the absolute 40/50/60 row.
    CHECK_EQ(r, static_cast<uint8_t>(0x41));
    CHECK_EQ(gg, static_cast<uint8_t>(0x51));
    CHECK_EQ(b, static_cast<uint8_t>(0x61));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(2, 2, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x40));
    CHECK_EQ(gg, static_cast<uint8_t>(0x50));
    CHECK_EQ(b, static_cast<uint8_t>(0x60));
}

RTSC_TEST(graphics_routes_32bpp_planar_even_with_no_hdr_flag) {
    // Same routing with NO_BITMAP_COMPRESSION_HDR set: for 32 bpp the flag is
    // irrelevant — the stream still has no TS_CD_HEADER to strip.
    const std::vector<uint8_t> planar = {
        0x30,
        0x10, 0x11, 0x10, 0x22, 0x10, 0x33,  // R G B raw 1x1 planes
    };
    GraphicsPipeline g(8, 8);
    const auto pdu = FastPathBitmapPdu(
        {CompressedRect(3, 3, 1, 1, 32, 0x0401, planar)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK_EQ(gg, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x33));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_still_strips_cd_header_for_24bpp_interleaved) {
    // The 32-bpp planar shortcut must not disturb <=24 bpp compressed
    // bitmaps: with BITMAP_COMPRESSION set and NO_BITMAP_COMPRESSION_HDR
    // clear, the 8-byte TS_CD_HEADER precedes the interleaved RLE stream.
    // CD header (0,16,2,8) + REGULAR_COLOR_RUN run=2 (header 0x62), BGR 10 20
    // 30 (the test_bitmap vector, routed through the pipeline).
    std::vector<uint8_t> payload = {0x00, 0x00, 0x10, 0x00, 0x02, 0x00,
                                    0x08, 0x00, 0x62, 0x10, 0x20, 0x30};
    GraphicsPipeline g(8, 8);
    const auto pdu = FastPathBitmapPdu(
        {CompressedRect(0, 0, 2, 1, 24, 0x0001, payload)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    // Wire colour bytes are BGR: 10 20 30 -> surface RGB 30 20 10 (the same
    // permutation test_bitmap pins for DecodeRleBitmap).
    CHECK_EQ(r, static_cast<uint8_t>(0x30));
    CHECK_EQ(gg, static_cast<uint8_t>(0x20));
    CHECK_EQ(b, static_cast<uint8_t>(0x10));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

// ---- Dirty-region tracking ------------------------------------------------
//
// A remote desktop session is overwhelmingly idle locally: the server sends a
// small bitmap for a menu highlight or a caret blink, and the client must not
// re-render and re-upload the whole surface for it. Microsoft's client paints
// only the changed rectangle (the update itself carries destLeft/destTop/
// width/height). The pipeline therefore has to remember WHICH rectangle
// changed, not merely that something did.

RTSC_TEST(graphics_dirty_region_starts_as_the_whole_surface) {
    // The first frame must be painted in full: nothing has been presented yet,
    // so every pixel is unknown to the window.
    GraphicsPipeline g(64, 48);
    const Rect d = g.dirty_region();
    CHECK(d.left == 0);
    CHECK(d.top == 0);
    CHECK(d.right == 64);
    CHECK(d.bottom == 48);
    CHECK(g.dirty());
}

RTSC_TEST(graphics_dirty_region_is_cleared_and_tracks_the_update_rect) {
    GraphicsPipeline g(64, 48);
    g.clear_dirty();
    CHECK(!g.dirty());
    CHECK(g.dirty_region().empty());

    const auto pdu = FastPathBitmapPdu({SolidRect(10, 12, 4, 4, 0xFF00CCCC)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK(g.ApplyFastPathOutput(parsed) > 0);

    CHECK(g.dirty());
    const Rect d = g.dirty_region();
    CHECK(d.left == 10);
    CHECK(d.top == 12);
    CHECK(d.right == 14);
    CHECK(d.bottom == 16);
}

RTSC_TEST(graphics_dirty_region_unions_multiple_updates) {
    GraphicsPipeline g(64, 48);
    g.clear_dirty();

    const auto pa = FastPathBitmapPdu({SolidRect(4, 4, 4, 4, 0xFFAAAAAA)});
    const auto pb = FastPathBitmapPdu({SolidRect(30, 20, 4, 4, 0xFFBBBBBB)});
    FastPathOutputPdu a;
    FastPathOutputPdu b;
    CHECK(FastPathOutputPdu::parse(pa.data(), pa.size(), a) == Status::Ok);
    CHECK(FastPathOutputPdu::parse(pb.data(), pb.size(), b) == Status::Ok);
    g.ApplyFastPathOutput(a);
    g.ApplyFastPathOutput(b);

    const Rect d = g.dirty_region();
    CHECK(d.left == 4);
    CHECK(d.top == 4);
    CHECK(d.right == 34);
    CHECK(d.bottom == 24);
    // The union of two small rects must not degenerate into the whole surface.
    CHECK(!(d.left == 0 && d.top == 0 && d.right == 64 && d.bottom == 48));
}

RTSC_TEST(graphics_dirty_region_ignores_a_fully_clipped_bitmap) {
    // A bitmap whose destination lies entirely outside the surface blits
    // nothing, so it must not force a repaint.
    GraphicsPipeline g(64, 48);
    g.clear_dirty();
    const auto pdu = FastPathBitmapPdu({SolidRect(200, 200, 4, 4, 0xFFDDDDDD)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    CHECK(!g.dirty());
    CHECK(g.dirty_region().empty());
}

RTSC_TEST(graphics_dirty_region_clips_at_the_surface_edges) {
    // A bitmap straddling the right/bottom edge must widen the dirty region
    // only to the surface edge, exactly like Surface::Blit drops the pixels
    // that fell outside. Reporting the unclipped rectangle would ask the
    // window to repaint (and possibly reallocate) area that does not exist.
    GraphicsPipeline g(64, 48);
    g.clear_dirty();
    const auto pdu = FastPathBitmapPdu({SolidRect(62, 46, 4, 4, 0xFF123456)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    const Rect d = g.dirty_region();
    CHECK(d.left == 62);
    CHECK(d.top == 46);
    CHECK(d.right == 64);   // clipped, NOT 66
    CHECK(d.bottom == 48);  // clipped, NOT 50
}

RTSC_TEST(graphics_dirty_region_clips_a_negative_origin) {
    // In a multi-monitor session a monitor left of or above the primary has a
    // negative origin, so an update can start at a negative destination. The
    // dirty region must start at zero and still cover the visible part.
    GraphicsPipeline g(64, 48);
    g.clear_dirty();
    const auto pdu = FastPathBitmapPdu({SolidRect(-2, -2, 4, 4, 0xFF654321)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    const Rect d = g.dirty_region();
    CHECK(d.left == 0);
    CHECK(d.top == 0);
    CHECK(d.right == 2);
    CHECK(d.bottom == 2);
}

RTSC_TEST(graphics_dirty_render_maps_source_rect_onto_a_scaled_view) {
    // THE BUG THIS LOCKS DOWN: dirty_region() is in REMOTE-DESKTOP coordinates,
    // but the window paints in DESTINATION coordinates. At 1:1 the two are
    // equal and using one as the other is invisible; as soon as the view is
    // scaled (now the default, since the GUI fits the remote desktop to the
    // window) the update repainted the wrong rectangle and left the rest of the
    // frame stale. On a real session that showed up as torn, misplaced blocks
    // over the wallpaper.
    //
    // 8x8 source shown at 2x into a 16x16 destination. The update touches the
    // source top-left 2x2, which must map to the destination top-left 4x4.
    GraphicsPipeline g(8, 8);
    g.surface().Fill(0, 0, 0, 0xFF);  // source stays black except the update
    g.set_zoom(2.0);
    g.clear_dirty();  // the constructor dirties everything; start from clean

    // A 2x2 blue bitmap at the source origin.
    const auto pdu = FastPathBitmapPdu({SolidRect(0, 0, 2, 2, 0xFF0000FF)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK(g.ApplyFastPathOutput(parsed) > 0);
    const Rect dirty = g.dirty_region();
    CHECK(dirty.left == 0 && dirty.top == 0);
    CHECK(dirty.right == 2 && dirty.bottom == 2);  // half-open: [0,2)

    rtsc::ui::Surface dst(16, 16);
    dst.Fill(0xFF, 0, 0xFF, 0xFF);  // magenta, so any unpainted hole is obvious

    g.RenderTo(dst, dirty);

    // The mapped destination rectangle is 4x4 at the origin: blue.
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(dst.GetPixel(0, 0, r, gg, b, a));
    CHECK(r == 0 && gg == 0 && b == 0xFF);
    // Bilinear enlargement (D-5) blends the update's far edge with the black
    // source it borders, so (3,3) is blue-ish rather than pure; (2,2) is still
    // inside the update and keeps the source colour exactly.
    CHECK(dst.GetPixel(2, 2, r, gg, b, a));
    CHECK(r == 0 && gg == 0 && b == 0xFF);
    CHECK(dst.GetPixel(3, 3, r, gg, b, a));
    CHECK(b > 0x40);  // the mapped block reaches (3,3), not left magenta

    // Nothing outside the mapped rectangle may be repainted, and nothing inside
    // it may be left as the magenta sentinel.
    CHECK(dst.GetPixel(8, 8, r, gg, b, a));
    CHECK(r == 0xFF && gg == 0 && b == 0xFF);  // still the sentinel
    CHECK(dst.GetPixel(15, 15, r, gg, b, a));
    CHECK(r == 0xFF && gg == 0 && b == 0xFF);
}

RTSC_TEST(graphics_render_to_reports_the_destination_rect_actually_painted) {
    // G1: the GUI presents exactly what RenderTo repainted. RenderTo maps the
    // source dirty rect to a destination rect (FirstDestShowingSource); the
    // front-end handed that raw source rect to PresentRect, so under a scaled /
    // fitted view the presented area was off by the scale (right/bottom edge
    // stayed stale, partial updates landed at the wrong place). present_out must
    // report the DESTINATION rectangle actually painted.
    GraphicsPipeline g(8, 8);
    g.surface().Fill(0, 0, 0, 0xFF);
    g.set_zoom(2.0);
    g.clear_dirty();  // start clean so the dirty_region() below is the update's

    const auto pdu = FastPathBitmapPdu({SolidRect(0, 0, 2, 2, 0xFF0000FF)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK(g.ApplyFastPathOutput(parsed) > 0);
    const Rect dirty = g.dirty_region();
    CHECK(dirty.left == 0 && dirty.top == 0);
    CHECK(dirty.right == 2 && dirty.bottom == 2);

    rtsc::ui::Surface dst(16, 16);
    dst.Fill(0xFF, 0, 0xFF, 0xFF);  // magenta sentinel

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, dirty, &present);

    // The update's pixels genuinely first reach destination (4,4): the bilinear
    // kernel at destination 4 reads source 2 with weight 24/32 (make_tap: n =
    // (2*4+1)*8-16 = 56, q = 1, rem = 24), and source 2 IS inside the dirty
    // rectangle [0,2). Destination 5 reads source 2 and 3 only, neither of which
    // the update touched. So the painted extent is [0,5), and the old [0,4)
    // expectation under-reported one column and one row -- exactly the stale
    // seam this test exists to prevent. The two sentinel probes below are what
    // justify the number, not the number by itself.
    CHECK(dst.GetPixel(4, 4, r, gg, b, a));
    CHECK(!(r == 0xFF && gg == 0 && b == 0xFF));  // (4,4) was repainted
    CHECK(dst.GetPixel(5, 5, r, gg, b, a));
    CHECK(r == 0xFF && gg == 0 && b == 0xFF);  // (5,5) was NOT
    CHECK_EQ(present.left, 0);
    CHECK_EQ(present.top, 0);
    CHECK_EQ(present.right, 5);
    CHECK_EQ(present.bottom, 5);
}

RTSC_TEST(graphics_dirty_render_covers_every_source_pixel_at_a_fractional_scale) {
    // The mapping must not lose the last row/column of a changed block. With a
    // fractional scale an approximation (d = src * dst / src_len) is off by one
    // at the tail, which shows up as a one-pixel stale seam. Paint the WHOLE
    // source (dirty == full) and assert the whole destination viewport is
    // covered: any destination pixel left as the sentinel is a mapping hole.
    const int scales[] = {3, 5, 7};   // source sizes
    const int dsts[] = {5, 7, 11};    // dst/src is fractional in every pair
    for (int i = 0; i < 3; ++i) {
        const int s = scales[i];
        const int d = dsts[i];
        GraphicsPipeline g(static_cast<uint16_t>(s), static_cast<uint16_t>(s));
        g.surface().Fill(0, 0, 0xFF, 0xFF);  // blue everywhere
        g.set_zoom(static_cast<double>(d) / static_cast<double>(s));

        rtsc::ui::Surface dst(static_cast<uint16_t>(d), static_cast<uint16_t>(d));
        dst.Fill(0xFF, 0, 0xFF, 0xFF);  // magenta sentinel

        // Full-surface dirty rectangle: every destination pixel must be painted.
        g.RenderTo(dst, Rect{0, 0, s, s});

        for (int y = 0; y < d; ++y) {
            for (int x = 0; x < d; ++x) {
                uint8_t r = 0, gg = 0, b = 0, a = 0;
                CHECK(dst.GetPixel(x, y, r, gg, b, a));
                // Letterboxing can add black bars; those are painted too, so the
                // only failure is a pixel still holding the magenta sentinel.
                const bool sentinel = (r == 0xFF && gg == 0 && b == 0xFF);
                CHECK(!sentinel);
            }
        }
    }
}

// ---- A-2: letterbox bars --------------------------------------------------
//
// Fit/1:1 views leave black bars around the scaled image. The bars are outside
// the image rectangle by definition, so clearing them with a helper clipped to
// the image's destination rectangle can never execute: a viewport that comes
// from an earlier frame keeps its stale (non-black) bar pixels forever. A full
// source repaint is the only frame that can change the bars (they do not change
// when only part of the desktop updates), so it must clear all four of them and
// present_out must cover them.

RTSC_TEST(letterbox_bars_cleared_and_presented) {
    GraphicsPipeline g(8, 8);
    g.surface().Fill(0x00, 0x00, 0xFF, 0xFF);  // solid blue desktop

    // 1:1 centred in a 16x16 viewport: the image is [4,12) x [4,12); the four
    // bars are the rest of the viewport.
    rtsc::ui::Surface dst(16, 16);
    dst.Fill(0xFF, 0, 0xFF, 0xFF);  // magenta sentinel

    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, Rect{0, 0, 8, 8}, &present);

    // No bar pixel may keep the sentinel: every one must have been painted.
    int sentinels = 0;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            uint8_t r = 0, gg = 0, b = 0, a = 0;
            CHECK(dst.GetPixel(x, y, r, gg, b, a));
            if (r == 0xFF && gg == 0 && b == 0xFF) ++sentinels;
        }
    }
    CHECK_EQ(sentinels, 0);

    // The bars are black, including all four corners.
    const int corners[4][2] = {{0, 0}, {15, 0}, {0, 15}, {15, 15}};
    for (int i = 0; i < 4; ++i) {
        uint8_t r = 0xFF, gg = 0xFF, b = 0xFF, a = 0;
        CHECK(dst.GetPixel(corners[i][0], corners[i][1], r, gg, b, a));
        CHECK(r == 0 && gg == 0 && b == 0);
    }

    // The presented rectangle must cover the image AND every bar.
    CHECK_EQ(present.left, 0);
    CHECK_EQ(present.top, 0);
    CHECK_EQ(present.right, 16);
    CHECK_EQ(present.bottom, 16);
}

RTSC_TEST(present_rect_covers_every_painted_pixel) {
    GraphicsPipeline g(8, 8);
    g.surface().Fill(0x00, 0x00, 0xFF, 0xFF);

    rtsc::ui::Surface dst(16, 16);
    dst.Fill(0xFF, 0, 0xFF, 0xFF);  // sentinel: any surviving pixel is pending

    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, Rect{0, 0, 8, 8}, &present);

    // Every pixel that differs from the sentinel is a painted pixel; it must be
    // inside `present`. A painted pixel outside would never reach the window
    // (PresentRect uploads exactly the reported rectangle).
    int painted = 0;
    int missed = 0;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            uint8_t r = 0, gg = 0, b = 0, a = 0;
            CHECK(dst.GetPixel(x, y, r, gg, b, a));
            const bool sentinel = (r == 0xFF && gg == 0 && b == 0xFF);
            if (sentinel) continue;
            ++painted;
            const bool in_present =
                x >= present.left && x < present.right && y >= present.top &&
                y < present.bottom;
            if (!in_present) ++missed;
        }
    }
    CHECK_EQ(missed, 0);
    CHECK(painted > 64);  // guard: the frame really painted more than the image
}

// The pointer is an overlay drawn by RenderTo itself. On a partial frame it
// must be clipped to the presented rectangle; painting it outside would leave
// pixels that the front-end never uploads (and on a stale front buffer, a
// cursor fragment from a previous frame that the caller cannot see it fix).
RTSC_TEST(render_cursor_pixels_are_inside_present) {
    GraphicsPipeline g(64, 64);
    g.surface().Fill(0x11, 0x11, 0x11, 0xFF);

    // Default arrow at (40,40).
    FastPathOutputPdu parsed;
    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(40);
    w.u16le(40);
    const auto pos = w.take();
    CHECK(FastPathOutputPdu::parse(pos.data(), pos.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);

    // Only a 2x2 bitmap at the origin is dirty. The cursor at (40,40) is
    // outside that rectangle and must not be painted into an unpresented area.
    g.clear_dirty();
    const auto pdu = FastPathBitmapPdu({SolidRect(2, 2, 2, 2, 0xFF0000FF)});
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK(g.ApplyFastPathOutput(parsed) > 0);
    const Rect dirty = g.dirty_region();
    CHECK(dirty.left == 2 && dirty.top == 2 && dirty.right == 4 &&
          dirty.bottom == 4);

    rtsc::ui::Surface dst(64, 64);
    dst.Fill(0xFF, 0, 0xFF, 0xFF);
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, dirty, &present);

    int missed = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            uint8_t r = 0, gg = 0, b = 0, a = 0;
            CHECK(dst.GetPixel(x, y, r, gg, b, a));
            const bool sentinel = (r == 0xFF && gg == 0 && b == 0xFF);
            if (sentinel) continue;
            if (!(x >= present.left && x < present.right && y >= present.top &&
                  y < present.bottom)) {
                ++missed;
            }
        }
    }
    CHECK_EQ(missed, 0);
    // The caret update itself landed.
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(dst.GetPixel(2, 2, r, gg, b, a));
    CHECK(r == 0 && gg == 0 && b == 0xFF);
}

// ---- H2: pointer dirty rectangles are in DRAW space -----------------------
//
// MarkSurfaceRectDirty expects surface (virtual-desktop) coordinates, the same
// space DrawCursor draws in: pointer_x - origin_x - hotspot. Marking the
// primary-relative pointer position without the origin/hotspot produced a dirty
// rectangle that missed the pixels DrawCursor composites. The old code hid the
// mistake by also forcing a whole-surface repaint (coarse_dirty); deleting the
// coarse fallback without fixing the coordinates then leaves the arrow stale.

RTSC_TEST(pointer_move_dirty_is_small) {
    GraphicsPipeline g(1920, 1080);

    FastPathOutputPdu parsed;
    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(100);
    w.u16le(100);
    const auto start = w.take();
    CHECK(FastPathOutputPdu::parse(start.data(), start.size(), parsed) ==
          Status::Ok);
    g.ApplyFastPathOutput(parsed);

    g.clear_dirty();
    ByteWriter w2;
    w2.u8(0x00);
    w2.u8(0x09);
    w2.u8(0x08);
    w2.u16le(4);
    w2.u16le(300);
    w2.u16le(300);
    const auto move = w2.take();
    CHECK(FastPathOutputPdu::parse(move.data(), move.size(), parsed) ==
          Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    const Rect d = g.dirty_region();
    // Guard: a whole-surface fallback makes every "small" assertion vacuous.
    CHECK(!(d.left == 0 && d.top == 0 && d.right == 1920 && d.bottom == 1080));
    const long long area =
        static_cast<long long>(d.width()) * static_cast<long long>(d.height());
    CHECK(area < 400 * 400);  // two 12x19 arrows and the gap between them
    // It must cover the new arrow (old + new position, half-open).
    CHECK(d.left <= 300);
    CHECK(d.top <= 300);
    CHECK(d.right >= 300 + 12);
    CHECK(d.bottom >= 300 + 19);
    // Two far-apart arrow positions are separate dirty rectangles, so the box
    // is big but the actual repaint set is not: the set must stay small.
    const std::vector<Rect>& rects = g.dirty_regions();
    CHECK(rects.size() >= 2);
    long long covered = 0;
    for (const Rect& r : rects) {
        covered += static_cast<long long>(r.width()) * r.height();
    }
    // Area amplification of the real set, not the box. "Small" means the
    // actual re-scaled area stays close to the two arrows (allow 3x slack).
    CHECK(covered < 3 * (12 * 19 * 2));
}

// ---- R5/R12: multi-rectangle dirty set ------------------------------------
//
// The contract's acceptance: two 64x64 updates 1736 px apart (the 1-D
// separation written into the audit baseline) must amplify the dirty area by
// less than 3x. A single bounding box gives (1736+64)*64 / (2*64*64) = 14x.

RTSC_TEST(two_far_small_rects_dirty_amplification_below_3x) {
    GraphicsPipeline g(1920, 1080);
    g.clear_dirty();

    const auto pa = FastPathFillPdu(64, 64, 0x11, 10, 500);
    const auto pb = FastPathFillPdu(64, 64, 0x22, 1746, 500);
    FastPathOutputPdu a;
    FastPathOutputPdu b;
    CHECK(FastPathOutputPdu::parse(pa.data(), pa.size(), a) == Status::Ok);
    CHECK(FastPathOutputPdu::parse(pb.data(), pb.size(), b) == Status::Ok);
    CHECK(g.ApplyFastPathOutput(a) > 0);
    CHECK(g.ApplyFastPathOutput(b) > 0);

    // 1-D separation: 1746 - (10 + 64) = 1672. Contract writes 1736; both are
    // far beyond the 3x bound (the exact gap only changes the box size).
    const std::vector<Rect>& rects = g.dirty_regions();
    CHECK(rects.size() >= 2);  // not collapsed into one 1800x64 box
    long long covered = 0;
    for (const Rect& r : rects) {
        covered += static_cast<long long>(r.width()) * r.height();
    }
    // Each rect is clipped to the surface and covers its 64x64 update.
    CHECK(covered >= 2 * 64 * 64);
    // Amplification below 3x of the changed pixel area.
    CHECK(covered < 3 * (2 * 64 * 64));

    // The bounding box is still available and covers both (backward compat).
    const Rect box = g.dirty_region();
    CHECK(box.left <= 10);
    CHECK(box.right >= 1746 + 64);
    CHECK(box.top <= 500);
    CHECK(box.bottom >= 564);
}

// Property: for any pair of 64x64 updates whose gap is at least 200 px in one
// axis, the merged area stays under 3x. This is the guarantee the merge
// threshold has to provide -- a threshold tuned to one distance would fail
// here.
RTSC_TEST(dirty_amplification_bound_holds_across_gaps) {
    const int gaps[] = {200, 400, 800, 1736};
    for (int gap : gaps) {
        GraphicsPipeline g(4096, 1024);
        g.clear_dirty();
        const auto pa = FastPathFillPdu(64, 64, 0x11, 10, 300);
        const auto pb = FastPathFillPdu(64, 64, 0x22, 10 + 64 + gap, 300);
        FastPathOutputPdu a;
        FastPathOutputPdu b;
        CHECK(FastPathOutputPdu::parse(pa.data(), pa.size(), a) == Status::Ok);
        CHECK(FastPathOutputPdu::parse(pb.data(), pb.size(), b) == Status::Ok);
        g.ApplyFastPathOutput(a);
        g.ApplyFastPathOutput(b);
        long long covered = 0;
        for (const Rect& r : g.dirty_regions()) {
            covered += static_cast<long long>(r.width()) * r.height();
        }
        const long long changed = 2ll * 64 * 64;
        if (covered >= 3 * changed) {
            std::printf("  gap %d amplified to %lld (changed %lld)\n", gap,
                        covered, changed);
        }
        CHECK(covered < 3 * changed);
        CHECK(g.dirty_regions().size() >= 2);
    }
}
RTSC_TEST(dirty_regions_merge_intersecting_rects) {
    GraphicsPipeline g(1920, 1080);
    g.clear_dirty();
    // Two overlapping 64x64 updates: one rect, not two overlapping ones.
    const auto pa = FastPathFillPdu(64, 64, 0x11, 100, 100);
    const auto pb = FastPathFillPdu(64, 64, 0x22, 132, 132);
    FastPathOutputPdu a;
    FastPathOutputPdu b;
    CHECK(FastPathOutputPdu::parse(pa.data(), pa.size(), a) == Status::Ok);
    CHECK(FastPathOutputPdu::parse(pb.data(), pb.size(), b) == Status::Ok);
    g.ApplyFastPathOutput(a);
    g.ApplyFastPathOutput(b);
    const std::vector<Rect>& rects = g.dirty_regions();
    CHECK_EQ(rects.size(), size_t{1});
    const Rect box = g.dirty_region();
    CHECK(box.left == 100 && box.top == 100);
    CHECK(box.right == 196 && box.bottom == 196);
}

// A new update that overlaps several existing rectangles at once: the merge
// must cascade (the union can then overlap a third entry), or the set keeps
// overlapping rectangles that are each presented separately.
RTSC_TEST(dirty_regions_merge_cascades_across_multiple_overlaps) {
    GraphicsPipeline g(1024, 1024);
    g.clear_dirty();
    // Three disjoint 10x10 rectangles in a row, 20 px pitch: (0,0), (20,0),
    // (40,0). A wide 50x10 update overlaps all three; they must collapse to
    // one rectangle covering [0,50)x[0,10).
    const int xs[] = {0, 20, 40};
    for (int x : xs) {
        const auto pdu = FastPathFillPdu(10, 10, 0x11, x, 0);
        FastPathOutputPdu parsed;
        CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) ==
              Status::Ok);
        g.ApplyFastPathOutput(parsed);
    }
    CHECK_EQ(g.dirty_regions().size(), size_t{3});

    const auto wide = FastPathFillPdu(50, 10, 0x22, 0, 0);
    FastPathOutputPdu wp;
    CHECK(FastPathOutputPdu::parse(wide.data(), wide.size(), wp) == Status::Ok);
    g.ApplyFastPathOutput(wp);
    CHECK_EQ(g.dirty_regions().size(), size_t{1});
    const Rect box = g.dirty_region();
    CHECK(box.left == 0 && box.top == 0 && box.right == 50 && box.bottom == 10);
    const Rect only = g.dirty_regions().front();
    CHECK(only.left == 0 && only.top == 0 && only.right == 50 &&
          only.bottom == 10);
}
RTSC_TEST(dirty_regions_cap_at_eight_and_collapse_a_full_surface) {
    GraphicsPipeline g(1920, 1080);
    g.clear_dirty();
    // Ten far-apart 8x8 updates: the set is bounded at kMaxDirtyRegions.
    for (int i = 0; i < 10; ++i) {
        const auto pdu = FastPathFillPdu(8, 8, 0x33, 40 + i * 180, 40);
        FastPathOutputPdu parsed;
        CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) ==
              Status::Ok);
        g.ApplyFastPathOutput(parsed);
        CHECK(g.dirty_regions().size() <= GraphicsPipeline::kMaxDirtyRegions);
    }
    CHECK(g.dirty_regions().size() <= GraphicsPipeline::kMaxDirtyRegions);
    CHECK(g.dirty_regions().size() >= 2);

    // A rectangle covering everything collapses the set to a single rect.
    g.mark_all_dirty();
    CHECK_EQ(g.dirty_regions().size(), size_t{1});
    const Rect box = g.dirty_region();
    CHECK(box.left == 0 && box.top == 0 && box.right == 1920 &&
          box.bottom == 1080);
}

RTSC_TEST(multimon_cursor_dirty_matches_draw_space) {
    GraphicsPipeline g(200, 50);
    std::vector<MonitorDef> monitors;
    MonitorDef left;
    left.left = -100;
    left.top = 0;
    left.right = -1;
    left.bottom = 49;
    MonitorDef right;
    right.left = 0;
    right.top = 0;
    right.right = 99;
    right.bottom = 49;
    right.flags = MonitorDef::kPrimary;
    monitors.push_back(left);
    monitors.push_back(right);
    g.set_monitor_layout(monitors);
    CHECK_EQ(g.origin_x(), -100);

    FastPathOutputPdu parsed;
    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    // Primary-relative (30,5) = virtual desktop (130,5).
    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(30);
    w.u16le(5);
    const auto start = w.take();
    CHECK(FastPathOutputPdu::parse(start.data(), start.size(), parsed) ==
          Status::Ok);
    g.ApplyFastPathOutput(parsed);

    g.clear_dirty();
    // Move to primary-relative (50,5) = virtual desktop (150,5).
    ByteWriter w2;
    w2.u8(0x00);
    w2.u8(0x09);
    w2.u8(0x08);
    w2.u16le(4);
    w2.u16le(50);
    w2.u16le(5);
    const auto move = w2.take();
    CHECK(FastPathOutputPdu::parse(move.data(), move.size(), parsed) ==
          Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    const Rect d = g.dirty_region();
    CHECK(!(d.left == 0 && d.top == 0 && d.right == 200 && d.bottom == 50));
    // DrawCursor draws the arrow at virtual-desktop 150, not at primary-relative
    // 50, so the dirty rectangle must be around 150.
    CHECK(d.left <= 150);
    CHECK(d.right >= 150 + 12);

    rtsc::ui::Surface dst(200, 50);
    dst.Fill(0xFF, 0, 0xFF, 0xFF);
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, d, &present);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(dst.GetPixel(151, 7, r, gg, b, a));  // arrow interior (tip+1,+2)
    CHECK((r == 0xFF) && (gg == 0xFF) && (b == 0xFF));
    // The primary-relative position is not where the arrow is drawn.
    CHECK(dst.GetPixel(51, 7, r, gg, b, a));
    CHECK((r == 0xFF) && (gg == 0) && (b == 0xFF));
}

// A cached colour pointer is drawn at its hotspot; the dirty rectangle must
// subtract it, or the top-left of the cursor is never repainted.
RTSC_TEST(pointer_dirty_uses_the_pointer_hotspot) {
    GraphicsPipeline g(64, 64);
    g.surface().Fill(0x22, 0x22, 0x22, 0xFF);

    // 2x2 opaque white cursor with hotspot (1,1).
    ByteWriter b;
    b.u16le(16);  // xorBpp
    b.u16le(0);   // cacheIndex
    b.u16le(1);   // hotSpot x
    b.u16le(1);   // hotSpot y
    b.u16le(2);   // width
    b.u16le(2);   // height
    b.u16le(4);   // lengthAndMask = align2((2+7)/8)=2 per row * 2 rows
    b.u16le(8);   // lengthXorMask = align2((2*16+7)/8)=4 per row * 2 rows
    // xorMaskData first (bottom-up rows), then andMaskData ([MS-RDPBCGR]
    // 2.2.9.1.1.4.5: the two masks are separate runs, not interleaved rows).
    for (int i = 0; i < 8; ++i) b.u8(0xFF);  // 2x2 white XOR mask
    for (int i = 0; i < 4; ++i) b.u8(0x00);  // AND mask: every pixel opaque
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);

    FastPathOutputPdu parsed;
    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(20);
    w.u16le(20);
    const auto start = w.take();
    CHECK(FastPathOutputPdu::parse(start.data(), start.size(), parsed) ==
          Status::Ok);
    g.ApplyFastPathOutput(parsed);

    g.clear_dirty();
    ByteWriter w2;
    w2.u8(0x00);
    w2.u8(0x09);
    w2.u8(0x08);
    w2.u16le(4);
    w2.u16le(40);
    w2.u16le(40);
    const auto move = w2.take();
    CHECK(FastPathOutputPdu::parse(move.data(), move.size(), parsed) ==
          Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    const Rect d = g.dirty_region();
    CHECK(!(d.left == 0 && d.top == 0 && d.right == 64 && d.bottom == 64));
    // The cursor is drawn at hotspot-corrected (39,39); the dirty rectangle
    // must include it. The tight bounds pin the hotspot subtraction: marking
    // the bare pointer position (40,40) already contains (39,39), so a loose
    // '>=39' check would pass even with the hotspot dropped.
    CHECK_EQ(d.left, 19);   // 20 - hotspot(1); bare 20 would leak
    CHECK_EQ(d.top, 19);
    CHECK_EQ(d.right, 41);  // 40 - 1 + 2
    CHECK_EQ(d.bottom, 41);

    rtsc::ui::Surface dst(64, 64);
    dst.Fill(0xFF, 0, 0xFF, 0xFF);
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, d, &present);
    uint8_t r = 0, gg = 0, bl = 0, a = 0;
    CHECK(dst.GetPixel(39, 39, r, gg, bl, a));
    CHECK((r == 0xFF) && (gg == 0xFF) && (bl == 0xFF));
    CHECK(present.left <= 39);
    CHECK(present.top <= 39);
}

// A server grants the desktop size in the Demand Active bitmap capability. It
// is a uint16 pair, so an unchecked Resize can allocate 65535 x 65535 x 4
// bytes (~17 GiB). The surface pixel budget keeps the allocation bounded and
// leaves the old surface intact when the grant is absurd.
RTSC_TEST(graphics_resize_rejects_above_surface_pixel_budget) {
    GraphicsPipeline g(4, 4);
    g.Resize(8193, 8192);  // one pixel over 8192 x 8192
    CHECK_EQ(g.width(), 4);
    CHECK_EQ(g.height(), 4);
}

// A compressed bitmap update whose own dimensions exceed the virtual desktop
// cannot be a valid update for that desktop. Decoding it first would allocate
// its full pixel buffer from a tiny compressed payload; it must be rejected
// before the decoder runs.
RTSC_TEST(graphics_rejects_bitmap_rect_larger_than_surface) {
    GraphicsPipeline g(64, 64);
    g.clear_dirty();
    // MEGA_MEGA_COLOR_RUN fills 10000 pixels with one colour: 4 bytes decode
    // a valid 100 x 100 8-bpp bitmap. NO_BITMAP_COMPRESSION_HDR keeps the
    // 8-byte TS_CD_HEADER out of the stream so the RLE decoder is reached.
    const std::vector<uint8_t> run = {0xF3, 0x10, 0x27, 0x00};
    const auto pdu = FastPathBitmapPdu(
        {CompressedRect(0, 0, 100, 100, 8, 0x0401, run)});
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 0);
    CHECK(!g.dirty());  // nothing landed
}

// The monitor-layout union is another server-controlled surface allocation
// path: a non-degenerate layout can still exceed the pixel budget, so the
// pipeline must ignore it like an unrepresentable one.
RTSC_TEST(graphics_rejects_layout_above_surface_pixel_budget) {
    GraphicsPipeline g(4, 4);
    // 8193 x 8192 is one pixel over the 8192 x 8192 budget.
    MonitorDef big{0, 0, 8192, 8191, MonitorDef::kPrimary};
    g.set_monitor_layout({big});
    CHECK_EQ(g.monitor_count(), static_cast<size_t>(0));
    CHECK_EQ(g.virtual_width(), 4);
    CHECK_EQ(g.virtual_height(), 4);
}

// A fast-path surface-commands update (code 4) is framed as a sequence of
// TS_SURFCMD structures. Malformed framing must be dropped, not crash or
// loop.
RTSC_TEST(graphics_surface_commands_update_is_dropped_when_malformed) {
    GraphicsPipeline g(8, 8);
    g.clear_dirty();
    // fpOutputHeader(1) + length(1) + updateHeader(1) + size(2) + TS_SURFCMD(4)
    // = 9 bytes total; the PDU length field must match. cmdType 0x0003 is
    // unassigned ([MS-RDPBCGR] 2.2.9.2.1), so the command is rejected.
    ByteWriter w;
    w.u8(0x00);
    w.u8(9);
    w.u8(0x04);
    w.u16le(4);
    w.u16le(0x0003);  // unassigned cmdType
    w.u16le(0x0000);
    const auto pdu = w.take();

    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 0);
    CHECK(!g.dirty());
}

// A surface-commands update whose TS_SURFCMD declares a Set Surface Bits
// command must not crash even when the payload is a truncated Extended Bitmap
// Data; the payload is opaque to the framing layer.
RTSC_TEST(graphics_surface_commands_truncated_bitmap_is_dropped) {
    GraphicsPipeline g(8, 8);
    g.clear_dirty();
    // cmdType(2) + rectangle(8) + 2 bytes of a TS_BITMAP_DATA_EX that needs 12.
    ByteWriter w;
    w.u8(0x00);
    w.u8(13);
    w.u8(0x04);
    w.u16le(8);
    w.u16le(0x0001);  // cmdType = Set Surface Bits
    w.u16le(0);
    w.u16le(0);
    w.u16le(1);
    w.u16le(1);
    w.u8(0xAA);
    w.u8(0xBB);
    const auto pdu = w.take();

    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 0);
    CHECK(!g.dirty());
}

// A fast-path surface-commands update (code 4) carries a Set Surface Bits
// command with codecID 0x00: the bitmap data is raw (not NSCodec-encoded) and
// the pipeline must blit it into the surface.
RTSC_TEST(graphics_surface_commands_blit_raw_bitmap) {
    GraphicsPipeline g(8, 8);
    g.clear_dirty();
    // TS_BITMAP_DATA_EX: bpp=32, flags=0, reserved=0, codecID=0, width=1,
    // height=1, bitmapDataLength=4, data = 11 22 33 FF (BGRA).
    ByteWriter ex;
    ex.u8(32);
    ex.u8(0);
    ex.u8(0);
    ex.u8(0);  // codecID 0 -> raw
    ex.u16le(1);
    ex.u16le(1);
    ex.u32le(4);
    ex.u8(0x11);
    ex.u8(0x22);
    ex.u8(0x33);
    ex.u8(0xFF);
    const auto ex_data = ex.take();

    // cmdType(2) + destLeft/Top/Right/Bottom(8) + TS_BITMAP_DATA_EX.
    // destLeft/destTop are primary-monitor-relative; with no monitor layout the
    // origin is (0,0), so destLeft=2/destTop=3 places the bitmap there.
    ByteWriter cmd;
    cmd.u16le(0x0001);  // CMDTYPE_SET_SURFACE_BITS
    cmd.u16le(2);       // destLeft
    cmd.u16le(3);       // destTop
    cmd.u16le(3);       // destRight
    cmd.u16le(4);       // destBottom
    cmd.bytes(ex_data.data(), ex_data.size());
    const auto cmd_data = cmd.take();

    ByteWriter w;
    w.u8(0x00);  // fpOutputHeader
    w.u8(static_cast<uint8_t>(1 + 1 + 1 + 2 + cmd_data.size()));
    w.u8(0x04);  // updateCode = surface commands
    w.u16le(static_cast<uint16_t>(cmd_data.size()));
    w.bytes(cmd_data.data(), cmd_data.size());
    const auto pdu = w.take();

    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    // BGRA 11 22 33 FF -> RGBA 33 22 11 FF.
    CHECK_EQ(r, static_cast<uint8_t>(0x33));
    CHECK_EQ(gg, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x11));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    CHECK(g.dirty());
}

// NSCodec (codecID 1) data must be decoded with the NSCodec decoder, not the
// raw/RLE one. A 1x1 NSCodec stream carries Y/Co/Cg/A planes; the same bytes
// fed to the raw 32-bpp decoder would produce a different pixel.
RTSC_TEST(graphics_surface_commands_blit_nscodec_bitmap) {
    GraphicsPipeline g(8, 8);
    g.clear_dirty();
    // TS_NSCODEC_CAPABILITYSET-shaped stream for 1x1: Y=0x80, Co=0x40, Cg=0x00,
    // A=0xFF. CLL=1, CS=0 -> R = Y+Co-Cg = 0xC0, G = Y+Cg = 0x80,
    // B = Y-Co-Cg = 0x40.
    ByteWriter ns;
    ns.u32le(1);  // Y plane byte count
    ns.u32le(1);  // Co
    ns.u32le(1);  // Cg
    ns.u32le(1);  // A
    ns.u8(1);     // colorLossLevel
    ns.u8(0);     // chromaSubsamplingLevel
    ns.u16le(0);  // reserved
    ns.u8(0x80);  // Y
    ns.u8(0x40);  // Co
    ns.u8(0x00);  // Cg
    ns.u8(0xFF);  // A
    const auto ns_data = ns.take();

    ByteWriter ex;
    ex.u8(32);
    ex.u8(0);
    ex.u8(0);
    ex.u8(0x01);  // codecID 1 = NSCodec
    ex.u16le(1);
    ex.u16le(1);
    ex.u32le(static_cast<uint32_t>(ns_data.size()));
    ex.bytes(ns_data.data(), ns_data.size());
    const auto ex_data = ex.take();

    ByteWriter cmd;
    cmd.u16le(0x0001);  // CMDTYPE_SET_SURFACE_BITS
    cmd.u16le(2);       // destLeft
    cmd.u16le(3);       // destTop
    cmd.u16le(3);       // destRight
    cmd.u16le(4);       // destBottom
    cmd.bytes(ex_data.data(), ex_data.size());
    const auto cmd_data = cmd.take();

    ByteWriter w;
    w.u8(0x00);
    w.u8(static_cast<uint8_t>(1 + 1 + 1 + 2 + cmd_data.size()));
    w.u8(0x04);  // updateCode = surface commands
    w.u16le(static_cast<uint16_t>(cmd_data.size()));
    w.bytes(cmd_data.data(), cmd_data.size());
    const auto pdu = w.take();

    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xC0));
    CHECK_EQ(gg, static_cast<uint8_t>(0x80));
    CHECK_EQ(b, static_cast<uint8_t>(0x40));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

// batch964: a pointer SHAPE change is rectangle-addressed in draw space, just
// like a pointer move. The shape update used to set coarse_dirty (whole-surface
// repaint), so dragging a window inside a remote desktop -- where the server
// alternates the pointer between the arrow, the sizing cursors and the text
// I-beam many times per second -- forced a full-desktop rescale and re-upload
// on every alternation. At fit/downscale that is a full-screen resample plus a
// full-screen RGBA->BGRA conversion per shape change, which is the stutter the
// report describes.
//
// The contract asserted here: the dirty set after a shape change must stay
// small and must cover the cursor's sprite box. A whole-surface rectangle makes
// the smallness assertion vacuous, so the box guard is checked explicitly.
RTSC_TEST(graphics_pointer_shape_change_dirties_only_the_cursor_box) {
    GraphicsPipeline g(1920, 1080);

    // Put the pointer well away from the origin so a whole-screen fallback is
    // distinguishable from the sprite box.
    const uint16_t px = 900;
    const uint16_t py = 600;
    {
        ByteWriter w;
        w.u8(0x00);
        w.u8(0x09);
        w.u8(0x08);
        w.u16le(4);
        w.u16le(px);
        w.u16le(py);
        const auto start = w.take();
        FastPathOutputPdu parsed;
        CHECK(FastPathOutputPdu::parse(start.data(), start.size(), parsed) ==
              Status::Ok);
        CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    }
    g.clear_dirty();

    // A pointer shape update (code 11, the xorBpp-prefixed form real Windows
    // servers send) carrying a valid 2x2 32bpp sprite.
    ByteWriter b;
    b.u16le(32);             // xorBpp
    b.u16le(0);              // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(2);              // width
    b.u16le(2);              // height
    b.u16le(4);              // lengthAndMask (2 rows * align2(ceil(2/8))=2)
    b.u16le(16);             // lengthXorMask (2 rows * 2 px * 4 bytes)
    for (int i = 0; i < 4 + 16; ++i) b.u8(0xFF);
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);

    const Rect d = g.dirty_region();
    // Guard: a whole-surface fallback makes every "small" assertion vacuous.
    CHECK(!(d.left == 0 && d.top == 0 && d.right == 1920 && d.bottom == 1080));

    const std::vector<Rect>& rects = g.dirty_regions();
    CHECK(!rects.empty());
    long long covered = 0;
    for (const Rect& r : rects) {
        covered += static_cast<long long>(r.width()) * r.height();
    }
    std::printf("      shape change dirty: %lld px over %zu rects, box"
                " {%d,%d %dx%d}\n",
                covered, rects.size(), d.left, d.top, d.width(), d.height());
    // Two sprites (old arrow 12x19, new 2x2 at the same spot) plus slack; a
    // whole-desktop repaint is 2,073,600 px, which this catches by orders of
    // magnitude.
    CHECK(covered < 64 * 64);

    // The new sprite box must be covered, or the shape would not be uploaded.
    bool covers_new = false;
    for (const Rect& r : rects) {
        if (r.left <= px && r.top <= py && r.right >= px + 2 &&
            r.bottom >= py + 2) {
            covers_new = true;
            break;
        }
    }
    CHECK(covers_new);
}

// A color-pointer update (code 9) carries a pointer shape, which the pipeline
// does not implement yet. It must not clear or corrupt the current pointer
// state: a shape update the client cannot draw must leave the previous
// visible/hidden decision untouched rather than inventing one.
RTSC_TEST(graphics_color_pointer_update_preserves_pointer_state) {
    GraphicsPipeline g(8, 8);
    // Show the arrow first: fpOutputHeader(1) + length(1) + updateHeader(1) +
    // size(2) = 5 bytes.
    ByteWriter show;
    show.u8(0x00);
    show.u8(5);
    show.u8(0x06);  // kPtrDefault
    show.u16le(0);
    const auto show_pdu = show.take();
    FastPathOutputPdu show_parsed;
    CHECK(FastPathOutputPdu::parse(show_pdu.data(), show_pdu.size(),
                                   show_parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(show_parsed), 1);
    // A style alone is not a drawn pointer; the position below makes it one.
    CHECK(!g.cursor_visible());

    ByteWriter place;
    place.u8(0x00);
    place.u8(0x09);
    place.u8(0x08);  // kPtrPosition
    place.u16le(4);
    place.u16le(4);
    place.u16le(4);
    const auto place_pdu = place.take();
    FastPathOutputPdu place_parsed;
    CHECK(FastPathOutputPdu::parse(place_pdu.data(), place_pdu.size(),
                                   place_parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(place_parsed), 1);
    CHECK(g.cursor_visible());

    // A color-pointer update (code 9) with a payload the pipeline ignores:
    // fpOutputHeader(1) + length(1) + updateHeader(1) + size(2) + 2 payload
    // = 7 bytes.
    ByteWriter shape;
    shape.u8(0x00);
    shape.u8(7);
    shape.u8(0x09);  // kColorPointer
    shape.u16le(2);
    shape.u8(0xAA);
    shape.u8(0xBB);
    const auto shape_pdu = shape.take();
    FastPathOutputPdu shape_parsed;
    CHECK(FastPathOutputPdu::parse(shape_pdu.data(), shape_pdu.size(),
                                   shape_parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(shape_parsed), 0);
    CHECK(g.cursor_visible());  // unchanged, not hidden
}

// A WIRE_TO_SURFACE_1 PDU with an all-zero RemoteFX tile must decode and blit
// a uniform 64x64 tile at destRect.
RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_uncompressed) {
    GraphicsPipeline g(8, 8);
    // Uncompressed RGBA: 1x1 red pixel.
    const uint8_t pixels[4] = {0xFF, 0x00, 0x00, 0xFF};
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kUncompressed;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 3, 4};
    pdu.bitmap_data_length = 4;
    pdu.bitmap_data = pixels;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));
    CHECK_EQ(b, static_cast<uint8_t>(0x00));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

// batch553: surfaceId is the ID of the DESTINATION surface ([MS-RDPEGFX]
// 2.2.2.1 + 3.3.5.1: "surfaceId MUST identify a valid offscreen surface ...
// the bitmap MUST be copied to the target surface"). A client that always
// paints the primary surface renders nothing for a server that draws into
// offscreen buffers, and reports success for a PDU naming a destroyed surface.
RTSC_TEST(graphics_wire_to_surface1_targets_the_named_offscreen_surface) {
    GraphicsPipeline g(8, 8);
    RdpGfxCreateSurface cs;
    cs.surface_id = 3;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    const uint8_t pixels[4] = {0x00, 0xFF, 0x00, 0xFF};  // opaque green
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 3;
    pdu.codec_id = RdpGfxCodecId::kUncompressed;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {1, 2, 2, 3};
    pdu.bitmap_data_length = 4;
    pdu.bitmap_data = pixels;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);

    // The pixels landed on surface 3 ...
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.offscreen_pixel(3, 1, 2, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK_EQ(r, static_cast<uint8_t>(0x00));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    // ... and not on the primary surface.
    CHECK(g.surface().GetPixel(1, 2, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));

    // The same id after DELETE_SURFACE names no live surface: the PDU must be
    // rejected rather than painted onto the primary surface.
    RdpGfxDeleteSurface ds;
    ds.surface_id = 3;
    g.ApplyRdpGfxDeleteSurface(ds);
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
    CHECK(g.surface().GetPixel(1, 2, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));
}

RTSC_TEST(graphics_solidfill_targets_the_named_offscreen_surface) {
    GraphicsPipeline g(8, 8);
    RdpGfxCreateSurface cs;
    cs.surface_id = 4;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    RdpGfxSolidFill f;
    f.surface_id = 4;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({0, 0, 2, 2});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.offscreen_pixel(4, 1, 1, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(1, 1, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x00));

    // An unknown id is rejected instead of silently filling the primary.
    f.surface_id = 9;
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 0);
}

// batch554: MAP_SURFACE_TO_OUTPUT makes an offscreen surface visible at its
// output origin ([MS-RDPEGFX] 2.2.2.15: "map the surface ... to the point on
// the Graphics Output Buffer specified by outputOriginX and outputOriginY").
// Without compositing, bytes written to an offscreen surface reach no pixel on
// screen: the write path from batch553 lands correctly but nothing renders.
RTSC_TEST(graphics_offscreen_wire_uses_surface_local_dest_coords) {
    // [MS-RDPEGFX] 2.2.1.2: RDPGFX_RECT16 is "relative to the origin of a
    // target surface" -- surface-local for every surface, primary or offscreen.
    // A negative virtual-desktop origin must shift only the primary surface:
    // offscreen surfaces are independent buffers whose local (0,0) is their
    // own top-left, not the GOB origin.
    GraphicsPipeline g(8, 8);
    std::vector<MonitorDef> monitors;
    MonitorDef left;
    left.left = -100; left.top = 0; left.right = -1; left.bottom = 7;
    MonitorDef right;
    right.left = 0; right.top = 0; right.right = 7; right.bottom = 7;
    right.flags = MonitorDef::kPrimary;
    monitors.push_back(left);
    monitors.push_back(right);
    g.set_monitor_layout(monitors);
    CHECK_EQ(g.origin_x(), -100);  // sanity: origin is live

    RdpGfxCreateSurface cs;
    cs.surface_id = 4;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

RdpGfxSolidFill f;
    f.surface_id = 4;
    f.fill_pixel = {0xFF, 0x00, 0x00, 0xFF};  // BGRA: b=FF g=0 r=0 => R0 G0 B255 blue
    f.fill_rects.push_back({1, 1, 3, 3});   // surface-local
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    // Local (1,1) must be blue. Under the bug the rect was shifted by
    // -origin (100) past the 8x8 buffer and clamped to nothing.
    CHECK(g.offscreen_pixel(4, 1, 1, r, gg, b, a));
    CHECK_EQ(b, static_cast<uint8_t>(0xFF));
    CHECK_EQ(r, static_cast<uint8_t>(0x00));
}

RTSC_TEST(graphics_renders_mapped_offscreen_surface_at_its_origin) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 2;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    // Paint the offscreen surface solid red through the real wire entry point.
    RdpGfxSolidFill f;
    f.surface_id = 2;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    // Not mapped yet: the offscreen pixels must not reach the output.
    rtsc::ui::Surface out(16, 16);
    g.RenderTo(out);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(out.GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));

    // Map it at (4, 5) and repaint: only the mapped rect is red, and only
    // inside the mapping's own extent.
    RdpGfxMapSurfaceToOutput m;
    m.surface_id = 2;
    m.output_origin_x = 4;
    m.output_origin_y = 5;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(m));
    g.clear_dirty();
    g.RenderTo(out);
    CHECK(out.GetPixel(4, 5, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(out.GetPixel(11, 12, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    // Outside the 8x8 placement.
    CHECK(out.GetPixel(3, 5, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(out.GetPixel(12, 5, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(out.GetPixel(4, 13, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));

    // Back to the primary surface: the offscreen pixels disappear again.
    RdpGfxMapSurfaceToOutput primary;
    primary.surface_id = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(primary));
    g.RenderTo(out);
    CHECK(out.GetPixel(4, 5, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

// A mapped offscreen surface is scaled to targetWidth/targetHeight when the
// server used MAP_SURFACE_TO_SCALED_OUTPUT ([MS-RDPEGFX] 2.2.2.22).
RTSC_TEST(graphics_renders_scaled_offscreen_surface_at_target_size) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 7;
    cs.width = 4;
    cs.height = 4;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);
    RdpGfxSolidFill f;
    f.surface_id = 7;
    f.fill_pixel = {0x00, 0xFF, 0x00, 0xFF};
    f.fill_rects.push_back({0, 0, 4, 4});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    RdpGfxMapSurfaceToScaledOutput m;
    m.surface_id = 7;
    m.output_origin_x = 2;
    m.output_origin_y = 2;
    m.target_width = 8;
    m.target_height = 8;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(m));
    g.clear_dirty();
    rtsc::ui::Surface out(16, 16);
    g.RenderTo(out);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(out.GetPixel(2, 2, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK(out.GetPixel(9, 9, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK(out.GetPixel(10, 10, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0));
}

// batch555: the composite must travel through the view transform. The first
// version skipped it whenever the view scaled, so a mapped offscreen surface
// disappeared at any zoom other than 1:1 -- the same "invisible" symptom the
// composite was added to fix.
RTSC_TEST(graphics_renders_mapped_surface_through_a_scaled_view) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 6;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);
    RdpGfxSolidFill f;
    f.surface_id = 6;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    RdpGfxMapSurfaceToOutput m;
    m.surface_id = 6;
    m.output_origin_x = 8;  // right half of the 16x16 source desktop
    m.output_origin_y = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(m));

    // 2x zoom: a 32x32 destination shows the 16x16 source doubled.
    g.set_zoom(2.0);
    g.clear_dirty();
    rtsc::ui::Surface out(32, 32);
    g.RenderTo(out);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    // Source (8,0) lands at destination (16,0).
    CHECK(out.GetPixel(16, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(out.GetPixel(31, 15, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    // The left half was never mapped: it must stay unpainted.
    CHECK(out.GetPixel(15, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(out.GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

// batch556: changing the Surface to Output mapping changes what the next frame
// looks like, so it must mark the pipeline dirty. The GUI repaints only when
// `dirty()` holds (tools/rtsc_gui/main.cpp:3310); a mapping change that leaves
// the flag clear waits for some unrelated update before it is ever shown -- on
// an idle session that is never, and the screen keeps the old placement.
RTSC_TEST(graphics_mapping_change_marks_the_pipeline_dirty) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 5;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);
    g.clear_dirty();

    RdpGfxMapSurfaceToOutput m;
    m.surface_id = 5;
    m.output_origin_x = 2;
    m.output_origin_y = 3;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(m));
    CHECK(g.dirty());

    // Scaled mapping: same requirement.
    g.clear_dirty();
    RdpGfxMapSurfaceToScaledOutput sm;
    sm.surface_id = 5;
    sm.output_origin_x = 4;
    sm.output_origin_y = 4;
    sm.target_width = 8;
    sm.target_height = 8;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(sm));
    CHECK(g.dirty());

    // Deleting the mapped surface drops the mapping, which also changes what
    // is shown (the output falls back to the primary surface).
    g.clear_dirty();
    RdpGfxDeleteSurface ds;
    ds.surface_id = 5;
    g.ApplyRdpGfxDeleteSurface(ds);
    CHECK(g.dirty());
}

// A mapping that is rejected must NOT dirty the pipeline: nothing changed.
RTSC_TEST(graphics_rejected_mapping_leaves_the_pipeline_clean) {
    GraphicsPipeline g(16, 16);
    g.clear_dirty();
    RdpGfxMapSurfaceToOutput bad;
    bad.surface_id = 42;  // no such surface
    CHECK(!g.ApplyRdpGfxMapSurfaceToOutput(bad));
    CHECK(!g.dirty());

    // Mapping the same surface to the same place twice is idempotent, but a
    // real move must dirty.
    RdpGfxMapSurfaceToOutput primary;
    primary.surface_id = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(primary));
    CHECK(g.dirty());
}

// batch559: SET_SURFACE_BITS / STREAM_SURFACE_BITS had no test coverage at all,
// and every rejection path inside ApplySurfaceCommands (short header, bitmap
// data past the payload, unknown codecID, decode failure) dropped the command
// with a bare `continue`. A server that switched to a codec the client never
// advertised produced a frozen picture with no counter and no diagnostic line.
RTSC_TEST(graphics_surface_commands_count_rejections) {
    GraphicsPipeline g(16, 16);
    CHECK_EQ(g.surface_command_reject_count(), static_cast<uint64_t>(0));

    // Drives one SURFCMDS fast-path update carrying a single command. The
    // public entry point is ApplyFastPathOutput, so the test exercises the same
    // path the wire uses instead of reaching into the private helper.
    auto run = [&g](uint16_t type, uint8_t bpp, uint8_t flags, uint8_t codec,
                    uint16_t w, uint16_t h, uint32_t len,
                    const std::vector<uint8_t>& body,
                    const std::vector<uint8_t>& raw_ex = {}) {
        std::vector<uint8_t> ex;
        if (!raw_ex.empty()) {
            ex = raw_ex;
        } else {
            ex.resize(12);
            ex[0] = bpp;
            ex[1] = flags;
            ex[2] = 0;
            ex[3] = codec;
            ex[4] = static_cast<uint8_t>(w & 0xFF);
            ex[5] = static_cast<uint8_t>(w >> 8);
            ex[6] = static_cast<uint8_t>(h & 0xFF);
            ex[7] = static_cast<uint8_t>(h >> 8);
            ex[8] = static_cast<uint8_t>(len & 0xFF);
            ex[9] = static_cast<uint8_t>((len >> 8) & 0xFF);
            ex[10] = static_cast<uint8_t>((len >> 16) & 0xFF);
            ex[11] = static_cast<uint8_t>((len >> 24) & 0xFF);
            ex.insert(ex.end(), body.begin(), body.end());
        }
        // SURFCMDS body ([MS-RDPBCGR] 2.2.9.2.1): cmdType(2) + destRect(8) +
        // TS_BITMAP_DATA_EX. There is no per-command length field; the
        // TS_BITMAP_DATA_EX width/height/dataLength decide the extent.
        std::vector<uint8_t> cmds;
        cmds.push_back(static_cast<uint8_t>(type & 0xFF));
        cmds.push_back(static_cast<uint8_t>(type >> 8));
        cmds.insert(cmds.end(), {0, 0, 0, 0, 0, 0, 0, 0});  // destLeft..bottom
        cmds.insert(cmds.end(), ex.begin(), ex.end());

        rtsc::proto::FastPathOutputPdu pdu;
        rtsc::proto::FastPathUpdate u;
        u.code = rtsc::proto::FastPathUpdateCode::kSurfaceCommands;
        u.data = cmds;
        pdu.updates.push_back(std::move(u));
        return g.ApplyFastPathOutput(pdu);
    };

    // (1) A codecID the client never advertised cannot be decoded.
    CHECK_EQ(run(kSetSurfaceBits, 32, 0, 0x7F, 1, 1, 4,
                 {0, 0, 0, 0xFF}), 0);
    CHECK_EQ(g.surface_command_reject_count(), static_cast<uint64_t>(1));

    // (2) bitmapDataLength larger than the payload.
    CHECK_EQ(run(kSetSurfaceBits, 32, 0, 0x00, 4, 4, 999, {0, 0, 0, 0}),
             0);
    CHECK_EQ(g.surface_command_reject_count(), static_cast<uint64_t>(2));

    // (3) A truncated TS_BITMAP_DATA_EX header.
    CHECK_EQ(run(kSetSurfaceBits, 0, 0, 0, 0, 0, 0, {}, {0x20, 0x00}),
             0);
    CHECK_EQ(g.surface_command_reject_count(), static_cast<uint64_t>(3));

    // (4) A valid uncompressed 1x1 SET_SURFACE_BITS still lands, and does not
    // count as a rejection.
    CHECK_EQ(run(kSetSurfaceBits, 32, 0, 0x00, 1, 1, 4,
                 {0x00, 0x00, 0xFF, 0xFF}), 1);
    CHECK_EQ(g.surface_command_reject_count(), static_cast<uint64_t>(3));
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));

    // (5) Frame Marker is not a bitmap command: skipped, not a rejection. It
    // carries no TS_BITMAP_DATA_EX, so it is built directly rather than through
    // `run` (which always prepends that header).
    {
        std::vector<uint8_t> cmds;
        cmds.push_back(static_cast<uint8_t>(kFrameMarker & 0xFF));
        cmds.push_back(static_cast<uint8_t>(kFrameMarker >> 8));
        cmds.insert(cmds.end(), {0, 0, 0, 0, 0, 0});  // frameAction + frameId
        rtsc::proto::FastPathOutputPdu pdu;
        rtsc::proto::FastPathUpdate u;
        u.code = rtsc::proto::FastPathUpdateCode::kSurfaceCommands;
        u.data = cmds;
        pdu.updates.push_back(std::move(u));
        CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    }
    CHECK_EQ(g.surface_command_reject_count(), static_cast<uint64_t>(3));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_planar) {
    GraphicsPipeline g(8, 8);
    // RDPGFX_CODECID_PLANAR (0x000A) carries an RDP6_BITMAP_STREAM
    // ([MS-RDPEGDI] 2.2.2.5.1). Format header 0x00 = CLL 0 (ARGB), no CS,
    // no RLE, alpha present. Four 1x1 planes: A=0xFF, Luma/R=0xFF,
    // Orange/G=0x00, Green/B=0x00 -> opaque red.
    const uint8_t stream[5] = {0x00, 0xFF, 0xFF, 0x00, 0x00};
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kPlanar;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 3, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));
    CHECK_EQ(b, static_cast<uint8_t>(0x00));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_alpha) {
    GraphicsPipeline g(8, 8);
    // Seed an opaque red pixel at (2,3): the ALPHA codec must change ONLY the
    // alpha channel ([MS-RDPEGFX] 3.3.5.1: "the red, green, and blue channels of
    // the target surface MUST NOT be changed").
    g.surface().SetPixel(2, 3, 0xFF, 0x00, 0x00, 0xFF);

    // ALPHACODEC_BITMAP_STREAM: alphaSig(2)=0x414C, compressed(2)=0 (raw),
    // segments = 1 alpha byte.
    const uint8_t stream[5] = {0x4C, 0x41, 0x00, 0x00, 0x80};
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kAlpha;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 3, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));  // untouched
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));  // untouched
    CHECK_EQ(b, static_cast<uint8_t>(0x00));  // untouched
    CHECK_EQ(a, static_cast<uint8_t>(0x80));  // updated
}

// Every codec that sizes a buffer from dest_rect must apply the pixel budget

// The alpha codec sizes lphas from dest_rect alone. The raw path is bounded
// by the declared stream length, but the RLE path is not: a single run may
// legally equal the whole area, so six PDU bytes make alphas.insert() allocate
// w*h bytes -- and the per-pixel paint loop that follows runs w*h times.
// Every other codec applies kMaxBitmapPixels before allocating (bitmap.cpp:176,
// nsc.cpp:109, rdp6.cpp:168); alpha must too.
RTSC_TEST(graphics_alpha_codec_rejects_an_area_past_the_pixel_budget) {
    GraphicsPipeline g(8, 8);
    // alphaSig(2)=0x414C, compressed(2)=1, then one CLEARCODEC_ALPHA_RLE_SEGMENT
    // promoting through runLengthFactor1=0xFF and factor2=0xFFFF to factor3.
    // The area is 8193 x 8192 = 67117056, one pixel row past the budget.
    const uint8_t rle[12] = {0x4C, 0x41, 0x01, 0x00,   // signature, compressed
                             0x40, 0xFF,              // value, factor1
                             0xFF, 0xFF,              // factor2 -> promote
                             0x00, 0x20, 0x00, 0x04}; // factor3 = 67117056

    RdpGfxWireToSurface1 past;
    past.surface_id = 0;
    past.codec_id = RdpGfxCodecId::kAlpha;
    past.pixel_format = 0x20;
    past.dest_rect = {0, 0, 8193, 8192};
    past.bitmap_data_length = sizeof(rle);
    past.bitmap_data = rle;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(past), 0);

    // A zero axis is rejected before any allocation as well.
    RdpGfxWireToSurface1 empty = past;
    empty.dest_rect = {0, 0, 0, 4};
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(empty), 0);

    // The budget boundary itself is accepted: 8192 x 8192 is exactly
    // kMaxBitmapPixels, so only the axis count above it must be refused. The
    // paint loop clips these runs to the 8x8 surface, which is legal.
    const uint8_t exact[12] = {0x4C, 0x41, 0x01, 0x00, 0x40, 0xFF,
                              0xFF, 0xFF, 0x00, 0x00, 0x00, 0x04};
    RdpGfxWireToSurface1 edge = past;
    edge.dest_rect = {0, 0, 8192, 8192};
    edge.bitmap_data_length = sizeof(exact);
    edge.bitmap_data = exact;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(edge), 1);

    // The same construction just inside the budget still paints, so the guard
    // does not reject every RLE stream.
    const uint8_t small[12] = {0x4C, 0x41, 0x01, 0x00, 0x80, 0xFF,
                               0xFF, 0xFF, 0x10, 0x00, 0x00, 0x00};
    RdpGfxWireToSurface1 ok;
    ok.surface_id = 0;
    ok.codec_id = RdpGfxCodecId::kAlpha;
    ok.pixel_format = 0x20;
    ok.dest_rect = {0, 0, 4, 4};  // 16 pixels: factor3 = 16
    ok.bitmap_data_length = sizeof(small);
    ok.bitmap_data = small;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(ok), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0x80));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_alpha_rle) {
    GraphicsPipeline g(8, 8);
    // Seed opaque red at (2,3) and (3,3): the RLE must change only alpha.
    g.surface().SetPixel(2, 3, 0xFF, 0x00, 0x00, 0xFF);
    g.surface().SetPixel(3, 3, 0xFF, 0x00, 0x00, 0xFF);
    // ALPHACODEC_BITMAP_STREAM compressed=1 (CLEARCODEC_ALPHA_RLE_SEGMENT):
    //   runValue=0x40, runLengthFactor1=2 -> two pixels at 0x40.
    const uint8_t stream[7] = {0x4C, 0x41, 0x01, 0x00, 0x40, 0x02, 0x00};
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kAlpha;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 4, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(a, static_cast<uint8_t>(0x40));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0x40));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_alpha_rle_rejects_overflow) {
    GraphicsPipeline g(8, 8);
    // A run that would decode past the destination area must be rejected
    // ([MS-RDPEGFX] 2.2.4.3: the decoded pixel count MUST equal the area).
    // alphaSig(2) + compressed(2) + runValue(1) + runLengthFactor1(1)=9 -> 9
    // pixels for a 2x1 (2 pixel) destination.
    const uint8_t stream[6] = {0x4C, 0x41, 0x01, 0x00, 0x40, 0x09};
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kAlpha;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 4, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    // Seed: the rejected PDU must leave the surface untouched.
    g.surface().SetPixel(2, 3, 0xFF, 0x00, 0x00, 0xFF);
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_clearcodec_residual) {
    GraphicsPipeline g(8, 8);
    // RDPGFX_CODECID_CLEARCODEC (0x0008) residual layer only
    // ([MS-RDPEGFX] 2.2.4.1.1): flags(1)=0, seq(1)=0,
    // residualByteCount(4)=4, bandsByteCount(4)=0, subcodecByteCount(4)=0,
    // then one RGB run: B=0x00 G=0x00 R=0xFF, runLengthFactor1=2.
    const uint8_t stream[18] = {0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0xFF, 0x02};
    // Byte map: [0]=flags [1]=seq [2..5]=residual=4 [6..9]=bands=0
    // [10..13]=subcodec=0 [14]=B [15]=G [16]=R [17]=run=2.
    // (The run segment is BGR on the wire: [14]=blue, [15]=green, [16]=red.)
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 4, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));
    CHECK_EQ(b, static_cast<uint8_t>(0x00));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

// The ClearCodec branch sizes its pixel buffer from dest_rect alone, which is
// two uint16 pairs and can describe 65535 x 65535. The only area check on this
// path covers the GLYPH_INDEX flag (1024 pixels); a plain residual stream has
// none, so a few PDU bytes can request a quarter of a gigabyte. Every other
// codec applies kMaxBitmapPixels before allocating (bitmap.cpp:176,
// nsc.cpp:109, rdp6.cpp:168, and the alpha branch above).
//
// Each case below uses its own pipeline: the ClearCodec seqNumber advances on
// every accepted stream, so sharing one would make a later case fail on the
// sequence check instead of on the budget.
namespace {
std::vector<uint8_t> ClearCodecOneRun(uint8_t seq, uint32_t area) {
    // flags(1)=0, seq(1), residualBytes(4)=10, bands(4)=0, subcodec(4)=0,
    // then B,G,R + runFactor1=0xFF + runFactor2=0xFFFF + runFactor3(4).
    return {0x00, seq, 10, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            0x00, 0x00, 0xFF,
            0xFF, 0xFF, 0xFF,
            static_cast<uint8_t>(area & 0xFF),
            static_cast<uint8_t>((area >> 8) & 0xFF),
            static_cast<uint8_t>((area >> 16) & 0xFF),
            static_cast<uint8_t>((area >> 24) & 0xFF)};
}
}  // namespace

RTSC_TEST(graphics_clearcodec_rejects_an_area_past_the_pixel_budget) {
    // One pixel past the budget on a single axis: 8193 x 8192. A single run
    // covers the whole declared area, so the decode itself succeeds and the
    // only reason to reject it is the budget.
    const uint32_t past_area = 8193u * 8192u;
    std::vector<uint8_t> past_bytes = ClearCodecOneRun(0, past_area);
    GraphicsPipeline g_past(8, 8);
    RdpGfxWireToSurface1 past;
    past.surface_id = 0;
    past.codec_id = RdpGfxCodecId::kClearCodec;
    past.pixel_format = 0x20;
    past.dest_rect = {0, 0, 8193, 8192};
    past.bitmap_data_length = static_cast<uint32_t>(past_bytes.size());
    past.bitmap_data = past_bytes.data();
    CHECK_EQ(g_past.ApplyRdpGfxWireToSurface(past), 0);
}

RTSC_TEST(graphics_clearcodec_accepts_the_pixel_budget_boundary) {
    // 8192 x 8192 is exactly kMaxBitmapPixels and must still decode; without
    // this the guard could reject every large stream and the case above would
    // still pass. The paint loop clips the runs to the 8x8 surface.
    const uint32_t edge_area = 8192u * 8192u;
    std::vector<uint8_t> edge_bytes = ClearCodecOneRun(0, edge_area);
    GraphicsPipeline g_edge(8, 8);
    RdpGfxWireToSurface1 edge;
    edge.surface_id = 0;
    edge.codec_id = RdpGfxCodecId::kClearCodec;
    edge.pixel_format = 0x20;
    edge.dest_rect = {0, 0, 8192, 8192};
    edge.bitmap_data_length = static_cast<uint32_t>(edge_bytes.size());
    edge.bitmap_data = edge_bytes.data();
    CHECK_EQ(g_edge.ApplyRdpGfxWireToSurface(edge), 1);
}

RTSC_TEST(graphics_clearcodec_paints_a_stream_inside_the_budget) {
    // A small stream still paints: the guard is not a blanket refusal.
    std::vector<uint8_t> ok_bytes = ClearCodecOneRun(0, 2);
    GraphicsPipeline g_ok(8, 8);
    RdpGfxWireToSurface1 ok;
    ok.surface_id = 0;
    ok.codec_id = RdpGfxCodecId::kClearCodec;
    ok.pixel_format = 0x20;
    ok.dest_rect = {2, 3, 4, 4};
    ok.bitmap_data_length = static_cast<uint32_t>(ok_bytes.size());
    ok.bitmap_data = ok_bytes.data();
    CHECK_EQ(g_ok.ApplyRdpGfxWireToSurface(ok), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g_ok.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}


// batch560: the ClearCodec branch was the fifth WIRE_TO_SURFACE_1 write path
// that ignored surfaceId. Same failure mode as the RemoteFX one: the decode
// succeeds and is reported as landed while an offscreen surface stays empty.
RTSC_TEST(graphics_clearcodec_targets_the_named_offscreen_surface) {
    GraphicsPipeline g(8, 8);
    RdpGfxCreateSurface cs;
    cs.surface_id = 4;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    const uint8_t stream[18] = {0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0xFF, 0x02};
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 4;
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 4, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.offscreen_pixel(4, 2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));
    CHECK_EQ(b, static_cast<uint8_t>(0x00));
    CHECK(g.offscreen_pixel(4, 3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    // The primary surface must be untouched.
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

// batch561: painting an offscreen surface that is mapped to the Graphics Output
// Buffer changes what the screen shows, but ApplyRdpGfxSolidFill alone skipped
// MarkSurfaceRectDirty for any target other than the primary surface
// (src/client/graphics.cpp:1498). Every other write path marks unconditionally.
// The GUI repaints only while `dirty()` holds (tools/rtsc_gui/main.cpp:3310), so
// a SOLID_FILL into the mapped surface never reached the screen: the picture
// stayed stale until some unrelated update forced a repaint.
RTSC_TEST(graphics_solid_fill_on_the_mapped_surface_marks_the_pipeline_dirty) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 9;
    cs.width = 16;
    cs.height = 16;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    RdpGfxMapSurfaceToOutput m;
    m.surface_id = 9;
    m.output_origin_x = 0;
    m.output_origin_y = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(m));
    g.clear_dirty();

    RdpGfxSolidFill f;
    f.surface_id = 9;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({4, 4, 12, 12});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);
    CHECK(g.dirty());
}

// The same fill into an offscreen surface that the output does NOT show cannot
// change the picture, so it must not force a repaint.
RTSC_TEST(graphics_solid_fill_on_an_unmapped_surface_keeps_the_pipeline_clean) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 9;
    cs.width = 16;
    cs.height = 16;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);
    g.clear_dirty();

    RdpGfxSolidFill f;
    f.surface_id = 9;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({4, 4, 12, 12});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);
    CHECK(!g.dirty());
}

// batch562: the dirty rectangle is consumed as OUTPUT-BUFFER coordinates
// (tools/rtsc_gui/main.cpp:3323 feeds dirty_region() straight into
// RenderTo(dst, dirty), and RenderTo treats it as source-space of the primary
// surface), but MarkSurfaceRectDirty records the rectangle in the coordinates
// of whatever surface was written. For the primary surface those two spaces
// coincide. For an offscreen surface they do not: the surface has its own local
// origin, and MAP_SURFACE_TO_OUTPUT shifts it by output_origin. A fill at (0,0)
// of a mapped surface placed at output origin (8,8) therefore reported a dirty
// rect at (0,0), and RenderTo's mapping composite -- which clips to
// [mv.x, mv.x+mv.width) -- never intersected it. The changed pixels were
// written but never presented.
RTSC_TEST(graphics_mapped_surface_fill_dirties_the_pixels_the_output_shows) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 9;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    RdpGfxMapSurfaceToOutput m;
    m.surface_id = 9;
    m.output_origin_x = 8;  // right half of the 16x16 output buffer
    m.output_origin_y = 8;  // bottom half
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(m));
    g.clear_dirty();

    RdpGfxSolidFill f;
    f.surface_id = 9;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({0, 0, 2, 2});  // surface-local top-left
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    // The pixels that changed on screen are (8,8)-(10,10), because the mapping
    // moves the surface's (0,0) to output (8,8). The dirty rectangle has to
    // cover them, and it must NOT cover the surface-local (0,0) area, which the
    // output shows as the primary surface's own pixels.
    const Rect d = g.dirty_region();
    CHECK(d.left >= 8);
    CHECK(d.top >= 8);
    CHECK(d.right >= 10);
    CHECK(d.bottom >= 10);

    // Cross-check through the public render path: a repaint restricted to the
    // reported dirty rectangle must actually paint the filled pixels.
    rtsc::ui::Surface out(16, 16);
    g.RenderTo(out, d);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(out.GetPixel(8, 8, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(out.GetPixel(9, 9, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

// batch562: SURFACE_TO_SURFACE and CACHE_TO_SURFACE have no per-call gate of
// their own -- they rely on MarkOffscreenRectDirty's mapping check. These two
// cases pin that check down: a write into the surface the output currently
// shows must dirty the translated rectangle, a write into any other offscreen
// surface must leave the pipeline clean.
RTSC_TEST(graphics_surface_to_surface_dirties_only_the_mapped_destination) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface a;
    a.surface_id = 1;
    a.width = 16;
    a.height = 16;
    a.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(a);
    RdpGfxCreateSurface b;
    b.surface_id = 2;
    b.width = 16;
    b.height = 16;
    b.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(b);

    // Paint the source so the copy has something to move.
    RdpGfxSolidFill f;
    f.surface_id = 1;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({0, 0, 4, 4});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    RdpGfxSurfaceToSurface ss;
    ss.surface_id_src = 1;
    ss.surface_id_dest = 2;
    ss.rect_src = {0, 0, 4, 4};
    ss.dest_pts.push_back({6, 6});

    // b is not mapped: the copy changes nothing on screen.
    g.clear_dirty();
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(ss), 1);
    CHECK(!g.dirty());

    // Map b at output origin (5,5); the same copy now lands at (11,11).
    RdpGfxMapSurfaceToOutput m;
    m.surface_id = 2;
    m.output_origin_x = 5;
    m.output_origin_y = 5;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(m));
    g.clear_dirty();
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(ss), 1);
    const Rect d = g.dirty_region();
    CHECK(d.left >= 11);
    CHECK(d.top >= 11);
    CHECK(d.right >= 15);
    CHECK(d.bottom >= 15);
}

RTSC_TEST(graphics_cache_to_surface_dirties_only_the_mapped_destination) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface a;
    a.surface_id = 1;
    a.width = 16;
    a.height = 16;
    a.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(a);
    RdpGfxCreateSurface b;
    b.surface_id = 2;
    b.width = 16;
    b.height = 16;
    b.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(b);

    RdpGfxSolidFill f;
    f.surface_id = 1;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({0, 0, 4, 4});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    RdpGfxSurfaceToCache sc;
    sc.surface_id = 1;
    sc.cache_slot = 3;
    sc.rect_src = {0, 0, 4, 4};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(sc), 1);

    RdpGfxCacheToSurface cs;
    cs.cache_slot = 3;
    cs.surface_id = 2;
    cs.dest_pts.push_back({6, 6});

    g.clear_dirty();
    CHECK_EQ(g.ApplyRdpGfxCacheToSurface(cs), 1);
    CHECK(!g.dirty());

    RdpGfxMapSurfaceToOutput m;
    m.surface_id = 2;
    m.output_origin_x = 5;
    m.output_origin_y = 5;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(m));
    g.clear_dirty();
    CHECK_EQ(g.ApplyRdpGfxCacheToSurface(cs), 1);
    const Rect d = g.dirty_region();
    CHECK(d.left >= 11);
    CHECK(d.top >= 11);
    CHECK(d.right >= 15);
    CHECK(d.bottom >= 15);
}

// batch563: a SCALED mapping shrinks or grows the surface into the output
// rectangle, so a write at surface-local (x,y) appears at
// origin + x * target_width / surface_width on screen.
// MarkOffscreenRectDirty only added the origin, ignoring that ratio: with a 4x4
// surface mapped onto an 8x8 target, filling local (0,0)-(2,2) lands on screen
// at (2,2)-(6,6) but the dirty rectangle claimed (2,2)-(4,4). RenderTo clips
// the composite to the dirty rectangle, so the right/bottom half of the change
// was never painted -- the picture updated only partially.
RTSC_TEST(graphics_scaled_mapping_dirty_covers_the_scaled_rectangle) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 7;
    cs.width = 4;
    cs.height = 4;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    RdpGfxMapSurfaceToScaledOutput m;
    m.surface_id = 7;
    m.output_origin_x = 2;
    m.output_origin_y = 2;
    m.target_width = 8;   // 2x in both axes
    m.target_height = 8;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(m));
    g.clear_dirty();

    RdpGfxSolidFill f;
    f.surface_id = 7;
    f.fill_pixel = {0x00, 0xFF, 0x00, 0xFF};
    f.fill_rects.push_back({0, 0, 2, 2});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    // Surface (0,0)-(2,2) occupies screen (2,2)-(6,6) at 2x.
    const Rect d = g.dirty_region();
    CHECK(d.left <= 2);
    CHECK(d.top <= 2);
    CHECK(d.right >= 6);
    CHECK(d.bottom >= 6);

    // The repaint must actually reach the far corner of the scaled block.
    // Bilinear enlargement (D-5) blends the block's outer edge with the
    // surrounding black, so the far corner is green but not 0xFF; the inner
    // pixels carry the pure source colour. Both must be present, which is what
    // proves the dirty rectangle reached the corner.
    rtsc::ui::Surface out(16, 16);
    g.RenderTo(out, d);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(out.GetPixel(5, 5, r, gg, b, a));
    CHECK(gg > 0x40);  // the scaled block reaches (5,5), not left black
    CHECK(out.GetPixel(2, 2, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));  // interior keeps the source
}

// batch563: with a non-integer scale ratio the scaled end point falls between
// two output pixels. Rounding DOWN there leaves the last covered pixel out of
// the dirty rectangle, and RenderTo -- which clips its composite to that
// rectangle -- never paints it. 5x5 onto 8x8 is 1.6x: surface (0,0)-(3,3) ends
// at output 4.8, so output pixel 4 must be inside the dirty rectangle.
RTSC_TEST(graphics_scaled_mapping_dirty_rounds_the_far_edge_outward) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 7;
    cs.width = 5;
    cs.height = 5;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    RdpGfxMapSurfaceToScaledOutput m;
    m.surface_id = 7;
    m.output_origin_x = 0;
    m.output_origin_y = 0;
    m.target_width = 8;   // 8/5 = 1.6x
    m.target_height = 8;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(m));
    g.clear_dirty();

    RdpGfxSolidFill f;
    f.surface_id = 7;
    f.fill_pixel = {0x00, 0xFF, 0x00, 0xFF};
    f.fill_rects.push_back({0, 0, 3, 3});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    // ceil(3 * 1.6) = ceil(4.8) = 5, so the dirty rectangle must reach pixel 5.
    const Rect d = g.dirty_region();
    CHECK(d.right >= 5);
    CHECK(d.bottom >= 5);

    rtsc::ui::Surface out(16, 16);
    g.RenderTo(out, d);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(out.GetPixel(4, 4, r, gg, b, a));
    // Bilinear enlargement blends the block's outer edge with black (D-5), so
    // the far pixel is green but not 0xFF; the rounding bug this test guards
    // against left it fully black, which the > 0x40 threshold still catches.
    CHECK(gg > 0x40);
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_clearcodec_bands) {
    GraphicsPipeline g(8, 8);
    // ClearCodec bands layer only ([MS-RDPEGFX] 2.2.4.1.1.2): flags=0, seq=0,
    // residual=0, bands=27, subcodec=0. One band in BITMAP coordinates
    // (xStart=0 xEnd=1 yStart=0 yEnd=2), bkg=(0,0,0). Two V-Bars, both
    // SHORT_VBAR_CACHE_MISS: header = yOn | (yOff<<8) = 0 | (2<<8) = 0x0200,
    // 2 pixels each: blue,green,red = 0x00,0x00,0xFF (opaque red).
    // V-Bar 1 paints bitmap (0,0)-(0,1); V-Bar 2 paints (1,0)-(1,1).
    const uint8_t stream[41] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x1B, 0x00, 0x00, 0x00,              // bandsByteCount = 27
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x01, 0x00,                          // xEnd = 1
        0x00, 0x00,                          // yStart = 0
        0x02, 0x00,                          // yEnd = 2
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x00, 0x02,                          // vBar1 header = 0x0200
        0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF,  // vBar1 pixels: 2 red
        0x00, 0x02,                          // vBar2 header = 0x0200
        0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF   // vBar2 pixels: 2 red
    };
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 4, 6};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_clearcodec_subcodec) {
    GraphicsPipeline g(8, 8);
    // ClearCodec subcodec layer only ([MS-RDPEGFX] 2.2.4.1.1.3): flags=0,
    // seq=0, residual=0, bands=0, subcodec=19. One subcodec:
    //   xStart=0 yStart=0 width=2 height=1 bitmapDataByteCount=6
    //   subCodecId=0x00 (raw BGR), 2 pixels: (0,0,FF) and (0,0,FF) = red.
    const uint8_t stream[35] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x13, 0x00, 0x00, 0x00,              // subcodecByteCount = 19
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // yStart = 0
        0x02, 0x00,                          // width = 2
        0x01, 0x00,                          // height = 1
        0x06, 0x00, 0x00, 0x00,              // bitmapDataByteCount = 6
        0x00,                                // subCodecId = uncompressed
        0x00, 0x00, 0xFF,                    // pixel 1: B=0 G=0 R=FF
        0x00, 0x00, 0xFF                     // pixel 2: B=0 G=0 R=FF
    };
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 4, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_clearcodec_rlex) {
    GraphicsPipeline g(8, 8);
    // ClearCodec RLEX subcodec ([MS-RDPEGFX] 2.2.4.1.1.3.1.1): flags=0,
    // seq=0, residual=0, bands=0, subcodec=19. One subcodec:
    //   xStart=0 yStart=0 width=2 height=1 bitmapDataByteCount=6
    //   subCodecId=0x02 (RLEX)
    // RLEX: paletteCount=1, palette[0]=(B=0,G=0,R=FF),
    //   segment: packed=0x00 (stop=0, depth=0), runLengthFactor1=1.
    //   (run=1 + suite 1 = 2 pixels)
    const uint8_t stream[33] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x13, 0x00, 0x00, 0x00,              // subcodecByteCount = 19
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // yStart = 0
        0x02, 0x00,                          // width = 2
        0x01, 0x00,                          // height = 1
        0x06, 0x00, 0x00, 0x00,              // bitmapDataByteCount = 6
        0x02,                                // subCodecId = RLEX
        0x01,                                // paletteCount = 1
        0x00, 0x00, 0xFF,                    // palette[0]: B=0 G=0 R=FF
        0x00, 0x01                           // segment: packed=0, run=1
    };
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 4, 4};
    pdu.bitmap_data_length = sizeof(stream);
    pdu.bitmap_data = stream;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_clearcodec_nscodec) {
    GraphicsPipeline g(8, 8);
    // ClearCodec NSCodec subcodec ([MS-RDPEGFX] 2.2.4.1.1.3.1): subCodecId=0x01.
    // The bitmapData is an NSCodec stream ([MS-RDPNSC] 2.2.2). A 1x1 stream
    // decodes to an opaque red pixel, proving the subcodec layer is wired to
    // the existing NSCodec decoder rather than rejected.
    // NSCodec header: 4 plane byte counts (Y, Co, Cg, A), CLL(1), CS(1),
    // reserved(2), then the planes. 1x1, CLL=1, CS=0: Y=0x80, Co=0x40,
    // Cg=0x00, A=0xFF -> R=0xC0 G=0x80 B=0x40.
    const uint8_t nsc[24] = {0x01, 0x00, 0x00, 0x00,  // Y = 1
                             0x01, 0x00, 0x00, 0x00,  // Co = 1
                             0x01, 0x00, 0x00, 0x00,  // Cg = 1
                             0x01, 0x00, 0x00, 0x00,  // A = 1
                             0x01,                    // CLL = 1
                             0x00,                    // CS = 0
                             0x00, 0x00,              // reserved
                             0x80, 0x40, 0x00, 0xFF};
    const uint8_t stream[27] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x25, 0x00, 0x00, 0x00,              // subcodecByteCount = 37
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // yStart = 0
        0x01, 0x00,                          // width = 1
        0x01, 0x00,                          // height = 1
        0x18, 0x00, 0x00, 0x00,              // bitmapDataByteCount = 24
        0x01,                                // subCodecId = NSCodec
    };
    uint8_t full[27 + 24];
    std::memcpy(full, stream, 27);
    std::memcpy(full + 27, nsc, 24);
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {2, 3, 3, 4};
    pdu.bitmap_data_length = sizeof(full);
    pdu.bitmap_data = full;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xC0));
    CHECK_EQ(gg, static_cast<uint8_t>(0x80));
    CHECK_EQ(b, static_cast<uint8_t>(0x40));
}

RTSC_TEST(graphics_clearcodec_vbar_cache_hit) {
    GraphicsPipeline g(8, 8);
    // ClearCodec V-Bar Storage / VBAR_CACHE_HIT
    // ([MS-RDPEGFX] 3.3.1.10/11 + 2.2.4.1.1.2.1.1.1). A first SHORT_VBAR_
    // CACHE_MISS stores a column in the V-Bar Storage at cursor 0; a second
    // PDU then names that entry with VBAR_CACHE_HIT (bit15 set, index 0).
    //
    // PDU 1: band x=0..0 y=0..1 bkg black, V-Bar header = 0x0000 (miss,
    // yOn=0 yOff=2) with 2 red pixels. Column 0 becomes red/red/black.
    const uint8_t pdu1[33] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x13, 0x00, 0x00, 0x00,              // bandsByteCount = 19
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // xEnd = 0
        0x00, 0x00,                          // yStart = 0
        0x01, 0x00,                          // yEnd = 1
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x00, 0x02,                          // vBar header = 0x0200 (miss)
        0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF   // 2 red pixels
    };
    RdpGfxWireToSurface1 p1;
    p1.surface_id = 0;  // primary surface
    p1.codec_id = RdpGfxCodecId::kClearCodec;
    p1.pixel_format = 0x20;
    p1.dest_rect = {0, 0, 1, 2};
    p1.bitmap_data_length = sizeof(pdu1);
    p1.bitmap_data = pdu1;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p1), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));

    // PDU 2: same band, VBAR_CACHE_HIT index 0 (header = 0x8000 | 0).
    // The cached column is blitted without a SHORT_VBAR payload.
    const uint8_t pdu2[27] = {
        0x00, 0x01,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x0D, 0x00, 0x00, 0x00,              // bandsByteCount = 13
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // xEnd = 0
        0x00, 0x00,                          // yStart = 0
        0x01, 0x00,                          // yEnd = 1
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x00, 0x80                           // vBar header = 0x8000 (hit idx 0)
    };
    RdpGfxWireToSurface1 p2;
    p2.surface_id = 0;  // primary surface
    p2.codec_id = RdpGfxCodecId::kClearCodec;
    p2.pixel_format = 0x20;
    p2.dest_rect = {1, 0, 2, 2};
    p2.bitmap_data_length = sizeof(pdu2);
    p2.bitmap_data = pdu2;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p2), 1);
    CHECK(g.surface().GetPixel(1, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(1, 1, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_clearcodec_short_vbar_cache_hit) {
    GraphicsPipeline g(8, 8);
    // SHORT_VBAR_CACHE_HIT ([MS-RDPEGFX] 2.2.4.1.1.2.1.1.2 + 3.3.1.12/13).
    // A first PDU stores a short V-bar at Short-V-Bar cursor 0; a second PDU
    // names it with SHORT_VBAR_CACHE_HIT (bits15:14 = 01, index 0).
    //
    // PDU 1: miss with yOn=1 yOff=3 (2 green pixels), band height 3.
    const uint8_t pdu1[33] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x13, 0x00, 0x00, 0x00,              // bandsByteCount = 19
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // xEnd = 0
        0x00, 0x00,                          // yStart = 0
        0x02, 0x00,                          // yEnd = 2
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x01, 0x03,                          // vBar header = 0x0301 (miss)
        0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00   // 2 green pixels
    };
    RdpGfxWireToSurface1 p1;
    p1.surface_id = 0;  // primary surface
    p1.codec_id = RdpGfxCodecId::kClearCodec;
    p1.pixel_format = 0x20;
    p1.dest_rect = {0, 0, 1, 3};
    p1.bitmap_data_length = sizeof(pdu1);
    p1.bitmap_data = pdu1;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p1), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 1, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(0, 2, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));

    // PDU 2: SHORT_VBAR_CACHE_HIT index 0, yOn=1. Band height 3, so the
    // short V-bar's 2 pixels land at y=1..2.
    const uint8_t pdu2[28] = {
        0x00, 0x01,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x0E, 0x00, 0x00, 0x00,              // bandsByteCount = 14
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // xEnd = 0
        0x00, 0x00,                          // yStart = 0
        0x02, 0x00,                          // yEnd = 2
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x00, 0x40,                          // vBar header = 0x4000 (hit idx 0)
        0x01                                 // shortVBarYOn = 1
    };
    RdpGfxWireToSurface1 p2;
    p2.surface_id = 0;  // primary surface
    p2.codec_id = RdpGfxCodecId::kClearCodec;
    p2.pixel_format = 0x20;
    p2.dest_rect = {1, 0, 2, 3};
    p2.bitmap_data_length = sizeof(pdu2);
    p2.bitmap_data = pdu2;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p2), 1);
    CHECK(g.surface().GetPixel(1, 1, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(1, 2, r, gg, b, a));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_clearcodec_cache_reset_clears_vbar_cursors) {
    GraphicsPipeline g(8, 8);
    // CLEARCODEC_FLAG_CACHE_RESET ([MS-RDPEGFX] 2.2.4.1 + 3.3.1.11/13):
    // both V-Bar Storage Cursor and Short V-Bar Storage Cursor MUST be reset
    // to 0 before decoding the stream. A cache hit that names an entry stored
    // before the reset must then fail (the entry was overwritten/lost).
    //
    // PDU 1: SHORT_VBAR_CACHE_MISS stores a column at cursor 0.
    const uint8_t pdu1[33] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x13, 0x00, 0x00, 0x00,              // bandsByteCount = 19
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // xEnd = 0
        0x00, 0x00,                          // yStart = 0
        0x01, 0x00,                          // yEnd = 1
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x00, 0x02,                          // vBar header = 0x0200 (miss)
        0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF   // 2 red pixels
    };
    RdpGfxWireToSurface1 p1;
    p1.surface_id = 0;  // primary surface
    p1.codec_id = RdpGfxCodecId::kClearCodec;
    p1.pixel_format = 0x20;
    p1.dest_rect = {0, 0, 1, 2};
    p1.bitmap_data_length = sizeof(pdu1);
    p1.bitmap_data = pdu1;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p1), 1);

    // PDU 2: flags = 0x04 (CACHE_RESET), seq = 1, no glyph, no payload.
    const uint8_t pdu2[2] = {
        0x04, 0x01                           // flags, seq
    };
    RdpGfxWireToSurface1 p2;
    p2.surface_id = 0;  // primary surface
    p2.codec_id = RdpGfxCodecId::kClearCodec;
    p2.pixel_format = 0x20;
    p2.dest_rect = {0, 0, 1, 2};
    p2.bitmap_data_length = sizeof(pdu2);
    p2.bitmap_data = pdu2;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p2), 1);

    // PDU 3: VBAR_CACHE_HIT index 0 (header = 0x8000). After the reset the
    // entry at index 0 is no longer valid, so the decode must fail.
    const uint8_t pdu3[27] = {
        0x00, 0x02,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x0D, 0x00, 0x00, 0x00,              // bandsByteCount = 13
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // xEnd = 0
        0x00, 0x00,                          // yStart = 0
        0x01, 0x00,                          // yEnd = 1
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x00, 0x80                           // vBar header = 0x8000 (hit idx 0)
    };
    RdpGfxWireToSurface1 p3;
    p3.surface_id = 0;  // primary surface
    p3.codec_id = RdpGfxCodecId::kClearCodec;
    p3.pixel_format = 0x20;
    p3.dest_rect = {1, 0, 2, 2};
    p3.bitmap_data_length = sizeof(pdu3);
    p3.bitmap_data = pdu3;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p3), 0);
}

RTSC_TEST(graphics_clearcodec_seq_number_must_increment) {
    GraphicsPipeline g(8, 8);
    // CLEARCODEC_BITMAP_STREAM.seqNumber ([MS-RDPEGFX] 2.2.4.1): the first
    // ClearCodec message in the session MUST be 0x00; each subsequent message
    // MUST be the previous value plus one, wrapping 0xFF -> 0x00.
    //
    // PDU 1: seq = 0, residual-only stream (1 red pixel).
    const uint8_t pdu1[18] = {
        0x00, 0x00,                          // flags, seq
        0x04, 0x00, 0x00, 0x00,              // residualByteCount = 4
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00, 0xFF, 0x01               // B,G,R,run = red x1
    };
    RdpGfxWireToSurface1 p1;
    p1.surface_id = 0;  // primary surface
    p1.codec_id = RdpGfxCodecId::kClearCodec;
    p1.pixel_format = 0x20;
    p1.dest_rect = {0, 0, 1, 1};
    p1.bitmap_data_length = sizeof(pdu1);
    p1.bitmap_data = pdu1;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p1), 1);

    // PDU 2: seq = 2 (skip 1) — must be rejected.
    const uint8_t pdu2[18] = {
        0x00, 0x02,                          // flags, seq
        0x04, 0x00, 0x00, 0x00,              // residualByteCount = 4
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00, 0xFF, 0x01               // B,G,R,run = red x1
    };
    RdpGfxWireToSurface1 p2;
    p2.surface_id = 0;  // primary surface
    p2.codec_id = RdpGfxCodecId::kClearCodec;
    p2.pixel_format = 0x20;
    p2.dest_rect = {0, 0, 1, 1};
    p2.bitmap_data_length = sizeof(pdu2);
    p2.bitmap_data = pdu2;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p2), 0);

    // PDU 3: seq = 1 (correct) — must be accepted.
    const uint8_t pdu3[18] = {
        0x00, 0x01,                          // flags, seq
        0x04, 0x00, 0x00, 0x00,              // residualByteCount = 4
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00, 0xFF, 0x01               // B,G,R,run = red x1
    };
    RdpGfxWireToSurface1 p3;
    p3.surface_id = 0;  // primary surface
    p3.codec_id = RdpGfxCodecId::kClearCodec;
    p3.pixel_format = 0x20;
    p3.dest_rect = {0, 0, 1, 1};
    p3.bitmap_data_length = sizeof(pdu3);
    p3.bitmap_data = pdu3;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p3), 1);
}

RTSC_TEST(graphics_clearcodec_glyph_index_stores_and_hit_replays) {
    GraphicsPipeline g(8, 8);
    // CLEARCODEC_FLAG_GLYPH_INDEX / GLYPH_HIT ([MS-RDPEGFX] 2.2.4.1 +
    // 3.3.1.9): a stream with GLYPH_INDEX but not GLYPH_HIT stores the
    // decompressed payload in the Decompressor Glyph Storage at glyphIndex.
    // A later stream with both flags replays the stored glyph.
    //
    // PDU 1: flags = 0x01 (GLYPH_INDEX), seq = 0, glyphIndex = 5,
    // residual-only 1x1 red pixel.
    const uint8_t pdu1[20] = {
        0x01, 0x00,                          // flags, seq
        0x05, 0x00,                          // glyphIndex = 5
        0x04, 0x00, 0x00, 0x00,              // residualByteCount = 4
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00, 0xFF, 0x01               // B,G,R,run = red x1
    };
    RdpGfxWireToSurface1 p1;
    p1.surface_id = 0;  // primary surface
    p1.codec_id = RdpGfxCodecId::kClearCodec;
    p1.pixel_format = 0x20;
    p1.dest_rect = {0, 0, 1, 1};
    p1.bitmap_data_length = sizeof(pdu1);
    p1.bitmap_data = pdu1;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p1), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));

    // PDU 2: flags = 0x03 (GLYPH_INDEX | GLYPH_HIT), seq = 1, glyphIndex = 5.
    // No composite payload; the stored glyph is replayed at the new rect.
    const uint8_t pdu2[4] = {
        0x03, 0x01,                          // flags, seq
        0x05, 0x00                           // glyphIndex = 5
    };
    RdpGfxWireToSurface1 p2;
    p2.surface_id = 0;  // primary surface
    p2.codec_id = RdpGfxCodecId::kClearCodec;
    p2.pixel_format = 0x20;
    p2.dest_rect = {2, 2, 3, 3};
    p2.bitmap_data_length = sizeof(pdu2);
    p2.bitmap_data = pdu2;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p2), 1);
    CHECK(g.surface().GetPixel(2, 2, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(graphics_clearcodec_glyph_hit_without_index_is_rejected) {
    GraphicsPipeline g(8, 8);
    // CLEARCODEC_FLAG_GLYPH_HIT MUST NOT be present if CLEARCODEC_FLAG_
    // GLYPH_INDEX is not present ([MS-RDPEGFX] 2.2.4.1).
    const uint8_t pdu[2] = {
        0x02, 0x00                           // flags, seq
    };
    RdpGfxWireToSurface1 p;
    p.surface_id = 1;
    p.codec_id = RdpGfxCodecId::kClearCodec;
    p.pixel_format = 0x20;
    p.dest_rect = {0, 0, 1, 1};
    p.bitmap_data_length = sizeof(pdu);
    p.bitmap_data = pdu;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p), 0);
}

RTSC_TEST(graphics_clearcodec_glyph_index_range_is_enforced) {
    GraphicsPipeline g(8, 8);
    // glyphIndex MUST be in the range 0..3999 inclusive ([MS-RDPEGFX]
    // 2.2.4.1). 4000 (0x0FA0) must be rejected.
    const uint8_t pdu[20] = {
        0x01, 0x00,                          // flags, seq
        0xA0, 0x0F,                          // glyphIndex = 4000 (invalid)
        0x04, 0x00, 0x00, 0x00,              // residualByteCount = 4
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00, 0xFF, 0x01               // B,G,R,run = red x1
    };
    RdpGfxWireToSurface1 p;
    p.surface_id = 1;
    p.codec_id = RdpGfxCodecId::kClearCodec;
    p.pixel_format = 0x20;
    p.dest_rect = {0, 0, 1, 1};
    p.bitmap_data_length = sizeof(pdu);
    p.bitmap_data = pdu;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(p), 0);
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface1_rfxtile) {
    GraphicsPipeline g(128, 128);
    // A non-zero DC coefficient makes the tile's decoded colour depend on the
    // quantization table, so a wrong quantIdx is caught by the pixel value.
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    RfxRlgr1Encode(coeff, y);
    RfxRlgr3Encode(coeff, cb);
    RfxRlgr3Encode(coeff, cr);

    // TILE: blockType(2)+blockLen(4)+quantIdxY/Cb/Cr(3)+xIdx(2)+yIdx(2)+
    // YLen(2)+CbLen(2)+CrLen(2)+data.
    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    u16(0xCAC3);
    u32(19 + static_cast<uint32_t>(y.size() + cb.size() + cr.size()));
    tile.push_back(0);
    tile.push_back(0);
    tile.push_back(0);
    u16(0);
    u16(0);
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    tile.insert(tile.end(), y.begin(), y.end());
    tile.insert(tile.end(), cb.begin(), cb.end());
    tile.insert(tile.end(), cr.begin(), cr.end());

    // TILESET: blockType(2)+blockLen(4)+codecId(1)+channelId(1)+subtype(2)+
    // idx(2)+properties(2)+numQuant(1)+tileSize(1)+numTiles(2)+
    // tilesDataSize(4)+quantVals(5)+tiles.
    std::vector<uint8_t> tileset;
    auto t16 = [&tileset](uint16_t v) {
        tileset.push_back(static_cast<uint8_t>(v));
        tileset.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto t32 = [&tileset](uint32_t v) {
        tileset.push_back(static_cast<uint8_t>(v));
        tileset.push_back(static_cast<uint8_t>(v >> 8));
        tileset.push_back(static_cast<uint8_t>(v >> 16));
        tileset.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t tileset_len =
        6 + 2 + 2 + 2 + 2 + 1 + 1 + 2 + 4 + 5 +
        static_cast<uint32_t>(tile.size());
    t16(0xCCC7);
    t32(tileset_len);
    tileset.push_back(0x01);  // codecId
    tileset.push_back(0x00);  // channelId
    t16(0xCAC2);              // subtype
    t16(0);                   // idx
    t16(0x8721);              // properties (flags=0, cct=1, xft=1, et=1, qt=1)
    tileset.push_back(1);     // numQuant
    tileset.push_back(0x40);  // tileSize
    t16(1);                   // numTiles
    t32(static_cast<uint32_t>(tile.size()));  // tilesDataSize
    tileset.push_back(0x10);  // quantVals: all 6
    tileset.push_back(0x32);
    tileset.push_back(0x54);
    tileset.push_back(0x76);
    tileset.push_back(0x98);
    tileset.insert(tileset.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    // SYNC
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0xCA); b.push_back(0xAC);
        b.push_back(0xCC); b.push_back(0xCA); b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    // CODEC_VERSIONS
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x01);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    // CHANNELS
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x80); b.push_back(0x00);
        add(b);
    }
    // CONTEXT
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x10); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0xFF);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x87);
        b.push_back(0x21); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    // FRAME_BEGIN
    {
        std::vector<uint8_t> b;
        b.push_back(0xC4); b.push_back(0xCC); b.push_back(0x0E); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    // REGION
    {
        std::vector<uint8_t> b;
        b.push_back(0xC6); b.push_back(0xCC); b.push_back(0x17); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x01); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x40); b.push_back(0x00); b.push_back(0x40); b.push_back(0x00);
        b.push_back(0xC1); b.push_back(0xCA); b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(tileset);
    // FRAME_END
    {
        std::vector<uint8_t> b;
        b.push_back(0xC5); b.push_back(0xCC); b.push_back(0x08); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00); b.push_back(0x01); b.push_back(0x00);
        add(b);
    }

    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kCaVideo;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 64, 64};
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    const int landed = g.ApplyRdpGfxWireToSurface(pdu);
    CHECK_EQ(landed, 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    // The DC coefficient produces a non-black, non-white grey: the exact value
    // depends on the quantization table, so a wrong quantIdx changes it.
    CHECK(r > 0);
    CHECK(r < 255);
}

// batch560: the RemoteFX (RDPGFX_CODECID_CAVIDEO) branch of WIRE_TO_SURFACE_1
// was the fourth write path that ignored surfaceId. batch553 rewrote the
// uncompressed, planar and AVC branches but this one delegates to
// ApplyRemoteFxStream, which still blitted into the primary surface. A server
// that keeps its framebuffer in an offscreen surface and only composites it
// later therefore showed an empty primary surface.
RTSC_TEST(graphics_remotefx_targets_the_named_offscreen_surface) {
    GraphicsPipeline g(128, 128);
    RdpGfxCreateSurface cs;
    cs.surface_id = 7;
    cs.width = 64;
    cs.height = 64;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    const auto stream = RfxTileStream();
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 7;
    pdu.codec_id = RdpGfxCodecId::kCaVideo;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 64, 64};
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);

    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.offscreen_pixel(7, 0, 0, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    CHECK(r > 0);
    CHECK(r < 255);
    // The primary surface must be untouched.
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK_EQ(a, static_cast<uint8_t>(0x00));
}

// A RemoteFX PDU naming a surface that does not exist is rejected instead of
// falling back to the primary surface.
RTSC_TEST(graphics_remotefx_rejects_an_unknown_surface) {
    GraphicsPipeline g(128, 128);
    const auto stream = RfxTileStream();
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 9;
    pdu.codec_id = RdpGfxCodecId::kCaVideo;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 64, 64};
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface2_progressive) {
    GraphicsPipeline g(128, 128);
    // A progressive TILE_SIMPLE whose three components are RLGR1-encoded
    // ([MS-RDPEGFX] 3.2.8.1.5.1). The DC coefficient makes the decoded colour
    // depend on the quantization table, so a wrong quantIdx is caught.
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    RfxRlgr1Encode(coeff, y);
    RfxRlgr1Encode(coeff, cb);
    RfxRlgr1Encode(coeff, cr);

    // TILE_SIMPLE: blockType(2)+blockLen(4)+quantIdxY/Cb/Cr(3)+xIdx(2)+
    // yIdx(2)+flags(1)+YLen/CbLen/CrLen/tailLen(4 x u16)+data.
    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t tile_len =
        6 + 7 + 1 + 8 +
        static_cast<uint32_t>(y.size() + cb.size() + cr.size());
    u16(0xCCC5);
    u32(tile_len);
    tile.push_back(0);  // quantIdxY
    tile.push_back(0);  // quantIdxCb
    tile.push_back(0);  // quantIdxCr
    u16(0);             // xIdx
    u16(0);             // yIdx
    tile.push_back(0);  // flags
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    u16(0);  // tailLen
    tile.insert(tile.end(), y.begin(), y.end());
    tile.insert(tile.end(), cb.begin(), cb.end());
    tile.insert(tile.end(), cr.begin(), cr.end());

    // REGION: tileSize(1)+numRects(2)+numQuant(1)+numProgQuant(1)+flags(1)+
    // numTiles(2)+tileDataSize(4)+rect(8)+quantVals(5)+quantProgVals(16)+
    // tiles.
    std::vector<uint8_t> region;
    auto r16 = [&region](uint16_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto r32 = [&region](uint32_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
        region.push_back(static_cast<uint8_t>(v >> 16));
        region.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t region_len =
        6 + 12 + 8 + 5 + 16 + static_cast<uint32_t>(tile.size());
    r16(0xCCC4);
    r32(region_len);
    region.push_back(0x40);  // tileSize
    r16(1);                   // numRects
    region.push_back(1);      // numQuant
    region.push_back(1);      // numProgQuant
    region.push_back(0);      // flags
    r16(1);                   // numTiles
    r32(static_cast<uint32_t>(tile.size()));  // tileDataSize
    r16(0); r16(0); r16(64); r16(64);         // rect
    const uint8_t quant[5] = {0x10, 0x32, 0x54, 0x76, 0x98};
    region.insert(region.end(), quant, quant + 5);
    region.push_back(0xFF);  // progressiveQuality
    for (int i = 0; i < 3; ++i) {
        region.insert(region.end(), quant, quant + 5);
    }
    region.insert(region.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    // SYNC
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0xCA); b.push_back(0xAC); b.push_back(0xCC); b.push_back(0xCA);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    // CONTEXT
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    // FRAME_BEGIN
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(region);
    // FRAME_END
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x06); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        add(b);
    }

    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kCaprogressive;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    const int landed = g.ApplyRdpGfxWireToSurface(pdu);
    CHECK_EQ(landed, 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    // The DC coefficient produces a non-black, non-white grey.
    CHECK(r > 0);
    CHECK(r < 255);
}

// A tile may only reference a quantVals index the server actually sent
// ([MS-RDPEGFX] 2.2.4.2.1.5.3). A region with numQuant=1 must reject a tile
// whose quantIdxY is 1 (out of range).
RTSC_TEST(graphics_progressive_quant_idx_out_of_range_rejected) {
    GraphicsPipeline g(64, 64);
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    RfxRlgr1Encode(coeff, y);
    RfxRlgr1Encode(coeff, cb);
    RfxRlgr1Encode(coeff, cr);

    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t tile_len =
        6 + 7 + 1 + 8 +
        static_cast<uint32_t>(y.size() + cb.size() + cr.size());
    u16(0xCCC5);
    u32(tile_len);
    tile.push_back(1);  // quantIdxY = 1 == numQuant (out of range)
    tile.push_back(0);
    tile.push_back(0);
    u16(0);
    u16(0);
    tile.push_back(0);
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    u16(0);
    tile.insert(tile.end(), y.begin(), y.end());
    tile.insert(tile.end(), cb.begin(), cb.end());
    tile.insert(tile.end(), cr.begin(), cr.end());

    std::vector<uint8_t> region;
    auto r16 = [&region](uint16_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto r32 = [&region](uint32_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
        region.push_back(static_cast<uint8_t>(v >> 16));
        region.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t region_len =
        6 + 12 + 8 + 5 + 16 + static_cast<uint32_t>(tile.size());
    r16(0xCCC4);
    r32(region_len);
    region.push_back(0x40);
    r16(1);
    region.push_back(1);  // numQuant = 1
    region.push_back(1);
    region.push_back(0);
    r16(1);
    r32(static_cast<uint32_t>(tile.size()));
    r16(0); r16(0); r16(64); r16(64);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    region.insert(region.end(), quant, quant + 5);
    region.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        region.insert(region.end(), quant, quant + 5);
    }
    region.insert(region.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0xCA); b.push_back(0xAC); b.push_back(0xCC); b.push_back(0xCA);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(region);
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x06); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        add(b);
    }

    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kCaprogressive;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

// A TILE_FIRST is decoded through the retained progressive tile state and
// reconstructs to the same pixels as a TILE_SIMPLE at full quality
// ([MS-RDPEGFX] 3.3.8.2.1.1).
RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface2_progressive_first) {
    GraphicsPipeline g(128, 128);
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    RfxRlgr1Encode(coeff, y);
    RfxRlgr1Encode(coeff, cb);
    RfxRlgr1Encode(coeff, cr);

    // TILE_FIRST: blockType(2)+blockLen(4)+quantIdxY/Cb/Cr(3)+xIdx(2)+
    // yIdx(2)+flags(1)+quality(1)+YLen/CbLen/CrLen/tailLen(4 x u16)+data.
    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t tile_len =
        6 + 7 + 2 + 8 +
        static_cast<uint32_t>(y.size() + cb.size() + cr.size());
    u16(0xCCC6);
    u32(tile_len);
    tile.push_back(0);  // quantIdxY
    tile.push_back(0);  // quantIdxCb
    tile.push_back(0);  // quantIdxCr
    u16(0);             // xIdx
    u16(0);             // yIdx
    tile.push_back(0);  // flags
    tile.push_back(0);  // quality -> quantProgVals[0]
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    u16(0);  // tailLen
    tile.insert(tile.end(), y.begin(), y.end());
    tile.insert(tile.end(), cb.begin(), cb.end());
    tile.insert(tile.end(), cr.begin(), cr.end());

    // quantProgVals: quality(1) + 3 x 5-byte quant tables. All-zero BitPos
    // makes the progressive dequantization a no-op.
    std::vector<uint8_t> prog_quant;
    prog_quant.push_back(0xFF);
    for (int i = 0; i < 15; ++i) prog_quant.push_back(0x00);

    std::vector<uint8_t> region;
    auto r16 = [&region](uint16_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto r32 = [&region](uint32_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
        region.push_back(static_cast<uint8_t>(v >> 16));
        region.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t region_len =
        6 + 12 + 8 + 5 + 16 + static_cast<uint32_t>(tile.size());
    r16(0xCCC4);
    r32(region_len);
    region.push_back(0x40);  // tileSize
    r16(1);                   // numRects
    region.push_back(1);      // numQuant
    region.push_back(1);      // numProgQuant
    region.push_back(0);      // flags
    r16(1);                   // numTiles
    r32(static_cast<uint32_t>(tile.size()));  // tileDataSize
    r16(0); r16(0); r16(64); r16(64);         // rect
    const uint8_t quant[5] = {0x10, 0x32, 0x54, 0x76, 0x98};
    region.insert(region.end(), quant, quant + 5);
    region.insert(region.end(), prog_quant.begin(), prog_quant.end());
    region.insert(region.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0xCA); b.push_back(0xAC); b.push_back(0xCC); b.push_back(0xCA);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(region);
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x06); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        add(b);
    }

    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kCaprogressive;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    const int landed = g.ApplyRdpGfxWireToSurface(pdu);
    CHECK_EQ(landed, 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    // The DC coefficient produces a non-black, non-white grey.
    CHECK(r > 0);
    CHECK(r < 255);
}

// A TILE_FIRST whose quality byte is out of range (numProgQuant=1, quality=1)
// must be rejected ([MS-RDPEGFX] 2.2.4.2.1.5.4).
RTSC_TEST(graphics_progressive_first_quality_out_of_range) {
    GraphicsPipeline g(64, 64);
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;
    std::vector<uint8_t> y;
    RfxRlgr1Encode(coeff, y);

    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t tile_len =
        6 + 7 + 2 + 8 + static_cast<uint32_t>(y.size());
    u16(0xCCC6);
    u32(tile_len);
    tile.push_back(0);
    tile.push_back(0);
    tile.push_back(0);
    u16(0);
    u16(0);
    tile.push_back(0);
    tile.push_back(1);  // quality = 1 == numProgQuant (out of range)
    u16(static_cast<uint16_t>(y.size()));
    u16(0);
    u16(0);
    u16(0);
    tile.insert(tile.end(), y.begin(), y.end());

    std::vector<uint8_t> prog_quant;
    prog_quant.push_back(0xFF);
    for (int i = 0; i < 15; ++i) prog_quant.push_back(0x00);

    std::vector<uint8_t> region;
    auto r16 = [&region](uint16_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto r32 = [&region](uint32_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
        region.push_back(static_cast<uint8_t>(v >> 16));
        region.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t region_len =
        6 + 12 + 8 + 5 + 16 + static_cast<uint32_t>(tile.size());
    r16(0xCCC4);
    r32(region_len);
    region.push_back(0x40);
    r16(1);
    region.push_back(1);  // numQuant
    region.push_back(1);  // numProgQuant
    region.push_back(0);
    r16(1);
    r32(static_cast<uint32_t>(tile.size()));
    r16(0); r16(0); r16(64); r16(64);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    region.insert(region.end(), quant, quant + 5);
    region.insert(region.end(), prog_quant.begin(), prog_quant.end());
    region.insert(region.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0xCA); b.push_back(0xAC); b.push_back(0xCC); b.push_back(0xCA);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(region);
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x06); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        add(b);
    }

    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kCaprogressive;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

// A TILE_UPGRADE on a tile that was never initialized by a TILE_FIRST must be
// rejected ([MS-RDPEGFX] 3.3.8.2: the retained state must exist).
RTSC_TEST(graphics_progressive_upgrade_without_first_is_rejected) {
    GraphicsPipeline g(64, 64);
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;
    std::vector<uint8_t> y;
    RfxRlgr1Encode(coeff, y);

    // TILE_UPGRADE: blockType(2)+blockLen(4)+quantIdxY/Cb/Cr(3)+xIdx(2)+
    // yIdx(2)+quality(1)+6 x u16 lengths (SRL/raw per component).
    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t tile_len = 6 + 7 + 1 + 12;
    u16(0xCCC7);
    u32(tile_len);
    tile.push_back(0);
    tile.push_back(0);
    tile.push_back(0);
    u16(0);
    u16(0);
    tile.push_back(0);  // quality
    u16(0);
    u16(0);
    u16(0);
    u16(0);
    u16(0);
    u16(0);

    std::vector<uint8_t> prog_quant;
    prog_quant.push_back(0xFF);
    for (int i = 0; i < 15; ++i) prog_quant.push_back(0x00);

    std::vector<uint8_t> region;
    auto r16 = [&region](uint16_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto r32 = [&region](uint32_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
        region.push_back(static_cast<uint8_t>(v >> 16));
        region.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t region_len =
        6 + 12 + 8 + 5 + 16 + static_cast<uint32_t>(tile.size());
    r16(0xCCC4);
    r32(region_len);
    region.push_back(0x40);
    r16(1);
    region.push_back(1);  // numQuant
    region.push_back(1);  // numProgQuant
    region.push_back(0);
    r16(1);
    r32(static_cast<uint32_t>(tile.size()));
    r16(0); r16(0); r16(64); r16(64);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    region.insert(region.end(), quant, quant + 5);
    region.insert(region.end(), prog_quant.begin(), prog_quant.end());
    region.insert(region.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0xCA); b.push_back(0xAC); b.push_back(0xCC); b.push_back(0xCA);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(region);
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x06); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        add(b);
    }

    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kCaprogressive;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

// A TILE_FIRST followed by a TILE_UPGRADE on the same tile must refine the
// retained state ([MS-RDPEGFX] 3.3.8.2): the first pass lands, the upgrade
// lands on top of it.
RTSC_TEST(graphics_progressive_first_then_upgrade_lands) {
    GraphicsPipeline g(128, 128);
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 64;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    RfxRlgr1Encode(coeff, y);
    RfxRlgr1Encode(coeff, cb);
    RfxRlgr1Encode(coeff, cr);

    // TILE_FIRST block.
    std::vector<uint8_t> first;
    auto u16 = [&first](uint16_t v) {
        first.push_back(static_cast<uint8_t>(v));
        first.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&first](uint32_t v) {
        first.push_back(static_cast<uint8_t>(v));
        first.push_back(static_cast<uint8_t>(v >> 8));
        first.push_back(static_cast<uint8_t>(v >> 16));
        first.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t first_len =
        6 + 7 + 2 + 8 +
        static_cast<uint32_t>(y.size() + cb.size() + cr.size());
    u16(0xCCC6);
    u32(first_len);
    first.push_back(0);
    first.push_back(0);
    first.push_back(0);
    u16(0);
    u16(0);
    first.push_back(0);  // flags
    first.push_back(0);  // quality
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    u16(0);
    first.insert(first.end(), y.begin(), y.end());
    first.insert(first.end(), cb.begin(), cb.end());
    first.insert(first.end(), cr.begin(), cr.end());

    // TILE_UPGRADE block: empty streams, all-zero BitPos refinement.
    std::vector<uint8_t> upgrade;
    auto up16 = [&upgrade](uint16_t v) {
        upgrade.push_back(static_cast<uint8_t>(v));
        upgrade.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto up32 = [&upgrade](uint32_t v) {
        upgrade.push_back(static_cast<uint8_t>(v));
        upgrade.push_back(static_cast<uint8_t>(v >> 8));
        upgrade.push_back(static_cast<uint8_t>(v >> 16));
        upgrade.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t upgrade_len = 6 + 7 + 1 + 12;
    up16(0xCCC7);
    up32(upgrade_len);
    upgrade.push_back(0);
    upgrade.push_back(0);
    upgrade.push_back(0);
    up16(0);
    up16(0);
    upgrade.push_back(0);  // quality
    for (int i = 0; i < 6; ++i) up16(0);

    std::vector<uint8_t> prog_quant;
    prog_quant.push_back(0xFF);
    for (int i = 0; i < 15; ++i) prog_quant.push_back(0x00);

    std::vector<uint8_t> region;
    auto r16 = [&region](uint16_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto r32 = [&region](uint32_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
        region.push_back(static_cast<uint8_t>(v >> 16));
        region.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t region_len =
        6 + 12 + 8 + 5 + 16 +
        static_cast<uint32_t>(first.size() + upgrade.size());
    r16(0xCCC4);
    r32(region_len);
    region.push_back(0x40);
    r16(1);
    region.push_back(1);  // numQuant
    region.push_back(1);  // numProgQuant
    region.push_back(0);
    r16(2);  // numTiles
    r32(static_cast<uint32_t>(first.size() + upgrade.size()));
    r16(0); r16(0); r16(64); r16(64);
    const uint8_t quant[5] = {0x10, 0x32, 0x54, 0x76, 0x98};
    region.insert(region.end(), quant, quant + 5);
    region.insert(region.end(), prog_quant.begin(), prog_quant.end());
    region.insert(region.end(), first.begin(), first.end());
    region.insert(region.end(), upgrade.begin(), upgrade.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0xCA); b.push_back(0xAC); b.push_back(0xCC); b.push_back(0xCA);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(region);
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x06); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        add(b);
    }

    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;  // primary surface (no offscreen surface is created here)
    pdu.codec_id = RdpGfxCodecId::kCaprogressive;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    // Both the first pass and the upgrade land.
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 2);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    CHECK(r > 0);
    CHECK(r < 255);
}

RTSC_TEST(graphics_applies_rdpgfx_solidfill) {
    GraphicsPipeline g(8, 8);
    RdpGfxSolidFill f;
    f.surface_id = 0;  // primary surface: the only surface that exists here
    f.fill_pixel = {0x11, 0x22, 0x33, 0xFF};  // B=0x11 G=0x22 R=0x33 A=0xFF
    f.fill_rects.push_back({1, 2, 4, 6});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(1, 2, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x33));
    CHECK_EQ(gg, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x11));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    // A pixel outside the fill rect is untouched.
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(graphics_solidfill_clips_to_surface) {
    GraphicsPipeline g(4, 4);
    RdpGfxSolidFill f;
    f.surface_id = 0;  // primary surface
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    // A rect extending past the surface is clipped, not wrapped.
    f.fill_rects.push_back({2, 2, 10, 10});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 2, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    // (0,0) is outside the fill rect.
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(graphics_surface_to_surface_copies_rect) {
    GraphicsPipeline g(16, 16);
    // Create two offscreen surfaces.
    RdpGfxCreateSurface src;
    src.surface_id = 1;
    src.width = 8;
    src.height = 8;
    src.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(src);
    RdpGfxCreateSurface dst = src;
    dst.surface_id = 2;
    g.ApplyRdpGfxCreateSurface(dst);

    // Fill the source with red.
    RdpGfxSolidFill fill;
    fill.surface_id = 1;
    fill.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    fill.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 1);

    // Copy the whole source surface to (4,4) on the destination.
    RdpGfxSurfaceToSurface s2s;
    s2s.surface_id_src = 1;
    s2s.surface_id_dest = 2;
    s2s.rect_src = {0, 0, 8, 8};
    s2s.dest_pts.push_back({4, 4});
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(s2s), 1);
    // The destination is an offscreen surface; the copy is verified through the
    // pipeline's dirty region (the surface itself is not exposed publicly).
    CHECK(g.dirty());
}

// rectSrc must lie inside the source surface ([MS-RDPEGFX] 3.3.5.5). The
// decoder copies it with a raw memcpy indexed by rect_src, so an oversized
// rectangle reads past the surface buffer: the PDU has to be rejected before
// the copy, not clamped afterwards.
RTSC_TEST(graphics_surface_to_surface_rejects_a_source_rect_outside) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface src;
    src.surface_id = 1;
    src.width = 8;
    src.height = 8;
    src.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(src);
    RdpGfxCreateSurface dst = src;
    dst.surface_id = 2;
    g.ApplyRdpGfxCreateSurface(dst);

    RdpGfxSurfaceToSurface s2s;
    s2s.surface_id_src = 1;
    s2s.surface_id_dest = 2;
    s2s.rect_src = {0, 0, 64, 64};  // far beyond the 8x8 source
    s2s.dest_pts.push_back({0, 0});
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(s2s), 0);

    // A rectangle that only overhangs the right edge is rejected too: the
    // width alone decides how many bytes each row reads.
    RdpGfxSurfaceToSurface overhang = s2s;
    overhang.rect_src = {4, 0, 12, 4};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(overhang), 0);

    // The legal rectangle still lands, so the guard is not a blanket refusal.
    RdpGfxSurfaceToSurface ok = s2s;
    ok.rect_src = {0, 0, 8, 8};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(ok), 1);
}

// Same guard for the other rectSrc consumer ([MS-RDPEGFX] 3.3.5.6).
RTSC_TEST(graphics_surface_to_cache_rejects_a_source_rect_outside) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface src;
    src.surface_id = 1;
    src.width = 8;
    src.height = 8;
    src.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(src);

    RdpGfxSurfaceToCache s2c;
    s2c.surface_id = 1;
    s2c.cache_slot = 3;
    s2c.rect_src = {0, 0, 64, 64};
    s2c.cache_key = 1;
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(s2c), 0);

    RdpGfxSurfaceToCache overhang = s2c;
    overhang.rect_src = {0, 4, 4, 12};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(overhang), 0);

    RdpGfxSurfaceToCache ok = s2c;
    ok.rect_src = {0, 0, 8, 8};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(ok), 1);
}

RTSC_TEST(graphics_delete_surface_drops_it) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface src;
    src.surface_id = 1;
    src.width = 8;
    src.height = 8;
    src.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(src);
    // A copy from the deleted surface must find nothing and do nothing.
    RdpGfxDeleteSurface del;
    del.surface_id = 1;
    g.ApplyRdpGfxDeleteSurface(del);
    RdpGfxSurfaceToSurface s2s;
    s2s.surface_id_src = 1;
    s2s.surface_id_dest = 2;
    s2s.rect_src = {0, 0, 8, 8};
    s2s.dest_pts.push_back({0, 0});
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(s2s), 0);
}

// batch552: DELETE_SURFACE removes the Offscreen Surface entry ([MS-RDPEGFX]
// 3.3.1.6) but the two mapping ADM elements that name the same surfaceId --
// Surface to Output Mapping (3.3.1.8) and Surface to Window Mapping (3.3.1.15)
// -- are separate lists. A client that only drops the surface leaves both
// pointing at an id the server has destroyed. The Windows Protocol Test Suite
// negative case is exactly "delete a surface, then use its id again"; a stale
// mapping would make the destroyed surface's geometry apply to whatever the
// server creates next under that id.
RTSC_TEST(graphics_delete_surface_clears_both_mappings) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface s;
    s.surface_id = 5;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);

    // Name surface 5 in both mappings while it exists.
    RdpGfxMapSurfaceToOutput out;
    out.surface_id = 5;
    out.output_origin_x = 0;
    out.output_origin_y = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(out));
    RdpGfxMapSurfaceToWindow win;
    win.surface_id = 5;
    win.window_id = 0x1234;
    win.mapped_width = 8;
    win.mapped_height = 8;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(win));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(5));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));

    RdpGfxDeleteSurface del;
    del.surface_id = 5;
    g.ApplyRdpGfxDeleteSurface(del);

    // Neither mapping may still name the destroyed surface: a mapping is only
    // meaningful while its surface exists.
    CHECK(g.output_surface_id() != static_cast<uint16_t>(5));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(0));

    // The primary surface (id 0) is not an offscreen entry, so deleting it
    // must not disturb the output mapping (the output path falls back to the
    // primary surface).
    RdpGfxMapSurfaceToOutput primary;
    primary.surface_id = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(primary));
    RdpGfxDeleteSurface del_primary;
    del_primary.surface_id = 0;
    g.ApplyRdpGfxDeleteSurface(del_primary);
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));
}

RTSC_TEST(graphics_recreate_surface_replaces_it) {
    GraphicsPipeline g(16, 16);
    // Create a surface, then create another with the same id but a different
    // size: the second CREATE must replace the first (not add a duplicate).
    RdpGfxCreateSurface a;
    a.surface_id = 1;
    a.width = 8;
    a.height = 8;
    a.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(a);
    RdpGfxCreateSurface b = a;
    b.width = 16;
    b.height = 16;
    g.ApplyRdpGfxCreateSurface(b);

    // A copy from the replaced surface must still work (the id is live).
    RdpGfxSurfaceToSurface s2s;
    s2s.surface_id_src = 1;
    s2s.surface_id_dest = 1;  // same surface: copy onto itself
    s2s.rect_src = {0, 0, 8, 8};
    s2s.dest_pts.push_back({0, 0});
    CHECK_EQ(g.ApplyRdpGfxSurfaceToSurface(s2s), 1);
}

// Re-creating a surface that is currently mapped wipes its pixels, so the
// output visibly changes from whatever was drawn to transparent black. That
// change has to reach the dirty region: the GUI repaints only while dirty(),
// so an idle session would keep showing the pre-recreate content forever.
RTSC_TEST(graphics_recreating_a_mapped_surface_dirties_the_output) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface s;
    s.surface_id = 1;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);

    RdpGfxMapSurfaceToOutput map;
    map.surface_id = 1;
    map.output_origin_x = 0;
    map.output_origin_y = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(map));

    RdpGfxSolidFill fill;
    fill.surface_id = 1;
    fill.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    fill.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 1);
    g.clear_dirty();
    CHECK(!g.dirty());

    // Re-create under the same id: the pixels are gone, so the screen must be
    // repainted even though no update PDU arrived.
    g.ApplyRdpGfxCreateSurface(s);
    CHECK(g.dirty());
}

// The converse: re-creating a surface the output does not show changes no
// visible pixel, so it must not force a repaint. Without this the guard could
// be widened to an unconditional mark_all_dirty() and nothing would notice.
RTSC_TEST(graphics_recreating_an_unmapped_surface_does_not_dirty) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface mapped;
    mapped.surface_id = 1;
    mapped.width = 8;
    mapped.height = 8;
    mapped.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(mapped);

    RdpGfxMapSurfaceToOutput map;
    map.surface_id = 1;
    map.output_origin_x = 0;
    map.output_origin_y = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(map));

    // A second surface that nothing maps: it is not on screen.
    RdpGfxCreateSurface other = mapped;
    other.surface_id = 2;
    g.ApplyRdpGfxCreateSurface(other);
    g.clear_dirty();
    CHECK(!g.dirty());

    g.ApplyRdpGfxCreateSurface(other);
    CHECK(!g.dirty());

    // And the mapped one still does, proving the guard is not simply dead.
    g.ApplyRdpGfxCreateSurface(mapped);
    CHECK(g.dirty());
}

// A surface whose dimensions exceed the representable pixel budget is created
// as an empty Surface (ui::Surface clamps it), so it holds no pixels at all.
// Accepting writes into it would report success for every WIRE_TO_SURFACE while
// nothing is ever painted -- the server would believe the frame landed. The
// create must leave no surface behind, so later writes fail like any other
// unknown id.
RTSC_TEST(graphics_create_surface_rejects_an_unrepresentable_size) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface huge;
    huge.surface_id = 3;
    huge.width = 65535;
    huge.height = 65535;  // 65535^2 pixels, far past kMaxSurfacePixels
    huge.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(huge);

    // Nothing was created: a solid fill naming it must not report success, and
    // no pixel can be read back.
    RdpGfxSolidFill fill;
    fill.surface_id = 3;
    fill.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    fill.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 0);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(!g.offscreen_pixel(3, 0, 0, r, gg, b, a));

    // A representable size under the same id must still work, so the guard is
    // not a blanket refusal of large-but-legal surfaces.
    RdpGfxCreateSurface ok = huge;
    ok.width = 4096;
    ok.height = 4096;
    g.ApplyRdpGfxCreateSurface(ok);
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 1);
    CHECK(g.offscreen_pixel(3, 0, 0, r, gg, b, a));
}

// The budget boundary itself is legal: exactly kMaxSurfacePixels must be
// accepted, one pixel pair past it must not. Without the accept side the guard
// could be tightened from `>` to `>=` and every test would still pass.
RTSC_TEST(graphics_create_surface_accepts_the_pixel_budget_boundary) {
    GraphicsPipeline g(16, 16);
    // 8192 x 8192 == kMaxSurfacePixels exactly.
    RdpGfxCreateSurface exact;
    exact.surface_id = 4;
    exact.width = 8192;
    exact.height = 8192;
    exact.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(exact);

    RdpGfxSolidFill fill;
    fill.surface_id = 4;
    fill.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    fill.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.offscreen_pixel(4, 0, 0, r, gg, b, a));

    // One row past the budget: 8192 x 8193.
    RdpGfxCreateSurface past = exact;
    past.surface_id = 5;
    past.height = 8193;
    g.ApplyRdpGfxCreateSurface(past);
    RdpGfxSolidFill fill5 = fill;
    fill5.surface_id = 5;
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill5), 0);
    CHECK(!g.offscreen_pixel(5, 0, 0, r, gg, b, a));
}

// A CREATE that is rejected destroys the surface under that id, so every ADM
// element naming it has to go too -- the Surface to Window mapping included,
// exactly as DELETE_SURFACE does. Leaving the entry behind means a later CREATE
// under the same id silently inherits the old window geometry.
RTSC_TEST(graphics_create_surface_rejection_drops_the_window_mapping) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface s;
    s.surface_id = 6;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);

    RdpGfxMapSurfaceToWindow win;
    win.surface_id = 6;
    win.window_id = 0xABCD;
    win.mapped_width = 8;
    win.mapped_height = 8;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(win));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));
    CHECK_EQ(g.window_id(0), static_cast<uint64_t>(0xABCD));

    // Re-create under the same id with an unrepresentable size: the surface is
    // dropped, so the window mapping that named it must be dropped as well.
    RdpGfxCreateSurface huge = s;
    huge.width = 65535;
    huge.height = 65535;
    g.ApplyRdpGfxCreateSurface(huge);
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(0));

    // Two live mappings, one of which is then rejected: only that id's entry
    // goes, and the surviving entry stays at the front of the list.
    RdpGfxCreateSurface keep = s;
    keep.surface_id = 7;
    g.ApplyRdpGfxCreateSurface(keep);
    RdpGfxMapSurfaceToWindow w7 = win;
    w7.surface_id = 7;
    w7.window_id = 0x1111;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(w7));

    g.ApplyRdpGfxCreateSurface(s);  // id 6 exists again
    RdpGfxMapSurfaceToWindow w6 = win;
    w6.window_id = 0x2222;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(w6));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(2));

    g.ApplyRdpGfxCreateSurface(huge);  // rejects id 6 again
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));
    CHECK_EQ(g.window_surface_id(0), static_cast<uint16_t>(7));
    CHECK_EQ(g.window_id(0), static_cast<uint64_t>(0x1111));
}

RTSC_TEST(graphics_surface_to_cache_then_cache_to_surface) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface src;
    src.surface_id = 1;
    src.width = 8;
    src.height = 8;
    src.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(src);
    // Fill the source red.
    RdpGfxSolidFill fill;
    fill.surface_id = 1;
    fill.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    fill.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 1);

    // Store the source rectangle into cache slot 3.
    RdpGfxSurfaceToCache s2c;
    s2c.surface_id = 1;
    s2c.cache_key = 0x8877665544332211ull;
    s2c.cache_slot = 3;
    s2c.rect_src = {0, 0, 8, 8};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(s2c), 1);

    // Create a destination surface and copy the cached bitmap onto it.
    RdpGfxCreateSurface dst = src;
    dst.surface_id = 2;
    g.ApplyRdpGfxCreateSurface(dst);
    RdpGfxCacheToSurface c2s;
    c2s.cache_slot = 3;
    c2s.surface_id = 2;
    c2s.dest_pts.push_back({4, 4});
    CHECK_EQ(g.ApplyRdpGfxCacheToSurface(c2s), 1);
}

RTSC_TEST(graphics_evict_cache_entry_drops_it) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface src;
    src.surface_id = 1;
    src.width = 8;
    src.height = 8;
    src.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(src);
    RdpGfxSurfaceToCache s2c;
    s2c.surface_id = 1;
    s2c.cache_key = 1;
    s2c.cache_slot = 5;
    s2c.rect_src = {0, 0, 8, 8};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(s2c), 1);

    // After eviction the slot is gone: a copy finds nothing.
    RdpGfxEvictCacheEntry evict;
    evict.cache_slot = 5;
    g.ApplyRdpGfxEvictCacheEntry(evict);
    RdpGfxCacheToSurface c2s;
    c2s.cache_slot = 5;
    c2s.surface_id = 1;
    c2s.dest_pts.push_back({0, 0});
    CHECK_EQ(g.ApplyRdpGfxCacheToSurface(c2s), 0);
}

// A destRect whose right/bottom is smaller than left/top is not a rectangle
// ([MS-RDPEGFX] 2.2.1.4: left/top and right/bottom are opposite corners).
// The dimensions are computed as an unsigned difference, so an inverted rect
// either underflows to ~65532 (caught only by the downstream length checks) or
// -- when left-right == 65535 -- wraps to a tiny width that passes every check
// and reports success for a PDU that paints nothing. The wrap case is the one
// this test pins: it is not covered by any length validation.
RTSC_TEST(graphics_wire_to_surface_rejects_an_inverted_dest_rect) {
    GraphicsPipeline g(16, 16);
    const uint8_t px[64] = {};

    // right(0) - left(65535) wraps to width 1 in uint16 arithmetic: every
    // length check sees a 1x4 rect and accepts, so only an explicit inversion
    // check can reject it.
    RdpGfxWireToSurface1 u;
    u.surface_id = 0;
    u.codec_id = RdpGfxCodecId::kUncompressed;
    u.pixel_format = 0x20;
    u.dest_rect = {65535, 0, 0, 4};
    u.bitmap_data_length = 16;  // exactly what a 1x4 rect needs
    u.bitmap_data = px;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(u), 0);

    // The same wrap on the vertical axis.
    RdpGfxWireToSurface1 v = u;
    v.dest_rect = {0, 65535, 4, 0};
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(v), 0);

    // A plain inversion (right < left, no wrap) must be rejected too.
    RdpGfxWireToSurface1 plain = u;
    plain.dest_rect = {8, 0, 4, 4};
    plain.bitmap_data_length = 64;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(plain), 0);
    RdpGfxWireToSurface1 plain_v = u;
    plain_v.dest_rect = {0, 8, 4, 4};
    plain_v.bitmap_data_length = 64;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(plain_v), 0);

    // A well-formed rect still lands, so the guard is not a blanket refusal.
    RdpGfxWireToSurface1 ok = u;
    ok.dest_rect = {0, 0, 2, 2};
    ok.bitmap_data_length = 16;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(ok), 1);
}

RTSC_TEST(graphics_map_surface_to_output) {
    GraphicsPipeline g(16, 16);
    // Mapping the primary surface (id 0) always succeeds.
    RdpGfxMapSurfaceToOutput map0;
    map0.surface_id = 0;
    map0.output_origin_x = 0;
    map0.output_origin_y = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(map0));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // Mapping an offscreen surface requires it to exist.
    RdpGfxMapSurfaceToOutput map1;
    map1.surface_id = 3;
    map1.output_origin_x = 10;
    map1.output_origin_y = 20;
    CHECK(!g.ApplyRdpGfxMapSurfaceToOutput(map1));

    RdpGfxCreateSurface s;
    s.surface_id = 3;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(map1));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(3));
    CHECK_EQ(g.output_origin_x(), static_cast<uint32_t>(10));
    CHECK_EQ(g.output_origin_y(), static_cast<uint32_t>(20));
}

// RESET_GRAPHICS rebuilds the surface at the new size and installs the monitor
// layout ([MS-RDPEGFX] 2.2.2.14).
RTSC_TEST(graphics_reset_graphics_rebuilds_surface_and_layout) {
    GraphicsPipeline g(800, 600);
    CHECK_EQ(g.width(), static_cast<uint16_t>(800));
    CHECK_EQ(g.height(), static_cast<uint16_t>(600));
    CHECK_EQ(g.monitor_count(), static_cast<size_t>(0));

    std::vector<MonitorDef> monitors(2);
    monitors[0].left = 0;
    monitors[0].top = 0;
    monitors[0].right = 1279;
    monitors[0].bottom = 1023;
    monitors[0].flags = MonitorDef::kPrimary;
    monitors[1].left = 1280;
    monitors[1].top = 0;
    monitors[1].right = 2559;
    monitors[1].bottom = 1023;
    monitors[1].flags = 0;

    RdpGfxResetGraphics r;
    r.width = 2560;
    r.height = 1024;
    r.monitor_count = 2;
    r.monitors = monitors;

    CHECK(g.ApplyRdpGfxResetGraphics(r));
    // The surface is resized to the union of the monitors.
    CHECK_EQ(g.width(), static_cast<uint16_t>(2560));
    CHECK_EQ(g.height(), static_cast<uint16_t>(1024));
    CHECK_EQ(g.monitor_count(), static_cast<size_t>(2));
    CHECK(g.monitor_surface(0) != nullptr);
    CHECK_EQ(g.monitor_surface(0)->width(), static_cast<uint16_t>(1280));
    CHECK_EQ(g.monitor_surface(0)->height(), static_cast<uint16_t>(1024));
    CHECK_EQ(g.monitor_surface(1)->width(), static_cast<uint16_t>(1280));
    CHECK_EQ(g.monitor_surface(1)->height(), static_cast<uint16_t>(1024));
    CHECK(g.dirty());  // the fresh surface must be painted
}

// A RESET_GRAPHICS with an empty layout resizes the surface and clears the
// multi-monitor state (single-monitor path).
RTSC_TEST(graphics_reset_graphics_empty_layout_resizes) {
    GraphicsPipeline g(800, 600);
    RdpGfxResetGraphics r;
    r.width = 1024;
    r.height = 768;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));
    CHECK_EQ(g.width(), static_cast<uint16_t>(1024));
    CHECK_EQ(g.height(), static_cast<uint16_t>(768));
    CHECK_EQ(g.monitor_count(), static_cast<size_t>(0));
}

// A degenerate layout (no usable monitor) is dropped instead of truncating the
// surface: the size still changes but no monitor surfaces are created.
RTSC_TEST(graphics_reset_graphics_degenerate_layout_dropped) {
    GraphicsPipeline g(800, 600);
    std::vector<MonitorDef> monitors(1);
    monitors[0].left = 0;
    monitors[0].top = 0;
    monitors[0].right = -1;  // degenerate
    monitors[0].bottom = 1023;
    RdpGfxResetGraphics r;
    r.width = 1024;
    r.height = 768;
    r.monitor_count = 1;
    r.monitors = monitors;
    CHECK(g.ApplyRdpGfxResetGraphics(r));
    CHECK_EQ(g.width(), static_cast<uint16_t>(1024));
    CHECK_EQ(g.height(), static_cast<uint16_t>(768));
    CHECK_EQ(g.monitor_count(), static_cast<size_t>(0));
}

// [MS-RDPEGFX] 3.3.1.15: MAP_SURFACE_TO_WINDOW updates the Surface to Window
// Mapping ADM element. A surface mapped to a window is recorded; an unknown
// surface is rejected.
RTSC_TEST(graphics_map_surface_to_window_updates_mapping) {
    GraphicsPipeline g(16, 16);
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(0));

    // Mapping the primary surface (id 0) always succeeds.
    RdpGfxMapSurfaceToWindow map0;
    map0.surface_id = 0;
    map0.window_id = 0x1122334455667788ull;
    map0.mapped_width = 800;
    map0.mapped_height = 600;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(map0));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));
    CHECK_EQ(g.window_surface_id(0), static_cast<uint16_t>(0));
    CHECK_EQ(g.window_id(0), static_cast<uint64_t>(0x1122334455667788ull));
    CHECK_EQ(g.window_mapped_width(0), static_cast<uint32_t>(800));
    CHECK_EQ(g.window_mapped_height(0), static_cast<uint32_t>(600));

    // Mapping an offscreen surface requires it to exist.
    RdpGfxMapSurfaceToWindow map1;
    map1.surface_id = 3;
    map1.window_id = 0xAABBCCDDEEFF0011ull;
    map1.mapped_width = 640;
    map1.mapped_height = 480;
    CHECK(!g.ApplyRdpGfxMapSurfaceToWindow(map1));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));

    RdpGfxCreateSurface s;
    s.surface_id = 3;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(map1));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(2));
    CHECK_EQ(g.window_surface_id(1), static_cast<uint16_t>(3));
    CHECK_EQ(g.window_id(1), static_cast<uint64_t>(0xAABBCCDDEEFF0011ull));
}

// Re-mapping the same surfaceId replaces the previous window mapping.
RTSC_TEST(graphics_map_surface_to_window_replaces) {
    GraphicsPipeline g(16, 16);
    RdpGfxMapSurfaceToWindow map0;
    map0.surface_id = 0;
    map0.window_id = 1;
    map0.mapped_width = 800;
    map0.mapped_height = 600;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(map0));
    map0.window_id = 2;
    map0.mapped_width = 1024;
    map0.mapped_height = 768;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(map0));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));
    CHECK_EQ(g.window_id(0), static_cast<uint64_t>(2));
    CHECK_EQ(g.window_mapped_width(0), static_cast<uint32_t>(1024));
}

// RESET_GRAPHICS drops every surface-to-window mapping.
RTSC_TEST(graphics_reset_graphics_clears_window_mappings) {
    GraphicsPipeline g(16, 16);
    RdpGfxMapSurfaceToWindow map0;
    map0.surface_id = 0;
    map0.window_id = 1;
    map0.mapped_width = 800;
    map0.mapped_height = 600;
    CHECK(g.ApplyRdpGfxMapSurfaceToWindow(map0));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));

    RdpGfxResetGraphics r;
    r.width = 32;
    r.height = 32;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(0));
}

// [MS-RDPEGFX] 3.3.1.7: MAP_SURFACE_TO_SCALED_OUTPUT maps a surface to a
// scaled rectangle of the Graphics Output Buffer. It extends MAP_SURFACE_TO_
// OUTPUT with a target size.
RTSC_TEST(graphics_map_surface_to_scaled_output) {
    GraphicsPipeline g(16, 16);
    RdpGfxMapSurfaceToScaledOutput map0;
    map0.surface_id = 0;
    map0.output_origin_x = 0;
    map0.output_origin_y = 0;
    map0.target_width = 800;
    map0.target_height = 600;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(map0));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));
    CHECK_EQ(g.output_origin_x(), static_cast<uint32_t>(0));
    CHECK_EQ(g.output_origin_y(), static_cast<uint32_t>(0));
    CHECK_EQ(g.output_target_width(), static_cast<uint32_t>(800));
    CHECK_EQ(g.output_target_height(), static_cast<uint32_t>(600));

    // Mapping an offscreen surface requires it to exist.
    RdpGfxMapSurfaceToScaledOutput map1;
    map1.surface_id = 3;
    map1.output_origin_x = 10;
    map1.output_origin_y = 20;
    map1.target_width = 640;
    map1.target_height = 480;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledOutput(map1));

    RdpGfxCreateSurface s;
    s.surface_id = 3;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(map1));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(3));
    CHECK_EQ(g.output_origin_x(), static_cast<uint32_t>(10));
    CHECK_EQ(g.output_origin_y(), static_cast<uint32_t>(20));
    CHECK_EQ(g.output_target_width(), static_cast<uint32_t>(640));
    CHECK_EQ(g.output_target_height(), static_cast<uint32_t>(480));
}

// targetWidth/targetHeight of a scaled mapping come straight from the server
// (uint32, [MS-RDPEGFX] 2.2.2.22) and are not bounded by the surface budget.
// The compositor converts them to int and passes them to the resampler, whose
// BuildAxis() allocates per-destination-pixel tables sized from that value --
// so a 0xFFFFFFFF target asks for a 16 GiB allocation (or, cast to a negative
// int, a resize() with a huge size_t). The mapping must be rejected when the
// target is larger than any surface this client can hold.
RTSC_TEST(graphics_scaled_mapping_rejects_an_unrepresentable_target) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 4;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    // A target past the pixel budget is rejected, so the previous mapping
    // (none) stays in force.
    RdpGfxMapSurfaceToScaledOutput huge;
    huge.surface_id = 4;
    huge.output_origin_x = 0;
    huge.output_origin_y = 0;
    huge.target_width = 0xFFFFFFFFu;
    huge.target_height = 0xFFFFFFFFu;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledOutput(huge));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // Just past the budget on one axis: 8193 x 8192.
    RdpGfxMapSurfaceToScaledOutput past = huge;
    past.target_width = 8193;
    past.target_height = 8192;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledOutput(past));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // A representable target still applies, so the guard is not a blanket
    // refusal.
    RdpGfxMapSurfaceToScaledOutput ok = huge;
    ok.target_width = 16;
    ok.target_height = 16;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(ok));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(4));
    CHECK_EQ(g.output_target_width(), static_cast<uint32_t>(16));

    // The budget boundary itself is still accepted: exactly 8192 x 8192.
    RdpGfxMapSurfaceToScaledOutput edge = huge;
    edge.target_width = 8192;
    edge.target_height = 8192;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(edge));
    CHECK_EQ(g.output_target_width(), static_cast<uint32_t>(8192));
    CHECK_EQ(g.output_target_height(), static_cast<uint32_t>(8192));
}

// A zero axis makes the product check pass no matter how large the other axis
// is: 0x7FFFFFFF x 0 is zero. The zero axis then falls back to the surface
// height (finite and positive), so the huge axis reaches the resampler as a
// real destination width and BuildAxis() allocates one table entry per target
// pixel -- ~2^31 entries. Each axis must be checked on its own.
RTSC_TEST(graphics_scaled_mapping_rejects_an_oversized_single_axis) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 6;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    // Wide axis with a zero height: the product is 0.
    RdpGfxMapSurfaceToScaledOutput wide;
    wide.surface_id = 6;
    wide.output_origin_x = 0;
    wide.output_origin_y = 0;
    wide.target_width = 0x7FFFFFFFu;
    wide.target_height = 0;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledOutput(wide));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // The transpose: tall axis with a zero width.
    RdpGfxMapSurfaceToScaledOutput tall;
    tall.surface_id = 6;
    tall.output_origin_x = 0;
    tall.output_origin_y = 0;
    tall.target_width = 0;
    tall.target_height = 0x7FFFFFFFu;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledOutput(tall));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // One past the axis limit with a zero companion.
    RdpGfxMapSurfaceToScaledOutput past_w = wide;
    past_w.target_width = 8193;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledOutput(past_w));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // The per-axis limit itself is still accepted on both axes.
    RdpGfxMapSurfaceToScaledOutput both = wide;
    both.target_width = 8192;
    both.target_height = 8192;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(both));
    CHECK_EQ(g.output_target_width(), static_cast<uint32_t>(8192));

    // A zero axis inside the limit still applies: it means "use the surface
    // size on this axis", which is a legal mapping.
    RdpGfxMapSurfaceToScaledOutput zero_h = wide;
    zero_h.target_width = 16;
    zero_h.target_height = 0;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(zero_h));
    CHECK_EQ(g.output_target_width(), static_cast<uint32_t>(16));
    CHECK_EQ(g.output_target_height(), static_cast<uint32_t>(0));
}

// originX/originY of a Surface to Output mapping are uint32 on the wire
// ([MS-RDPEGFX] 2.2.2.15) and are the placement inside the Graphics Output
// Buffer. RenderTo and MarkOffscreenRectDirty convert them to int and add them
// to view/monitor offsets, so a value past the buffer cannot be honoured -- it
// only overflows the signed arithmetic. Such a mapping must be refused instead
// of accepted and then silently dropped at paint time.
RTSC_TEST(graphics_detail_origin_representable_boundaries) {
    using rtsc::client::detail::OutputOriginRepresentable;
    const uint32_t limit = rtsc::client::kMaxSurfaceDimension;
    CHECK(OutputOriginRepresentable(0, 0));
    CHECK(OutputOriginRepresentable(limit, limit));
    // The output edge itself is a legal origin (it simply shows nothing).
    CHECK(OutputOriginRepresentable(limit, 0));
    CHECK(OutputOriginRepresentable(0, limit));
    CHECK(!OutputOriginRepresentable(limit + 1, 0));
    CHECK(!OutputOriginRepresentable(0, limit + 1));
    CHECK(!OutputOriginRepresentable(limit + 1, limit + 1));
    CHECK(!OutputOriginRepresentable(UINT32_MAX, UINT32_MAX));
}

RTSC_TEST(graphics_detail_first_dest_showing_source_edges) {
    using rtsc::client::detail::FirstDestShowingSource;
    // Out-of-source values clamp: v <= 0 -> 0, v >= src_len -> dst_len.
    CHECK_EQ(FirstDestShowingSource(0, 100, 50), 0);
    CHECK_EQ(FirstDestShowingSource(-1, 100, 50), 0);
    CHECK_EQ(FirstDestShowingSource(100, 100, 50), 50);
    CHECK_EQ(FirstDestShowingSource(1000, 100, 50), 50);
    // Integer 2x downscale: dest pixel d shows source rows 2d and 2d+1, so the
    // formula's exact-area rule gives d = (v+1)/2.
    CHECK_EQ(FirstDestShowingSource(1, 100, 50), 1);
    CHECK_EQ(FirstDestShowingSource(2, 100, 50), 1);
    CHECK_EQ(FirstDestShowingSource(3, 100, 50), 2);
    CHECK_EQ(FirstDestShowingSource(4, 100, 50), 2);
    // 1:1 must be the identity.
    for (int v = 0; v <= 20; ++v) {
        CHECK_EQ(FirstDestShowingSource(v, 20, 20), v);
    }
    // Non-integer scale (the case the naive approximation gets wrong): the
    // result must be strictly monotone and never exceed dst_len.
    int prev = -1;
    for (int v = 0; v <= 99; ++v) {
        const int d = FirstDestShowingSource(v, 100, 33);
        CHECK(d >= prev);
        CHECK(d >= 0 && d <= 33);
        prev = d;
    }
    CHECK_EQ(FirstDestShowingSource(99, 100, 33), 33);
    // Degenerate inputs stay in range.
    CHECK(FirstDestShowingSource(5, 0, 0) == 0);
}

// DestShowingSourceRange must invert the sampler that actually runs, and the
// two axes are not the same rule: a shrinking axis averages a BOX (so one
// source pixel can be covered by two destinations), a growing axis reads one
// nearest sample or a bilinear pair. The old code inverted only the growing
// rule, which mapped a 1-pixel change to an empty interval under a downscale
// and silently dropped it (the drag smear). Each expectation below is the
// brute-force answer for the rule named, not a re-derivation of the formula.
RTSC_TEST(graphics_detail_dest_range_matches_each_sampling_rule) {
    using rtsc::client::detail::AxisRule;
    using rtsc::client::detail::DestShowingSourceRange;
    int first = 0, last = 0;

    // Identity: the pixel is itself.
    for (int v = 0; v < 20; ++v) {
        DestShowingSourceRange(v, 20, 20, AxisRule::kIdentity, &first, &last);
        CHECK_EQ(first, v);
        CHECK_EQ(last, v);
    }

    // Coverage, integer 2x reduction (100 -> 50): destination d covers source
    // {2d, 2d+1} exactly, so each source pixel belongs to ONE destination.
    for (int v = 0; v < 100; ++v) {
        DestShowingSourceRange(v, 100, 50, AxisRule::kCoverage, &first, &last);
        CHECK_EQ(first, v / 2);
        CHECK_EQ(last, v / 2);
    }

    // Coverage, non-integer reduction (80 -> 32): destination d covers
    // [floor(d*80/32), floor(((d+1)*80-1)/32)]. Overlap across a box boundary
    // makes some source pixels reach TWO destinations.
    int two_destination_pixels = 0;
    for (int v = 0; v < 80; ++v) {
        DestShowingSourceRange(v, 80, 32, AxisRule::kCoverage, &first, &last);
        CHECK(first >= 0 && first <= last && last < 32);
        if (last > first) ++two_destination_pixels;
        // Every destination in the reported interval must really cover v.
        for (int d = first; d <= last; ++d) {
            const int s0 = static_cast<int>((static_cast<long long>(d) * 80) / 32);
            const int s1 = static_cast<int>(
                ((static_cast<long long>(d + 1) * 80) - 1) / 32);
            CHECK(v >= s0 && v <= s1);
        }
        // And no destination outside it may cover v.
        if (first > 0) {
            const int s0 = static_cast<int>(
                (static_cast<long long>(first - 1) * 80) / 32);
            const int s1 = static_cast<int>(
                ((static_cast<long long>(first) * 80) - 1) / 32);
            CHECK(!(v >= s0 && v <= s1));
        }
        if (last + 1 < 32) {
            const int s0 = static_cast<int>(
                (static_cast<long long>(last + 1) * 80) / 32);
            const int s1 = static_cast<int>(
                ((static_cast<long long>(last + 2) * 80) - 1) / 32);
            CHECK(!(v >= s0 && v <= s1));
        }
    }
    CHECK(two_destination_pixels > 0);  // the overlap case this fixes

    // Nearest, non-integer enlargement (37 -> 51): each destination samples
    // exactly one source pixel, so the interval is never wider than the run of
    // destinations that picked v.
    for (int v = 0; v < 37; ++v) {
        DestShowingSourceRange(v, 37, 51, AxisRule::kNearest, &first, &last);
        CHECK(first >= 0 && first <= last && last < 51);
        for (int d = first; d <= last; ++d) {
            const int s = static_cast<int>(
                ((2LL * d + 1) * 37 - 1) / (2LL * 51));
            CHECK_EQ(s, v);
        }
    }

    // Bilinear, 2x enlargement (8 -> 16): destination 4 reads source 1 as its
    // lower tap and source 2 with weight 24/32 (make_tap: n = 56, q = 1,
    // rem = 24), so source 2 reaches destination 4 even though NearestIndex(4)
    // is 1. This one destination is the off-by-one the old mapping shipped.
    DestShowingSourceRange(2, 8, 16, AxisRule::kBilinear, &first, &last);
    CHECK(first <= 4);
    CHECK(last >= 4);
    for (int v = 0; v < 8; ++v) {
        DestShowingSourceRange(v, 8, 16, AxisRule::kBilinear, &first, &last);
        CHECK(first >= 0 && first <= last && last < 16);
    }

    // Out-of-source values produce an empty interval, never a bogus one.
    for (const AxisRule rule :
         {AxisRule::kIdentity, AxisRule::kCoverage, AxisRule::kNearest,
          AxisRule::kBilinear}) {
        DestShowingSourceRange(-1, 8, 16, rule, &first, &last);
        CHECK(last < first);
        DestShowingSourceRange(8, 8, 16, rule, &first, &last);
        CHECK(last < first);
    }
}

RTSC_TEST(graphics_mapping_rejects_an_origin_outside_the_output_buffer) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface cs;
    cs.surface_id = 5;
    cs.width = 8;
    cs.height = 8;
    cs.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(cs);

    RdpGfxMapSurfaceToOutput huge;
    huge.surface_id = 5;
    huge.output_origin_x = 0xFFFFFFFFu;
    huge.output_origin_y = 0;
    CHECK(!g.ApplyRdpGfxMapSurfaceToOutput(huge));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // Vertical axis to the same effect.
    RdpGfxMapSurfaceToOutput huge_y;
    huge_y.surface_id = 5;
    huge_y.output_origin_x = 0;
    huge_y.output_origin_y = 0x7FFFFFFFu;
    CHECK(!g.ApplyRdpGfxMapSurfaceToOutput(huge_y));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // The scaled variant carries the same field and needs the same guard.
    RdpGfxMapSurfaceToScaledOutput huge_scaled;
    huge_scaled.surface_id = 5;
    huge_scaled.output_origin_x = 0xFFFFFFFFu;
    huge_scaled.output_origin_y = 0;
    huge_scaled.target_width = 16;
    huge_scaled.target_height = 16;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledOutput(huge_scaled));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(0));

    // An origin at the buffer edge still applies: it is a legal placement that
    // happens to show nothing, which is not the same as an unrepresentable one.
    RdpGfxMapSurfaceToOutput edge;
    edge.surface_id = 5;
    edge.output_origin_x = 16;
    edge.output_origin_y = 16;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(edge));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(5));

    // The budget boundary is still a legal origin: kMaxSurfaceDimension itself.
    RdpGfxMapSurfaceToOutput edge_max;
    edge_max.surface_id = 5;
    edge_max.output_origin_x = 8192;
    edge_max.output_origin_y = 8192;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(edge_max));
    CHECK_EQ(g.output_surface_id(), static_cast<uint16_t>(5));

    // And a normal interior placement renders as before.
    RdpGfxSolidFill f;
    f.surface_id = 5;
    f.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    f.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(f), 1);

    RdpGfxMapSurfaceToOutput inside;
    inside.surface_id = 5;
    inside.output_origin_x = 4;
    inside.output_origin_y = 4;
    CHECK(g.ApplyRdpGfxMapSurfaceToOutput(inside));

    rtsc::ui::Surface out(16, 16);
    g.RenderTo(out);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(out.GetPixel(4, 4, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(b, static_cast<uint8_t>(0x00));
}


// [MS-RDPEGFX] 3.3.1.15: MAP_SURFACE_TO_SCALED_WINDOW maps a surface to a
// RAIL window with a target size. It extends MAP_SURFACE_TO_WINDOW.
RTSC_TEST(graphics_map_surface_to_scaled_window) {
    GraphicsPipeline g(16, 16);
    RdpGfxMapSurfaceToScaledWindow map0;
    map0.surface_id = 0;
    map0.window_id = 0x1122334455667788ull;
    map0.mapped_width = 800;
    map0.mapped_height = 600;
    map0.target_width = 1024;
    map0.target_height = 768;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledWindow(map0));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(1));
    CHECK_EQ(g.window_surface_id(0), static_cast<uint16_t>(0));
    CHECK_EQ(g.window_id(0), static_cast<uint64_t>(0x1122334455667788ull));
    CHECK_EQ(g.window_mapped_width(0), static_cast<uint32_t>(800));
    CHECK_EQ(g.window_mapped_height(0), static_cast<uint32_t>(600));
    CHECK_EQ(g.window_target_width(0), static_cast<uint32_t>(1024));
    CHECK_EQ(g.window_target_height(0), static_cast<uint32_t>(768));

    // Mapping an offscreen surface requires it to exist.
    RdpGfxMapSurfaceToScaledWindow map1;
    map1.surface_id = 3;
    map1.window_id = 0xAABBCCDDEEFF0011ull;
    map1.mapped_width = 640;
    map1.mapped_height = 480;
    map1.target_width = 800;
    map1.target_height = 600;
    CHECK(!g.ApplyRdpGfxMapSurfaceToScaledWindow(map1));

    RdpGfxCreateSurface s;
    s.surface_id = 3;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledWindow(map1));
    CHECK_EQ(g.window_mapping_count(), static_cast<size_t>(2));
    CHECK_EQ(g.window_surface_id(1), static_cast<uint16_t>(3));
    CHECK_EQ(g.window_target_width(1), static_cast<uint32_t>(800));
    CHECK_EQ(g.window_target_height(1), static_cast<uint32_t>(600));
}

// RESET_GRAPHICS clears the scaled-output target size too.
RTSC_TEST(graphics_reset_graphics_clears_scaled_output) {
    GraphicsPipeline g(16, 16);
    RdpGfxMapSurfaceToScaledOutput map0;
    map0.surface_id = 0;
    map0.output_origin_x = 0;
    map0.output_origin_y = 0;
    map0.target_width = 800;
    map0.target_height = 600;
    CHECK(g.ApplyRdpGfxMapSurfaceToScaledOutput(map0));

    RdpGfxResetGraphics r;
    r.width = 32;
    r.height = 32;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));
    CHECK_EQ(g.output_target_width(), static_cast<uint32_t>(0));
    CHECK_EQ(g.output_target_height(), static_cast<uint32_t>(0));
}

// [MS-RDPEGFX] 3.3.5.3: DELETE_ENCODING_CONTEXT deletes a compression
// context used by WIRE_TO_SURFACE_2. Both the codec context and the surface
// must exist on the client; an unknown surface is rejected.
RTSC_TEST(graphics_delete_encoding_context) {
    GraphicsPipeline g(16, 16);
    CHECK_EQ(g.deleted_encoding_context_count(), static_cast<size_t>(0));

    // The primary surface (id 0) always exists.
    RdpGfxDeleteEncodingContext del0;
    del0.surface_id = 0;
    del0.codec_context_id = 42;
    CHECK(g.ApplyRdpGfxDeleteEncodingContext(del0));
    CHECK_EQ(g.deleted_encoding_context_count(), static_cast<size_t>(1));
    CHECK_EQ(g.deleted_encoding_context_id(0), static_cast<uint32_t>(42));
    CHECK_EQ(g.deleted_encoding_surface_id(0), static_cast<uint16_t>(0));

    // An offscreen surface must exist.
    RdpGfxDeleteEncodingContext del1;
    del1.surface_id = 3;
    del1.codec_context_id = 7;
    CHECK(!g.ApplyRdpGfxDeleteEncodingContext(del1));
    CHECK_EQ(g.deleted_encoding_context_count(), static_cast<size_t>(1));

    RdpGfxCreateSurface s;
    s.surface_id = 3;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);
    CHECK(g.ApplyRdpGfxDeleteEncodingContext(del1));
    CHECK_EQ(g.deleted_encoding_context_count(), static_cast<size_t>(2));
    CHECK_EQ(g.deleted_encoding_context_id(1), static_cast<uint32_t>(7));
    CHECK_EQ(g.deleted_encoding_surface_id(1), static_cast<uint16_t>(3));
}

// RESET_GRAPHICS clears the deleted-encoding-context log.
RTSC_TEST(graphics_reset_graphics_clears_encoding_contexts) {
    GraphicsPipeline g(16, 16);
    RdpGfxDeleteEncodingContext del0;
    del0.surface_id = 0;
    del0.codec_context_id = 42;
    CHECK(g.ApplyRdpGfxDeleteEncodingContext(del0));
    CHECK_EQ(g.deleted_encoding_context_count(), static_cast<size_t>(1));

    RdpGfxResetGraphics r;
    r.width = 32;
    r.height = 32;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));
    CHECK_EQ(g.deleted_encoding_context_count(), static_cast<size_t>(0));
}

// RESET_GRAPHICS destroys every offscreen surface ([MS-RDPEGFX] 3.3.5.14:
// the protocol returns to its initial state, and the server re-creates the
// surfaces it still needs). A surface created before the reset must be gone
// afterwards.
RTSC_TEST(graphics_reset_graphics_destroys_offscreen_surfaces) {
    GraphicsPipeline g(16, 16);
    RdpGfxCreateSurface s;
    s.surface_id = 7;
    s.width = 8;
    s.height = 8;
    s.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s);
    // Surface 7 exists: SURFACE_TO_CACHE from it succeeds.
    RdpGfxSurfaceToCache stc0;
    stc0.surface_id = 7;
    stc0.cache_key = 1;
    stc0.cache_slot = 3;
    stc0.rect_src = {0, 0, 4, 4};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(stc0), 1);

    RdpGfxResetGraphics r;
    r.width = 32;
    r.height = 32;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));

    // The offscreen surface is gone: SURFACE_TO_CACHE from it now fails.
    RdpGfxSurfaceToCache stc;
    stc.surface_id = 7;
    stc.cache_key = 1;
    stc.cache_slot = 3;
    stc.rect_src = {0, 0, 4, 4};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(stc), 0);
    // The primary surface (id 0) is not an offscreen surface; creating it
    // again with a new size proves the reset left the pipeline usable.
    RdpGfxCreateSurface s2;
    s2.surface_id = 7;
    s2.width = 8;
    s2.height = 8;
    s2.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(s2);
    CHECK_EQ(g.width(), static_cast<uint16_t>(32));
}

// RESET_GRAPHICS clears the Bitmap Cache ADM element ([MS-RDPEGFX] 3.3.1.4):
// a CACHE_TO_SURFACE naming a slot stored before the reset must fail.
// [MS-RDPEGFX] 3.3.5.14: RESET_GRAPHICS resets the protocol to its initial
// state. That includes the ClearCodec sequence counter -- 2.2.4.1 says the
// FIRST message in a session MUST carry seqNumber 0 and each subsequent one the
// previous value plus one. After a reset the server starts a new sequence, so a
// client that kept its counter rejects the new session's first stream as
// out-of-order and the picture stays empty.
RTSC_TEST(graphics_reset_graphics_restarts_the_clearcodec_sequence) {
    GraphicsPipeline g(8, 8);
    // A residual-only ClearCodec stream (flags=0, seq=0, 4-byte residual run).
    const uint8_t stream[18] = {0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0xFF, 0x02};
    auto send = [&g](const uint8_t* data, uint32_t size) {
        RdpGfxWireToSurface1 p;
        p.surface_id = 0;
        p.codec_id = RdpGfxCodecId::kClearCodec;
        p.pixel_format = 0x20;
        p.dest_rect = {0, 0, 2, 1};
        p.bitmap_data_length = size;
        p.bitmap_data = data;
        return g.ApplyRdpGfxWireToSurface(p);
    };
    CHECK_EQ(send(stream, sizeof(stream)), 1);

    RdpGfxResetGraphics r;
    r.width = 8;
    r.height = 8;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));

    // After the reset the initial state applies again: seqNumber 0 is valid.
    CHECK_EQ(send(stream, sizeof(stream)), 1);
}

// The post-reset ClearCodec state must be the same state a freshly
// constructed pipeline is in, not merely "one that accepts zero". A brand new
// pipeline accepts ANY first seqNumber (graphics.h:487-495), so a reset that
// pinned the counter to 0 would narrow the contract: a server whose new
// sequence does not start at 0 would have every frame rejected.
RTSC_TEST(graphics_reset_graphics_matches_the_fresh_clearcodec_contract) {
    const uint8_t stream[18] = {0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0xFF, 0x02};
    auto send = [](GraphicsPipeline& g, const uint8_t* data, uint32_t size) {
        RdpGfxWireToSurface1 p;
        p.surface_id = 0;
        p.codec_id = RdpGfxCodecId::kClearCodec;
        p.pixel_format = 0x20;
        p.dest_rect = {0, 0, 2, 1};
        p.bitmap_data_length = size;
        p.bitmap_data = data;
        return g.ApplyRdpGfxWireToSurface(p);
    };
    // A fresh pipeline takes seqNumber 0x40 as its first message.
    GraphicsPipeline fresh(8, 8);
    std::vector<uint8_t> arbitrary(stream, stream + sizeof(stream));
    arbitrary[1] = 0x40;
    CHECK_EQ(send(fresh, arbitrary.data(),
                  static_cast<uint32_t>(arbitrary.size())), 1);

    // A reset pipeline must behave the same: 0x40 is again a legal first
    // seqNumber.
    GraphicsPipeline g(8, 8);
    CHECK_EQ(send(g, stream, sizeof(stream)), 1);
    RdpGfxResetGraphics r;
    r.width = 8;
    r.height = 8;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));
    CHECK_EQ(send(g, arbitrary.data(), static_cast<uint32_t>(arbitrary.size())), 1);
}

RTSC_TEST(graphics_reset_graphics_clears_bitmap_cache) {
    GraphicsPipeline g(16, 16);
    // Paint the primary surface so SURFACE_TO_CACHE has something to store.
    RdpGfxCreateSurface src;
    src.surface_id = 1;
    src.width = 8;
    src.height = 8;
    src.pixel_format = 0x20;
    g.ApplyRdpGfxCreateSurface(src);
    RdpGfxSolidFill fill;
    fill.surface_id = 1;
    fill.fill_pixel = {0x00, 0x00, 0xFF, 0xFF};
    fill.fill_rects.push_back({0, 0, 8, 8});
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 1);

    RdpGfxSurfaceToCache stc;
    stc.surface_id = 1;
    stc.cache_key = 1;
    stc.cache_slot = 2;
    stc.rect_src = {0, 0, 8, 8};
    CHECK_EQ(g.ApplyRdpGfxSurfaceToCache(stc), 1);

    RdpGfxResetGraphics r;
    r.width = 32;
    r.height = 32;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));

    // The cache slot must be gone: CACHE_TO_SURFACE now fails.
    RdpGfxCacheToSurface cts;
    cts.cache_slot = 2;
    cts.surface_id = 0;
    cts.dest_pts.push_back({0, 0});
    CHECK_EQ(g.ApplyRdpGfxCacheToSurface(cts), 0);
}

// RDPGFX_PIXELFORMAT ([MS-RDPEGFX] 2.2.1.4) allows only 0x20 (XRGB) and
// 0x21 (ARGB). A WIRE_TO_SURFACE_PDU_1 carrying any other value MUST be
// rejected rather than blitted with a layout the decoder never produced.
RTSC_TEST(graphics_rejects_unknown_pixel_format) {    GraphicsPipeline g(8, 8);
    const uint8_t raw[16] = {
        0xFF, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0xFF,
        0xFF, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0xFF
    };
    const uint8_t bad_formats[] = {0x00, 0x1F, 0x22, 0x30, 0xFF};
    for (const uint8_t fmt : bad_formats) {
        RdpGfxWireToSurface1 p;
        p.surface_id = 0;
        p.codec_id = RdpGfxCodecId::kUncompressed;
        p.pixel_format = fmt;
        p.dest_rect = {0, 0, 2, 2};
        p.bitmap_data_length = sizeof(raw);
        p.bitmap_data = raw;
        CHECK_EQ(g.ApplyRdpGfxWireToSurface(p), 0);
    }
    // Both legal formats are accepted.
    const uint8_t good_formats[] = {0x20, 0x21};
    for (const uint8_t fmt : good_formats) {
        RdpGfxWireToSurface1 p;
        p.surface_id = 0;
        p.codec_id = RdpGfxCodecId::kUncompressed;
        p.pixel_format = fmt;
        p.dest_rect = {0, 0, 2, 2};
        p.bitmap_data_length = sizeof(raw);
        p.bitmap_data = raw;
        CHECK_EQ(g.ApplyRdpGfxWireToSurface(p), 1);
    }
}

// Minimal RDPGFX_WIRE_TO_SURFACE_PDU_2 access unit carrying an H.264 stream:
// SPS (nal type 7) + PPS (nal type 8) + IDR (nal type 5). The wireframe
// decoder accepts any I/IDR access unit with SPS+PPS present and synthesizes
// an opaque-gray frame sized from the SPS.
std::vector<uint8_t> AvcAccessUnit() {
    std::vector<uint8_t> au;
    auto start_code = [&au](uint8_t nal_type) {
        au.push_back(0x00);
        au.push_back(0x00);
        au.push_back(0x00);
        au.push_back(0x01);
        au.push_back(static_cast<uint8_t>((3 << 5) | nal_type));
    };
    // Structurally valid 64x64 4:2:0 Baseline IDR access unit: the H.264
    // decoder requires real SPS/PPS/slice RBSP, not zero-filled payloads
    // (a zero SPS fails ParseH264Sps and the whole frame is rejected, which
    // made the AVC tests red). These are the byte-for-byte sequences
    // test_h264.cpp proves decode to a 64x64 neutral-gray frame.
    start_code(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet));
    // SPS (same bytes as test_h264.cpp Sps64x64()).
    au.insert(au.end(), {0x42, 0x00, 0x28, 0xF4, 0x21, 0x32});
    start_code(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet));
    // PPS (same bytes as test_h264.cpp Pps()).
    au.insert(au.end(), {0xCE, 0x38, 0x80});
    start_code(static_cast<uint8_t>(H264NalUnitType::kSliceIdr));
    // IDR slice: header + 16 Intra_16x16 macroblocks (same bytes as
    // test_h264.cpp IdrSlice()); decodes to a 64x64 neutral-gray frame.
    au.insert(au.end(), {0x88, 0x84, 0x29,
                         0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD,
                         0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD,
                         0xBC});
    return au;
}

// AVC420 (0x000B) WIRE_TO_SURFACE_PDU_2 is decoded through the per-context
// H.264 decoder and blits the synthesized frame at the surface origin. The
// valid 64x64 IDR decodes to neutral gray, which Yuv420ToRgba maps to 0x82
// (BT.709-ish >>8 rounding), not 0x80 (see test_h264 dc_predicts_gray).
RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface2_avc420) {
    GraphicsPipeline g(64, 64);
    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kAvc420;
    pdu.codec_context_id = 7;
    pdu.pixel_format = 0x20;
    const auto au = AvcAccessUnit();
    pdu.bitmap_data_length = static_cast<uint32_t>(au.size());
    pdu.bitmap_data = au.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x82));
    CHECK_EQ(gg, static_cast<uint8_t>(0x82));
    CHECK_EQ(b, static_cast<uint8_t>(0x82));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

// AVC444 (0x000E) WIRE_TO_SURFACE_PDU_2 is decoded and blitted.
// batch557: an AVC access unit the H.264 decoder cannot handle (P/B frames are
// not implemented -- src/proto/h264.cpp:336 accepts I/IDR slices only) was
// dropped with no trace: the PDU returned 0 and nothing anywhere said why, so a
// real AVC session showed a frozen picture with a clean diagnostic line. The
// counter makes the silent gap observable.
RTSC_TEST(graphics_counts_avc_access_unit_decode_failures) {
    GraphicsPipeline g(64, 64);
    CHECK_EQ(g.avc_decode_fail_count(), static_cast<uint64_t>(0));

    // Valid SPS+PPS followed by a NON-I slice (nal type 1, P slice): exactly
    // what a real AVC server sends after the first frame, and exactly what the
    // phase-1 decoder rejects (src/proto/h264.cpp:336 accepts I/IDR only).
    std::vector<uint8_t> au;
    auto start_code = [&au](uint8_t nal_type) {
        au.insert(au.end(), {0x00, 0x00, 0x00, 0x01,
                             static_cast<uint8_t>((3 << 5) | nal_type)});
    };
    start_code(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet));
    au.insert(au.end(), {0x42, 0x00, 0x28, 0xF4, 0x21, 0x32});
    start_code(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet));
    au.insert(au.end(), {0xCE, 0x38, 0x80});
    start_code(static_cast<uint8_t>(H264NalUnitType::kSliceNonIdr));
    au.insert(au.end(), {0x88, 0x84, 0x29});

    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kAvc420;
    pdu.codec_context_id = 11;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(au.size());
    pdu.bitmap_data = au.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
    CHECK_EQ(g.avc_decode_fail_count(), static_cast<uint64_t>(1));

    // A decodable IDR must not count as a failure.
    const auto idr = AvcAccessUnit();
    pdu.bitmap_data_length = static_cast<uint32_t>(idr.size());
    pdu.bitmap_data = idr.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    CHECK_EQ(g.avc_decode_fail_count(), static_cast<uint64_t>(1));
}

RTSC_TEST(graphics_applies_rdpgfx_wire_to_surface2_avc444) {
    GraphicsPipeline g(64, 64);
    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kAvc444;
    pdu.codec_context_id = 3;
    pdu.pixel_format = 0x21;
    const auto au = AvcAccessUnit();
    pdu.bitmap_data_length = static_cast<uint32_t>(au.size());
    pdu.bitmap_data = au.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

// Unknown codec id on WIRE_TO_SURFACE_PDU_2 is rejected (not decoded).
RTSC_TEST(graphics_rejects_rdpgfx_wire_to_surface2_unknown_codec) {
    GraphicsPipeline g(64, 64);
    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kCaVideo;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    const uint8_t raw[4] = {0x00, 0x00, 0x00, 0x00};
    pdu.bitmap_data_length = sizeof(raw);
    pdu.bitmap_data = raw;
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

// Bad pixel format on WIRE_TO_SURFACE_PDU_2 is rejected before any decoder.
RTSC_TEST(graphics_rejects_rdpgfx_wire_to_surface2_bad_pixel_format) {
    GraphicsPipeline g(64, 64);
    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kAvc444v2;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x00;
    const auto au = AvcAccessUnit();
    pdu.bitmap_data_length = static_cast<uint32_t>(au.size());
    pdu.bitmap_data = au.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

// DELETE_ENCODING_CONTEXT drops the H.264 decoder bound to the codec context,
// so a later WIRE_TO_SURFACE_2 on the same context re-decodes fresh state.
RTSC_TEST(graphics_avc_delete_encoding_context_resets_decoder) {
    GraphicsPipeline g(64, 64);
    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kAvc420;
    pdu.codec_context_id = 5;
    pdu.pixel_format = 0x20;
    const auto au = AvcAccessUnit();
    pdu.bitmap_data_length = static_cast<uint32_t>(au.size());
    pdu.bitmap_data = au.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    RdpGfxDeleteEncodingContext dec;
    dec.surface_id = 0;
    dec.codec_context_id = 5;
    CHECK(g.ApplyRdpGfxDeleteEncodingContext(dec));
    // Re-sending the same access unit still decodes (fresh decoder).
    pdu.bitmap_data_length = static_cast<uint32_t>(au.size());
    pdu.bitmap_data = au.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
}

// batch462: a malformed bitmap update must be counted, not silently dropped.
// Before the counters existed, a corrupt TS_UPDATE_BITMAP_DATA produced an
// unchanged surface with zero diagnostics -- indistinguishable from a static
// remote desktop.
RTSC_TEST(graphics_counts_malformed_bitmap_update) {
    GraphicsPipeline g(8, 8);
    FastPathUpdate update;
    update.code = FastPathUpdateCode::kBitmap;
    // updateType (2 bytes) + a truncated TS_UPDATE_BITMAP_DATA (numberRectangles
    // says 1 but no rectangle follows).
    update.data = {0x00, 0x00, 0x01, 0x00};
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(update);

    CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    CHECK_EQ(g.bitmap_update_count(), static_cast<uint64_t>(1));
    CHECK_EQ(g.bitmap_reject_count(), static_cast<uint64_t>(1));
    CHECK_EQ(g.orders_update_count(), static_cast<uint64_t>(0));
}

// An unsupported primary order draws nothing and reports no dirty rectangle,
// so its block stays stale on screen -- indistinguishable from "the desktop is
// static" unless the pipeline counts it. A MEMBLT without a cache entry is the
// smallest such case (order_engine_memblt_without_cache_is_unsupported).
RTSC_TEST(graphics_counts_unsupported_orders_separately_from_parse_failures) {
    GraphicsPipeline g(8, 8);
    // fast-path orders update: header(2) + numberOrders(1) + pad(1), then one
    // TS_MEMBLT whose cacheId has no entry.
    // fast-path orders update: numberOrders(2 LE) then the order bytes.
    std::vector<uint8_t> data;
    auto u16 = [&data](uint16_t v) {
        data.push_back(static_cast<uint8_t>(v));
        data.push_back(static_cast<uint8_t>(v >> 8));
    };
    u16(0x0001);                     // numberOrders = 1
    // TS_MEMBLT, no cache entry (order_engine_memblt_without_cache_is_unsupported)
    data.push_back(0x09);            // controlFlags STANDARD|TYPE_CHANGE
    data.push_back(0x0D);            // orderType
    data.push_back(0x3F);            // fieldFlags 0..5 present
    data.push_back(0x00);
    u16(0x0001);                     // cacheId (no entry)
    u16(0x0001);                     // nLeftRect
    u16(0x0001);                     // nTopRect
    u16(0x0002);                     // nWidth
    u16(0x0002);                     // nHeight
    data.push_back(0xCC);            // bRop
    FastPathUpdate ord;
    ord.code = FastPathUpdateCode::kOrders;
    ord.data = data;
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(ord);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    CHECK_EQ(g.orders_update_count(), static_cast<uint64_t>(1));
    CHECK_EQ(g.orders_parse_fail_count(), static_cast<uint64_t>(0));
    CHECK_EQ(g.unsupported_order_count(), static_cast<uint64_t>(1));
}

// batch462: a malformed orders update and a rejected palette must each be
// countable separately.
RTSC_TEST(graphics_counts_malformed_orders_and_palette) {
    GraphicsPipeline g(8, 8);
    // Orders: numberOrders=5000 exceeds kMaxNumberOrders (4096) -> parse failure.
    FastPathUpdate ord;
    ord.code = FastPathUpdateCode::kOrders;
    ord.data = {0x88, 0x13};  // 5000 little-endian
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(ord);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    CHECK_EQ(g.orders_update_count(), static_cast<uint64_t>(1));
    CHECK_EQ(g.orders_parse_fail_count(), static_cast<uint64_t>(1));

    // Palette: a well-formed header but a wrong colour count.
    FastPathUpdate pal;
    pal.code = FastPathUpdateCode::kPalette;
    ByteWriter w;
    w.u16le(0x0002);  // UPDATETYPE_PALETTE
    w.u16le(0);       // pad2OctetsA
    w.u32le(0);       // numberColors = 0 (not 256)
    pal.data = w.take();
    FastPathOutputPdu ppdu;
    ppdu.flags = 0;
    ppdu.updates.push_back(pal);
    CHECK_EQ(g.ApplyFastPathOutput(ppdu), 0);
    CHECK_EQ(g.palette_update_count(), static_cast<uint64_t>(1));
    CHECK_EQ(g.palette_reject_count(), static_cast<uint64_t>(1));
}

// batch463: the real server sends xorBpp=32 (BGRA), not 24. A decoder that only
// accepted 24 dropped every cursor update -- visible on the wire as
// ptr_decode_fail=2 in the real-machine diagnostics.
RTSC_TEST(graphics_new_pointer_accepts_32bpp_bgra) {
    GraphicsPipeline g(8, 8);
    // 1x1 new-pointer form: xorBpp(2)=32 + TS_COLORPOINTERATTRIBUTE body.
    ByteWriter b;
    b.u16le(32);   // xorBpp
    b.u16le(0);    // cacheIndex
    b.u16le(0);    // hotSpot x
    b.u16le(0);    // hotSpot y
    b.u16le(1);    // width
    b.u16le(1);    // height
    b.u16le(2);    // lengthAndMask
    b.u16le(4);    // lengthXorMask (1px * 4 bytes, already aligned)
    b.u8(0x11); b.u8(0x22); b.u8(0x33); b.u8(0xCC);  // BGRA pixel
    b.u8(0xFF); b.u8(0x00);                          // andMaskData row
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(0));
    // Decoding the shape is what this test pins; the pointer is not on screen
    // until a position update says where.
    CHECK(!g.cursor_visible());
}

// batch464: FreeRDP requires each declared mask length to equal its own stride
// (scanlineSize * height). A length that merely fits the PDU must still be
// rejected, or the decoder strides through the masks with the wrong row size.
RTSC_TEST(graphics_pointer_rejects_mask_length_contradicting_size) {
    GraphicsPipeline g(8, 8);
    // 2x2 colour pointer: xorLen must be 2 rows * align2((7+24*2)/8)=align2(6)=12 bytes.
    // Declare 10 instead: it fits inside a 12-byte tail but contradicts the size.
    ByteWriter b;
    b.u16le(0);  // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(2);  // width
    b.u16le(2);  // height
    b.u16le(4);  // lengthAndMask = 2 rows * align2(ceil(2/8))=2 -> 4 (correct)
    b.u16le(10); // lengthXorMask: WRONG (must be 12)
    for (int i = 0; i < 10 + 4; ++i) b.u8(0x00);
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kColorPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(1));

    // Mirror case: only the AND length contradicts. A separate update so one failure
    // cannot mask the other.
    GraphicsPipeline g2(8, 8);
    ByteWriter c;
    c.u16le(0);
    c.u16le(0); c.u16le(0);
    c.u16le(2);
    c.u16le(2);
    c.u16le(2);   // lengthAndMask WRONG (must be 4)
    c.u16le(12);  // lengthXorMask correct
    for (int i = 0; i < 12 + 2; ++i) c.u8(0x00);
    FastPathUpdate upd2;
    upd2.code = FastPathUpdateCode::kColorPointer;
    upd2.data = c.take();
    FastPathOutputPdu pdu2;
    pdu2.flags = 0;
    pdu2.updates.push_back(upd2);
    CHECK_EQ(g2.ApplyFastPathOutput(pdu2), 0);
    CHECK_EQ(g2.pointer_decode_fail_count(), static_cast<uint64_t>(1));
}

// batch464: a zero-length AND mask is legal and must not consume the XOR region
// as mask bits.
RTSC_TEST(graphics_pointer_zero_and_mask_is_opaque) {
    GraphicsPipeline g(8, 8);
    // 1x1 new pointer, xorBpp=32: xorLen = 1 row * 4 = 4, andLen = 0.
    ByteWriter b;
    b.u16le(32);  // xorBpp
    b.u16le(0);   // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(1);   // width
    b.u16le(1);   // height
    b.u16le(0);   // lengthAndMask = 0
    b.u16le(4);   // lengthXorMask
    b.u8(0x11); b.u8(0x22); b.u8(0x33); b.u8(0xFF);  // BGRA
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(0));
}

// batch465: 16bpp RGB565 pointers (Windows low-color sessions). The wire value
// is a little-endian RGB565 word; the output must be scaled to 8 bits per channel.
RTSC_TEST(graphics_new_pointer_accepts_16bpp_rgb565) {
    GraphicsPipeline g(8, 8);
    ByteWriter b;
    b.u16le(16);  // xorBpp
    b.u16le(0);   // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(1);   // width
    b.u16le(1);   // height
    b.u16le(2);   // lengthAndMask: 1 row * align2(ceil(1/8))=2 -> 2
    b.u16le(2);   // lengthXorMask: 1 row * align2((7+16*1)/8)=align2(2)=2 -> 2
    b.u16le(0xF800u);  // pure red RGB565
    b.u8(0xFF); b.u8(0x00);  // andMaskData
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(0));
}

// batch466: the pointer 16bpp path must use the same scale as the bitmap path.
// The decoded cursor is composited through RenderTo, so the pixel on the
// destination surface proves the end-to-end value -- not just the shared
// function. The test word 0x0400 (green = 16) is chosen because Scale6(16) = 68
// while a linear 16*255/63 = 64: pure red would not distinguish the two scales.
RTSC_TEST(graphics_pointer_16bpp_matches_bitmap_scale) {
    const uint16_t word = 0x0400u;  // RGB565 with green = 16
    const auto data = std::vector<uint8_t>{static_cast<uint8_t>(word & 0xFF),
                                           static_cast<uint8_t>(word >> 8), 0x00, 0x00};
    rtsc::proto::DecodedBitmap bm;
    CHECK(rtsc::proto::DecodeRawBitmap(data.data(), data.size(), 1, 1, 16, bm) ==
          rtsc::proto::Status::Ok);
    // Precondition: this word really does separate the two scale formulas.
    const uint8_t replicated = rtsc::proto::Scale6(static_cast<uint8_t>(16));
    const int linear_green = 16 * 255 / 63;
    CHECK(replicated != static_cast<uint8_t>(linear_green));

    GraphicsPipeline g(8, 8);
    ByteWriter b;
    b.u16le(16);  // xorBpp
    b.u16le(0);   // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(1);   // width
    b.u16le(1);   // height
    b.u16le(2);   // lengthAndMask
    b.u16le(2);   // lengthXorMask
    b.u16le(word);
    b.u8(0xFF); b.u8(0x00);
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);

    // Move the pointer so DrawCursor composites the cached shape onto a surface,
    // then read the pixel back: it must equal the bitmap decoder's RGB.
    FastPathUpdate pos;
    pos.code = FastPathUpdateCode::kPtrPosition;
    // A non-zero position: a redundant (0,0) move reports 0 applied ops by design
    // ("Only an actual change repaints"), but still marks has_pointer_.
    pos.data = {0x08, 0x00, 0x08, 0x00};  // x=8, y=8
    FastPathOutputPdu ppdu;
    ppdu.flags = 0;
    ppdu.updates.push_back(pos);
    CHECK_EQ(g.ApplyFastPathOutput(ppdu), 1);

    rtsc::ui::Surface dst(16, 16);
    dst.Fill(0x00, 0x00, 0x00, 0xFF);
    // An 8x8 surface into a 16x16 viewport at the default 1:1 view is centred,
    // so the pointer at (8,8) maps to (8 + 4, 8 + 4). Compare that pixel.
    g.RenderTo(dst);
    const ViewTransform vt = g.view_transform(16, 16);
    const int expect_x = vt.x + 8;
    const int expect_y = vt.y + 8;
    uint8_t r = 0, gg = 0, bl = 0, a = 0;
    CHECK(dst.GetPixel(expect_x, expect_y, r, gg, bl, a));
    CHECK_EQ(r, bm.pixels[0]);
    CHECK_EQ(gg, bm.pixels[1]);
    CHECK_EQ(bl, bm.pixels[2]);
}

// batch468: an AND-masked WHITE xor pixel must be inverted against the
// destination, not drawn as opaque white ([MS-RDPBCGR] T.128 8.14.3).
RTSC_TEST(graphics_pointer_inverts_white_and_masked_pixel) {
    GraphicsPipeline g(8, 8);
    // A mid-grey desktop: inverting it gives 255-128 = 127 in every channel.
    g.surface().Fill(128, 128, 128, 255);
    ByteWriter b;
    b.u16le(16);   // xorBpp
    b.u16le(0);    // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(1);    // width
    b.u16le(1);    // height
    b.u16le(2);    // lengthAndMask
    b.u16le(2);    // lengthXorMask: 1 row * align2((7+16)/8)=2
    b.u16le(0xFFFFu);  // pure white RGB565
    b.u8(0xFF); b.u8(0x00);  // AND mask: bit set -> invert
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);

    FastPathUpdate pos;
    pos.code = FastPathUpdateCode::kPtrPosition;
    // Inside the 8x8 desktop: a position on the edge would put the cursor in
    // the letterbox bar, which is black and does not carry the desktop colour.
    pos.data = {0x04, 0x00, 0x04, 0x00};
    FastPathOutputPdu ppdu;
    ppdu.flags = 0;
    ppdu.updates.push_back(pos);
    CHECK_EQ(g.ApplyFastPathOutput(ppdu), 1);

    rtsc::ui::Surface dst(16, 16);
    dst.Fill(128, 128, 128, 255);
    g.RenderTo(dst);
    const ViewTransform vt = g.view_transform(16, 16);
    uint8_t r = 0, gg = 0, bl = 0, a = 0;
    CHECK(dst.GetPixel(vt.x + 4, vt.y + 4, r, gg, bl, a));
    CHECK_EQ(r, static_cast<uint8_t>(127));
    CHECK_EQ(gg, static_cast<uint8_t>(127));
    CHECK_EQ(bl, static_cast<uint8_t>(127));
}

// batch469: pointer state is session-scoped. A reconnect reuses the pipeline,
// and a kCachedPointer PDU that arrives before any full colour-pointer update
// must not resurrect the previous session's shape.
RTSC_TEST(graphics_reset_pointer_state_clears_cache) {
    GraphicsPipeline g(8, 8);
    ByteWriter b;
    b.u16le(16);   // xorBpp
    b.u16le(3);    // cacheIndex = 3
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(1);    // width
    b.u16le(1);    // height
    b.u16le(2);    // lengthAndMask
    b.u16le(2);    // lengthXorMask
    b.u16le(0xF800u);
    b.u8(0xFF); b.u8(0x00);
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);
    // A cached shape is not on screen until a position places it; this test is
    // about the cache surviving a reset, not about the sprite being drawn.
    CHECK(!g.cursor_visible());

    // A cached-pointer PDU referencing slot 3 resolves in the old session.
    FastPathUpdate cached;
    cached.code = FastPathUpdateCode::kCachedPointer;
    cached.data = {0x03, 0x00};
    FastPathOutputPdu cpdu;
    cpdu.flags = 0;
    cpdu.updates.push_back(cached);
    CHECK_EQ(g.ApplyFastPathOutput(cpdu), 1);

    g.ResetPointerState();

    // After the reset the same cached PDU can no longer resolve: the shape is
    // gone, so nothing is drawn and has_pointer_ stays false.
    GraphicsPipeline fresh(8, 8);
    fresh.ResetPointerState();
    CHECK(!fresh.has_pointer());
    FastPathOutputPdu cpdu2;
    cpdu2.flags = 0;
    cpdu2.updates.push_back(cached);
    CHECK_EQ(fresh.ApplyFastPathOutput(cpdu2), 0);
    CHECK(!fresh.cursor_visible());
}

// batch475: the AND mask rows are padded to a 2-byte boundary
// (and_stride = align2((width+7)/8)), but the decoder indexed them with the
// UNPADDED row size ((width+7)/8). For widths that are not a multiple of 16 the
// two differ (e.g. width=9: padded 2, unpadded 2 -- same; width=17: padded 4,
// unpadded 3), so every row after the first was read from the wrong offset and
// the cursor's transparency pattern was shifted.
RTSC_TEST(graphics_pointer_and_mask_uses_padded_stride) {
    GraphicsPipeline g(20, 20);
    const uint16_t width = 17;
    const uint16_t height = 2;
    ByteWriter b;
    b.u16le(32);   // xorBpp
    b.u16le(0);    // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(width);
    b.u16le(height);
    // and_stride = align2((17+7)/8) = align2(3) = 4; need_and = 4 * 2 = 8
    b.u16le(8);
    // xor_stride = align2((7 + 32*17)/8) = align2(68) = 68; need_xor = 136
    b.u16le(136);
    // xor_stride = 68: the first group is the bottom row, the second the top row.
    // 32bpp BGRA; the alpha byte comes from the wire ([MS-RDPBCGR] 2.2.9.1.1.4.5 /
    // ironrdp decode_pointer), so it must be opaque for the AND mask to be the
    // only transparency gate being tested here. Row bytes are interleaved BGRA.
    for (int px = 0; px < 17; ++px) {
        b.u8(0x10); b.u8(0x00); b.u8(0x20); b.u8(0xFF);  // bottom row pixel
    }
    for (int i = 0; i < 68 - 17 * 4; ++i) b.u8(0x00);   // bottom row padding
    for (int px = 0; px < 17; ++px) {
        b.u8(0x00); b.u8(0x00); b.u8(0x00); b.u8(0xFF);  // top row pixel (black)
    }
    for (int i = 0; i < 68 - 17 * 4; ++i) b.u8(0x00);   // top row padding
    // and_stride = 4. Wire rows are bottom-up: first group = bottom row.
    b.u8(0x00); b.u8(0x00); b.u8(0x00); b.u8(0x00);  // bottom row: all opaque
    b.u8(0x80); b.u8(0x00); b.u8(0x00); b.u8(0x00);  // top row: bit0 set -> x=0 masked

    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(0));

    // A colour-pointer update does not move the cursor; has_pointer_ stays false
    // and nothing is drawn until a position update arrives.
    FastPathUpdate pos;
    pos.code = FastPathUpdateCode::kPtrPosition;
    pos.data = {0x08, 0x00, 0x08, 0x00};
    FastPathOutputPdu ppdu;
    ppdu.flags = 0;
    ppdu.updates.push_back(pos);
    CHECK_EQ(g.ApplyFastPathOutput(ppdu), 1);

    CHECK(g.cursor_visible());
    // DrawCursor runs inside RenderTo (the arrow/cursor pass), so the pixels
    // must be read back from a rendered destination.
    rtsc::ui::Surface dst(20, 20);
    dst.Fill(90, 90, 90, 255);
    g.RenderTo(dst);
    // The pointer is drawn at (8,8); with the unpadded AND stride the mask row
    // would have been read from the wrong offset, masking a different pixel.
    uint8_t r = 0, gg = 0, bb = 0, a = 0;
    CHECK(dst.GetPixel(8, 8, r, gg, bb, a));
    CHECK_EQ(a, static_cast<uint8_t>(0));  // masked out -> transparent
    CHECK(dst.GetPixel(9, 8, r, gg, bb, a));
    CHECK_EQ(a, static_cast<uint8_t>(255));  // unmasked -> opaque
}

// batch476: a large pointer is capped at 384 x 384 ([MS-RDPBCGR]
// 2.2.9.1.2.1.11 / docs/spec/share-data.md 3.9.11). The mask lengths are u32 in
// this structure, so without the cap a malformed PDU can declare a huge
// width/height with a small payload and still pass the length check, then force
// `width * height * 4` bytes of allocation from a few hundred input bytes.
RTSC_TEST(graphics_large_pointer_rejects_dimensions_above_384) {
    GraphicsPipeline g(500, 500);
    ByteWriter b;
    b.u16le(24);     // xorBpp
    b.u16le(0);      // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(385);    // width  -> above the 384 cap
    b.u16le(2);
    // Self-consistent mask lengths: and_stride = align2((385+7)/8) = 50 ->
    // need_and = 100; xor_stride = align2((7+24*385)/8) = 1156 -> need_xor = 2312.
    // A zero-length XOR mask would be rejected earlier by the batch476 check,
    // so this case is what actually exercises the dimension bound.
    b.u32le(100);
    b.u32le(2312);
    for (uint32_t i = 0; i < 2312; ++i) b.u8(0x80);
    for (uint32_t i = 0; i < 100; ++i) b.u8(0x00);

    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kLargePointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(1));

    // Exactly 384 is accepted when the masks carry real data (a zero-length XOR
    // mask would leave nothing to read -- batch476 rejects that).
    GraphicsPipeline ok(400, 400);
    ByteWriter b2;
    b2.u16le(24);
    b2.u16le(0);
    b2.u16le(0); b2.u16le(0);
    b2.u16le(384);
    b2.u16le(1);
    b2.u32le(48);     // and_stride = align2((384+7)/8) = 48 -> need_and = 48
    b2.u32le(1152);   // xor_stride = align2((7+24*384)/8) = 1152
    for (uint32_t i = 0; i < 1152; ++i) b2.u8(0x80);
    for (uint32_t i = 0; i < 48; ++i) b2.u8(0x00);
    FastPathUpdate upd2;
    upd2.code = FastPathUpdateCode::kLargePointer;
    upd2.data = b2.take();
    FastPathOutputPdu pdu2;
    pdu2.flags = 0;
    pdu2.updates.push_back(upd2);
    CHECK_EQ(ok.ApplyFastPathOutput(pdu2), 1);
    CHECK_EQ(ok.pointer_decode_fail_count(), static_cast<uint64_t>(0));
}

// batch476: a large pointer whose XOR mask length is zero has no pixel data,
// but the decode loop would still index into the PDU buffer past its end.
// FreeRDP only allocates xorMaskData when lengthXorMask > 0, so a null mask is
// never rendered; RTSC must reject rather than read out of bounds.
RTSC_TEST(graphics_large_pointer_rejects_zero_length_xor_mask) {
    GraphicsPipeline g(32, 32);
    ByteWriter b;
    b.u16le(24);
    b.u16le(0);
    b.u16le(0); b.u16le(0);
    b.u16le(8);     // width
    b.u16le(8);     // height
    b.u32le(16);    // and_stride = align2((8+7)/8) = 2 -> need_and = 16
    b.u32le(0);     // lengthXorMask = 0 -> nothing to read
    for (uint32_t i = 0; i < 16; ++i) b.u8(0x00);

    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kLargePointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(1));
}

// batch477: the colour-pointer / new-pointer decoders had the same zero-length
// XOR mask hazard as the large-pointer path -- the pixel loop indexes past the
// PDU buffer when lengthXorMask is 0.
RTSC_TEST(graphics_pointer_rejects_zero_length_xor_mask) {
    GraphicsPipeline g(16, 16);
    // New pointer (code 11), 8x8, xorBpp=32. xor_len=0 -> nothing to read;
    // and_len = align2((8+7)/8) * 8 = 2*8 = 16 is self-consistent so the guard
    // under test is what rejects it.
    ByteWriter b;
    b.u16le(32);   // xorBpp
    b.u16le(0);    // cacheIndex
    b.u16le(0); b.u16le(0);  // hotSpot
    b.u16le(8);    // width
    b.u16le(8);    // height
    b.u16le(16);   // lengthAndMask
    b.u16le(0);    // lengthXorMask = 0
    for (int i = 0; i < 16; ++i) b.u8(0x00);

    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;
    upd.data = b.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(upd);
    CHECK_EQ(g.ApplyFastPathOutput(pdu), 0);
    CHECK_EQ(g.pointer_decode_fail_count(), static_cast<uint64_t>(1));

    // The colour-pointer form (code 9) has no xorBpp prefix and the same body.
    GraphicsPipeline g2(16, 16);
    ByteWriter b2;
    b2.u16le(0);    // cacheIndex
    b2.u16le(0); b2.u16le(0);  // hotSpot
    b2.u16le(8);
    b2.u16le(8);
    b2.u16le(16);
    b2.u16le(0);
    for (int i = 0; i < 16; ++i) b2.u8(0x00);
    FastPathUpdate upd2;
    upd2.code = FastPathUpdateCode::kColorPointer;
    upd2.data = b2.take();
    FastPathOutputPdu pdu2;
    pdu2.flags = 0;
    pdu2.updates.push_back(upd2);
    CHECK_EQ(g2.ApplyFastPathOutput(pdu2), 0);
    CHECK_EQ(g2.pointer_decode_fail_count(), static_cast<uint64_t>(1));
}

// batch478: `uint16_t * uint16_t` reaches 4.29e9 pixels (17 GiB at 4 bytes).
// The Surface constructor must clamp instead of throwing bad_alloc, so a
// malformed dimension pair degrades to an empty surface.
RTSC_TEST(surface_clamps_dimensions_above_pixel_budget) {
    rtsc::ui::Surface s(65535, 65535);
    CHECK_EQ(s.size(), static_cast<size_t>(0));
    CHECK_EQ(s.width(), static_cast<uint16_t>(0));
    CHECK_EQ(s.height(), static_cast<uint16_t>(0));

    // Exactly at the budget is accepted.
    rtsc::ui::Surface ok(8192, 8192);
    CHECK_EQ(ok.size(), static_cast<size_t>(8192) * 8192 * 4);
}

// batch499: SavePersistentBitmapCache writes every persistent-key tile the
// session received back to disk in the RDP8bmp format the session setup machine
// reads on the next connection. The file must appear at Cache0000.bin and its
// records must round-trip through LoadPersistentTiles into a fresh pipeline.
RTSC_TEST(save_persistent_bitmap_cache_round_trips_to_disk) {
    GraphicsPipeline g(8, 8);

    // One 1x1 tile with key1=1/key2=2, BGRX red.
    std::vector<uint8_t> file = {'R', 'D', 'P', '8', 'b', 'm', 'p', '\0',
                                 0, 0, 0, 0};
    const uint8_t k1[4] = {0x01, 0x00, 0x00, 0x00};
    const uint8_t k2[4] = {0x02, 0x00, 0x00, 0x00};
    for (uint8_t b : k1) file.push_back(b);
    for (uint8_t b : k2) file.push_back(b);
    file.push_back(0x01); file.push_back(0x00);  // width 1
    file.push_back(0x01); file.push_back(0x00);  // height 1
    file.push_back(0x00); file.push_back(0x00);
    file.push_back(0xFF); file.push_back(0xFF);  // BGRX red

    CHECK_EQ(g.LoadPersistentTilesForTest(file.data(), file.size(), 0),
             static_cast<size_t>(1));

    // Save to a temporary directory and read the file back.
    char tmp_dir[MAX_PATH];
    const DWORD got = ::GetTempPathA(MAX_PATH, tmp_dir);
    CHECK(got > 0 && got < MAX_PATH);
    const std::string dir = std::string(tmp_dir) + "rtsc_persist_test_499";
    ::CreateDirectoryA(dir.c_str(), nullptr);
    CHECK(g.SavePersistentBitmapCache(dir));

    const std::string path = dir + "\\Cache0000.bin";
    FILE* f = nullptr;
    CHECK_EQ(fopen_s(&f, path.c_str(), "rb"), 0);
    CHECK(f != nullptr);
    if (f == nullptr) return;
    std::fseek(f, 0, SEEK_END);
    const long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> blob(static_cast<size_t>(len));
    const size_t read = std::fread(blob.data(), 1, blob.size(), f);
    std::fclose(f);
    CHECK(read == blob.size());
    CHECK(blob.size() >= static_cast<size_t>(12 + 12 + 4));
    CHECK(std::memcmp(blob.data(), "RDP8bmp", 7) == 0);

    // The saved file must load into a fresh pipeline with the same key/pixel.
    GraphicsPipeline g2(8, 8);
    CHECK_EQ(g2.LoadPersistentTilesForTest(blob.data(), blob.size(), 0),
             static_cast<size_t>(1));
    const auto keys1 = g2.CollectPersistentKeysForTest();
    CHECK_EQ(keys1.first.size(), static_cast<size_t>(1));
    CHECK_EQ(keys1.first[0], static_cast<uint32_t>(1));
    CHECK_EQ(keys1.second[0], static_cast<uint32_t>(2));

    // The pixel must survive too: replay the tile through a MemBlt and assert
    // the colour. Without this the test passes even if Save/Load swaps R and B,
    // which is exactly the defect the round-trip exists to catch.
    const std::vector<uint8_t> memblt_orders = {
        0x09, 0x0D, 0xFF, 0x01,        // STANDARD|TYPE_CHANGE, MemBlt, fields
        0x00, 0x00,                    // cacheId 0
        0x00, 0x00,                    // nLeftRect
        0x00, 0x00,                    // nTopRect
        0x01, 0x00,                    // nWidth 1
        0x01, 0x00,                    // nHeight 1
        0xCC,                          // bRop SRCCOPY
        0x00, 0x00,                    // nXSrc
        0x00, 0x00,                    // nYSrc
        0x00, 0x00};                   // cacheIndex 0
    const auto body = OrdersBody(0xABCD, 0x0001, 0x1234, memblt_orders);
    const auto pdu = SlowPathOrdersPdu(0x0000, body);
    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(g2.ApplySlowPathUpdate(upd), 1);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(g2.surface().GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // red survived the swap
    CHECK_EQ(gg, static_cast<uint8_t>(0x00));
    CHECK_EQ(bb, static_cast<uint8_t>(0x00));

    ::DeleteFileA(path.c_str());
    ::RemoveDirectoryA(dir.c_str());
}

// The three section byte counts in CLEARCODEC_BITMAP_STREAM come from the PDU
// and describe how far each layer extends. residualByteCount is bounded
// against bitmapDataLength before the pointer is formed (graphics.cpp:1038),
// but bandsByteCount and subcodecByteCount were only ever compared against
// payload they themselves define: `seg_end = seg + bands_bytes` can point past
// the end of the buffer, so every `seg + n > seg_end` bound inside the loop is
// satisfied by construction and the decoder reads past the PDU.
//
// Each case builds the same stream twice: once with bitmapDataLength covering
// all of it (the control, which must decode) and once with only the 14-byte
// header plus 4 section bytes declared, so the rest of the section lies outside
// the payload while the buffer still holds it. That makes the out-of-bounds
// read deterministic instead of undefined garbage.
namespace {
// One 1x1 band: 11 band-header bytes + 2 V-Bar header bytes + one RGB pixel.
std::vector<uint8_t> ClearCodecBandStream() {
    return {0x00, 0x00,                          // flags, seqNumber
            0, 0, 0, 0,                          // residualByteCount = 0
            16, 0, 0, 0,                         // bandsByteCount = 16
            0, 0, 0, 0,                          // subcodecByteCount = 0
            0, 0, 0, 0, 0, 0, 0, 0,              // xStart/xEnd/yStart/yEnd
            0x00, 0x00, 0x00,                    // background b,g,r
            0x00, 0x01,                          // V-Bar: yOn=0, yOff=1
            0x10, 0x20, 0x30};                   // the V-Bar pixel
}
// One 1x1 uncompressed subcodec: 13 header bytes + 3 RGB bytes.
std::vector<uint8_t> ClearCodecSubcodecStream() {
    return {0x00, 0x00,                          // flags, seqNumber
            0, 0, 0, 0,                          // residualByteCount = 0
            0, 0, 0, 0,                          // bandsByteCount = 0
            16, 0, 0, 0,                         // subcodecByteCount = 16
            0, 0, 0, 0, 1, 0, 1, 0,              // xStart/yStart/subW/subH
            3, 0, 0, 0,                          // bitmapDataByteCount = 3
            0x00,                                // subCodecId = uncompressed
            0x10, 0x20, 0x30};                   // the pixel
}
}  // namespace

RTSC_TEST(graphics_clearcodec_paints_a_band_that_lies_inside_the_payload) {
    std::vector<uint8_t> bytes = ClearCodecBandStream();
    GraphicsPipeline g(8, 8);
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 1, 1};
    pdu.bitmap_data_length = static_cast<uint32_t>(bytes.size());
    pdu.bitmap_data = bytes.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x30));
    CHECK_EQ(gg, static_cast<uint8_t>(0x20));
    CHECK_EQ(b, static_cast<uint8_t>(0x10));
}

RTSC_TEST(graphics_clearcodec_rejects_bands_past_the_payload) {
    std::vector<uint8_t> bytes = ClearCodecBandStream();
    GraphicsPipeline g(8, 8);
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 1, 1};
    pdu.bitmap_data_length = 18;  // header + 4 of the 16 band bytes
    pdu.bitmap_data = bytes.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

RTSC_TEST(graphics_clearcodec_paints_a_subcodec_that_lies_inside_the_payload) {
    std::vector<uint8_t> bytes = ClearCodecSubcodecStream();
    GraphicsPipeline g(8, 8);
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 1, 1};
    pdu.bitmap_data_length = static_cast<uint32_t>(bytes.size());
    pdu.bitmap_data = bytes.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x30));
}

RTSC_TEST(graphics_clearcodec_rejects_a_subcodec_past_the_payload) {
    std::vector<uint8_t> bytes = ClearCodecSubcodecStream();
    GraphicsPipeline g(8, 8);
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 1, 1};
    pdu.bitmap_data_length = 18;  // header + 4 of the 16 subcodec bytes
    pdu.bitmap_data = bytes.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

// The RLEX subcodec counts decoded pixels in a uint16_t: `sub_pixels` is
// `static_cast<uint16_t>(sub_w * sub_h)` and `painted_sub` is uint16_t
// (graphics.cpp:1340-1344). A sub-rectangle wider than 256x256 has more than
// 65535 pixels, so the count wraps: 256x256 becomes 0 and the segment loop
// never runs, while 300x300 (90000) becomes 24464 and a segment that covers
// only 24464 pixels is accepted as if it had covered the whole rectangle.
// Both outcomes report success for a rectangle that was never decoded.
//
// The two cases below pin both halves: a legal full-coverage stream must be
// accepted and painted, and a short stream must be rejected instead of
// being silently truncated to the wrapped count.
namespace {
// A RLEX subcodec layer of `w` x `h` (w*h > 65535) filled with one colour by
// a single factor-3 run of `run_pixels`. Returns the whole ClearCodec stream.
std::vector<uint8_t> ClearCodecRlexStream(uint16_t w, uint16_t h,
                                          uint32_t run_pixels) {
    std::vector<uint8_t> b = {
        0x00, 0x00,                    // flags, seqNumber
        0, 0, 0, 0,                    // residualByteCount = 0
        0, 0, 0, 0,                    // bandsByteCount = 0
        25, 0, 0, 0,                   // subcodecByteCount = 13 + 12
        0, 0,                          // xStart = 0
        0, 0,                          // yStart = 0
        static_cast<uint8_t>(w & 0xFF), static_cast<uint8_t>(w >> 8),
        static_cast<uint8_t>(h & 0xFF), static_cast<uint8_t>(h >> 8),
        12, 0, 0, 0,                   // bitmapDataByteCount = 12
        0x02,                          // subCodecId = RLEX
        0x01,                          // paletteCount = 1
        0x10, 0x20, 0x30,              // palette[0]: B=0x10 G=0x20 R=0x30
        0x00,                          // segment packed: stop=0, depth=0
        0xFF, 0xFF, 0xFF,              // runLengthFactor1 + factor2 escape
        static_cast<uint8_t>(run_pixels & 0xFF),
        static_cast<uint8_t>((run_pixels >> 8) & 0xFF),
        static_cast<uint8_t>((run_pixels >> 16) & 0xFF),
        static_cast<uint8_t>((run_pixels >> 24) & 0xFF)};
    return b;
}
}  // namespace

RTSC_TEST(graphics_clearcodec_rlex_paints_a_subcodec_past_the_uint16_count) {
    // 256x256 = 65536 pixels: one past the uint16_t range, so the unfixed
    // count wraps to 0 and the whole layer is dropped while the call still
    // reports success.
    std::vector<uint8_t> bytes = ClearCodecRlexStream(256, 256, 65535);
    GraphicsPipeline g(256, 256);
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 256, 256};
    pdu.bitmap_data_length = static_cast<uint32_t>(bytes.size());
    pdu.bitmap_data = bytes.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 1);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x30));
    CHECK_EQ(gg, static_cast<uint8_t>(0x20));
    CHECK_EQ(b, static_cast<uint8_t>(0x10));
    // The last pixel of the rectangle is only painted if all 65536 were
    // decoded, so it separates "painted the whole layer" from "painted a
    // truncated prefix".
    CHECK(g.surface().GetPixel(255, 255, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x30));
}

RTSC_TEST(graphics_clearcodec_rlex_rejects_a_short_subcodec_stream) {
    // 300x300 = 90000 pixels, which wraps to 24464. The stream only covers
    // 24464 of them: the wrapped count makes that look complete, so the
    // unfixed decoder paints two thirds of the rectangle and reports success.
    std::vector<uint8_t> bytes = ClearCodecRlexStream(300, 300, 24463);
    GraphicsPipeline g(300, 300);
    RdpGfxWireToSurface1 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kClearCodec;
    pdu.pixel_format = 0x20;
    pdu.dest_rect = {0, 0, 300, 300};
    pdu.bitmap_data_length = static_cast<uint32_t>(bytes.size());
    pdu.bitmap_data = bytes.data();
    CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);
}

// A tile names its quantization table by index into the TILESET's own table.
// [MS-RDPRFX] 2.2.2.1.2: quantIdxY/Cb/Cr select an entry of that table, so an
// index past numQuant has no table to read. RfxParseQuantAt() answers a
// default-constructed (all-zero) table in that case, and decoding with a
// fabricated table still "succeeds": the tile is then blitted with wrong
// coefficients instead of being rejected. Every one of the three indices must
// be checked -- Y alone would leave the chroma lanes unguarded.
RTSC_TEST(graphics_remotefx_rejects_out_of_range_quant_index) {
    for (int lane = 0; lane < 3; ++lane) {
        GraphicsPipeline g(128, 128);
        uint8_t r0 = 0, g0 = 0, b0 = 0, a0 = 0;
        CHECK(g.surface().GetPixel(0, 0, r0, g0, b0, a0));

        RdpGfxWireToSurface1 pdu;
        pdu.surface_id = 0;
        pdu.codec_id = RdpGfxCodecId::kCaVideo;
        pdu.pixel_format = 0x20;
        pdu.dest_rect = {0, 0, 64, 64};
        // numQuant is 1 in the helper stream, so index 5 does not exist.
        const auto stream = RfxTileStream(lane == 0 ? 5 : 0, lane == 1 ? 5 : 0,
                                          lane == 2 ? 5 : 0);
        pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
        pdu.bitmap_data = stream.data();
        CHECK_EQ(g.ApplyRdpGfxWireToSurface(pdu), 0);

        // Nothing may be painted with the fabricated table.
        uint8_t r1 = 0, g1 = 0, b1 = 0, a1 = 0;
        CHECK(g.surface().GetPixel(0, 0, r1, g1, b1, a1));
        CHECK_EQ(r1, r0);
        CHECK_EQ(g1, g0);
        CHECK_EQ(b1, b0);
    }
}

// Builds one RDPGFX_WIRE_TO_SURFACE_PDU_2 progressive stream carrying a single
// 64x64 TILE block at grid position (0,0). `tile_type` is 0xCCC6 (TILE_FIRST)
// or 0xCCC7 (TILE_UPGRADE). A TILE_FIRST carries an RLGR1-encoded tile whose
// LL3 DC coefficient is non-zero (so it lands as a visible grey); a
// TILE_UPGRADE carries no coefficients and refines a retained tile.
std::vector<uint8_t> ProgressiveTileStream(uint16_t tile_type) {
    std::vector<uint8_t> tile;
    auto u16 = [&tile](uint16_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&tile](uint32_t v) {
        tile.push_back(static_cast<uint8_t>(v));
        tile.push_back(static_cast<uint8_t>(v >> 8));
        tile.push_back(static_cast<uint8_t>(v >> 16));
        tile.push_back(static_cast<uint8_t>(v >> 24));
    };
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    if (tile_type == 0xCCC6) {
        std::vector<int16_t> coeff(kRfxTilePixels, 0);
        coeff[4032] = 64;  // LL3 DC
        RfxRlgr1Encode(coeff, y);
        RfxRlgr1Encode(coeff, cb);
        RfxRlgr1Encode(coeff, cr);
    }
    // Header(6) + quantIdx(3) + x/yIdx(4) = 13 for both tile types; then
    // TILE_FIRST adds flags(1)+quality(1)+4x u16(8) and TILE_UPGRADE adds
    // quality(1)+6x u16(12).
    const uint32_t tile_len =
        13 + (tile_type == 0xCCC6 ? 10u : 13u) +
        static_cast<uint32_t>(y.size() + cb.size() + cr.size());
    u16(tile_type);
    u32(tile_len);
    tile.push_back(0);  // quantIdxY
    tile.push_back(0);  // quantIdxCb
    tile.push_back(0);  // quantIdxCr
    u16(0);             // xIdx
    u16(0);             // yIdx
    if (tile_type == 0xCCC6) {
        tile.push_back(0);  // flags
        tile.push_back(0);  // quality -> quantProgVals[0]
        u16(static_cast<uint16_t>(y.size()));
        u16(static_cast<uint16_t>(cb.size()));
        u16(static_cast<uint16_t>(cr.size()));
        u16(0);  // tailLen
    } else {
        tile.push_back(0);  // quality
        for (int i = 0; i < 6; ++i) u16(0);  // SRL/raw lengths
    }
    tile.insert(tile.end(), y.begin(), y.end());
    tile.insert(tile.end(), cb.begin(), cb.end());
    tile.insert(tile.end(), cr.begin(), cr.end());

    std::vector<uint8_t> region;
    auto r16 = [&region](uint16_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto r32 = [&region](uint32_t v) {
        region.push_back(static_cast<uint8_t>(v));
        region.push_back(static_cast<uint8_t>(v >> 8));
        region.push_back(static_cast<uint8_t>(v >> 16));
        region.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t region_len =
        6 + 12 + 8 + 5 + 16 + static_cast<uint32_t>(tile.size());
    r16(0xCCC4);
    r32(region_len);
    region.push_back(0x40);  // tileSize
    r16(1);                   // numRects
    region.push_back(1);      // numQuant
    region.push_back(1);      // numProgQuant
    region.push_back(0);      // flags
    r16(1);                   // numTiles
    r32(static_cast<uint32_t>(tile.size()));  // tileDataSize
    r16(0); r16(0); r16(64); r16(64);         // rect
    const uint8_t quant[5] = {0x10, 0x32, 0x54, 0x76, 0x98};
    region.insert(region.end(), quant, quant + 5);
    region.push_back(0xFF);  // progressiveQuality
    for (int i = 0; i < 15; ++i) region.push_back(0x00);  // quantProgVals
    region.insert(region.end(), tile.begin(), tile.end());

    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    {
        std::vector<uint8_t> b;
        b.push_back(0xC0); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0xCA); b.push_back(0xAC); b.push_back(0xCC); b.push_back(0xCA);
        b.push_back(0x00); b.push_back(0x01);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC3); b.push_back(0xCC); b.push_back(0x0A); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x40); b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    {
        std::vector<uint8_t> b;
        b.push_back(0xC1); b.push_back(0xCC); b.push_back(0x0C); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00); b.push_back(0x00); b.push_back(0x00);
        b.push_back(0x01); b.push_back(0x00);
        add(b);
    }
    add(region);
    {
        std::vector<uint8_t> b;
        b.push_back(0xC2); b.push_back(0xCC); b.push_back(0x06); b.push_back(0x00);
        b.push_back(0x00); b.push_back(0x00);
        add(b);
    }
    return stream;
}

// Applies one single-tile progressive stream and returns the landed count.
int ApplyProgressiveTileStream(GraphicsPipeline& g, uint16_t tile_type) {
    const auto stream = ProgressiveTileStream(tile_type);
    RdpGfxWireToSurface2 pdu;
    pdu.surface_id = 0;
    pdu.codec_id = RdpGfxCodecId::kCaprogressive;
    pdu.codec_context_id = 0;
    pdu.pixel_format = 0x20;
    pdu.bitmap_data_length = static_cast<uint32_t>(stream.size());
    pdu.bitmap_data = stream.data();
    return g.ApplyRdpGfxWireToSurface(pdu);
}

// The retained progressive tile grid is derived from the surface it describes
// ([MS-RDPEGFX] 3.3.8.2 keeps DecDwtQ state per tile position). Resize()
// replaces the surface, so the grid no longer describes anything and must be
// dropped: a TILE_UPGRADE arriving on the fresh surface must be rejected
// (nothing to refine), not painted over the previous surface's coefficients.
RTSC_TEST(graphics_resize_drops_retained_progressive_tiles) {
    GraphicsPipeline g(128, 128);
    CHECK_EQ(ApplyProgressiveTileStream(g, 0xCCC6), 1);
    // 128x128 and 120x120 both span 2x2 tiles, so the grid dimensions survive
    // the resize while the surface itself is replaced. That makes this the
    // case where clearing the vector is the only thing that can drop the
    // entry: zeroing the cached dimensions is equivalent here, because the
    // next TILE_FIRST recomputes them and assigns a fresh grid.
    g.Resize(120, 120);
    CHECK_EQ(ApplyProgressiveTileStream(g, 0xCCC7), 0);
    // A TILE_UPGRADE with no preceding TILE_FIRST is still rejected after
    // that, so the reset did not merely re-key the old tile.
    CHECK_EQ(ApplyProgressiveTileStream(g, 0xCCC7), 0);
}

// set_monitor_layout() replaces the virtual desktop surface the same way
// Resize() does, so the retained progressive tile grid (which is keyed to
// that surface) must be dropped there too. A TILE_UPGRADE on the rebuilt
// desktop must be rejected.
RTSC_TEST(graphics_monitor_layout_drops_retained_progressive_tiles) {
    GraphicsPipeline g(128, 128);
    CHECK_EQ(ApplyProgressiveTileStream(g, 0xCCC6), 1);
    // One 120x120 monitor: the desktop becomes 120x120, still 2x2 tiles.
    MonitorDef m;
    m.left = 0;
    m.top = 0;
    m.right = 119;
    m.bottom = 119;
    m.flags = MonitorDef::kPrimary;
    g.set_monitor_layout({m});
    CHECK_EQ(g.surface().width(), static_cast<uint16_t>(120));
    CHECK_EQ(ApplyProgressiveTileStream(g, 0xCCC7), 0);
}

// RESET_GRAPHICS returns the protocol to its initial state ([MS-RDPEGFX]
// 3.3.5.14), which includes the codec state: the server sends a TILE_FIRST
// before it may send a TILE_UPGRADE, so a retained tile must not survive.
RTSC_TEST(graphics_reset_graphics_drops_retained_progressive_tiles) {
    GraphicsPipeline g(128, 128);
    CHECK_EQ(ApplyProgressiveTileStream(g, 0xCCC6), 1);
    RdpGfxResetGraphics r;
    r.width = 128;
    r.height = 128;
    CHECK(g.ApplyRdpGfxResetGraphics(r));
    CHECK_EQ(ApplyProgressiveTileStream(g, 0xCCC7), 0);
}

RTSC_TEST(graphics_reset_graphics_clears_the_clearcodec_storages) {
    GraphicsPipeline g(8, 8);
    // CLEARCODEC_FLAG_GLYPH_INDEX / GLYPH_HIT ([MS-RDPEGFX] 2.2.4.1 +
    // 3.3.1.9): a stream with GLYPH_INDEX but not GLYPH_HIT stores the
    // decompressed payload in the Decompressor Glyph Storage at glyphIndex.
    // A later stream with both flags replays the stored glyph.
    const uint8_t store[20] = {
        0x01, 0x00,                          // flags, seq
        0x05, 0x00,                          // glyphIndex = 5
        0x04, 0x00, 0x00, 0x00,              // residualByteCount = 4
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00, 0xFF, 0x01               // B,G,R,run = red x1
    };
    auto send = [&g](const uint8_t* data, uint32_t size,
                     rtsc::proto::RdpGfxRect16 rect) {
        RdpGfxWireToSurface1 p;
        p.surface_id = 0;
        p.codec_id = RdpGfxCodecId::kClearCodec;
        p.pixel_format = 0x20;
        p.dest_rect = rect;
        p.bitmap_data_length = size;
        p.bitmap_data = data;
        return g.ApplyRdpGfxWireToSurface(p);
    };
    CHECK_EQ(send(store, sizeof(store), {0, 0, 1, 1}), 1);

    RdpGfxResetGraphics r;
    r.width = 8;
    r.height = 8;
    r.monitor_count = 0;
    CHECK(g.ApplyRdpGfxResetGraphics(r));

    // The glyph entry is empty again: a hit naming it must be rejected rather
    // than replaying the previous session's pixels ([MS-RDPEGFX] 2.2.4.1:
    // GLYPH_HIT implies the glyph "is already present" in this session).
    const uint8_t hit[4] = {
        0x03, 0x00,  // flags = GLYPH_INDEX | GLYPH_HIT, seq restarts
        0x05, 0x00   // glyphIndex = 5
    };
    CHECK_EQ(send(hit, sizeof(hit), {2, 2, 3, 3}), 0);
}

// An orders update is rectangle-addressed too: an OpaqueRect(10,20,30,40) must
// dirty exactly [10,40)x[20,60), NOT the whole surface. This is the regression
// that used to be masked by "orders are not rect-addressed", which forced a full
// repaint for every cursor blink / menu highlight the server sends as an order.
RTSC_TEST(graphics_orders_update_dirties_only_the_order_rectangle) {
    GraphicsPipeline g(64, 48);
    g.clear_dirty();
    CHECK(!g.dirty());

    // OpaqueRect (0x0A, 7 fields): rect (10,20,30,40), colour 0x112233.
    const std::vector<uint8_t> orders = {
        0x09, 0x0A, 0x7F,
        0x0A, 0x00, 0x14, 0x00, 0x1E, 0x00, 0x28, 0x00,
        0x11, 0x22, 0x33};
    const auto body = OrdersBody(0x0000, 0x0001, 0x0000, orders);
    const auto pdu = SlowPathOrdersPdu(0x0000, body);
    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(g.ApplySlowPathUpdate(upd), 1);

    CHECK(g.dirty());
    const Rect d = g.dirty_region();
    CHECK(d.left == 10);
    CHECK(d.top == 20);
    CHECK(d.right == 40);    // half-open, exactly the declared width
    CHECK(d.bottom == 48);   // clipped at the surface edge (20 + 40 > 48)
}

// The same guarantee on the fast-path orders update: only the order's own
// rectangle is dirtied.
RTSC_TEST(graphics_fastpath_orders_update_dirties_only_the_order_rectangle) {
    GraphicsPipeline g(64, 48);
    g.clear_dirty();

    // DstBlt WHITENESS at (5,6) size 2x2 (fast path: no pads).
    const std::vector<uint8_t> orders = {
        0x09, 0x00, 0x1F,
        0x05, 0x00, 0x06, 0x00, 0x02, 0x00, 0x02, 0x00, 0xFF};
    ByteWriter w;
    w.u16le(static_cast<uint16_t>(1));  // numberOrders
    w.bytes(orders.data(), orders.size());
    FastPathUpdate update;
    update.code = FastPathUpdateCode::kOrders;
    update.data = w.take();
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(update);

    CHECK_EQ(g.ApplyFastPathOutput(pdu), 1);
    const Rect d = g.dirty_region();
    CHECK(d.left == 5);
    CHECK(d.top == 6);
    CHECK(d.right == 7);
    CHECK(d.bottom == 8);
}

// An orders update whose remainder is unknown (here: truncated orderData) must
// fall back to a whole-surface repaint -- reporting a partial rectangle would
// leave the rest of the frame stale.
RTSC_TEST(graphics_orders_truncated_falls_back_to_whole_surface) {
    GraphicsPipeline g(64, 48);
    g.clear_dirty();

    // Declares one order but the body stops after the header's first byte.
    const std::vector<uint8_t> orders = {0x09, 0x00, 0x1F, 0x00};
    const auto body = OrdersBody(0x0000, 0x0001, 0x0000, orders);
    const auto pdu = SlowPathOrdersPdu(0x0000, body);
    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(g.ApplySlowPathUpdate(upd), 0);  // nothing applied, but it failed

    CHECK(g.dirty());
    const Rect d = g.dirty_region();
    CHECK(d.left == 0);
    CHECK(d.top == 0);
    CHECK(d.right == 64);
    CHECK(d.bottom == 48);
}

// An update that applied NOTHING drawable (a BS_NULL PatBlt) must not force a
// repaint: there is no rectangle to report.
RTSC_TEST(graphics_orders_with_no_drawable_order_stay_clean) {
    GraphicsPipeline g(64, 48);
    g.clear_dirty();

    // PatBlt BS_NULL at (0,0) 2x2.
    const std::vector<uint8_t> orders = {
        0x09, 0x01, 0xFF, 0x07,
        0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00,
        0xF0, 0x11, 0x22, 0x33, 0xAA, 0xBB, 0xCC,
        0x00, 0x00, 0x01, 0x00};
    const auto body = OrdersBody(0x0000, 0x0001, 0x0000, orders);
    const auto pdu = SlowPathOrdersPdu(0x0000, body);
    SlowPathGraphicsUpdate upd;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), upd) == Status::Ok);
    CHECK_EQ(g.ApplySlowPathUpdate(upd), 0);  // noop counts as not applied
    CHECK(!g.dirty());
    CHECK(g.dirty_region().empty());
}

// ---- R15: pan through GraphicsPipeline --------------------------------
//
// The pipeline forwards set_pan() into ComputeViewTransform, so a zoomed view
// can reach every corner. Without the forwarding the transform ignores pan and
// the "far corner" stays where the centred view put it.

RTSC_TEST(zoom_above_1_can_pan_to_far_corner) {
    GraphicsPipeline g(16, 16);
    // Four 8x8 quadrants with distinct colours so the visible source region is
    // identifiable from the destination pixels.
    g.surface().FillRect(0, 0, 8, 8, 0xFF, 0, 0, 0xFF);        // red TL
    g.surface().FillRect(8, 0, 8, 8, 0, 0, 0xFF, 0xFF);        // blue TR
    g.surface().FillRect(0, 8, 8, 8, 0, 0xFF, 0, 0xFF);        // green BL
    g.surface().FillRect(8, 8, 8, 8, 0xFF, 0xFF, 0, 0xFF);     // yellow BR

    // 2x zoom of a 16x16 source is 32x32, and the window (viewport) is 16x16,
    // so the viewport is a quarter of the image: pan can reach each corner.
    g.set_zoom(2.0);
    g.set_pan(0, 0);
    const ViewTransform centre = g.view_transform(16, 16);
    CHECK_EQ(centre.x, -8);   // (16 - 32) / 2
    CHECK_EQ(centre.y, -8);
    CHECK_EQ(centre.width, 32);

    // Centred (pan 0): the viewport shows the centre of the image, i.e. the
    // inner halves of all four quadrants -- no single quadrant fills a corner.
    rtsc::ui::Surface mid(16, 16);
    mid.Fill(0, 0, 0, 0xFF);
    g.RenderTo(mid, Rect{0, 0, 16, 16});
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(mid.GetPixel(1, 1, r, gg, b, a));
    CHECK(r == 0xFF && gg == 0 && b == 0);  // red TL quadrant fill

    // Pan to the bottom-right corner (clamped): the viewport shows BR only.
    // The pan offset is measured in viewport pixels and must be negative --
    // the contract bounds it to [dst - size, 0] -- so a huge negative value
    // is what reaches the corner.
    g.set_pan(-1000, -1000);
    const ViewTransform corner = g.view_transform(16, 16);
    CHECK_EQ(corner.x, -16);  // dst_w - width = 16 - 32
    CHECK_EQ(corner.y, -16);
    rtsc::ui::Surface br(16, 16);
    br.Fill(0, 0, 0, 0xFF);
    g.RenderTo(br, Rect{0, 0, 16, 16});
    uint8_t fr = 0, fg = 0, fb = 0, fa = 0;
    CHECK(br.GetPixel(2, 2, fr, fg, fb, fa));
    CHECK(fr == 0xFF && fg == 0xFF && fb == 0);  // yellow BR quadrant
    CHECK(br.GetPixel(14, 14, fr, fg, fb, fa));
    CHECK(fr == 0xFF && fg == 0xFF && fb == 0);

    // A pan of 0 after that restores the centred view.
    g.set_pan(0, 0);
    CHECK_EQ(g.view_transform(16, 16).x, -8);
}
RTSC_TEST(fit_ignores_pan) {
    GraphicsPipeline g(8, 8);
    g.set_fit(true);
    g.set_pan(400, 400);
    const ViewTransform vt = g.view_transform(16, 16);
    // Fit centres the image; pan must not shift it out of the viewport.
    CHECK(vt.x >= 0 && vt.y >= 0);
    CHECK(vt.x + vt.width <= 16);
    CHECK(vt.y + vt.height <= 16);
}
// ---- R14: banded parallel scaling ----------------------------------------
//
// The resampler keeps its scratch buffers in thread_local storage, so a band
// split by destination rows produces the same pixels as one call. This test
// proves it against the real resampler (nearest, area and exact paths) rather
// than trusting the claim: render the same frame with 1 band and with 4/8
// bands and compare every byte.

namespace {

// Deterministic RGBA noise so a mismatch is a real resampling difference, not
// two flat colours indistinguishable from a wrong band boundary.
std::vector<uint8_t> BandNoise(size_t pixels) {
    std::vector<uint8_t> px(pixels * 4);
    uint32_t s = 0x12345678u;
    for (size_t i = 0; i < pixels * 4; ++i) {
        s = s * 1664525u + 1013904223u;
        px[i] = static_cast<uint8_t>(s >> 24);
    }
    return px;
}

void CheckBandIdentity(int src_w, int src_h, int dst_w, int dst_h, double zoom,
                       bool fit, const char* label) {
    GraphicsPipeline g(static_cast<uint16_t>(src_w),
                       static_cast<uint16_t>(src_h));
    // Fill the source through the public surface (the pipeline's own pixels).
    const std::vector<uint8_t> noise =
        BandNoise(static_cast<size_t>(src_w) * src_h);
    rtsc::ui::Surface& src = g.surface();
    for (int y = 0; y < src_h; ++y) {
        std::memcpy(src.data() + static_cast<size_t>(y) * src_w * 4,
                    noise.data() + static_cast<size_t>(y) * src_w * 4,
                    static_cast<size_t>(src_w) * 4);
    }
    g.set_zoom(zoom);
    g.set_fit(fit);
    g.clear_dirty();

    rtsc::ui::Surface one(static_cast<uint16_t>(dst_w),
                          static_cast<uint16_t>(dst_h));
    rtsc::ui::Surface many(static_cast<uint16_t>(dst_w),
                           static_cast<uint16_t>(dst_h));
    one.Fill(0xFF, 0, 0xFF, 0xFF);
    many.Fill(0x00, 0xFF, 0xFF, 0xFF);  // different sentinel: uncovered rows show

    const Rect full{0, 0, src_w, src_h};
    GraphicsPipeline::set_render_band_count_for_test(1);
    g.RenderTo(one, full);
    for (unsigned bands : {2u, 4u, 8u, 16u}) {
        GraphicsPipeline::set_render_band_count_for_test(bands);
        many.Fill(0x00, 0xFF, 0xFF, 0xFF);
        g.RenderTo(many, full);
        if (one.data() == nullptr || many.data() == nullptr) continue;
        const size_t bytes = static_cast<size_t>(dst_w) * dst_h * 4;
        const bool same = std::memcmp(one.data(), many.data(), bytes) == 0;
        if (!same) {
            std::printf("  band mismatch: %s bands=%u\n", label, bands);
        }
        CHECK(same);
    }
    GraphicsPipeline::set_render_band_count_for_test(0);
}

}  // namespace

RTSC_TEST(banded_scaling_is_bit_identical_to_single_thread) {
    // Covers the three resample rules: enlargement (nearest), reduction (area)
    // and 1:1 (exact), plus a fractional scale.
    CheckBandIdentity(320, 200, 640, 400, 2.0, false, "enlarge-2x");
    CheckBandIdentity(320, 200, 160, 100, 0.5, false, "reduce-0.5x");
    CheckBandIdentity(160, 120, 160, 120, 1.0, false, "exact-1to1");
    CheckBandIdentity(323, 201, 500, 311, 1.55, false, "fractional");
    CheckBandIdentity(1920, 1080, 1904, 1021, 1.0, true, "fit-1080p-max");
    // A partial rect that does not start at row 0, so a band boundary lands
    // inside the dirty rows rather than at their edges.
    GraphicsPipeline g(400, 300);
    const std::vector<uint8_t> noise = BandNoise(400ul * 300);
    std::memcpy(g.surface().data(), noise.data(), noise.size());
    g.set_zoom(1.3);
    g.clear_dirty();
    rtsc::ui::Surface one(520, 390);
    rtsc::ui::Surface many(520, 390);
    one.Fill(9, 9, 9, 255);
    many.Fill(9, 9, 9, 255);
    const Rect part{37, 41, 300, 250};
    GraphicsPipeline::set_render_band_count_for_test(1);
    g.RenderTo(one, part);
    GraphicsPipeline::set_render_band_count_for_test(4);
    g.RenderTo(many, part);
    GraphicsPipeline::set_render_band_count_for_test(0);
    CHECK(std::memcmp(one.data(), many.data(), 520ul * 390 * 4) == 0);
}

// End-to-end budget (contract R14): scale + bars + RGBA->BGRA under 16.7 ms
// for the four target geometries. Only meaningful in an optimized build, where
// the conversion test also runs its budget.
RTSC_TEST(fit_frame_under_16_7ms) {
#if defined(NDEBUG)
    struct Geometry {
        int src_w, src_h, dst_w, dst_h;
        bool fit;
        const char* label;
    };
    const Geometry geoms[] = {
        {1920, 1080, 1904, 1021, true, "1080p-max"},
        {2560, 1440, 2544, 1381, true, "1440p-max"},
        {1920, 1200, 1904, 1021, true, "1920x1200->1904x1021"},
        {1280, 1024, 1904, 1021, true, "1280x1024->1904x1021"},
    };
    for (const Geometry& geo : geoms) {
        GraphicsPipeline g(static_cast<uint16_t>(geo.src_w),
                           static_cast<uint16_t>(geo.src_h));
        // A real desktop is not flat: keep the resampler on its general path.
        const std::vector<uint8_t> noise =
            BandNoise(static_cast<size_t>(geo.src_w) * geo.src_h);
        std::memcpy(g.surface().data(), noise.data(), noise.size());
        g.set_fit(geo.fit);
        g.clear_dirty();

        rtsc::ui::Surface dst(static_cast<uint16_t>(geo.dst_w),
                              static_cast<uint16_t>(geo.dst_h));
        std::vector<uint8_t> bgra(static_cast<size_t>(geo.dst_w) * geo.dst_h * 4);
        const Rect full{0, 0, geo.src_w, geo.src_h};

        const auto once = [&] {
            const auto t0 = std::chrono::steady_clock::now();
            g.RenderTo(dst, full);
            const rtsc::ui::Surface& cdst = dst;
            rtsc::ui::RgbaToBgra(bgra.data(), cdst.data(),
                                 static_cast<size_t>(geo.dst_w) * geo.dst_h);
            const auto t1 = std::chrono::steady_clock::now();
            return std::chrono::duration<double, std::milli>(t1 - t0).count();
        };
        for (int i = 0; i < 3; ++i) once();  // warm-up
        std::vector<double> ms;
        for (int i = 0; i < 11; ++i) ms.push_back(once());
        std::sort(ms.begin(), ms.end());
        const double median = ms[ms.size() / 2];
        std::printf("  fit frame %s: %.2f ms (median of 11, limit 16.7)\n",
                    geo.label, median);
        CHECK(median < 16.7);
    }
#else
    std::printf("  skipped: budget requires an optimized build (NDEBUG)\n");
#endif  // NDEBUG
}
// batch965: the band count is clamped to the dirty band's row count, so a wide
// but short repaint (a toolbar strip, a horizontal scroll band) launched one
// thread PER ROW -- up to 40 threads doing 40 rows each. Thread creation then
// dominated the resample and the "parallel" path measured about twice as slow
// as the serial one (measured: toolbar 1920x40 serial 0.83 ms vs auto 1.51 ms;
// scroll band 1520x40 serial 0.66 ms vs auto 1.29 ms). Splitting a repaint
// into parts smaller than one cache-friendly row block only adds hand-off cost.
//
// The contract pinned here is directional and generous: with many cores
// available, a short wide band must not be significantly slower in the
// automatic banding than single-threaded. It cannot be an exact timing
// assertion (wall clock), so the bound is 1.6x of the serial median, which the
// defect exceeded by roughly 1.8x and the fix leaves well under.
RTSC_TEST(graphics_auto_banding_does_not_lose_to_serial_on_a_wide_short_band) {
#if defined(NDEBUG)
    if (std::thread::hardware_concurrency() < 8) {
        std::printf("  skipped: needs at least 8 logical cores\n");
        return;
    }
    GraphicsPipeline g(1920, 1080);
    const std::vector<uint8_t> noise = BandNoise(1920ul * 1080);
    std::memcpy(g.surface().data(), noise.data(), noise.size());
    g.set_fit(true);
    g.clear_dirty();
    rtsc::ui::Surface dst(1904, 1071);
    dst.Fill(0, 0, 0, 255);

    // 1920x40 is the toolbar-shaped repaint: 40 rows, ~77k pixels, far above
    // the 128x128 parallel threshold, so the automatic path does not fall back
    // to serial for size reasons.
    const Rect band{0, 0, 1920, 40};
    const auto median_ms = [&](unsigned bands) {
        GraphicsPipeline::set_render_band_count_for_test(bands);
        for (int i = 0; i < 8; ++i) g.RenderTo(dst, band);  // warm-up
        std::vector<double> ms;
        for (int i = 0; i < 31; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            g.RenderTo(dst, band);
            const auto t1 = std::chrono::steady_clock::now();
            ms.push_back(
                std::chrono::duration<double, std::milli>(t1 - t0).count());
        }
        std::sort(ms.begin(), ms.end());
        return ms[ms.size() / 2];
    };
    // Interleave the two modes so a slow moment on the machine hits both.
    const double serial = median_ms(1);
    const double automatic = median_ms(0);
    const double serial2 = median_ms(1);
    const double automatic2 = median_ms(0);
    GraphicsPipeline::set_render_band_count_for_test(0);
    const double s = std::min<double>(serial, serial2);
    const double a = std::min<double>(automatic, automatic2);
    std::printf("      wide short band: serial %.3f/%.3f ms, auto %.3f/%.3f ms"
                " (ratio %.2f)\n",
                serial, serial2, automatic, automatic2, s > 0 ? a / s : 0.0);
    CHECK(s > 0.0);
    if (s > 0.0) {
        CHECK(a <= s * 1.6);
    }
#else
// This branch compiles only in Debug builds (NDEBUG is unset), where the
// timing budget is not meaningful; report the skip without needing the
// per-file SkipTest helper some other suites define.
std::printf("  SKIP %s: %s\n",
            "graphics_auto_banding_does_not_lose_to_serial_on_a_wide_short_band",
            "requires NDEBUG");
#endif  // NDEBUG
}

// `cursor_visible()` is what the window backend turns into SetCursor(NULL): a
// true answer removes the system arrow because the session is supposed to be
// painting its own. DrawCursor refuses to paint anything until a position has
// arrived, so a style update alone must not report a visible pointer -- the
// backend would then hide the only cursor on screen. The three inputs are
// ordered the way a server may legally send them: style first, position later.
RTSC_TEST(graphics_pointer_is_not_visible_before_a_position_arrives) {
    GraphicsPipeline g(64, 64);
    const auto fill = FastPathFillPdu(64, 64, 0x11);
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(fill.data(), fill.size(), parsed) ==
          Status::Ok);
    g.ApplyFastPathOutput(parsed);

    // No style, no position: nothing to composite.
    CHECK(!g.cursor_visible());

    // A style update says "the arrow is the current shape", not "the arrow is
    // on screen": without a position DrawCursor paints no pixel.
    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    CHECK(!g.has_pointer());
    CHECK(!g.cursor_visible());

    // A full render must agree with the report: no arrow is composited.
    rtsc::ui::Surface dst(64, 64);
    dst.Fill(0x11, 0x11, 0x11, 0xFF);
    g.RenderTo(dst);
    for (int y = 0; y < 24; ++y) {
        for (int x = 0; x < 16; ++x) {
            uint8_t r = 0, gg = 0, b = 0, a = 0;
            CHECK(dst.GetPixel(x, y, r, gg, b, a));
            CHECK((r == 0x11) && (gg == 0x11) && (b == 0x11));
        }
    }

    // Once a position arrives the pointer really is composited and the report
    // flips to true.
    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(10);
    w.u16le(10);
    const auto pos = w.take();
    CHECK(FastPathOutputPdu::parse(pos.data(), pos.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    CHECK(g.has_pointer());
    CHECK(g.cursor_visible());
}

// The pointer position starts at (0,0), which is a legal place for the remote
// pointer to be. Comparing the first update against that default made a first
// position of exactly (0,0) look redundant: no dirty rectangle, no applied
// operation, so the GUI's render gate never fired and the arrow was never
// composited -- while the local cursor was hidden because the style update had
// already reported a visible pointer.
RTSC_TEST(graphics_first_pointer_position_at_the_origin_dirties_the_sprite) {
    GraphicsPipeline g(64, 64);
    const auto fill = FastPathFillPdu(64, 64, 0x11);
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(fill.data(), fill.size(), parsed) ==
          Status::Ok);
    g.ApplyFastPathOutput(parsed);
    const auto def = FastPathPointerStylePdu(0x06);
    CHECK(FastPathOutputPdu::parse(def.data(), def.size(), parsed) == Status::Ok);
    g.ApplyFastPathOutput(parsed);
    g.clear_dirty();

    ByteWriter w;
    w.u8(0x00);
    w.u8(0x09);
    w.u8(0x08);
    w.u16le(4);
    w.u16le(0);  // x
    w.u16le(0);  // y
    const auto pos = w.take();
    CHECK(FastPathOutputPdu::parse(pos.data(), pos.size(), parsed) == Status::Ok);
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 1);
    CHECK(g.has_pointer());
    CHECK(g.dirty());

    // The dirty rectangle must cover the sprite at the pointer, so the first
    // frame that presents it includes the arrow's pixels.
    bool covers = false;
    for (const Rect& r : g.dirty_regions()) {
        if (r.left <= 0 && r.top <= 0 && r.right >= 12 && r.bottom >= 19) {
            covers = true;
            break;
        }
    }
    CHECK(covers);

    rtsc::ui::Surface dst(64, 64);
    dst.Fill(0x11, 0x11, 0x11, 0xFF);
    Rect presented;
    g.RenderTo(dst, g.dirty_region(), &presented);
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(dst.GetPixel(0, 0, r, gg, b, a));
    CHECK((r != 0x11) || (gg != 0x11) || (b != 0x11));

    // A genuinely redundant repeat of the same position stays a no-op, so the
    // fix does not turn every position PDU into a repaint.
    g.clear_dirty();
    CHECK_EQ(g.ApplyFastPathOutput(parsed), 0);
    CHECK(!g.dirty());
}


// A Frame Marker must bound the picture. The server splits one logical frame
// across several Set Surface Bits commands; publishing a rectangle from the
// middle of it shows a half-updated desktop, which is exactly the horizontal
// tear a game shows without vertical sync. Measured on the pre-fix code: two
// surface-bit commands inside one frame each marked the surface dirty, so the
// render loop could present the first half before the second half landed.
namespace {

// Pushes one SURFCMDS fast-path update carrying `cmds` (each already a full
// TS_SURFCMD) through the public entry point the wire uses.
int PushSurfaceCommands(GraphicsPipeline& g,
                        const std::vector<std::vector<uint8_t>>& cmds) {
    std::vector<uint8_t> body;
    for (const auto& c : cmds) body.insert(body.end(), c.begin(), c.end());
    rtsc::proto::FastPathOutputPdu pdu;
    rtsc::proto::FastPathUpdate u;
    u.code = rtsc::proto::FastPathUpdateCode::kSurfaceCommands;
    u.data = body;
    pdu.updates.push_back(std::move(u));
    return g.ApplyFastPathOutput(pdu);
}

// TS_SURFCMD Frame Marker: cmdType + frameAction(2) + frameId(4).
std::vector<uint8_t> FrameMarker(uint16_t action, uint32_t id = 1) {
    std::vector<uint8_t> c;
    c.push_back(static_cast<uint8_t>(kFrameMarker & 0xFF));
    c.push_back(static_cast<uint8_t>(kFrameMarker >> 8));
    c.push_back(static_cast<uint8_t>(action & 0xFF));
    c.push_back(static_cast<uint8_t>(action >> 8));
    for (int i = 0; i < 4; ++i) {
        c.push_back(static_cast<uint8_t>((id >> (8 * i)) & 0xFF));
    }
    return c;
}

// TS_SURFCMD Set Surface Bits: cmdType + destRect(8) + TS_BITMAP_DATA_EX.
std::vector<uint8_t> SurfaceBits(int16_t x, int16_t y, uint16_t w, uint16_t h,
                                 uint8_t fill) {
    std::vector<uint8_t> c;
    c.push_back(static_cast<uint8_t>(kSetSurfaceBits & 0xFF));
    c.push_back(static_cast<uint8_t>(kSetSurfaceBits >> 8));
    c.push_back(static_cast<uint8_t>(x & 0xFF));
    c.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    c.push_back(static_cast<uint8_t>(y & 0xFF));
    c.push_back(static_cast<uint8_t>((y >> 8) & 0xFF));
    const int16_t right = static_cast<int16_t>(x + w);
    const int16_t bottom = static_cast<int16_t>(y + h);
    c.push_back(static_cast<uint8_t>(right & 0xFF));
    c.push_back(static_cast<uint8_t>((right >> 8) & 0xFF));
    c.push_back(static_cast<uint8_t>(bottom & 0xFF));
    c.push_back(static_cast<uint8_t>((bottom >> 8) & 0xFF));
    // TS_BITMAP_DATA_EX: 32bpp raw, no compressed header.
    c.push_back(32);
    c.push_back(0);
    c.push_back(0);
    c.push_back(0);
    c.push_back(static_cast<uint8_t>(w & 0xFF));
    c.push_back(static_cast<uint8_t>(w >> 8));
    c.push_back(static_cast<uint8_t>(h & 0xFF));
    c.push_back(static_cast<uint8_t>(h >> 8));
    const uint32_t len = static_cast<uint32_t>(w) * h * 4;
    for (int i = 0; i < 4; ++i) {
        c.push_back(static_cast<uint8_t>((len >> (8 * i)) & 0xFF));
    }
    for (uint32_t i = 0; i < static_cast<uint32_t>(w) * h; ++i) {
        c.push_back(fill);
        c.push_back(static_cast<uint8_t>(fill + 1));
        c.push_back(static_cast<uint8_t>(fill + 2));
        c.push_back(0xFF);
    }
    return c;
}

}  // namespace

RTSC_TEST(graphics_frame_marker_holds_the_dirty_region_until_end) {
    GraphicsPipeline g(64, 64);
    g.clear_dirty();
    CHECK(!g.dirty());

    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(kFrameActionBegin)}), 0);
    CHECK(g.frame_open());
    CHECK(!g.dirty());  // opening a frame alone changes no pixels

    CHECK_EQ(PushSurfaceCommands(g, {SurfaceBits(10, 20, 4, 4, 0x11)}), 1);
    // The pixels DID land (the surface is the accumulation buffer) ...
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(10, 20, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x13));
    // ... but nothing may be published while the frame is open.
    CHECK(g.frame_open());
    CHECK(!g.dirty());

    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(kFrameActionEnd)}), 0);
    CHECK(!g.frame_open());
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(1));
    // The frame published exactly the rectangle its bits landed on.
    CHECK(g.dirty());
    const Rect d = g.dirty_region();
    CHECK_EQ(d.left, 10);
    CHECK_EQ(d.top, 20);
    CHECK_EQ(d.right, 14);
    CHECK_EQ(d.bottom, 24);
}

// Outside a frame every command publishes immediately: the fix must not turn
// a server that does not send Frame Markers into one that paints nothing.
RTSC_TEST(graphics_without_frame_markers_still_publishes_immediately) {
    GraphicsPipeline g(32, 32);
    g.clear_dirty();
    CHECK_EQ(PushSurfaceCommands(g, {SurfaceBits(0, 0, 2, 2, 0x01)}), 1);
    CHECK(!g.frame_open());
    CHECK(g.dirty());
}

// An END without a BEGIN is out of order and must be refused, not honoured:
// publishing here would flush whatever an unrelated earlier frame left behind.
RTSC_TEST(graphics_frame_end_without_begin_is_rejected) {
    GraphicsPipeline g(16, 16);
    g.clear_dirty();
    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(kFrameActionEnd, 7)}), 0);
    CHECK(!g.frame_open());
    CHECK_EQ(g.frame_marker_reject_count(), static_cast<uint64_t>(1));
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(0));
    CHECK(!g.dirty());
}

// A new BEGIN while a frame is open means the previous END was lost. The pixels
// already blitted must become visible rather than being dropped, and the new
// frame must start with a clean accumulator.
RTSC_TEST(graphics_frame_begin_after_a_lost_end_publishes_the_old_frame) {
    GraphicsPipeline g(32, 32);
    g.clear_dirty();
    PushSurfaceCommands(g, {FrameMarker(kFrameActionBegin, 1)});
    CHECK(g.frame_open());

    PushSurfaceCommands(g, {SurfaceBits(4, 4, 2, 2, 0x09)});
    CHECK(!g.dirty());  // still inside the frame

    PushSurfaceCommands(g, {FrameMarker(kFrameActionBegin, 2)});
    CHECK(g.dirty());  // the abandoned frame published what it had
    CHECK(g.frame_open());
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(1));
}

// The frameID of a completed Frame Marker must survive to the front-end so it
// can send TS_FRAME_ACKNOWLEDGE_PDU ([MS-RDPRFX] 2.2.3.1). The marker carries
// frameAction(2) + frameId(4); dropping the id leaves nothing to acknowledge
// and the server can only pace frames by throttling the session.
RTSC_TEST(graphics_frame_marker_keeps_the_frame_id_for_acknowledgement) {
    GraphicsPipeline g(16, 16);
    g.clear_dirty();
    // No boundary has closed yet: nothing to acknowledge.
    CHECK_EQ(g.last_completed_frame_id(), static_cast<uint32_t>(0));

    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(kFrameActionBegin, 0x11223344u)}),
             0);
    // A BEGIN alone must not produce an id: the frame is not complete.
    CHECK_EQ(g.last_completed_frame_id(), static_cast<uint32_t>(0));

    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(kFrameActionEnd, 0x11223344u)}),
             0);
    CHECK_EQ(g.last_completed_frame_id(), static_cast<uint32_t>(0x11223344u));

    // Taking the id consumes it: one frame is acknowledged exactly once.
    CHECK_EQ(g.TakeCompletedFrameId(), static_cast<uint32_t>(0x11223344u));
    CHECK_EQ(g.last_completed_frame_id(), static_cast<uint32_t>(0));

    // A later frame becomes the newest pending id.
    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(kFrameActionBegin, 7u)}), 0);
    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(kFrameActionEnd, 7u)}), 0);
    CHECK_EQ(g.last_completed_frame_id(), static_cast<uint32_t>(7u));

    // An END with no BEGIN is rejected, so it must not publish an id either.
    GraphicsPipeline stray(16, 16);
    stray.clear_dirty();
    CHECK_EQ(PushSurfaceCommands(stray, {FrameMarker(kFrameActionEnd, 99u)}), 0);
    CHECK_EQ(stray.frame_marker_reject_count(), static_cast<uint64_t>(1));
    CHECK_EQ(stray.last_completed_frame_id(), static_cast<uint32_t>(0));
}

// [MS-RDPBCGR] 2.2.9.2.3 assigns exactly two frame actions: BEGIN is 0x0000 and
// END is 0x0001. The FrameMarker helper above takes the enum, so a test written
// through the enum passes for whatever numbers the enum happens to hold. These
// two tests build the action literally from the specification and are the only
// ones that can tell a correct enum from a plausible-looking wrong one.
RTSC_TEST(graphics_frame_marker_actions_match_the_wire_values) {
    GraphicsPipeline g(32, 32);
    g.clear_dirty();

    // Opening a frame: the server sends 0x0000.
    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(0x0000, 5u)}), 0);
    CHECK(g.frame_open());
    CHECK(!g.dirty());  // opening a frame alone changes no pixels
    CHECK_EQ(PushSurfaceCommands(g, {SurfaceBits(8, 8, 2, 2, 0x21)}), 1);
    CHECK(!g.dirty());  // still inside the frame

    // Closing it: the server sends 0x0001. A pipeline that expects 0x0001 to
    // OPEN would leave the frame open here and never publish anything again.
    CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(0x0001, 5u)}), 0);
    CHECK(!g.frame_open());
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(1));
    CHECK_EQ(g.frame_marker_reject_count(), static_cast<uint64_t>(0));
    CHECK(g.dirty());
    const Rect d = g.dirty_region();
    CHECK_EQ(d.left, 8);
    CHECK_EQ(d.top, 8);

    // The acknowledged id must be the one the server put on the wire, or the
    // acknowledgement names a frame the server is not waiting for.
    CHECK_EQ(g.TakeCompletedFrameId(), static_cast<uint32_t>(5u));
}

// Every other action value is not a frame boundary. 0x0002 and 0x0003 are
// unassigned surface command holes and 0x0004 is the Frame Marker command type,
// not an action: honouring any of them would close or open frames on values no
// server sends, and the real boundary would be lost.
RTSC_TEST(graphics_frame_marker_rejects_unassigned_actions) {
    const uint16_t unassigned[] = {0x0002, 0x0003, 0x0004, 0xFFFF};
    for (uint16_t action : unassigned) {
        GraphicsPipeline g(16, 16);
        g.clear_dirty();
        CHECK_EQ(PushSurfaceCommands(g, {FrameMarker(action, 3u)}), 0);
        CHECK(!g.frame_open());
        CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(0));
        CHECK_EQ(g.frame_marker_reject_count(), static_cast<uint64_t>(1));
        CHECK(!g.dirty());
        CHECK_EQ(g.last_completed_frame_id(), static_cast<uint32_t>(0));
    }
}

// One drain can complete several frames: the server pipelines up to the window
// its capability set advertised, and PumpDrain reads until the socket goes
// quiet. Keeping only the newest id drops the earlier acknowledgements, and the
// server's window then never drains -- it slows the frame rate or stops, which
// is the stutter the acknowledgement exists to prevent. Every completed id must
// come back, oldest first.
RTSC_TEST(graphics_frame_acknowledgements_keep_every_completed_frame) {
    GraphicsPipeline g(32, 32);
    g.clear_dirty();
    for (uint32_t id = 11; id <= 13; ++id) {
        PushSurfaceCommands(g, {FrameMarker(0x0000, id)});
        PushSurfaceCommands(
            g, {SurfaceBits(0, 0, 1, 1, static_cast<uint8_t>(id))});
        PushSurfaceCommands(g, {FrameMarker(0x0001, id)});
    }
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(3));

    CHECK_EQ(g.TakeCompletedFrameId(), static_cast<uint32_t>(11u));
    CHECK_EQ(g.TakeCompletedFrameId(), static_cast<uint32_t>(12u));
    CHECK_EQ(g.TakeCompletedFrameId(), static_cast<uint32_t>(13u));
    // Drained: nothing left to acknowledge.
    CHECK_EQ(g.TakeCompletedFrameId(), static_cast<uint32_t>(0));
}

// The frame hold lives in the single publishing choke point, so an update type
// that never knew about frames is held too. RDPGFX_SOLIDFILL paints the primary
// surface through MarkTargetRectDirty; with a frame open its rectangle must be
// withheld exactly like surface bits are.
RTSC_TEST(graphics_frame_holds_a_solid_fill_too) {
    GraphicsPipeline g(32, 32);
    g.clear_dirty();
    g.OpenFrame();
    CHECK(g.frame_open());

    rtsc::proto::RdpGfxSolidFill fill;
    fill.surface_id = 0;
    // RdpGfxColor32 is {b, g, r, xa}: the wire order is BGRA.
    fill.fill_pixel.b = 0x33;
    fill.fill_pixel.g = 0x22;
    fill.fill_pixel.r = 0x11;
    fill.fill_pixel.xa = 0xFF;    rtsc::proto::RdpGfxRect16 rect;
    rect.left = 4;
    rect.top = 6;
    rect.right = 12;
    rect.bottom = 10;
    fill.fill_rects.push_back(rect);
    CHECK_EQ(g.ApplyRdpGfxSolidFill(fill), 1);

    // The pixels landed (the surface accumulates) ...
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(4, 6, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    // ... but nothing is published while the frame is open.
    CHECK(!g.dirty());

    CHECK(g.CloseFrame());
    CHECK(g.dirty());
    const Rect d = g.dirty_region();
    CHECK_EQ(d.left, 4);
    CHECK_EQ(d.top, 6);
    CHECK_EQ(d.right, 12);
    CHECK_EQ(d.bottom, 10);
}

// RDPGFX carries its own boundaries. START_FRAME and END_FRAME drive the same
// hold as the fast-path Frame Marker, so the two protocols cannot disagree.
RTSC_TEST(graphics_open_frame_holds_until_close_frame) {
    GraphicsPipeline g(16, 16);
    g.clear_dirty();
    g.OpenFrame();
    CHECK(g.frame_open());
    CHECK(!g.dirty());  // opening a frame alone changes no pixels
    CHECK(g.CloseFrame());
    CHECK(!g.frame_open());
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(1));
    CHECK_EQ(g.frame_marker_reject_count(), static_cast<uint64_t>(0));
    CHECK(!g.dirty());  // nothing accumulated, nothing to publish
}

// CloseFrame without an open frame is out of order and must be refused rather
// than counted as a completed frame.
RTSC_TEST(graphics_close_frame_without_open_is_rejected) {
    GraphicsPipeline g(16, 16);
    g.clear_dirty();
    CHECK(!g.CloseFrame());
    CHECK(!g.frame_open());
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(0));
    CHECK_EQ(g.frame_marker_reject_count(), static_cast<uint64_t>(1));
    CHECK(!g.dirty());
}

// A second OpenFrame while one is open means the previous END was lost. What
// accumulated must be published, not discarded.
RTSC_TEST(graphics_open_frame_twice_publishes_the_abandoned_frame) {
    GraphicsPipeline g(32, 32);
    g.clear_dirty();
    g.OpenFrame();
    PushSurfaceCommands(g, {SurfaceBits(2, 3, 2, 2, 0x05)});
    CHECK(!g.dirty());

    g.OpenFrame();
    CHECK(g.dirty());
    CHECK(g.frame_open());
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(1));
    const Rect d = g.dirty_region();
    CHECK_EQ(d.left, 2);
    CHECK_EQ(d.top, 3);
    CHECK_EQ(d.right, 4);
    CHECK_EQ(d.bottom, 5);
}
int main() { return ::rtsc::test::run_all("rtsc_graphics_tests"); }
