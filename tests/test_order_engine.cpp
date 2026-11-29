// Order engine: dispatches primary drawing orders onto a ui::Surface.
//
// Entry convention: ParseOrdersUpdate takes the payload starting at updateType
// (the 18-byte share data header is not part of it). The test buffers therefore
// carry an 18-byte shareDataHeader placeholder before updateType.

#include "rtsc/client/graphics.h"
#include "rtsc/proto/output.h"
#include "rtsc/proto/share.h"
#include "rtsc/render/order_engine.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdateCode;
using rtsc::proto::OrderParserState;
using rtsc::proto::OrderType;
using rtsc::proto::Status;
using rtsc::render::OrderEngine;
using rtsc::render::OrderEngineResult;
using rtsc::render::OrdersUpdate;
using rtsc::render::ParseOrdersUpdate;
using rtsc::render::ParseOrdersUpdateBody;
using rtsc::ui::Surface;

namespace {

// Builds an update payload: updateType + padA + numberOrders + padB + orders.
// An 18-byte shareDataHeader placeholder precedes updateType.
std::vector<uint8_t> MakeUpdate(uint16_t update_type, uint16_t pad_a,
                                 uint16_t number_orders, uint16_t pad_b,
                                 const std::vector<uint8_t>& orders) {
    std::vector<uint8_t> buf(18, 0x00);  // shareDataHeader placeholder
    auto u16 = [&buf](uint16_t v) {
        buf.push_back(static_cast<uint8_t>(v));
        buf.push_back(static_cast<uint8_t>(v >> 8));
    };
    u16(update_type);
    u16(pad_a);
    u16(number_orders);
    u16(pad_b);
    buf.insert(buf.end(), orders.begin(), orders.end());
    return buf;
}

}  // namespace

RTSC_TEST(order_engine_applies_mixed_orders) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // DstBlt 0x00, WHITENESS (0xFF), rect (0,0,4,4).
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x04);
    push(0x00);
    push(0x04);
    push(0x00);
    push(0xFF);
    // PatBlt 0x01, BS_SOLID, rect (0,0,2,2), PATCOPY, BackColor, ForeColor.
    // 12 fields but BrushExtra (field 11) is absent for BS_SOLID -> 0x7FF.
    push(0x09);
    push(0x01);
    push(0xFF);
    push(0x07);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xF0);
    push(0x11);
    push(0x22);
    push(0x33);
    push(0xAA);
    push(0xBB);
    push(0xCC);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    // ScrBlt 0x02, rect (4,4,4,4), SRCCOPY, src (0,0).
    push(0x09);
    push(0x02);
    push(0x7F);
    push(0x04);
    push(0x00);
    push(0x04);
    push(0x00);
    push(0x04);
    push(0x00);
    push(0x04);
    push(0x00);
    push(0xCC);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x1234, 0x0003, 0x5678, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    CHECK_EQ(update.number_orders, static_cast<uint16_t>(3));

    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 3);
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);

    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    auto expect = [&](int x, int y, uint8_t er, uint8_t eg, uint8_t eb) {
        CHECK(surface.GetPixel(x, y, rr, gg, bb, aa));
        CHECK_EQ(rr, er);
        CHECK_EQ(gg, eg);
        CHECK_EQ(bb, eb);
    };
    expect(0, 0, 0xAA, 0xBB, 0xCC);  // PatBlt ForeColor
    expect(1, 1, 0xAA, 0xBB, 0xCC);
    expect(2, 0, 0xFF, 0xFF, 0xFF);  // DstBlt WHITENESS
    expect(3, 3, 0xFF, 0xFF, 0xFF);
    expect(4, 4, 0xAA, 0xBB, 0xCC);  // ScrBlt copied (0,0)
    expect(5, 5, 0xAA, 0xBB, 0xCC);
    expect(6, 4, 0xFF, 0xFF, 0xFF);  // src (2,0)
    expect(7, 7, 0xFF, 0xFF, 0xFF);
    expect(7, 0, 0x00, 0x00, 0x00);  // untouched
    expect(0, 7, 0x00, 0x00, 0x00);
}

RTSC_TEST(order_engine_number_orders_zero) {
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0000, 0x0000, {});
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 0);
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
}

// MemBlt (0x0D, 9 fields) references a bitmap cache entry; this client has no
// bitmap cache, so the order must be parsed and skipped WITHOUT aborting the
// order stream (unlike an unknown orderType).
RTSC_TEST(order_engine_memblt_without_cache_is_unsupported) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // MemBlt: controlFlags 0x09 (STANDARD|TYPE_CHANGE), orderType 0x0D,
    // fieldFlags 0x3F 0x00 (fields 0..5 present: cacheId, nLeftRect, nTopRect,
    // nWidth, nHeight, bRop), then cacheId=1, left=1, top=1, width=2,
    // height=2, bRop=0xCC.
    push(0x09);
    push(0x0D);
    push(0x3F);
    push(0x00);
    push(0x01); push(0x00);  // cacheId
    push(0x01); push(0x00);  // nLeftRect
    push(0x01); push(0x00);  // nTopRect
    push(0x02); push(0x00);  // nWidth
    push(0x02); push(0x00);  // nHeight
    push(0xCC);              // bRop
    // DstBlt WHITENESS (0,0,2,2) - must still run after the MemBlt.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    // A MemBlt with no cached entry cannot be rendered; it is counted
    // unsupported, not failed, so the rest of the stream still applies.
    CHECK_EQ(r.unsupported, 1);

    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    CHECK(!r.unknown_order_type);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // DstBlt still applied
}
// Mem3Blt (0x0E, 16 fields) also references a bitmap cache entry; without the
    // cache populated it must be parsed and counted unsupported WITHOUT aborting
    // the order stream.
    RTSC_TEST(order_engine_mem3blt_without_cache_is_unsupported) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        // Mem3Blt: controlFlags 0x09 (STANDARD|TYPE_CHANGE), orderType 0x0E,
        // fieldFlags 0x01 0x00 0x00 (field 0 only: cacheId), then cacheId=1.
        push(0x09);
        push(0x0E);
        push(0x01);
        push(0x00);
        push(0x00);
    push(0x01); push(0x00);  // cacheId
    // DstBlt WHITENESS (0,0,2,2) - must still run after the Mem3Blt.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.unsupported, 1);
    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    CHECK(!r.unknown_order_type);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // DstBlt still applied
}
RTSC_TEST(order_engine_unknown_order_type_stops) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Order 1: GlyphIndex (0x1B, 22 fields -> 3 flag bytes) — unknown to the engine.
    push(0x09);
    push(0x1B);
    push(0x7F);
    push(0x0F);
    push(0x00);
    // Order 2: DstBlt (0x00) — must NOT be processed after the unknown one.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x7F, 0x7F, 0x7F, 0x7F);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 0);
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    CHECK(r.unknown_order_type);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x7F));  // unchanged
}

// A parsed-but-unimplemented PatBlt (BS_NULL, or zero/negative size) must be
// counted and skipped WITHOUT aborting the rest of the PDU.
RTSC_TEST(order_engine_patblt_bsnull_does_not_stop) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    auto patblt = [&push](uint8_t style, uint16_t left, uint16_t top,
                          uint16_t width, uint16_t height, uint8_t rop,
                          uint8_t org_x, uint8_t org_y) {
        // fields 0..10 present (BrushExtra absent) -> fieldFlags 0x7FF.
        push(0x09); push(0x01); push(0xFF); push(0x07);
        push(static_cast<uint8_t>(left)); push(static_cast<uint8_t>(left >> 8));
        push(static_cast<uint8_t>(top)); push(static_cast<uint8_t>(top >> 8));
        push(static_cast<uint8_t>(width)); push(static_cast<uint8_t>(width >> 8));
        push(static_cast<uint8_t>(height)); push(static_cast<uint8_t>(height >> 8));
        push(rop);
        push(0x11); push(0x22); push(0x33);  // back
        push(0xAA); push(0xBB); push(0xCC);  // fore
        push(org_x); push(org_y);
        push(style);
        push(0x00);  // hatch
    };
    patblt(0x01 /* BS_NULL */, 0, 0, 2, 2, 0xF0, 0, 0);
    patblt(0x00 /* BS_SOLID */, 0, 0, 2, 2, 0xF0, 0, 0);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.noop, 1);
    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    CHECK(!r.unknown_order_type);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xAA));  // BS_SOLID PatBlt still ran
}

RTSC_TEST(order_engine_patblt_zero_size_noop) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Order 1: PatBlt BS_SOLID with width = 0 -> noop.
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0x00); push(0x00);  // left
    push(0x00); push(0x00);  // top
    push(0x00); push(0x00);  // width = 0
    push(0x02); push(0x00);  // height
    push(0xF0);              // rop
    push(0x11); push(0x22); push(0x33);  // back
    push(0xAA); push(0xBB); push(0xCC);  // fore
    push(0x00); push(0x00);  // orgX, orgY
    push(0x00);              // style = BS_SOLID
    push(0x00);              // hatch
    // Order 2: DstBlt WHITENESS -> still applied.
    push(0x09); push(0x00); push(0x1F);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.noop, 1);
    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.unknown_order_type);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(order_engine_patblt_cached_brush_continues) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Order 1: PatBlt with brush_style = 0x83 (TS_CACHED_BRUSH): unsupported
    // but the body still parses (fields 0..10; BrushExtra is only for
    // BS_PATTERN, so field 11 is absent here).
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0x00); push(0x00);  // left
    push(0x00); push(0x00);  // top
    push(0x02); push(0x00);  // width
    push(0x02); push(0x00);  // height
    push(0xF0);              // rop
    push(0x11); push(0x22); push(0x33);  // back
    push(0xAA); push(0xBB); push(0xCC);  // fore
    push(0x00); push(0x00);  // orgX, orgY
    push(0x83);              // style = TS_CACHED_BRUSH
    push(0x00);              // hatch
    // Order 2: DstBlt WHITENESS -> must still be applied.
    push(0x09); push(0x00); push(0x1F);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.unsupported, 1);

    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    CHECK(!r.unknown_order_type);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(order_engine_truncated) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // DstBlt header + a body one byte short of the required 9.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x04);
    push(0x00);
    push(0x04);
    push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK(r.truncated);
    CHECK_EQ(r.applied, 0);
}

RTSC_TEST(order_engine_update_type_must_be_orders) {
    const auto buf = MakeUpdate(0x0001, 0x0000, 0x0001, 0x0000, {});
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) ==
          Status::InvalidField);
}

