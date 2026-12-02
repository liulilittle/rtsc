// batch942 audit B, probe 7: multimon origin is not subtracted when the
// pointer-move dirty rectangles are marked, so the repainted rectangle is
// offset from where the cursor is actually painted (and from where the
// previous cursor was erased).
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/proto/output.h"

using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdate;
using rtsc::proto::FastPathUpdateCode;
using rtsc::proto::MonitorDef;
using rtsc::ui::Surface;

namespace {

void PtrDefault(GraphicsPipeline& g) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPtrDefault;
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    g.ApplyFastPathOutput(p);
}

void PtrMove(GraphicsPipeline& g, int x, int y) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPtrPosition;
    u.data = {static_cast<uint8_t>(x & 0xFF), static_cast<uint8_t>(x >> 8),
              static_cast<uint8_t>(y & 0xFF), static_cast<uint8_t>(y >> 8)};
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    g.ApplyFastPathOutput(p);
}

}  // namespace

int main() {
    // Two 800x600 monitors side by side, the left one at x = -800. The union
    // origin is therefore (-800, 0) and the primary surface is 1600x600.
    std::vector<MonitorDef> layout;
    layout.push_back(MonitorDef{-800, 0, 799, 599});
    layout.push_back(MonitorDef{0, 0, 799, 599});
    GraphicsPipeline g(1600, 600);
    g.set_monitor_layout(layout);
    std::printf("origin=(%d,%d) virtual=%dx%d\n", g.origin_x(), g.origin_y(),
                g.virtual_width(), g.virtual_height());

    PtrDefault(g);
    // Pointer at desktop (300,300): the left monitor's local x = 1100.
    PtrMove(g, 300, 300);
    g.clear_dirty();
    PtrMove(g, 301, 300);
    const Rect d = g.dirty_region();
    // DrawCursor paints at ((pointer_x - origin_x) mapped). The dirty rects are
    // built from pointer_x directly, so they sit origin_x pixels to the right
    // of the pixels the cursor actually occupies.
    std::printf(
        "pointer move 300->301: dirty=(%d,%d,%d,%d); cursor paints at x~=%d "
        "(desktop->surface)\n",
        d.left, d.top, d.right, d.bottom, 301 - g.origin_x());
    // Correct: the dirty rectangle is in SURFACE space, i.e. near 1101 here.
    // Wrong: it is marked from the raw desktop coordinate (near 300), so a
    // partial repaint would leave the painted cursor outside the repainted
    // area (offset by origin_x = -800).
    const bool in_surface_space = d.left >= 1000;
    std::printf("ASSERT multimon_cursor_dirty_is_in_surface_space: %s "
                "(dirty.left=%d, expected ~1100)\n",
                in_surface_space ? "PASS" : "FAIL", d.left);
    return 0;
}
