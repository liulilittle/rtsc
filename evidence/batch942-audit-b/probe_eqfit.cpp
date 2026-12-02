// batch942 audit B, probe 8: equal-ratio fit (owner decision A) vs the current
// two-axis fit, on the three common scenes, plus a separable two-pass
// downscale prototype to see whether R14 (<16.7 ms) is reachable.
//
// The equal-ratio transform is the one in evidence/batch942-audit-b/mut_view_fit.cpp
// (same as product except the fit branch), linked as an object override.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/ui/surface.h"

using rtsc::client::ComputeViewTransform;
using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::ui::Surface;

namespace {

double BestRenderTo(const GraphicsPipeline& g, Surface& dst, int reps) {
    const Rect whole{0, 0, g.surface().width(), g.surface().height()};
    double best = 1e9;
    for (int k = 0; k < 3; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) g.RenderTo(dst, whole, nullptr);
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - t0)
                              .count() /
                          reps;
        if (ms < best) best = ms;
    }
    return best;
}

// ---- separable two-pass box downscale prototype (speed estimate only) ----
// Exact integer coverage weights, same contract as ResampleArea, but the
// horizontal pass runs once per SOURCE row into an intermediate and the
// vertical pass consumes that intermediate. This is the classic separable
// form and should be ~2x fewer multiplies than the fused per-destination-row
// tap product for the both-axes-shrinking shape.
struct Tap {
    int s;
    uint32_t w;
};

std::vector<std::vector<Tap>> BuildTaps(int sn, int dn) {
    std::vector<std::vector<Tap>> out(static_cast<size_t>(dn));
    for (int d = 0; d < dn; ++d) {
        const long long lo = static_cast<long long>(d) * sn;
        const long long hi = static_cast<long long>(d + 1) * sn;
        const int s0 = static_cast<int>(lo / dn);
        const int s1 = static_cast<int>((hi - 1) / dn);
        for (int s = s0; s <= s1 && s < sn; ++s) {
            const long long ov =
                std::min(hi, static_cast<long long>(s + 1) * dn) -
                std::max(lo, static_cast<long long>(s) * dn);
            if (ov <= 0) continue;
            out[static_cast<size_t>(d)].push_back(
                {s, static_cast<uint32_t>(ov)});
        }
    }
    return out;
}

void DownscaleTwoPass(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw,
                      int dh) {
    static std::vector<uint32_t> mid;      // sh * dw * 4
    static std::vector<std::vector<Tap>> xt;
    static std::vector<std::vector<Tap>> yt;
    static int cached_sw = -1, cached_sh = -1, cached_dw = -1, cached_dh = -1;
    if (cached_sw != sw || cached_sh != sh || cached_dw != dw ||
        cached_dh != dh) {
        xt = BuildTaps(sw, dw);
        yt = BuildTaps(sh, dh);
        mid.assign(static_cast<size_t>(sh) * dw * 4, 0u);
        cached_sw = sw;
        cached_sh = sh;
        cached_dw = dw;
        cached_dh = dh;
    }
    // Pass 1: horizontal. One output row per source row, weights sum to sw.
    for (int y = 0; y < sh; ++y) {
        const uint8_t* row = src + static_cast<size_t>(y) * sw * 4;
        uint32_t* out = mid.data() + static_cast<size_t>(y) * dw * 4;
        for (int x = 0; x < dw; ++x) {
            uint32_t a0 = 0, a1 = 0, a2 = 0, a3 = 0;
            for (const Tap& t : xt[static_cast<size_t>(x)]) {
                const uint8_t* p = row + static_cast<size_t>(t.s) * 4;
                a0 += static_cast<uint32_t>(p[0]) * t.w;
                a1 += static_cast<uint32_t>(p[1]) * t.w;
                a2 += static_cast<uint32_t>(p[2]) * t.w;
                a3 += static_cast<uint32_t>(p[3]) * t.w;
            }
            out[x * 4 + 0] = a0;
            out[x * 4 + 1] = a1;
            out[x * 4 + 2] = a2;
            out[x * 4 + 3] = a3;
        }
    }
    // Pass 2: vertical. weights sum to sh; total denominator sw*sh.
    const uint64_t total =
        static_cast<uint64_t>(sw) * static_cast<uint64_t>(sh);
    std::vector<uint64_t> acc(static_cast<size_t>(dw) * 4);
    for (int y = 0; y < dh; ++y) {
        std::fill(acc.begin(), acc.end(), 0ULL);
        for (const Tap& t : yt[static_cast<size_t>(y)]) {
            const uint32_t* row =
                mid.data() + static_cast<size_t>(t.s) * dw * 4;
            for (int i = 0; i < dw * 4; ++i) {
                acc[static_cast<size_t>(i)] +=
                    static_cast<uint64_t>(row[i]) * t.w;
            }
        }
        uint8_t* drow = dst + static_cast<size_t>(y) * dw * 4;
        for (int i = 0; i < dw * 4; ++i) {
            drow[i] = static_cast<uint8_t>(
                (acc[static_cast<size_t>(i)] + total / 2) / total);
        }
    }
}

double BestTwoPass(const Surface& src, int dw, int dh, int reps) {
    std::vector<uint8_t> dst(static_cast<size_t>(dw) * dh * 4);
    DownscaleTwoPass(src.data(), src.width(), src.height(), dst.data(), dw, dh);
    double best = 1e9;
    for (int k = 0; k < 3; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) {
            DownscaleTwoPass(src.data(), src.width(), src.height(),
                             dst.data(), dw, dh);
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
    struct Case {
        int sw, sh, cw, ch;
        const char* label;
    } cases[] = {
        {1920, 1080, 1904, 1021, "1080p desktop, maximized 1080p"},
        {2560, 1440, 2544, 1381, "1440p desktop, maximized 1440p"},
        {1920, 1200, 1904, 1021, "1920x1200 desktop, maximized 1080p"},
    };

    std::printf(
        "%-42s %-22s %-9s %-10s %-10s\n", "case",
        "equal-fit scale/dest", "eq-fit ms", "2pass ms", "reduction");
    for (const Case& c : cases) {
        // Equal-ratio transform (this binary links the equal-fit view.cpp).
        const auto vt =
            ComputeViewTransform(c.sw, c.sh, c.cw, c.ch, 1.0, true);
        GraphicsPipeline g(static_cast<uint16_t>(c.sw),
                           static_cast<uint16_t>(c.sh));
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_fit(true);
        Surface dst(static_cast<uint16_t>(c.cw), static_cast<uint16_t>(c.ch));
        const double t_fit = BestRenderTo(g, dst, 8);
        const double t_2p = BestTwoPass(g.surface(), vt.width, vt.height, 8);
        std::printf("%-42s s=%.4f %dx%d     %8.3f  %8.3f   %.2fx\n", c.label,
                    vt.scale_x, vt.width, vt.height, t_fit, t_2p,
                    t_fit / t_2p);
        std::printf("  aspect: sx/sy = %.9f (1.0 = preserved)\n",
                    vt.scale_x / vt.scale_y);
    }

    std::printf(
        "\nR14 gate is 16.7 ms INCLUDING RgbaToBgra (0.197 ms measured) and the "
        "GDI blit.\n");
    return 0;
}