RTSC_TEST(order_engine_state_persists_across_pdus) {
    // PDU 1: DstBlt with all fields (sets the body state).
    std::vector<uint8_t> orders1;
    auto push1 = [&orders1](uint8_t v) { orders1.push_back(v); };
    push1(0x09);
    push1(0x00);
    push1(0x1F);
    push1(0x01);
    push1(0x00);  // left = 1
    push1(0x02);
    push1(0x00);  // top = 2
    push1(0x03);
    push1(0x00);  // width = 3
    push1(0x04);
    push1(0x00);  // height = 4
    push1(0xCC);
    const auto b1 = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders1);
    OrdersUpdate u1;
    CHECK(ParseOrdersUpdate(b1.data() + 18, b1.size() - 18, u1) == Status::Ok);

    // PDU 2: DstBlt with only bRop present (reuses the previous coords).
    std::vector<uint8_t> orders2;
    auto push2 = [&orders2](uint8_t v) { orders2.push_back(v); };
    push2(0x01);  // STANDARD only (orderType reused = DstBlt)
    push2(0x10);  // fieldFlags: only bRop present
    push2(0xFF);  // WHITENESS
    const auto b2 = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders2);
    OrdersUpdate u2;
    CHECK(ParseOrdersUpdate(b2.data() + 18, b2.size() - 18, u2) == Status::Ok);

    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    CHECK_EQ(engine.Apply(u1, surface).applied, 1);
    CHECK_EQ(engine.Apply(u2, surface).applied, 1);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(1, 2, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // rect (1,2,3,4) whitened
}

RTSC_TEST(order_engine_number_orders_upper_bound) {
    const auto buf = MakeUpdate(0x0000, 0x0000, 5000, 0x0000, {});
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) ==
          Status::InvalidField);
}

// Builds the body that follows updateType (no updateType, no shareDataHeader):
// pad2OctetsA(2) + numberOrders(2) + pad2OctetsB(2) + orderData.
std::vector<uint8_t> MakeBody(uint16_t pad_a, uint16_t number_orders,
                              uint16_t pad_b,
                              const std::vector<uint8_t>& orders) {
    std::vector<uint8_t> buf;
    auto u16 = [&buf](uint16_t v) {
        buf.push_back(static_cast<uint8_t>(v));
        buf.push_back(static_cast<uint8_t>(v >> 8));
    };
    u16(pad_a);
    u16(number_orders);
    u16(pad_b);
    buf.insert(buf.end(), orders.begin(), orders.end());
    return buf;
}

// The slow-path entry parses the body that follows updateType and draws with it.
RTSC_TEST(orders_update_body_parses_after_update_type) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // DstBlt 0x00, WHITENESS, rect (0,0,2,2).
    push(0x09); push(0x00); push(0x1F);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0xFF);

    const auto body = MakeBody(0xABCD, 0x0001, 0x1234, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdateBody(body.data(), body.size(), update) == Status::Ok);
    CHECK_EQ(update.number_orders, static_cast<uint16_t>(1));
    CHECK(update.order_data == orders);  // pads ignored, orderData preserved

    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    CHECK_EQ(engine.Apply(update, surface).applied, 1);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // drew from the body payload
}

// The fast and body entries must agree: ParseOrdersUpdate strips updateType and
// delegates, so the same logical content yields the same OrdersUpdate.
RTSC_TEST(orders_update_fast_and_body_agree) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // DstBlt 0x00, WHITENESS, rect (0,0,2,2).
    push(0x09); push(0x00); push(0x1F);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0xFF);
    // DstBlt 0x00, BLACKNESS, rect (2,2,2,2).
    push(0x09); push(0x00); push(0x1F);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x1234, 0x0002, 0x5678, orders);
    const uint8_t* fast_data = buf.data() + 18;  // at updateType
    const size_t fast_size = buf.size() - 18;
    const uint8_t* body_data = fast_data + 2;    // after updateType
    const size_t body_size = fast_size - 2;

    OrdersUpdate fast;
    CHECK(ParseOrdersUpdate(fast_data, fast_size, fast) == Status::Ok);
    OrdersUpdate body;
    CHECK(ParseOrdersUpdateBody(body_data, body_size, body) == Status::Ok);

    CHECK_EQ(fast.number_orders, body.number_orders);
    CHECK(fast.order_data == body.order_data);
    CHECK(fast.order_data == orders);
}

// The body header is padA + numberOrders + padB (6 bytes). Below that the call
// cannot even read numberOrders; exactly 6 bytes is a legal empty body.
RTSC_TEST(orders_update_body_rejects_short) {
    const uint8_t five[5] = {0x00, 0x00, 0x00, 0x00, 0x00};
    OrdersUpdate update;
    CHECK(ParseOrdersUpdateBody(five, 5, update) == Status::NeedMoreData);

    const uint8_t six[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    update = OrdersUpdate{};
    CHECK(ParseOrdersUpdateBody(six, 6, update) == Status::Ok);
    CHECK_EQ(update.number_orders, static_cast<uint16_t>(0));
    CHECK(update.order_data.empty());
}

RTSC_TEST(order_engine_pad_ignored) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0xABCD, 0x0001, 0x1234, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    CHECK_EQ(engine.Apply(update, surface).applied, 1);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
}

// A secondary order (TS_STANDARD|TS_SECONDARY) whose orderType is not modelled
// must be skipped by its explicit length, and the following primary order must
// still be processed.
RTSC_TEST(order_engine_skips_unknown_secondary) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Secondary CACHE_COLOR_TABLE (0x01): controlFlags 0x03, orderLength -3
    // (actual = -3 + 13 = 10 = 6 header + 4 body), extraFlags 0, orderType 1.
    push(0x03);
    push(0xFD);
    push(0xFF);
    push(0x00);
    push(0x00);
    push(0x01);
    push(0x01);
    push(0x02);
    push(0x03);
    push(0x04);
    // DstBlt WHITENESS (0,0,2,2) — must still run.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.secondary_skipped, 1);
    CHECK_EQ(r.secondary_cached, 0);
    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // DstBlt still applied
}

// Cache Bitmap - Revision 2 ([MS-RDPEGDI] 2.2.2.2.1.2.3) must also be parsed
// and skipped, not silently ignored: the order engine fails closed on a
// malformed body of any implemented cache-bitmap order.
// Cache Bitmap - Revision 2 ([MS-RDPEGDI] 2.2.2.2.1.2.3) must also be parsed
// and skipped, not silently ignored: the order engine fails closed on a
// malformed body of any implemented cache-bitmap order.
RTSC_TEST(order_engine_skips_cache_bitmap_rev2) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Secondary CACHE_BITMAP_COMPRESSED_REV2 (0x05): controlFlags 0x03,
    // orderLength = 6 header + 4 body - 13 = -3 = 0xFFFD,
    // extraFlags = cacheId(1) | bitsPerPixelId(6) << 3 = 0x31, orderType 5.
    push(0x03);
    push(0xFD);
    push(0xFF);
    push(0x31);
    push(0x00);
    push(0x05);
    // bitmapWidth=2 (two-byte unsigned), bitmapHeight=2, bitmapLength=0
    // (four-byte unsigned), cacheIndex=3, no bitmapDataStream.
    push(0x02);
    push(0x02);
    push(0x00);
    push(0x03);
    // DstBlt WHITENESS (0,0,2,2) - must still run after the cache order.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.secondary_skipped, 1);
    CHECK_EQ(r.secondary_cached, 0);
    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // DstBlt still applied
}

