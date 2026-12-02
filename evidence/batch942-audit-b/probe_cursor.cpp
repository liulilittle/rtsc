// batch942 audit B, probe 4: cursor hot-spot is not subtracted when the
// pointer-move dirty rectangles are computed, so the stale-cursor repaint
// misses the pixels the cursor actually painted.
#include <cstdio>

#include "rtsc/client/graphics.h"
#include "rtsc/proto/output.h"

using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdate;
using rtsc::proto::FastPathUpdateCode;
using rtsc::ui::Surface;

namespace {

// A 4x4 16bpp colour pointer with the given hotspot, XOR = solid green.
void SendPointer(GraphicsPipeline& g, int hot_x, int hot_y) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPointer;
    std::vector<uint8_t> d;
    auto u16 = [&d](uint16_t v) {
        d.push_back(static_cast<uint8_t>(v));
        d.push_back(static_cast<uint8_t>(v >> 8));
    };
    u16(16);  // xorBpp
    u16(0);   // cacheIndex
    u16(static_cast<uint16_t>(hot_x));
    u16(static_cast<uint16_t>(hot_y));
    u16(4);  // width
    u16(4);  // height
    u16(2);  // lengthAndMask (1 row, aligned to 2)
    u16(2);  // lengthXorMask  (4 px * 2 bytes = 8? no: stride is align2((16*4+7)/8)=8)
    // The decoder requires xor_length == xor_stride * height:
    //   align2((16*4 + 7)/8) = align2(8) = 8, * 4 rows = 32.
    d.clear();
    u16(16);
    u16(0);
    u16(static_cast<uint16_t>(hot_x));
    u16(static_cast<uint16_t>(hot_y));
    u16(4);
    u16(4);
    u16(8);   // and mask: 4 rows * align2((7+4)/8) = 4 * 2 = 8
    u16(32);  // xor mask: 8 bytes/row * 4 rows
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            d.push_back(0xE0);  // RGB565 pure green, low byte
            d.push_back(0x07);
        }
    }
    for (int i = 0; i < 8; ++i) d.push_back(0x00);  // AND: opaque
    u.data = d;
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    g.ApplyFastPathOutput(p);
}

void MovePointer(GraphicsPipeline& g, int x, int y) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPtrPosition;
    u.data = {static_cast<uint8_t>(x & 0xFF), static_cast<uint8_t>(x >> 8),
              static_cast<uint8_t>(y & 0xFF), static_cast<uint8_t>(y >> 8)};
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    g.ApplyFastPathOutput(p);
}

bool IsGreen(const Surface& s, int x, int y) {
    uint8_t r = 0, g = 0, b = 0, a = 0;
    if (!s.GetPixel(x, y, r, g, b, a)) return false;
    return r == 0 && g != 0 && b == 0;
}

}  // namespace

int main() {
    // 64x64 desktop so a cursor move does not hit a surface edge.
    GraphicsPipeline g(64, 64);
    g.surface().Fill(0, 0, 0, 0xFF);
    g.set_fit(false);
    g.set_zoom(1.0);
    SendPointer(g, /*hot_x=*/2, /*hot_y=*/2);
    MovePointer(g, 20, 20);
    // A pointer SHAPE update is coarse (mark_all_dirty); clear it so the next
    // measurement sees only the one-pixel move's dirty rectangle.
    g.clear_dirty();

    Surface dst(64, 64);
    dst.Fill(0, 0, 0, 0xFF);
    g.RenderTo(dst, Rect{0, 0, 64, 64}, nullptr);
    g.clear_dirty();

    // Move one pixel. The code marks dirty at (20,20) and (21,20) with the
    // pointer SIZE, not offset by the hotspot, but DrawCursor paints at
    // (x-hot_x, y-hot_y) = (18,18) and (19,18).
    MovePointer(g, 21, 20);
    const Rect d = g.dirty_region();
    std::printf("dirty=(%d,%d,%d,%d); cursor paints at x=%d..%d,y=%d..%d\n",
                d.left, d.top, d.right, d.bottom, 21 - 2, 21 - 2 + 3, 20 - 2,
                20 - 2 + 3);
    g.RenderTo(dst, d, nullptr);

    // Pixels the cursor painted but the dirty rect did not cover are stale if
    // they still show the PREVIOUS cursor there and are not the new cursor.
    // Old cursor occupied (18..21, 18..21). New cursor occupies (19..22, 18..21).
    // Untouched columns 18 is outside dirty (dirty starts at 20), so if it still
    // looks like a cursor, it is a ghost.
    int ghost = 0;
    for (int y = 18; y <= 21; ++y) {
        for (int x = 18; x <= 18; ++x) {
            if (IsGreen(dst, x, y)) ++ghost;
        }
    }
    std::printf("ghost cursor pixels left at x=18,y=18..21: %d of 4\n", ghost);
    std::printf("ASSERT hotspot_offset_no_ghost: %s\n",
                ghost == 0 ? "PASS" : "FAIL");

    // Also check that the *drawn* area outside the dirty rectangle is nonzero,
    // i.e. the contract "present exactly what was repainted" does not hold.
    int painted_outside = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            if (x >= d.left && x < d.right && y >= d.top && y < d.bottom) {
                continue;
            }
            if (IsGreen(dst, x, y) &&
                !(x >= 19 && x <= 22 && y >= 18 && y <= 21)) {
                ++painted_outside;
            }
        }
    }
    std::printf("cursor pixels outside dirty that are not the new cursor: %d\n",
                painted_outside);
    std::printf("ASSERT cursor_inside_dirty: %s\n",
                painted_outside == 0 ? "PASS" : "FAIL");
    return 0;
}
