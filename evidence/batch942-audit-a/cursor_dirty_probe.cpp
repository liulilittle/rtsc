// Batch 942 audit A probe 7 (cross-scope note for the performance audit).
// Product sources are not modified. Links the real build\ui-main libraries.
//
// graphics.cpp:366-379 marks BOTH the old and the new cursor rectangle dirty,
// then sets `coarse_dirty = true`, and :547-554 turns any coarse update into
// mark_all_dirty() -- the whole surface. So a one-pixel cursor move re-renders
// and re-uploads the ENTIRE remote desktop (resample + RGBA->BGRA + BitBlt).
// This prints the dirty rectangle a move produces, plus the per-frame cost of
// the resulting full-frame RenderTo, so the performance audit has the number.
#include <chrono>
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/ui/surface.h"

using namespace rtsc::client;
using namespace rtsc::proto;

namespace {

void PrintRect(const char* tag, const Rect& r) {
    std::printf("%s=[%d,%d,%d,%d] area=%d\n", tag, r.left, r.top, r.right,
                r.bottom, r.width() * r.height());
}

}  // namespace

int main() {
    GraphicsPipeline g(1920, 1080);
    g.surface().Fill(0x20, 0x30, 0x40, 0xFF);
    g.clear_dirty();

    // A pointer position update, exactly the shape the server sends while the
    // user moves the mouse.
    auto make_move = [](uint16_t x, uint16_t y) {
        FastPathOutputPdu pdu;
        pdu.flags = 0;
        FastPathUpdate upd;
        upd.code = FastPathUpdateCode::kPtrPosition;
        upd.data = {static_cast<uint8_t>(x & 0xFF),
                    static_cast<uint8_t>(x >> 8),
                    static_cast<uint8_t>(y & 0xFF),
                    static_cast<uint8_t>(y >> 8)};
        pdu.updates.push_back(upd);
        return pdu;
    };

    FastPathOutputPdu first = make_move(100, 100);
    const int applied_first = g.ApplyFastPathOutput(first);
    PrintRect("one_pixel_pointer_move_dirty", g.dirty_region());
    std::printf("applied=%d surface_area=%d\n", applied_first, 1920 * 1080);

    // Cost of presenting that dirty rectangle through the real pipeline.
    rtsc::ui::Surface dst(1920, 1080);
    const Rect dirty = g.dirty_region();
    Rect present(0, 0, 0, 0);
    const auto t0 = std::chrono::steady_clock::now();
    constexpr int kIters = 30;
    for (int i = 0; i < kIters; ++i) {
        g.RenderTo(dst, dirty, &present);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double ms =
        std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
    PrintRect("present_rect", present);
    std::printf("FULL_FRAME_RENDER_MS=%.3f (1920x1080, %.0f%% of surface)\n", ms,
                100.0 * present.width() * present.height() /
                    (1920.0 * 1080.0));

    // R11 contract (§7): a 1px pointer move must dirty < 2000 px on a
    // 1920x1080 viewport. Current code marks the WHOLE surface, so this is red.
    const int dirty_area = dirty.width() * dirty.height();
    constexpr int kR11Limit = 2000;
    const bool r11_ok = dirty_area < kR11Limit;
    std::printf(
        "ASSERT pointer_move_dirty_is_small: dirty_area=%d limit=%d -> %s\n",
        dirty_area, kR11Limit, r11_ok ? "PASS" : "FAIL");
    return r11_ok ? 0 : 1;
}