// A valid Cache Bitmap - Revision 2 populates the cache and a following MemBlt
// replays it: this is what keeps the server from resending the same pixels on
// every repaint.
RTSC_TEST(order_engine_cache_bitmap_rev2_then_memblt_replays) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Secondary CACHE_BITMAP_UNCOMPRESSED_REV2 (0x04): controlFlags 0x03,
    // orderLength encodes body_len - 13 (see the parser), extraFlags =
    // cacheId(0) | bppId(4)<<3 = 0x20 (16bpp), orderType 4. Body: width=2,
    // height=2, length=8, cacheIndex=0, then 2 rows of 4 bytes (bottom-up on
    // the wire for raw bitmaps).
    const uint8_t tile[] = {
        0xFF, 0xFF, 0x00, 0x00,  // row 0: two white pixels
        0x00, 0x00, 0xFF, 0xFF   // row 1: two black pixels
    };
    push(0x03);
    // The parser computes actual = orderLength + 13, and actual covers the whole
    // secondary order (6-byte header + body). Body = 1+1+1+1+8 = 12, so
    // actual = 18 and orderLength = 18 - 13 = 5.
    push(0x05);
    push(0x00);
    push(0x20);  // extraFlags: cacheId 0, bppId 4 (16bpp)
    push(0x00);
    push(0x04);  // orderType
    push(0x02);  // bitmapWidth (1-byte encoding: value < 0x80)
    push(0x02);  // bitmapHeight
    push(0x08);  // bitmapLength (1-byte encoding: 8)
    push(0x00);  // cacheIndex (1-byte encoding: 0)
    for (uint8_t b : tile) push(b);

    // MemBlt replaying cache 0 index 0 at (0,0) size 2x2.
    // fieldFlags bits: 0(cacheId) + 1..4(coords) + 5(bRop) + 6,7(src coords)
    // + 8(cacheIndex) = 0x03 | 0x00 | 0xFC... -> 0xFF for bits 0-7 plus
    // bit 8 in the high byte => 0x01FF. But the parser reads only one byte?
    push(0x09);
    push(0x0D);
    push(0xFF);  // fieldFlags low byte: fields 0..7 present
    push(0x01);  // fieldFlags high byte: field 8 (cacheIndex) present
    push(0x00); push(0x00);  // cacheId 0
    push(0x00); push(0x00);  // nLeftRect 0
    push(0x00); push(0x00);  // nTopRect 0
    push(0x02); push(0x00);  // nWidth 2
    push(0x02); push(0x00);  // nHeight 2
    push(0xCC);              // bRop SRCCOPY
    push(0x00); push(0x00);  // nXSrc 0
    push(0x00); push(0x00);  // nYSrc 0
    push(0x00); push(0x00);  // cacheIndex 0

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.secondary_cached, 1);
    CHECK_EQ(r.secondary_skipped, 0);
    CHECK_EQ(r.applied, 1);       // the MemBlt applied the cached tile
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    // Raw bitmap rows are bottom-up on the wire: row 0 lands at the bottom of
    // the decoded (top-down) tile, so the top-left pixel is the second row's
    // first pixel = black.
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x00));
    CHECK(surface.GetPixel(0, 1, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // bottom-left: white
}

// [MS-RDPEGDI] 2.2.2.2.1.1.2.10: Mem3Blt has 16 fields, so BackColor (field 8)
// and ForeColor (field 9) each carry all three RGB bytes under ONE flag --
// unlike PatBlt, which uses one flag per component. A parser that reads three
// separate flags would desynchronise every following field.
RTSC_TEST(mem3blt_backcolor_and_forecolor_use_one_field_flag) {
    // fieldFlags: bits 0 (cacheId), 8 (BackColor), 9 (ForeColor) present.
    const uint8_t control = static_cast<uint8_t>(0x01 | 0x08);  // STANDARD|TYPE_CHANGE
    const std::vector<uint8_t> body = {
        0x00, 0x00,              // cacheId 0
        0x00, 0x00,              // nLeftRect
        0x00, 0x00,              // nTopRect
        0x02, 0x00,              // nWidth
        0x02, 0x00,              // nHeight
        0x00, 0x00,              // (bRop absent -> fieldFlags bit5 clear)
    };
    (void)body;
    // Build the whole order: control, type, 3 flag bytes, then the fields whose
    // flags are set. Only cacheId(0), BackColor(8), ForeColor(9) are present.
    std::vector<uint8_t> raw = {control, 0x0E, 0x01, 0x03, 0x00};
    raw.push_back(0x00); raw.push_back(0x00);          // cacheId
    raw.push_back(0x11); raw.push_back(0x22); raw.push_back(0x33);  // BackColor
    raw.push_back(0x44); raw.push_back(0x55); raw.push_back(0x66);  // ForeColor
    OrderParserState st;
    st.order_type = 0x0E;
    rtsc::proto::OrderHeader h;
    size_t used = 0;
    CHECK(ParseOrderHeader(raw.data(), raw.size(), st, h, used) == Status::Ok);
    rtsc::proto::OrderBodyState bs;
    rtsc::proto::Mem3BltOrder order;
    size_t consumed = 0;
    const Status s = rtsc::proto::ParseMem3BltBody(h, raw.data() + used,
                                                   raw.size() - used, bs, order,
                                                   consumed);
    CHECK(s == Status::Ok);
    CHECK_EQ(order.cache_id, static_cast<uint16_t>(0));
    CHECK_EQ(order.back_red, static_cast<uint8_t>(0x11));
    CHECK_EQ(order.back_green, static_cast<uint8_t>(0x22));
    CHECK_EQ(order.back_blue, static_cast<uint8_t>(0x33));
    CHECK_EQ(order.fore_red, static_cast<uint8_t>(0x44));
    CHECK_EQ(order.fore_green, static_cast<uint8_t>(0x55));
    CHECK_EQ(order.fore_blue, static_cast<uint8_t>(0x66));
}

// Mem3Blt is MemBlt with a brush: BS_SOLID fills the destination rectangle with
    // ForeColor before the cached tile is copied. The order is parsed and replayed,
    // proving the bitmap cache + brush path works end to end.
    RTSC_TEST(order_engine_cache_bitmap_rev2_then_mem3blt_replays) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        const uint8_t tile[] = {
            0xFF, 0xFF, 0x00, 0x00,
            0x00, 0x00, 0xFF, 0xFF
        };
        // CacheBitmap Rev2 (same encoding as the MemBlt test).
        push(0x03);
        push(0x05);
        push(0x00);
        push(0x20);  // cacheId 0, bppId 4 (16bpp)
        push(0x00);
        push(0x04);  // orderType uncompressed
        push(0x02);
        push(0x02);
        push(0x08);
        push(0x00);
        for (uint8_t b : tile) push(b);

        // Mem3Blt primary order. [MS-RDPEGDI] 2.2.2.2.1.1.2.10 has 16 fields:
        // 0 cacheId(2), 1-4 coords(2 each), 5 bRop(1), 6-7 src(2 each),
        // 8 BackColor(3), 9 ForeColor(3), 10-11 brushOrg(1 each), 12 style(1),
        // 13 hatch(1), 14 brushExtra(7), 15 cacheIndex(2).
        // Each colour occupies ONE field flag, unlike PatBlt which uses one flag
        // per RGB component.
        // Total body = 2+8+1+4+3+3+2+1+1+7+2 = 34 bytes.
        // controlFlags must include TS_TYPE_CHANGE (0x08) so the orderType byte
        // is present, otherwise the engine keeps the last type (DstBlt).
        push(0x09);  // controlFlags TS_STANDARD|TS_TYPE_CHANGE
        push(0x0E);  // orderType Mem3Blt
        push(0xFF);  // fieldFlags[0]: bits 0..7 present
        push(0x8F);  // fieldFlags[1]: bits 8..11 + 15 (cacheIndex) present
        push(0x00);  // fieldFlags[2]: bits 16..19 (none present)
        push(0x00); push(0x00);  // cacheId 0
        push(0x00); push(0x00);  // nLeftRect 0
        push(0x00); push(0x00);  // nTopRect 0
        push(0x02); push(0x00);  // nWidth 2
        push(0x02); push(0x00);  // nHeight 2
        push(0xCC);              // bRop SRCCOPY
        push(0x00); push(0x00);  // nXSrc 0
        push(0x00); push(0x00);  // nYSrc 0
        push(0x00); push(0x00); push(0x00);  // BackColor black (3 bytes)
        push(0xFF); push(0x00); push(0x00);  // ForeColor red (3 bytes)
        push(0x00); push(0x00);  // brushOrgX/Y
        push(0x00);              // brushStyle BS_SOLID
        push(0x00);              // brushHatch
        push(0x00); push(0x00); push(0x00); push(0x00);
        push(0x00); push(0x00); push(0x00);  // brushExtra (7 bytes)
        push(0x00); push(0x00);  // cacheIndex 0

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.secondary_cached, 1);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.unsupported, 0);
        CHECK_EQ(r.failed, 0);
        // BS_SOLID red fill then the tile copy: top-left pixel of the tile is black
        // (bottom-up row order), but the rest of the 2x2 rect shows the red fill.
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0x00));  // tile pixel covers the fill
        // (2,2) is outside the 2x2 destination rectangle, so it keeps the
        // original grey; the fill is clipped to the order's own bounds.
        CHECK(surface.GetPixel(2, 2, rr, gg, bb, aa));
