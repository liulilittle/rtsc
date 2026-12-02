// batch942 audit B, probe 9: verify whether the minimal fast path (split dst
// rows across threads and call the public ScaleSurfaceClipped per band) makes
// R14 (<16.7 ms) reachable. The resampler's tap tables are thread_local
// (src/client/resample.cpp:322-325), and each dst row depends only on source
// rows, so bands are independent. Product code is NOT touched: this uses the
// public view.h API the same way RenderTo does.
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

#include "rtsc/client/view.h"
#include "rtsc/ui/surface.h"

using rtsc::client::ComputeViewTransform;
using rtsc::client::ScaleSurfaceClipped;
using rtsc::client::ViewTransform;
using rtsc::ui::Surface;

namespace {

double BestBand(const Surface& src, Surface& dst, const ViewTransform& vt,
                int threads, int reps) {
    double best = 1e9;
    for (int k = 0; k < 3; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) {
            const int bands = threads;
            const int h = vt.height;
            std::vector<std::thread> pool;
            pool.reserve(static_cast<size_t>(bands));
            for (int b = 0; b < bands; ++b) {
                const int y0 = vt.y + b * h / bands;
                const int y1 = vt.y + (b + 1) * h / bands;
                pool.emplace_back([&, y0, y1] {
                    ScaleSurfaceClipped(src, dst, vt, 0, y0, dst.width(), y1);
                });
            }
            for (auto& t : pool) t.join();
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
    std::printf("hardware_concurrency=%u\n",
                std::thread::hardware_concurrency());
    struct Case {
        int sw, sh, cw, ch;
        const char* label;
    } cases[] = {
        {1920, 1080, 1904, 1021, "1080p desktop, maximized 1080p"},
        {2560, 1440, 2544, 1381, "1440p desktop, maximized 1440p"},
        {1920, 1200, 1904, 1021, "1920x1200 desktop, maximized 1080p"},
    };
    for (const Case& c : cases) {
        Surface src(static_cast<uint16_t>(c.sw), static_cast<uint16_t>(c.sh));
        src.Fill(0x30, 0x60, 0x90, 0xFF);
        Surface dst(static_cast<uint16_t>(c.cw), static_cast<uint16_t>(c.ch));
        // Equal-ratio fit (owner decision A): single scale, centred, black bars.
        const double s =
            std::min(static_cast<double>(c.cw) / c.sw,
                     static_cast<double>(c.ch) / c.sh);
        ViewTransform vt;
        vt.scale = s;
        vt.scale_x = s;
        vt.scale_y = s;
        vt.width = static_cast<int>(c.sw * s);   // approx; exact in product
        vt.height = static_cast<int>(c.sh * s);
        vt.x = (c.cw - vt.width) / 2;
        vt.y = (c.ch - vt.height) / 2;
        std::printf("\n%s: equal s=%.4f dest %dx%d\n", c.label, s, vt.width,
                    vt.height);
        for (int t : {1, 2, 4, 8}) {
            const double ms = BestBand(src, dst, vt, t, t == 1 ? 6 : 4);
            std::printf("  threads=%-2d %7.3f ms  %s\n", t, ms,
                        ms < 16.7 ? "R14 PASS" : "R14 FAIL");
        }
    }
    return 0;
}
