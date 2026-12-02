// batch942 audit B, probe 12: is band-parallel ScaleSurfaceClipped bit-identical
// to the single-threaded call? R14's only proven remedy is band parallelism, so
// this must hold before it can be recommended.
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "rtsc/client/view.h"
#include "rtsc/ui/surface.h"

using rtsc::client::ScaleSurfaceClipped;
using rtsc::client::ViewTransform;
using rtsc::ui::Surface;

namespace {

ViewTransform EqualFit(int sw, int sh, int dw, int dh) {
    const double s = std::min(static_cast<double>(dw) / sw,
                              static_cast<double>(dh) / sh);
    ViewTransform vt;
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

void Banded(const Surface& src, Surface& dst, const ViewTransform& vt,
            int bands) {
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(bands));
    for (int b = 0; b < bands; ++b) {
        const int y0 = vt.y + b * vt.height / bands;
        const int y1 = vt.y + (b + 1) * vt.height / bands;
        pool.emplace_back([&, y0, y1] {
            ScaleSurfaceClipped(src, dst, vt, 0, y0, dst.width(), y1);
        });
    }
    for (auto& t : pool) t.join();
}

}  // namespace

int main() {
    struct Case {
        int sw, sh, dw, dh;
        const char* label;
    } cases[] = {
        {1920, 1080, 1904, 1021, "1080p maximized"},
        {2560, 1440, 2544, 1381, "1440p maximized"},
        {1920, 1200, 1904, 1021, "1920x1200 -> 1080p"},
        {1280, 1024, 1904, 1021, "1280x1024 -> 1904x1021"},
    };
    int all_ok = 1;
    for (const Case& c : cases) {
        Surface src(static_cast<uint16_t>(c.sw), static_cast<uint16_t>(c.sh));
        // Deterministic, high-frequency content so any band seam or blending
        // difference would show up.
        for (int y = 0; y < c.sh; ++y) {
            for (int x = 0; x < c.sw; ++x) {
                src.SetPixel(x, y, static_cast<uint8_t>(x * 7 + y * 13),
                             static_cast<uint8_t>(x * 31 + y * 17),
                             static_cast<uint8_t>(x * 3 + y * 29), 255);
            }
        }
        const ViewTransform vt = EqualFit(c.sw, c.sh, c.dw, c.dh);
        Surface ref(static_cast<uint16_t>(c.dw), static_cast<uint16_t>(c.dh));
        Surface par(static_cast<uint16_t>(c.dw), static_cast<uint16_t>(c.dh));
        ref.Fill(0, 0, 0, 255);
        par.Fill(0, 0, 0, 255);
        // Single-threaded, same clip rectangle as the union of the bands.
        ScaleSurfaceClipped(src, ref, vt, 0, 0, c.dw, c.dh);
        int mismatched_bands = 0;
        for (int bands : {2, 4, 8}) {
            par.Fill(0, 0, 0, 255);
            Banded(src, par, vt, bands);
            const size_t n = static_cast<size_t>(c.dw) * c.dh * 4;
            const bool same = std::memcmp(ref.data(), par.data(), n) == 0;
            std::printf("%-26s bands=%d bit-identical=%s\n", c.label, bands,
                        same ? "YES" : "NO");
            if (!same) {
                ++mismatched_bands;
                all_ok = 0;
            }
        }
    }
    std::printf("\nASSERT band_parallel_is_bit_identical: %s\n",
                all_ok ? "PASS" : "FAIL");
    return all_ok ? 0 : 1;
}