CHECK_EQ(rr, static_cast<uint8_t>(0x7F));
    }

    // [MS-RDPEGDI] 2.2.2.2.1.1.2.9: the source rectangle starts at (nXSrc,
    // ActualYSrc) where ActualYSrc = (SourceBitmapHeight - nHeight) - nYSrc;
    // nYSrc is an INVERTED y-coordinate. A client that ignores the source origin
    // and always blits from (0,0) renders the wrong part of the tile whenever the
    // server names a sub-rectangle. This test uses a 4x4 tile and a 2x2 blit
    // whose source origin is the tile's bottom-right quadrant.
    RTSC_TEST(order_engine_memblt_honours_source_rectangle_origin) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        // 4x4 32bpp tile; bytes map directly to B,G,R (wire order), so each
        // pixel is distinct and the blit can be checked exactly.
        // Wire rows are bottom-up, so wire row 0 becomes image row 3.
        const uint8_t tile[] = {
            0x11, 0x00, 0x00, 0xFF,  0x22, 0x00, 0x00, 0xFF,
            0x33, 0x00, 0x00, 0xFF,  0x44, 0x00, 0x00, 0xFF,  // wire row 0 -> image row 3
            0x55, 0x00, 0x00, 0xFF,  0x66, 0x00, 0x00, 0xFF,
            0x77, 0x00, 0x00, 0xFF,  0x88, 0x00, 0x00, 0xFF,  // wire row 1 -> image row 2
            0x99, 0x00, 0x00, 0xFF,  0xAA, 0x00, 0x00, 0xFF,
            0xBB, 0x00, 0x00, 0xFF,  0xCC, 0x00, 0x00, 0xFF,  // wire row 2 -> image row 1
            0xDD, 0x00, 0x00, 0xFF,  0xEE, 0x00, 0x00, 0xFF,
            0xFF, 0x00, 0x00, 0xFF,  0x00, 0x00, 0x00, 0xFF,  // wire row 3 -> image row 0
        };
        push(0x03);
        push(0x00);  // placeholder for orderLength, fixed below
        push(0x00);
        push(0x30);  // cacheId 0, bppId 6 (32bpp)
        push(0x00);
        push(0x04);  // orderType uncompressed
        push(0x04);  // bitmapWidth 4
        push(0x04);  // bitmapHeight 4
        // bitmapLength 64 encodes as TWO bytes: the high 2 bits of the first
        // byte are a count of extra bytes (0..3), so 0x40 alone would declare
        // count=2. 64 = 0x40 => first byte 0x40 | (64 >> 8) = 0x40, second
        // byte 64 & 0xFF = 0x40.
        push(0x40);  // bitmapLength high byte
        push(0x40);  // bitmapLength low byte
        push(0x00);  // cacheIndex 0
        for (uint8_t b : tile) push(b);
        // Body = 1+1+2+1+64 = 69 bytes; actual = 69 + 6 (header) = 75;
        // orderLength = actual - 13 = 62.
        orders[1] = static_cast<uint8_t>(62);

        // MemBlt: destination (0,0) 2x2, source origin (2,2) in the tile.
        // nYSrc=2 with nHeight=2 and SourceBitmapHeight=4 gives
        // ActualYSrc = (4 - 2) - 2 = 0, so the source rectangle is rows 0..1,
        // columns 2..3 of the decoded tile -- the top-right quadrant.
        // Decoded tile rows (top-down): row0 = DD EE FF 00, row1 = 99 AA BB CC.
        // So the blit must land DD EE / 99 AA at the destination.
        push(0x09);
        push(0x0D);
        push(0xFF);  // fieldFlags low byte: fields 0..7 present
        push(0x01);  // fieldFlags high byte: field 8 (cacheIndex) present
        push(0x00); push(0x00);  // cacheId 0
        push(0x00); push(0x00);  // nLeftRect 0
        push(0x00); push(0x00);  // nTopRect 0
        push(0x02); push(0x00);  // nWidth 2
        push(0x02); push(0x00);  // nHeight 2
        push(0xCC);              // bRop SRCCOPY
        push(0x02); push(0x00);  // nXSrc 2
        push(0x02); push(0x00);  // nYSrc 2 (inverted)
        push(0x00); push(0x00);  // cacheIndex 0

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.secondary_cached, 1);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.unsupported, 0);
        CHECK_EQ(r.failed, 0);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        // The blit must copy the tile's top-right quadrant (columns 2..3,
        // rows 0..1), not its top-left quadrant. PixelToRgba maps wire B,G,R,A
        // to R=s[2], G=s[1], B=s[0], so the test checks the BLUE channel.
        // Decoded image row 0 = [DD, EE, FF, 00]; row 1 = [99, AA, BB, CC].
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(bb, static_cast<uint8_t>(0xFF));
        CHECK(surface.GetPixel(1, 0, rr, gg, bb, aa));
        CHECK_EQ(bb, static_cast<uint8_t>(0x00));
        CHECK(surface.GetPixel(0, 1, rr, gg, bb, aa));
        CHECK_EQ(bb, static_cast<uint8_t>(0xBB));
        CHECK(surface.GetPixel(1, 1, rr, gg, bb, aa));
        CHECK_EQ(bb, static_cast<uint8_t>(0xCC));
    }

    // [MS-RDPEGDI] 2.2.2.2.1.1.2.9: the bRop of a MemBlt MUST combine source and
    // destination bits; a raw copy is only correct for SRCCOPY (0xCC). This test
    // uses BLACKNESS (0x00), whose ROP3 code paints every destination pixel black
    // regardless of the source -- a raw copy would instead show the tile.
    RTSC_TEST(order_engine_memblt_applies_rop_not_raw_copy) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        const uint8_t tile[] = {
            0xFF, 0xFF, 0xFF, 0xFF,
            0xFF, 0xFF, 0xFF, 0xFF
        };
        push(0x03);
        push(0x05);
        push(0x00);
        push(0x20);  // cacheId 0, bppId 4 (16bpp)
        push(0x00);
        push(0x04);
        push(0x02);
        push(0x02);
        push(0x08);
        push(0x00);
        for (uint8_t b : tile) push(b);

        // MemBlt with bRop = BLACKNESS (0x00): the whole destination rectangle
        // must become black even though the tile is white.
        push(0x09);
        push(0x0D);
        push(0xFF);
        push(0x01);
        push(0x00); push(0x00);  // cacheId 0
        push(0x00); push(0x00);  // nLeftRect 0
        push(0x00); push(0x00);  // nTopRect 0
        push(0x02); push(0x00);  // nWidth 2
        push(0x02); push(0x00);  // nHeight 2
        push(0x00);              // bRop BLACKNESS
        push(0x00); push(0x00);  // nXSrc 0
        push(0x00); push(0x00);  // nYSrc 0
        push(0x00); push(0x00);  // cacheIndex 0

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.unsupported, 0);
        CHECK_EQ(r.failed, 0);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        // Every destination pixel in the 2x2 rectangle must be black.
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                CHECK(surface.GetPixel(x, y, rr, gg, bb, aa));
                CHECK_EQ(rr, static_cast<uint8_t>(0x00));
                CHECK_EQ(gg, static_cast<uint8_t>(0x00));
                CHECK_EQ(bb, static_cast<uint8_t>(0x00));
            }
        }
        // Outside the rectangle the original grey fill must remain.
        CHECK(surface.GetPixel(3, 3, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0x7F));
    }

    // [MS-RDPEGDI] 2.2.2.2.1.1.2.9: MemBlt.cacheId's HIGH byte is the Color Table
    // Cache entry (0..5) and its LOW byte is the bitmap cache ID. A color-table
    // index in the high byte must not change which bitmap cell is replayed.
    RTSC_TEST(order_engine_memblt_cacheid_high_byte_is_color_table) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        const uint8_t tile[] = {
            0xFF, 0xFF, 0x00, 0x00,
            0x00, 0x00, 0xFF, 0xFF
        };
        // CacheBitmap Rev2 into bitmap cache 1 (extraFlags cacheId = 1).
        push(0x03);
        push(0x05);
        push(0x00);
        push(0x21);  // extraFlags: cacheId 1, bppId 4 (16bpp)
        push(0x00);
        push(0x04);
        push(0x02);
        push(0x02);
        push(0x08);
        push(0x00);
        for (uint8_t b : tile) push(b);

        // MemBlt with cacheId = 0x0201: high byte 0x02 = color table entry 2,
        // low byte 0x01 = bitmap cache 1.
        push(0x09);
        push(0x0D);
        push(0xFF);
        push(0x01);
        push(0x01); push(0x02);  // cacheId: color table 2, bitmap cache 1
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x02); push(0x00);
        push(0x02); push(0x00);
        push(0xCC);
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x00); push(0x00);

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.secondary_cached, 1);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.unsupported, 0);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0x00));  // tile replayed from cell 1
    }

    // [MS-RDPEGDI] 2.2.2.2.1.1.2.9: cacheIndex = BITMAPCACHE_WAITING_LIST_INDEX
    // (32767) names the LAST entry of the cell, not an out-of-range slot.
    RTSC_TEST(order_engine_memblt_waiting_list_index_uses_last_entry) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        const uint8_t tile[] = {
            0xFF, 0xFF, 0x00, 0x00,
            0x00, 0x00, 0xFF, 0xFF
        };
        // CacheBitmap Rev2 with CBR2_DO_NOT_CACHE -> cacheIndex 32767.
        // extraFlags: cacheId 0 | bppId 4<<3 (0x20) | DO_NOT_CACHE(0x10)<<7
        // (0x800) = 0x820.
        push(0x03);
        // Body = width(1) + height(1) + length(1) + cacheIndex(2) + tile(8) = 13,
        // so actual = 6 + 13 = 19 and orderLength = 19 - 13 = 6.
        push(0x06);
        push(0x00);
        push(0x20);
        push(0x08);
        push(0x04);
        push(0x02);
        push(0x02);
        push(0x08);
        // cacheIndex = 32767 via the two-byte unsigned encoding:
        // ((0xFF & 0x7F) << 8) | 0xFF = 0x7FFF.
        push(0xFF);
        push(0xFF);
        for (uint8_t b : tile) push(b);

        // MemBlt replaying the waiting-list slot.
        push(0x09);
        push(0x0D);
        push(0xFF);
        push(0x01);
        push(0x00); push(0x00);  // cacheId 0
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x02); push(0x00);
        push(0x02); push(0x00);
        push(0xCC);
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0xFF); push(0x7F);  // cacheIndex 32767 (plain u16le)

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.secondary_cached, 1);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.unsupported, 0);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0x00));  // tile replayed from last slot
    }

    // A 32bpp compressed Cache Bitmap - Revision 2 tile carries an RDP6_BITMAP_STREAM
    // ([MS-RDPEGDI] 2.2.2.5.1), not interleaved RLE, and never a bitmapComprHdr.
    // This is the exact vector from the real server (64x64, all-black tile,
    // 513 bytes); it must populate the cache so a following MemBlt can replay
    // it, which is what makes the desktop visible at all.
    RTSC_TEST(order_engine_cache_bitmap_rev2_32bpp_rdp6_then_memblt) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        // RDP6 stream: format header 0x10 (CLL=0 ARGB, RLE, no alpha),
        // then 4 planes each 128 bytes of extended runs. 513 bytes total.
        std::vector<uint8_t> rdp6(513, 0);
        rdp6[0] = 0x10;
        for (size_t i = 1; i < 513; ++i) {
            rdp6[i] = ((i % 2) == 1) ? 0xF2 : 0x11;
        }
        // Secondary CACHE_BITMAP_COMPRESSED_REV2 (0x05): extraFlags =
        // cacheId 0 | bppId 6<<3 (0x30) | HEIGHT_SAME_AS_WIDTH(0x01)<<7 (0x80)
        // = 0xB0.
        push(0x03);
        // Body = width(1) + length(2) + cacheIndex(1) + rdp6(513) = 517,
        // actual = 6 + 517 = 523, orderLength = 523 - 13 = 510 = 0x01FE.
        push(0xFE);
        push(0x01);
        push(0xB0);
        push(0x00);
        push(0x05);
        push(0x40);  // width 64 (height same)
        // bitmapLength = 513 via the FourByteUnsigned encoding: 513 = 0x201 needs 2
        // bytes; b0 = ((2-1)<<6) | (513 >> 8) = 0x42, b1 = 513 & 0xFF = 0x01.
        push(0x42);
        push(0x01);
        push(0x00);  // cacheIndex 0 (1-byte encoding)
        for (uint8_t b : rdp6) push(b);

        // MemBlt replaying cache 0 index 0 at (0,0) size 2x2.
        push(0x09);
        push(0x0D);
        push(0xFF);
        push(0x01);
        push(0x00); push(0x00);  // cacheId 0
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x02); push(0x00);
        push(0x02); push(0x00);
        push(0xCC);
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x00); push(0x00);

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.secondary_cached, 1);
        CHECK_EQ(r.secondary_skipped, 0);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.unsupported, 0);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0x00));  // decoded tile pixel
    }

    // A malformed Cache Bitmap - Revision 2 body (bitmapLength declares 4 bytes
    // but none follow) must fail closed: the order is counted as failed and the
    // rest of the PDU is not applied.
    RTSC_TEST(order_engine_cache_bitmap_rev2_malformed_fails_closed) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        // orderLength = 6 header + 4 body - 13 = -3 = 0xFFFD.
        push(0x03);
        push(0xFD);
        push(0xFF);
        push(0x31);
        push(0x00);
        push(0x05);
        // bitmapWidth=2, bitmapHeight=2, bitmapLength=4 (no data follows),
        // cacheIndex=3.
        push(0x02);
        push(0x02);
        push(0x04);
        push(0x03);

        // DstBlt WHITENESS (0,0,2,2) - must NOT be applied.
        push(0x09);
        push(0x00);
        push(0x1F);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x02);
        push(0x00);
        push(0x02);
        push(0x00);
        push(0xFF);

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x00, 0x00, 0x00, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.failed, 1);
        CHECK_EQ(r.applied, 0);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0x00));  // DstBlt not applied
    }

    // Cache Bitmap - Revision 3 ([MS-RDPEGDI] 2.2.2.2.1.2.8) is parsed and cached:
    // the bitmap cache is populated, but a malformed body must fail closed rather
    // than be silently ignored. A following DstBlt must still run when the order
    // is well-formed.
    // Persistent cache: the RDP 8 disk format is "RDP8bmp\0" + u32 version followed
