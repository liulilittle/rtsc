// Batch 942 audit A probe 9: R14 budget for the EQUAL-RATIO fit design (N1).
//
// AI-2 measured the CURRENT independent-axis fit: 1920x1080 -> 1904x1021 at
// 21.6 ms, because the two axis ratios differ (0.9917 vs 0.9454) and that lands
// in the general two-axis tap path. The open question is whether equal-ratio fit
// (scale = min(...)) degrades to a pure downscale (area fast path) and whether
// that alone meets R14 (< 16.7 ms for a 1080p desktop maximized).
//
// No product sources are modified. Prints:
//   - the equal-ratio ViewTransform each geometry would produce,
//   - which resampler ChooseResample() selects,
//   - the measured cost of ScaleSurfaceClipped (the dominant term of RenderTo),
//   - the measured cost of the current RenderTo for cross-checking.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/ui/surface.h"

using namespace rtsc::client;

namespace {

const char* ResampleName(Resample r) {
    switch (r) {
        case Resample::kExact:
            return "exact";
        case Resample::kNearest:
            return "nearest";
        case Resample::kArea:
            return "area";
    }
    return "?";
}

// The ViewTransform N1 would produce: one ratio for both axes, centred.
ViewTransform EqualRatioFit(int sw, int sh, int dw, int dh) {
    ViewTransform vt;
    const double sx = static_cast<double>(dw) / sw;
    const double sy = static_cast<double>(dh) / sh;
    const double s = sx < sy ? sx : sy;
    vt.scale = s;
    vt.scale_x = s;
    vt.scale_y = s;
    vt.width = static_cast<int>(std::lround(sw * s));
    vt.height = static_cast<int>(std::lround(sh * s));
    if (vt.width < 1) vt.width = 1;
    if (vt.height < 1) vt.height = 1;
    vt.x = (dw - vt.width) / 2;
    vt.y = (dh - vt.height) / 2;
    if (vt.x < 0) vt.x = 0;
    if (vt.y < 0) vt.y = 0;
    return vt;
}

double MedianMs(int iters, auto&& fn) {
    for (int i = 0; i < 3; ++i) fn();  // warm
    std::vector<double> v;
    v.reserve(static_cast<size_t>(iters));
    for (int i = 0; i < iters; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        const auto t1 = std::chrono::steady_clock::now();
        v.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

void Case(const char* label, int sw, int sh, int dw, int dh) {
    rtsc::ui::Surface src(static_cast<uint16_t>(sw), static_cast<uint16_t>(sh));
    src.Fill(0x20, 0x40, 0x60, 0xFF);
    rtsc::ui::Surface dst(static_cast<uint16_t>(dw), static_cast<uint16_t>(dh));

    const ViewTransform eq = EqualRatioFit(sw, sh, dw, dh);
    const Resample which = ChooseResample(eq, sw, sh);
    const double ms = MedianMs(20, [&] {
        ScaleSurfaceClipped(src, dst, eq, 0, 0, dw, dh);
    });

    // Cross-check: the current independent-axis fit, same geometry.
    GraphicsPipeline g(static_cast<uint16_t>(sw), static_cast<uint16_t>(sh));
    g.surface().Fill(0x20, 0x40, 0x60, 0xFF);
    g.set_zoom(1.0);
    g.set_fit(true);
    const ViewTransform cur = g.view_transform(static_cast<uint16_t>(dw),
                                               static_cast<uint16_t>(dh));
    const double cur_ms = MedianMs(20, [&] {
        g.RenderTo(dst, Rect{0, 0, sw, sh});
    });

    std::printf(
        "%s %dx%d -> %dx%d\n"
        "  equal-ratio: scale=%.6f view=%dx%d at (%d,%d) resampler=%s "
        "cost=%.3f ms (%.1f%% of 16.7)\n"
        "  current fit: sx=%.6f sy=%.6f view=%dx%d resampler=%s "
        "RenderTo=%.3f ms (%.1f%% of 16.7)\n",
        label, sw, sh, dw, dh, eq.scale, eq.width, eq.height, eq.x, eq.y,
        ResampleName(which), ms, 100.0 * ms / 16.7, cur.scale_x, cur.scale_y,
        cur.width, cur.height, ResampleName(ChooseResample(cur, sw, sh)),
        cur_ms, 100.0 * cur_ms / 16.7);
}

}  // namespace

int main() {
    // Client area of a maximized 1080p window, measured by AI-2
    // (probe_metrics.out.txt): 1904x1021.
    Case("1080p maximized", 1920, 1080, 1904, 1021);
    // AI-2's 1440p maximized client area.
    Case("1440p maximized", 2560, 1440, 2544, 1381);
    // The benchmark geometry tests/test_view.cpp already covers.
    Case("1280x1024 windowed", 1280, 1024, 1904, 1021);
    // 1:1 reference (exact copy path).
    Case("1:1 exact", 1280, 1024, 1280, 1024);
    return 0;
}
