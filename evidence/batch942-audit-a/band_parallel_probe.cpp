// Batch 942 audit A probe 10: is band-parallel scaling a valid R14 path?
//
// Two questions, both answered by measurement (no product sources modified):
//   Q1 correctness: does ScaleSurfaceClipped() produce bit-identical output when
//      the destination is split into N horizontal bands (each call clipped to its
//      own rows) versus one whole-frame call? If not, parallel bands change
//      pixels and the whole idea is invalid.
//   Q2 speed: what is the wall time for 1 thread vs N threads at 1080p/1440p?
//
// The resampler keeps all scratch buffers in `static thread_local` (resample.cpp
// :182/:322/:323/:400/:401/:476/:529) and the axis tables are rebuilt per thread
// from (src,dst) sizes, so bands only share read-only data.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "rtsc/client/view.h"
#include "rtsc/ui/surface.h"

using namespace rtsc::client;

namespace {

ViewTransform EqualRatioFit(int sw, int sh, int dw, int dh) {
    ViewTransform vt;
    const double sx = static_cast<double>(dw) / sw;
    const double sy = static_cast<double>(dh) / sh;
    const double s = sx < sy ? sx : sy;
    vt.scale = s;
    vt.scale_x = s;
    vt.scale_y = s;
    vt.width = static_cast<int>(sw * s + 0.5);
    vt.height = static_cast<int>(sh * s + 0.5);
    if (vt.width < 1) vt.width = 1;
    if (vt.height < 1) vt.height = 1;
    vt.x = (dw - vt.width) / 2;
    vt.y = (dh - vt.height) / 2;
    if (vt.x < 0) vt.x = 0;
    if (vt.y < 0) vt.y = 0;
    return vt;
}

// One band-parallel scale: bands are half-open row ranges of the destination.
void ScaleBanded(const rtsc::ui::Surface& src, rtsc::ui::Surface& dst,
                 const ViewTransform& vt, int bands) {
    const int h = dst.height();
    if (bands <= 1) {
        ScaleSurfaceClipped(src, dst, vt, 0, 0, dst.width(), h);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(bands));
    for (int b = 0; b < bands; ++b) {
        const int y0 = h * b / bands;
        const int y1 = h * (b + 1) / bands;
        pool.emplace_back([&, y0, y1] {
            ScaleSurfaceClipped(src, dst, vt, 0, y0, dst.width(), y1);
        });
    }
    for (auto& t : pool) t.join();
}

struct Result {
    double ms = 0.0;
    bool identical = false;
};

Result RunCase(const char* label, int sw, int sh, int dw, int dh, int bands) {
    rtsc::ui::Surface src(static_cast<uint16_t>(sw), static_cast<uint16_t>(sh));
    // Structured content so any band-boundary bug shows up as a byte diff.
    for (int y = 0; y < sh; ++y) {
        for (int x = 0; x < sw; ++x) {
            src.SetPixel(x, y, static_cast<uint8_t>((x * 7 + y * 13) & 0xFF),
                         static_cast<uint8_t>((x ^ y) & 0xFF),
                         static_cast<uint8_t>((x * 3 - y * 5) & 0xFF), 255);
        }
    }
    rtsc::ui::Surface ref(static_cast<uint16_t>(dw), static_cast<uint16_t>(dh));
    rtsc::ui::Surface got(static_cast<uint16_t>(dw), static_cast<uint16_t>(dh));
    ref.Fill(0, 0, 0, 255);
    got.Fill(0, 0, 0, 255);
    const ViewTransform vt = EqualRatioFit(sw, sh, dw, dh);

    ScaleBanded(src, ref, vt, 1);
    const auto t0 = std::chrono::steady_clock::now();
    ScaleBanded(src, got, vt, bands);
    const auto t1 = std::chrono::steady_clock::now();

    const size_t bytes = static_cast<size_t>(dw) * static_cast<size_t>(dh) * 4;
    const bool same =
        std::memcmp(ref.data(), got.data(), bytes) == 0;
    std::printf(
        "%s bands=%d time=%.3f ms bit_identical=%d (%.1f%% of 16.7ms)\n", label,
        bands, std::chrono::duration<double, std::milli>(t1 - t0).count(),
        same ? 1 : 0,
        100.0 * std::chrono::duration<double, std::milli>(t1 - t0).count() / 16.7);
    return {std::chrono::duration<double, std::milli>(t1 - t0).count(), same};
}

}  // namespace

int main() {
    const unsigned hw = std::thread::hardware_concurrency();
    std::printf("hardware_concurrency=%u\n", hw);

    int bad = 0;
    // Best-of-3 minimises scheduler noise on a shared host.
    const struct {
        const char* label;
        int sw, sh, dw, dh;
    } cases[] = {
        {"1080p", 1920, 1080, 1904, 1021},
        {"1440p", 2560, 1440, 2544, 1381},
        {"1280x1024", 1280, 1024, 1276, 1021},
    };
    for (const auto& c : cases) {
        for (int bands : {1, 2, 4, 8}) {
            Result best;
            best.ms = 1e9;
            for (int rep = 0; rep < 3; ++rep) {
                Result r = RunCase(c.label, c.sw, c.sh, c.dw, c.dh, bands);
                if (!r.identical) { best.identical = false; }
                if (rep == 0) best.identical = r.identical;
                if (r.ms < best.ms) best.ms = r.ms;
                if (r.identical) best.identical = true;
            }
            if (!best.identical) ++bad;
            std::printf("  %s bands=%d best=%.3f ms identical=%d\n", c.label,
                        bands, best.ms, best.identical ? 1 : 0);
        }
    }
    std::printf("BAND_VERDICT bit_identical_failures=%d\n", bad);
    // Red only if a band split changed pixels (correctness), not on timing.
    return bad == 0 ? 0 : 1;
}