// by records of key1/key2/width/height + BGRX pixels top-down. LoadPersistentTiles
// must convert BGRX -> RGBA and record the key so the server can be told the
// client already has the bitmap.
RTSC_TEST(persistent_tiles_load_from_disk_format) {
    // One 2x2 tile, BGRX rows top-down.
    std::vector<uint8_t> file = {'R', 'D', 'P', '8', 'b', 'm', 'p', '\0'};
    file.push_back(0x00); file.push_back(0x00);
    file.push_back(0x00); file.push_back(0x00);  // version
    // key1 = 0x11223344, key2 = 0x55667788
    const uint8_t k1[4] = {0x44, 0x33, 0x22, 0x11};
    const uint8_t k2[4] = {0x88, 0x77, 0x66, 0x55};
    for (uint8_t b : k1) file.push_back(b);
    for (uint8_t b : k2) file.push_back(b);
    file.push_back(0x02); file.push_back(0x00);  // width 2
    file.push_back(0x02); file.push_back(0x00);  // height 2
    // Row 0: red then green (BGRX)
    file.push_back(0x00); file.push_back(0x00);
    file.push_back(0xFF); file.push_back(0xFF);
    file.push_back(0x00); file.push_back(0xFF);
    file.push_back(0x00); file.push_back(0xFF);
    // Row 1: blue then white
    file.push_back(0xFF); file.push_back(0x00);
    file.push_back(0x00); file.push_back(0xFF);
    file.push_back(0xFF); file.push_back(0xFF);
    file.push_back(0xFF); file.push_back(0xFF);

    OrderEngine engine;
    CHECK_EQ(engine.LoadPersistentTiles(file.data(), file.size(), 0),
             static_cast<size_t>(1));

    std::vector<uint32_t> keys1, keys2;
    CHECK_EQ(engine.CollectPersistentKeys(keys1, keys2),
             static_cast<size_t>(1));
    CHECK_EQ(keys1[0], static_cast<uint32_t>(0x11223344));
    CHECK_EQ(keys2[0], static_cast<uint32_t>(0x55667788));

    // The stored tile must be replayable through a MemBlt: check the pixels.
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);  // STANDARD|TYPE_CHANGE
    push(0x0D);  // MemBlt
    push(0xFF);  // fields 0..7 present
    push(0x01);  // field 8 (cacheIndex) present
    push(0x00); push(0x00);  // cacheId 0
    push(0x00); push(0x00);  // nLeftRect
    push(0x00); push(0x00);  // nTopRect
    push(0x02); push(0x00);  // nWidth 2
    push(0x02); push(0x00);  // nHeight 2
    push(0xCC);              // bRop SRCCOPY
    push(0x00); push(0x00);  // nXSrc 0
    push(0x00); push(0x00);  // nYSrc 0
    push(0x00); push(0x00);  // cacheIndex 0

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 1);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // red
    CHECK(surface.GetPixel(1, 0, rr, gg, bb, aa));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));  // green
    CHECK(surface.GetPixel(0, 1, rr, gg, bb, aa));
    CHECK_EQ(bb, static_cast<uint8_t>(0xFF));  // blue
}

RTSC_TEST(persistent_tiles_save_load_round_trip) {
    // Save the in-memory cache, then load it back into a fresh engine: the
    // pixels, dimensions and keys must survive byte-for-byte.
    OrderEngine first;
    std::vector<uint8_t> file = {'R', 'D', 'P', '8', 'b', 'm', 'p', '\0',
                                 0, 0, 0, 0};
    const uint8_t k1[4] = {0x01, 0x00, 0x00, 0x00};  // key1 = 1
    const uint8_t k2[4] = {0x02, 0x00, 0x00, 0x00};  // key2 = 2
    for (uint8_t b : k1) file.push_back(b);
    for (uint8_t b : k2) file.push_back(b);
    file.push_back(0x01); file.push_back(0x00);  // width 1
    file.push_back(0x01); file.push_back(0x00);  // height 1
    file.push_back(0xAA); file.push_back(0xBB);
    file.push_back(0xCC); file.push_back(0xFF);  // BGRX

    CHECK_EQ(first.LoadPersistentTiles(file.data(), file.size(), 0),
             static_cast<size_t>(1));

    const auto blob = first.SavePersistentTiles();
    CHECK(blob.size() >= static_cast<size_t>(12 + 12 + 4));
    CHECK_EQ(std::memcmp(blob.data(), "RDP8bmp", 7), 0);

    OrderEngine second;
    CHECK_EQ(second.LoadPersistentTiles(blob.data(), blob.size(), 0),
             static_cast<size_t>(1));
    std::vector<uint32_t> keys1, keys2;
    CHECK_EQ(second.CollectPersistentKeys(keys1, keys2),
             static_cast<size_t>(1));
    CHECK_EQ(keys1[0], static_cast<uint32_t>(1));
    CHECK_EQ(keys2[0], static_cast<uint32_t>(2));

    // Replay the tile through a MemBlt to confirm the pixel survived.
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09); push(0x0D); push(0xFF); push(0x01);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x01); push(0x00);
    push(0x01); push(0x00);
    push(0xCC);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngineResult r = second.Apply(update, surface);
    CHECK_EQ(r.applied, 1);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xCC));  // R was B on disk
    CHECK_EQ(gg, static_cast<uint8_t>(0xBB));
    CHECK_EQ(bb, static_cast<uint8_t>(0xAA));  // B was R on disk
}

RTSC_TEST(persistent_tiles_reject_bad_magic_and_truncation) {
    OrderEngine engine;
    // Wrong magic.
    const uint8_t bad[12] = {'X', 'X', 'X', 'X', 'X', 'X', 'X', 'X',
                             0, 0, 0, 0};
    CHECK_EQ(engine.LoadPersistentTiles(bad, sizeof(bad), 0),
             static_cast<size_t>(0));
    // Right magic but truncated payload.
    const uint8_t trunc[12] = {'R', 'D', 'P', '8', 'b', 'm', 'p', '\0',
                               0, 0, 0, 0};
    CHECK_EQ(engine.LoadPersistentTiles(trunc, sizeof(trunc), 0),
             static_cast<size_t>(0));
    // Out-of-range cell id.
    CHECK_EQ(engine.LoadPersistentTiles(trunc, sizeof(trunc), 9),
             static_cast<size_t>(0));
}

RTSC_TEST(order_engine_skips_cache_bitmap_rev3) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        // Secondary CACHE_BITMAP_COMPRESSED_REV3 (0x08): controlFlags 0x03,
        // orderLength = 6 header + 22 body - 13 = 15 = 0x0F, extraFlags 0x0031
        // (cacheId=1, bitsPerPixelId=6/32bpp, flags=0), orderType 8.
        push(0x03);
        push(0x0F);
        push(0x00);
        push(0x31);
        push(0x00);
        push(0x08);
        // cacheIndex=5, key1=1, key2=2, TS_BITMAP_DATA_EX (12 + 0 data).
        push(0x05); push(0x00);
        push(0x01); push(0x00); push(0x00); push(0x00);
        push(0x02); push(0x00); push(0x00); push(0x00);
        push(0x20); push(0x00); push(0x00); push(0x01);
        push(0x02); push(0x00); push(0x02); push(0x00);
        push(0x00); push(0x00); push(0x00); push(0x00);
        // DstBlt WHITENESS (0,0,2,2) — must still run.
        push(0x09);
        push(0x00);
        push(0x1F);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x02);
        push(0x00);
        push(0x02);
        push(0x00);
        push(0xFF);

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x00, 0x00, 0x00, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        // The Rev3 tile has zero data bytes, so it is not cached; it is skipped.
        CHECK_EQ(r.secondary_skipped, 1);
        CHECK_EQ(r.secondary_cached, 0);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.failed, 0);
        CHECK(!r.truncated);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // DstBlt still applied
    }

    // Cache Bitmap Rev3 with a real 2x2 tile: the order is decoded into the
    // cache and replayed by a following MemBlt.
    RTSC_TEST(order_engine_cache_bitmap_rev3_then_memblt_replays) {
        std::vector<uint8_t> orders;
        auto push = [&orders](uint8_t v) { orders.push_back(v); };
        const uint8_t tile[] = {
            0xFF, 0xFF, 0x00, 0x00,
            0x00, 0x00, 0xFF, 0xFF
        };
        // Secondary CACHE_BITMAP_COMPRESSED_REV3 (0x08): controlFlags 0x03,
        // orderLength = body_len - 13. Body = 2+4+4+12+8 = 30, so
        // orderLength = 6 + 30 - 13 = 23.
        push(0x03);
        push(0x17);
        push(0x00);
        push(0x20);  // extraFlags: cacheId 0, bppId 4 (16bpp)
        push(0x00);
        push(0x08);  // orderType Rev3
        push(0x00); push(0x00);  // cacheIndex 0
        push(0x00); push(0x00); push(0x00); push(0x00);  // key1
        push(0x00); push(0x00); push(0x00); push(0x00);  // key2
        push(0x10);  // bppId 16bpp (0x10)
        push(0x00);  // flags: uncompressed
        push(0x00);  // reserved
        push(0x00);  // codecID 0 (raw/RLE)
        push(0x02); push(0x00);  // width 2
        push(0x02); push(0x00);  // height 2
        push(0x08); push(0x00); push(0x00); push(0x00);  // dataLength 8
        for (uint8_t b : tile) push(b);

        // MemBlt replaying cache 0 index 0 at (0,0).
        push(0x09);
        push(0x0D);
        push(0xFF);
        push(0x01);
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x02); push(0x00);
        push(0x02); push(0x00);
        push(0xCC);
        push(0x00); push(0x00);
        push(0x00); push(0x00);
        push(0x00); push(0x00);

        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
        Surface surface(8, 8);
        surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
        OrderEngine engine;
        OrderEngineResult r = engine.Apply(update, surface);
        CHECK_EQ(r.secondary_cached, 1);
        CHECK_EQ(r.applied, 1);
        CHECK_EQ(r.failed, 0);
        uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
        CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0x00));  // tile pixel (bottom-up)
        CHECK(surface.GetPixel(0, 1, rr, gg, bb, aa));
        CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // bottom-left: white
    }

