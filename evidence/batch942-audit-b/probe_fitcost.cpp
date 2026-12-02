// batch942 audit B, probe 5: fit-mode frame cost for the window sizes a real
// session actually gets when the user maximizes (client area = screen minus
// caption/menu). These are the shapes where the generic two-axis area path is
// taken (both axes shrink, non-integer ratio).
#include <chrono>
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"

using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::ui::Surface;

namespace {
double BestFit(int sw, int sh, int dw, int dh, int reps) {
    GraphicsPipeline g(static_cast<uint16_t>(sw), static_cast<uint16_t>(sh));
    g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
    g.set_fit(true);
    Surface dst(static_cast<uint16_t>(dw), static_cast<uint16_t>(dh));
    double best = 1e9;
    for (int k = 0; k < 3; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) {
            g.RenderTo(dst, Rect{0, 0, sw, sh}, nullptr);
        }
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - t0)
                              .count() /
                          reps;
        if (ms < best) best = ms;
    }
    return best;
}
}  // namespace

int main() {
    struct C {
        int sw, sh, dw, dh;
        const char* label;
    } cases[] = {
        {1920, 1080, 1904, 1021, "1080p desktop, maximized (client 1904x1021)"},
        {1920, 1080, 1920, 1000, "1080p desktop, taskbar/menu 80px"},
        {2560, 1440, 1904, 1021, "1440p desktop, maximized on 1080p screen"},
        {1366, 768, 1904, 1021, "laptop 1366x768 desktop, fullscreen 1080p"},
        {1280, 1024, 1904, 1021, "1280x1024 desktop, maximized on 1080p"},
        {2560, 1440, 2544, 1381, "1440p desktop, maximized on 1440p"},
        {1920, 1200, 1904, 1021, "1920x1200 desktop, maximized on 1080p"},
        {1680, 1050, 1600, 900, "1680x1050 desktop in a 1600x900 window"},
    };
    for (const C& c : cases) {
        const double ms = BestFit(c.sw, c.sh, c.dw, c.dh, 8);
        std::printf("%-50s %6.3f ms  (%.0f%% of the 16.7 ms frame)\n", c.label,
                    ms, 100.0 * ms / 16.7);
    }
    return 0;
}