// A malformed Cache Bitmap - Revision 3 body must fail closed: the order is
// counted as failed and the rest of the PDU is not applied.
RTSC_TEST(order_engine_cache_bitmap_rev3_malformed_fails_closed) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // extraFlags bitsPerPixelId = 0x7 (undefined) -> InvalidField.
    push(0x03);
    push(0x0F);
    push(0x00);
    push(0x38);  // cacheId=0, bitsPerPixelId=7, flags=0
    push(0x00);
    push(0x08);
    push(0x05); push(0x00);
    push(0x01); push(0x00); push(0x00); push(0x00);
    push(0x02); push(0x00); push(0x00); push(0x00);
    push(0x20); push(0x00); push(0x00); push(0x01);
    push(0x02); push(0x00); push(0x02); push(0x00);
    push(0x00); push(0x00); push(0x00); push(0x00);
    // DstBlt WHITENESS (0,0,2,2) — must NOT be applied after the malformed
    // Cache Bitmap Rev3.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 1);
    CHECK_EQ(r.applied, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x00));  // DstBlt not applied
}

// An alternate secondary order (only TS_SECONDARY) has a 1-byte header with no
// length field ([MS-RDPEGDI] 2.2.2.2.1.3.1.1), so it cannot be skipped without
// decoding it. The engine fails closed: the order is counted as failed and the
// rest of the PDU (here a DstBlt) is not applied.
RTSC_TEST(order_engine_alternate_secondary_fails_closed) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Real ALTSEC SWITCH_SURFACE: header 0x02 (class=TS_SECONDARY, orderType=
    // TS_ALTSEC_SWITCH_SURFACE 0x00) + bitmapId 0x0000 (2 bytes).
    push(0x02);
    push(0x00);
    push(0x00);
    // DstBlt WHITENESS (0,0,2,2) — must NOT be applied after the fail-closed
    // alternate secondary.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x7F, 0x7F, 0x7F, 0x7F);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 1);
    CHECK_EQ(r.secondary_skipped, 0);
    CHECK_EQ(r.applied, 0);
    CHECK(!r.truncated);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x7F));  // unchanged: DstBlt dropped
}

// MemBlt field state is per-order persistent ([MS-RDPEGDI] 2.2.2.2.1.1.1):
// an absent field reuses the last value sent for that order, so a second
// MemBlt that only carries cacheId/nLeftRect/cacheIndex must still blit at the
// previous width/height/top. Without this the destination rectangle collapses to
// zero and the tile is never drawn.
RTSC_TEST(order_engine_memblt_absent_fields_reuse_previous_values) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Cache Bitmap - Revision 2 uncompressed, cache 0 index 0, 2x2, 16bpp,
    // all-white tile (bottom-up rows).
    const uint8_t tile[] = {
        0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF
    };
    push(0x03);
    push(0x05);
    push(0x00);
    push(0x20);  // extraFlags: cacheId 0, bppId 4 (16bpp)
    push(0x00);
    push(0x04);  // orderType UNCOMPRESSED_REV2
    push(0x02);  // bitmapWidth
    push(0x02);  // bitmapHeight
    push(0x08);  // bitmapLength
    push(0x00);  // cacheIndex
    for (uint8_t b : tile) push(b);

    // First MemBlt: all fields present -> (0,0,2,2), cache 0 index 0.
    push(0x09);
    push(0x0D);
    push(0xFF);
    push(0x01);  // fieldFlags: fields 0..8 present
    push(0x00); push(0x00);  // cacheId 0
    push(0x00); push(0x00);  // nLeftRect 0
    push(0x00); push(0x00);  // nTopRect 0
    push(0x02); push(0x00);  // nWidth 2
    push(0x02); push(0x00);  // nHeight 2
    push(0xCC);              // bRop SRCCOPY
    push(0x00); push(0x00);  // nXSrc 0
    push(0x00); push(0x00);  // nYSrc 0
    push(0x00); push(0x00);  // cacheIndex 0

    // Second MemBlt: only cacheId, nLeftRect and cacheIndex are sent. The
    // server relies on the client keeping top=0, width=2, height=2.
    // fieldFlags bit0 (cacheId) | bit1 (nLeftRect) | bit8 (cacheIndex) = 0x01,
    // 0x01 -> 0x01 | 0x01<<0 ... = low byte 0x03, high byte 0x01.
    push(0x01);  // STANDARD only; orderType stays MemBlt
    push(0x03);
    push(0x01);
    push(0x00); push(0x00);  // cacheId 0
    push(0x02); push(0x00);  // nLeftRect 2
    push(0x00); push(0x00);  // cacheIndex 0

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0003, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.secondary_cached, 1);
    CHECK_EQ(r.applied, 2);       // both MemBlts applied
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    // First blit at (0,0): white.
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    // Second blit at (2,0): white -- proves the reused width/height/top.
    CHECK(surface.GetPixel(2, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    CHECK(surface.GetPixel(3, 1, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    // (4,0) is outside both 2x2 rectangles and keeps the grey fill.
    CHECK(surface.GetPixel(4, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x7F));
}

// MemBlt cacheId and cacheIndex are per-order persistent fields too. The real
// server sends a full MemBlt once, then a run of MemBlts carrying only a
// nLeftRect delta; those must replay from the SAME cache cell/index. Without
// this the cacheId defaults to 0 and every subsequent tile is "unsupported".
RTSC_TEST(order_engine_memblt_absent_cacheid_reuses_previous) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    const uint8_t tile[] = {
        0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF
    };
    // Populate cache 2 (the third advertised cell), matching the real server.
    push(0x03);
    push(0x05);
    push(0x00);
    push(0x22);  // extraFlags: cacheId 2 | bppId 4 << 3 (16bpp)
    push(0x00);
    push(0x04);
    push(0x02);
    push(0x02);
    push(0x08);
    push(0x00);
    for (uint8_t b : tile) push(b);

    // First MemBlt: cacheId 2 explicitly, index 0, at (0,0).
    push(0x09);
    push(0x0D);
    push(0xFF);
    push(0x01);
    push(0x02); push(0x00);  // cacheId 2
    push(0x00); push(0x00);  // nLeftRect 0
    push(0x00); push(0x00);  // nTopRect 0
    push(0x02); push(0x00);  // nWidth 2
    push(0x02); push(0x00);  // nHeight 2
    push(0xCC);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x00); push(0x00);  // cacheIndex 0

    // Second MemBlt: STANDARD|DELTA_COORDINATES|ZERO_FIELD_BYTE_BIT0 (0x51),
    // fieldFlags low byte 0x02 (only nLeftRect), high byte omitted as zero.
    // cacheId / cacheIndex / bRop / width / height are all absent and must be
    // reused from the first MemBlt.
    push(0x51);
    push(0x02);
    push(0x02);              // nLeftRect delta +2

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0003, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.secondary_cached, 1);
    CHECK_EQ(r.applied, 2);
    CHECK_EQ(r.unsupported, 0);   // proves the cacheId was reused, not reset
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    CHECK(surface.GetPixel(2, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    CHECK(surface.GetPixel(3, 1, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
}

// TS_DELTA_COORDINATES makes a present coordinate a signed delta from the last
// value sent for that order ([MS-RDPEGDI] 2.2.2.2.1.1.1 / COORD_FIELD). The first
// MemBlt sets (4,0,2,2); the second sends only left=+4 as a 1-byte delta, so it
// must land at x=8 with width/height/top unchanged.
RTSC_TEST(order_engine_memblt_delta_coordinates_accumulate) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    const uint8_t tile[] = {
        0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF
    };
    push(0x03);
    // actual = orderLength + 13; the whole secondary order is 18 bytes
    // (6-byte header + 4 body fields + 8 tile), so orderLength = 5.
    push(0x05);
    push(0x00);
    push(0x20);  // extraFlags: cacheId 0 | bppId 4 << 3 (16bpp)
    push(0x00);
    push(0x04);
    push(0x02);
    push(0x02);
    push(0x08);
    push(0x00);
    for (uint8_t b : tile) push(b);

    // First MemBlt: full fields, absolute coords.
    push(0x09);
    push(0x0D);
    push(0xFF);
    push(0x01);
    push(0x00); push(0x00);  // cacheId
    push(0x04); push(0x00);  // nLeftRect 4
    push(0x00); push(0x00);  // nTopRect 0
    push(0x02); push(0x00);  // nWidth 2
    push(0x02); push(0x00);  // nHeight 2
    push(0xCC);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x00); push(0x00);

    // Second MemBlt: controlFlags STANDARD|TYPE_CHANGE|DELTA_COORDINATES (0x19),
    // orderType 0x0D, only nLeftRect present as a -4 delta, plus cacheId and
    // cacheIndex. bRop is absent and must reuse the MemBlt's own last value.
    push(0x19);
    push(0x0D);
    push(0x03);
    push(0x01);
    push(0x00); push(0x00);  // cacheId 0
    push(static_cast<uint8_t>(0xFC));  // nLeftRect delta -4
    push(0x00); push(0x00);  // cacheIndex 0

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0003, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(16, 4);
    surface.Fill(0x7F, 0x7F, 0x7F, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 2);
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    // First blit at x=4.
    CHECK(surface.GetPixel(4, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    // Second MemBlt at x=0 (4 + (-4) delta), not at x=4 again.
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    CHECK(surface.GetPixel(1, 1, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    // x=6 is between the two rects and keeps the grey fill.
    CHECK(surface.GetPixel(6, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x7F));
}

// A secondary order whose adjusted length runs past the end of orderData is a
// truncation, not a silent skip.
RTSC_TEST(order_engine_secondary_truncated) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // orderLength 93 -> actual 106, but only 2 body bytes follow.
    push(0x03);
    push(0x5D);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x01);
    push(0x01);
    push(0x02);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK(r.truncated);
    CHECK_EQ(r.secondary_skipped, 0);
}

// A CACHE_BRUSH secondary order populates the brush cache; the following PatBlt
// with TS_CACHED_BRUSH then draws with the cached 8x8 pattern.
RTSC_TEST(order_engine_caches_brush_then_patblt_uses_it) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Secondary CACHE_BRUSH (0x07): controlFlags 0x03, orderLength 7 (actual 20),
    // extraFlags 0, orderType 7. Body: cacheEntry 0, BMF_1BPP, 8x8, Style 0x81,
    // iBytes 8, brushData = FF 00*7 (bottom row first per spec).
    push(0x03);
    push(0x07);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x07);
    push(0x00);
    push(0x01);
    push(0x08);
    push(0x08);
    push(0x81);
    push(0x08);
    push(0xFF);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    // PatBlt (0,0,8,8), PATCOPY, back=(11,22,33), fore=(AA,BB,CC),
    // BrushStyle 0x81 = TS_CACHED_BRUSH|BMF_1BPP, BrushHatch 0 (cache index).
    push(0x09);
    push(0x01);
    push(0xFF);
    push(0x07);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x08);
    push(0x00);
    push(0x08);
    push(0x00);
    push(0xF0);
    push(0x11);
    push(0x22);
    push(0x33);
    push(0xAA);
    push(0xBB);
    push(0xCC);
    push(0x00);
    push(0x00);
    push(0x81);
    push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(16, 16);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.secondary_cached, 1);
    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.unsupported, 0);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    auto px = [&](int x, int y, uint8_t er, uint8_t eg, uint8_t eb) {
        CHECK(surface.GetPixel(x, y, rr, gg, bb, aa));
        CHECK_EQ(rr, er);
        CHECK_EQ(gg, eg);
        CHECK_EQ(bb, eb);
    };
    // brushData[0] is the BOTTOM row (spec: rows are reversed), so the top row
    // (y=0) is all-fore and the bottom row (y=7) is all-back.
    px(0, 0, 0xAA, 0xBB, 0xCC);
    px(7, 0, 0xAA, 0xBB, 0xCC);
    px(0, 7, 0x11, 0x22, 0x33);
    px(7, 7, 0x11, 0x22, 0x33);
    px(3, 3, 0xAA, 0xBB, 0xCC);
}

// A TS_CACHED_BRUSH PatBlt whose cache index was never populated is unsupported
// (never silently drawn), and the loop continues.
RTSC_TEST(order_engine_cached_brush_miss_unsupported) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // PatBlt (0,0,2,2), PATCOPY, BrushStyle 0x81, BrushHatch 5 (not cached).
    push(0x09);
    push(0x01);
    push(0xFF);
    push(0x07);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xF0);
    push(0x11);
    push(0x22);
    push(0x33);
    push(0xAA);
    push(0xBB);
    push(0xCC);
    push(0x00);
    push(0x00);
    push(0x81);
    push(0x05);
    // DstBlt WHITENESS (0,0,2,2) — must still run.
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.unsupported, 1);

    CHECK_EQ(r.applied, 1);
    CHECK_EQ(r.failed, 0);
    CHECK(!r.truncated);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));  // DstBlt still applied
}

// Two cached brushes must be selected by BrushHatch (the cache index), not by
// entry 0.
RTSC_TEST(order_engine_cached_brush_uses_selected_index) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    auto cache_brush = [&push](uint8_t entry, uint8_t first_row,
                               uint8_t last_row) {
        // Secondary CACHE_BRUSH: actual = 6 + 14 = 20 -> orderLength 7.
        push(0x03);
        push(0x07);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x07);
        push(entry);
        push(0x01);  // BMF_1BPP
        push(0x08);
        push(0x08);
        push(0x81);
        push(0x08);
        push(first_row);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x00);
        push(0x00);
        push(last_row);
    };
    auto patblt = [&push](uint16_t left, uint8_t hatch) {
        push(0x09);
        push(0x01);
        push(0xFF);
        push(0x07);
        push(static_cast<uint8_t>(left));
        push(static_cast<uint8_t>(left >> 8));
        push(0x00);
        push(0x00);
        push(0x08);
        push(0x00);
        push(0x08);
        push(0x00);
        push(0xF0);
        push(0x11);
        push(0x22);
        push(0x33);
        push(0xAA);
        push(0xBB);
        push(0xCC);
        push(0x00);
        push(0x00);
        push(0x81);
        push(hatch);
    };
    // Index 0: brushData[0]=FF is the bottom row -> top row fore, bottom back.
    cache_brush(0, 0xFF, 0x00);
    // Index 1: brushData[7]=FF is the top row -> top row back, bottom fore.
    cache_brush(1, 0x00, 0xFF);
    patblt(0, 1);  // hatch 1 -> index 1
    patblt(8, 0);  // hatch 0 -> index 0

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0004, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(16, 16);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.secondary_cached, 2);
    CHECK_EQ(r.applied, 2);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    auto px = [&](int x, int y, uint8_t er, uint8_t eg, uint8_t eb) {
        CHECK(surface.GetPixel(x, y, rr, gg, bb, aa));
        CHECK_EQ(rr, er);
        CHECK_EQ(gg, eg);
        CHECK_EQ(bb, eb);
    };
    // hatch 1 (index 1): top row back, bottom row fore.
    px(0, 0, 0x11, 0x22, 0x33);
    px(0, 7, 0xAA, 0xBB, 0xCC);
    // hatch 0 (index 0): top row fore, bottom row back.
    px(8, 0, 0xAA, 0xBB, 0xCC);
    px(8, 7, 0x11, 0x22, 0x33);
}

RTSC_TEST(graphics_dispatch_orders_update) {
    // A fast-path output PDU carrying one orders update.
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);
    push(0x00);
    push(0x1F);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0x02);
    push(0x00);
    push(0xFF);
    const auto payload = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);

    rtsc::proto::FastPathUpdate update;
    update.code = FastPathUpdateCode::kOrders;
    // [MS-RDPEGDI] 2.2.2.2: a Fast-Path Orders Update body is numberOrders(2) +
    // orderData with no pad words and no updateType. MakeUpdate always inserts
    // the slow-path padB, so build the fast-path body explicitly.
    update.data.clear();
    update.data.push_back(0x01);  // numberOrders low byte
    update.data.push_back(0x00);  // numberOrders high byte
    update.data.insert(update.data.end(), orders.begin(), orders.end());
    rtsc::proto::FastPathOutputPdu pdu;
    pdu.flags = 0;
    pdu.updates.push_back(update);

    rtsc::client::GraphicsPipeline pipeline(8, 8);
    const int drawn = pipeline.ApplyFastPathOutput(pdu);
    CHECK_EQ(drawn, 1);  // one applied order counts toward the return value
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(pipeline.surface().GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(order_engine_accepts_zero_field_flags) {
    std::vector<uint8_t> orders;
    orders.push_back(0x09);
    orders.push_back(0x00);
    orders.push_back(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(4, 4);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 0);
    CHECK_EQ(r.applied, 1);
}

RTSC_TEST(order_engine_scrblt_clips_out_of_surface_source) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);
    push(0x02);
    push(0x7F);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x0A); push(0x00);
    push(0x0A); push(0x00);
    push(0xCC); push(0x00);
    push(0x0A); push(0x00);
    push(0x0A); push(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(4, 4);
    surface.Fill(0xFF, 0xFF, 0xFF, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 0);
    CHECK_EQ(r.applied, 1);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK_EQ(bb, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(order_engine_patblt_clips_out_of_surface) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // PatBlt: BS_SOLID, rect (0,0,32767,32767), PATCOPY, colors.
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0xFF); push(0x7F);
    push(0xFF); push(0x7F);
    push(0xF0); push(0x00);
    push(0x11); push(0x22); push(0x33);
    push(0xAA); push(0xBB); push(0xCC);
    push(0x00); push(0x00); push(0x00); push(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(4, 4);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(3, 3, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x33));
    CHECK_EQ(gg, static_cast<uint8_t>(0xAA));
    CHECK_EQ(bb, static_cast<uint8_t>(0xBB));
}

RTSC_TEST(order_engine_hatched_patblt_clips_out_of_surface) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // PatBlt: BS_HATCHED (0x02), hatch 0x00, rect (0,0,32767,32767), PATCOPY.
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0xFF); push(0x7F);
    push(0xFF); push(0x7F);
    push(0xF0); push(0x02);
    push(0x11); push(0x22); push(0x33);
    push(0xAA); push(0xBB); push(0xCC);
    push(0x00); push(0x00); push(0x00); push(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(4, 4);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(3, 3, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x33));
    CHECK_EQ(gg, static_cast<uint8_t>(0xAA));
    CHECK_EQ(bb, static_cast<uint8_t>(0xBB));
}

RTSC_TEST(order_engine_hatched_patblt_huge_rect_does_not_hang) {
    // A 32767x32767 hatched PatBlt must be clipped before the pixel loop:
    // without clipping it would iterate ~1e9 times. The order is accepted and
    // only the surface area is touched.
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0xFF); push(0x7F);
    push(0xFF); push(0x7F);
    push(0xF0); push(0x02);
    push(0x11); push(0x22); push(0x33);
    push(0xAA); push(0xBB); push(0xCC);
    push(0x00); push(0x00); push(0x00); push(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(4, 4);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x33));
    CHECK_EQ(gg, static_cast<uint8_t>(0xAA));
    CHECK_EQ(bb, static_cast<uint8_t>(0xBB));
}

RTSC_TEST(order_engine_hatched_patblt_negative_rect_is_noop) {
    // n_left/n_top may be negative ([MS-RDPEGDI] 2.2.2.2.1.1.1.1). A rect
    // entirely left/above the surface must not draw.
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0x00); push(0x80);
    push(0x00); push(0x80);
    push(0x10); push(0x00);
    push(0x10); push(0x00);
    push(0xF0); push(0x02);
    push(0x11); push(0x22); push(0x33);
    push(0xAA); push(0xBB); push(0xCC);
    push(0x00); push(0x00); push(0x00); push(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(4, 4);
    surface.Fill(0xFF, 0xFF, 0xFF, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0xFF));
    CHECK_EQ(gg, static_cast<uint8_t>(0xFF));
    CHECK_EQ(bb, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(order_engine_hatched_patblt_negative_left_clipped) {
    // n_left=-3, width=5: only x=0..1 are on the surface. Without clipping
    // the loop starts at -3 (Mod8 of a negative is handled, but the loop
    // still walks 5 columns; more importantly the huge/negative combos must
    // stay bounded). This pins the clipped left edge.
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0xFD); push(0xFF);
    push(0x00); push(0x00);
    push(0x05); push(0x00);
    push(0x05); push(0x00);
    push(0xF0); push(0x02);
    push(0x11); push(0x22); push(0x33);
    push(0xAA); push(0xBB); push(0xCC);
    push(0x00); push(0x00); push(0x00); push(0x00);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(4, 4);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.failed, 0);
    uint8_t rr = 0, gg = 0, bb = 0, aa = 0;
    CHECK(surface.GetPixel(0, 0, rr, gg, bb, aa));
    CHECK_EQ(rr, static_cast<uint8_t>(0x33));
    CHECK_EQ(gg, static_cast<uint8_t>(0xAA));
    CHECK_EQ(bb, static_cast<uint8_t>(0xBB));
}
// A reconnect reuses the same OrderEngine instance (GraphicsPipeline keeps one
// across sessions, graphics.h). The persistent parser state is session-scoped:
// [MS-RDPEGDI] 2.2.2.2.1.1.2 keeps orderType in TS_ORDER_HEADER only so that a
// following order MAY omit TS_TYPE_CHANGE *within* one session. A new session
// starts from the initial orderType (0x01 = PatBlt); carrying the previous
// session's value makes the new session's first type-less order parse as the
// wrong order type and fail.
// ---- Dirty-rectangle tracking -------------------------------------------------
//
// The primary drawing orders are rectangle-addressed: every order names its own
// destination rectangle (nLeftRect/nTopRect/nWidth/nHeight). The engine must hand
// that rectangle back so the graphics pipeline marks ONLY the changed pixels
// dirty instead of repainting the whole surface. Orders that drew nothing
// (kNoOp / kUnsupported) and orders whose extent cannot be bounded conservatively
// contribute no rectangle.

namespace {

void ExpectDirty(const OrderEngineResult& r, bool has_dirty, int left, int top,
                 int right, int bottom) {
    CHECK(static_cast<int>(r.has_dirty) == (has_dirty ? 1 : 0));
    if (!has_dirty) return;
    CHECK_EQ(r.dirty.left, left);
    CHECK_EQ(r.dirty.top, top);
    CHECK_EQ(r.dirty.right, right);
    CHECK_EQ(r.dirty.bottom, bottom);
}

// OpaqueRect(10,20,30,40): a fully in-surface order contributes exactly its own
// rectangle.
RTSC_TEST(order_engine_opaque_rect_reports_its_rectangle) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // control STANDARD|TYPE_CHANGE, orderType OpaqueRect 0x0A, fields 0..6 present
    // (bits 0..6 -> 0x7F, one flag byte).
    push(0x09);
    push(0x0A);
    push(0x7F);
    push(0x0A); push(0x00);  // nLeftRect 10
    push(0x14); push(0x00);  // nTopRect 20
    push(0x1E); push(0x00);  // nWidth 30
    push(0x28); push(0x00);  // nHeight 40
    push(0x11); push(0x22); push(0x33);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(64, 64);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 1);
    ExpectDirty(r, true, 10, 20, 40, 60);
}

// A rectangle that starts off-surface must be clipped to the pixels that
// actually landed; reporting the unclipped rectangle would repaint area outside
// the surface.
RTSC_TEST(order_engine_dirty_clips_a_negative_origin) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);
    push(0x0A);
    push(0x7F);
    push(0xFB); push(0xFF);  // nLeftRect -5
    push(0x14); push(0x00);  // nTopRect 20
    push(0x88); push(0x13);  // nWidth 5000
    push(0x28); push(0x00);  // nHeight 40
    push(0x00); push(0x00); push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(64, 48);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 1);
    ExpectDirty(r, true, 0, 20, 64, 48);
}

// Several applied orders union into ONE bounding rectangle, not per-order
// rectangles and not the whole surface.
RTSC_TEST(order_engine_dirty_unions_multiple_orders) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    auto opaque = [&push](int left, int top, int w, int h, uint8_t rgb) {
        push(0x09); push(0x0A); push(0x7F);
        push(static_cast<uint8_t>(left & 0xFF));
        push(static_cast<uint8_t>(left >> 8));
        push(static_cast<uint8_t>(top & 0xFF));
        push(static_cast<uint8_t>(top >> 8));
        push(static_cast<uint8_t>(w & 0xFF));
        push(static_cast<uint8_t>(w >> 8));
        push(static_cast<uint8_t>(h & 0xFF));
        push(static_cast<uint8_t>(h >> 8));
        push(rgb); push(rgb); push(rgb);
    };
    opaque(4, 4, 4, 4, 0x11);
    opaque(30, 20, 4, 4, 0x22);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0002, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(64, 48);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 2);
    ExpectDirty(r, true, 4, 4, 34, 24);
}

// An order whose rectangle lies entirely off-surface draws nothing, so it must
// not contribute a rectangle at all.
RTSC_TEST(order_engine_fully_off_surface_order_contributes_no_dirty) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);
    push(0x0A);
    push(0x7F);
    push(0xC8); push(0x00);  // nLeftRect 200
    push(0xC8); push(0x00);  // nTopRect 200
    push(0x04); push(0x00);
    push(0x04); push(0x00);
    push(0x00); push(0x00); push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(64, 48);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 1);
    ExpectDirty(r, false, 0, 0, 0, 0);
}

// BS_NULL PatBlt (kNoOp) draws nothing: no rectangle.
RTSC_TEST(order_engine_noop_order_contributes_no_dirty) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09); push(0x01); push(0xFF); push(0x07);
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0xF0);
    push(0x11); push(0x22); push(0x33);
    push(0xAA); push(0xBB); push(0xCC);
    push(0x00); push(0x00);
    push(0x01);  // BS_NULL
    push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.noop, 1);
    ExpectDirty(r, false, 0, 0, 0, 0);
}

// A MemBlt with no cached entry is kUnsupported: no rectangle.
RTSC_TEST(order_engine_unsupported_order_contributes_no_dirty) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);
    push(0x0D);
    push(0x3F);
    push(0x00);
    push(0x01); push(0x00);  // cacheId
    push(0x00); push(0x00);
    push(0x00); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0xCC);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.unsupported, 1);
    ExpectDirty(r, false, 0, 0, 0, 0);
}

// An unknown orderType stops the loop with an unknowable extent: the caller must
// fall back to a full-surface repaint, so has_dirty is false.
RTSC_TEST(order_engine_unknown_order_type_has_no_dirty_rectangle) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);
    push(0x1B);  // Index order: known to the parser, unimplemented by the engine
    push(0x7F);
    push(0x0F);
    push(0x00);

    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK(r.unknown_order_type);
    ExpectDirty(r, false, 0, 0, 0, 0);
}

// DstBlt is rectangle-addressed too, and a zero-size order is a no-op.
RTSC_TEST(order_engine_dstblt_reports_its_rectangle_and_noop_when_zero) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09); push(0x00); push(0x1F);
    push(0x03); push(0x00);
    push(0x05); push(0x00);
    push(0x02); push(0x00);
    push(0x02); push(0x00);
    push(0xFF);
    const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
    OrdersUpdate update;
    CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) == Status::Ok);
    Surface surface(8, 8);
    OrderEngine engine;
    OrderEngineResult r = engine.Apply(update, surface);
    CHECK_EQ(r.applied, 1);
    ExpectDirty(r, true, 3, 5, 5, 7);
}

}  // namespace

RTSC_TEST(order_engine_reset_restores_the_initial_order_type) {
    // Order 1: an ScrBlt (0x02) with TS_TYPE_CHANGE. It leaves the parser
    // state at orderType = ScrBlt, which is not the initial value.
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    push(0x09);              // STANDARD | TYPE_CHANGE
    push(0x02);              // ScrBlt
    push(0x7F);              // fieldFlags
    push(0x00); push(0x00);  // nLeftRect
    push(0x00); push(0x00);  // nTopRect
    push(0x04); push(0x00);  // nWidth
    push(0x04); push(0x00);  // nHeight
    push(0xCC);              // bRop = SRCCOPY
    push(0x00); push(0x00);  // nXSrc
    push(0x00); push(0x00);  // nYSrc
    {
        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) ==
              Status::Ok);
        Surface surface(8, 8);
        OrderEngine engine;
        CHECK_EQ(engine.Apply(update, surface).applied, 1);
        CHECK_EQ(engine.state().order_type,
                 static_cast<uint8_t>(rtsc::proto::TS_ENC_SCRBLT_ORDER));
        engine.Reset();
        // Reset() must restore the initial orderType, exactly the value a
        // freshly constructed engine holds.
        CHECK_EQ(engine.state().order_type,
                 static_cast<uint8_t>(rtsc::proto::TS_ENC_PATBLT_ORDER));
        CHECK_EQ(engine.state().order_type, OrderEngine().state().order_type);
    }
}

// The brush cache is session-scoped too: a CACHE_BRUSH secondary order in the
// previous session must not make a TS_CACHED_BRUSH PatBlt in the new session
// resolve to a brush the new server never sent. After Reset() the cache lookup
// must miss, so the PatBlt draws nothing (kNoOp) instead of the stale pattern.
RTSC_TEST(order_engine_reset_drops_cached_brushes) {
    std::vector<uint8_t> orders;
    auto push = [&orders](uint8_t v) { orders.push_back(v); };
    // Secondary CACHE_BRUSH (0x07) into cacheEntry 0 (same layout as
    // order_engine_caches_brush_then_patblt_uses_it).
    push(0x03);
    push(0x07);
    push(0x00); push(0x00); push(0x00); push(0x07);
    push(0x00);   // cacheEntry 0
    push(0x01);   // BMF_1BPP
    push(0x08);   // width 8
    push(0x08);   // height 8
    push(0x81);   // style
    push(0x08);   // iBytes
    push(0xFF);
    push(0x00); push(0x00); push(0x00); push(0x00);
    push(0x00); push(0x00); push(0x00);

    Surface surface(16, 16);
    surface.Fill(0x00, 0x00, 0x00, 0xFF);
    OrderEngine engine;
    {
        const auto buf = MakeUpdate(0x0000, 0x0000, 0x0001, 0x0000, orders);
        OrdersUpdate update;
        CHECK(ParseOrdersUpdate(buf.data() + 18, buf.size() - 18, update) ==
              Status::Ok);
        CHECK_EQ(engine.Apply(update, surface).secondary_cached, 1);
    }
    // The brush is present before the reset...
    {
        uint8_t format = 0;
        uint8_t length = 0;
        CHECK(engine.Lookup(0, format, length) != nullptr);
    }
    engine.Reset();
    // ...and gone after it: a new session must fetch the brush again.
    {
        uint8_t format = 0;
        uint8_t length = 0;
        CHECK(engine.Lookup(0, format, length) == nullptr);
    }
}
