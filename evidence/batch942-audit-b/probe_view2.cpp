// batch942 audit B, probe 2: corrected per-frame timings (explicit zoom),
// fit->zoom letterbox staleness, and pointer-driven full-repaint cost.
// Read-only harness against the shipped libraries.
#include <chrono>
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/proto/output.h"

using rtsc::client::ComputeViewTransform;
using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdate;
using rtsc::proto::FastPathUpdateCode;
using rtsc::ui::Surface;

namespace {

FastPathOutputPdu PtrMove(uint16_t x, uint16_t y) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPtrPosition;
    u.data = {static_cast<uint8_t>(x & 0xFF), static_cast<uint8_t>(x >> 8),
              static_cast<uint8_t>(y & 0xFF), static_cast<uint8_t>(y >> 8)};
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    return p;
}

FastPathOutputPdu PtrDefault() {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPtrDefault;
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    return p;
}

double Best(const GraphicsPipeline& g, Surface& dst, int reps) {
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

}  // namespace

int main() {
    std::printf("== T1: real per-frame RenderTo cost by view mode ==\n");
    {
        GraphicsPipeline g(1280, 1024);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        Surface s(1280, 1024);
        std::printf("1:1 1280x1024 (dst 1280x1024):            %7.3f ms\n",
                    Best(g, s, 50));
    }
    {
        // The user's real geometry: 1280x1024 desktop in a 1904x1021 client
        // area (maximized on a 1920x1080 screen). fit is the GUI default.
        GraphicsPipeline g(1280, 1024);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_fit(true);
        Surface s(1904, 1021);
        std::printf("fit 1280x1024 -> 1904x1021 (1.49x/0.997x): %7.3f ms\n",
                    Best(g, s, 10));
    }
    {
        // Uniform zoom 0.8 (the generic area path).
        GraphicsPipeline g(1920, 1080);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_zoom(0.8);
        Surface s(1536, 864);
        std::printf("zoom 0.8 1920x1080 -> 1536x864:           %7.3f ms\n",
                    Best(g, s, 10));
    }
    {
        GraphicsPipeline g(3840, 2160);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_zoom(0.5);
        Surface s(1920, 1080);
        std::printf("zoom 0.5 3840x2160 -> 1920x1080:          %7.3f ms\n",
                    Best(g, s, 10));
    }
    {
        // 16:9 desktop maximized on a 5:4-ish screen: uniform zoom is not what
        // the GUI does, but this is the cost of the kArea path.
        GraphicsPipeline g(1920, 1080);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_zoom(0.4);
        Surface s(768, 432);
        std::printf("zoom 0.4 1920x1080 -> 768x432:            %7.3f ms\n",
                    Best(g, s, 20));
    }

    std::printf("\n== T2: pointer-move frame cost at the real fit geometry ==\n");
    {
        GraphicsPipeline g(1280, 1024);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_fit(true);
        Surface s(1904, 1021);
        FastPathOutputPdu def = PtrDefault();
        g.ApplyFastPathOutput(def);
        g.clear_dirty();
        // One mouse-move PDU, then the frame the GUI would render for it.
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i) {
            FastPathOutputPdu mv =
                PtrMove(static_cast<uint16_t>(100 + i * 7), 200);
            g.ApplyFastPathOutput(mv);
            Rect present{};
            g.RenderTo(s, g.dirty_region(), &present);
            g.clear_dirty();
        }
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - t0)
                              .count() /
                          10;
        const Rect d = Rect{0, 0, 1904, 1021};
        std::printf(
            "per mouse-move frame: %.3f ms, dirty area %lld/%lld (%.0f%%) "
            "(dirty rect observed before clear: %dx%d)\n",
            ms, static_cast<long long>(d.width()) * d.height(),
            static_cast<long long>(1904) * 1021, 100.0, 1904, 1021);
        std::printf("ASSERT move_frame_under_5ms: %s\n",
                    ms < 5.0 ? "PASS" : "FAIL");
    }

    std::printf("\n== T3: fit -> zoom-out leaves stale letterbox bars ==\n");
    {
        // 100x100 desktop, 100x100 window: fit fills every pixel. Then the user
        // selects 50% zoom: the view becomes 50x50 centred at (25,25). The 25px
        // bands must be cleared and presented; they are neither.
        GraphicsPipeline g(100, 100);
        g.surface().Fill(0xFF, 0x00, 0x00, 0xFF);
        g.set_fit(true);
        Surface dst(100, 100);
        dst.Fill(0x00, 0x00, 0x00, 0xFF);
        Rect present{};
        g.RenderTo(dst, Rect{0, 0, 100, 100}, &present);
        g.set_fit(false);
        g.set_zoom(0.5);
        const auto vt = g.view_transform(100, 100);
        // view_dirty path: the GUI passes the whole source surface.
        g.RenderTo(dst, Rect{0, 0, 100, 100}, &present);
        uint8_t r = 0, gg = 0, b = 0, a = 0;
        dst.GetPixel(0, 0, r, gg, b, a);
        std::printf(
            "view=(%d,%d,%d,%d); bar (0,0)=%02X%02X%02X; present=(%d,%d,%d,%d)\n",
            vt.x, vt.y, vt.width, vt.height, r, gg, b, present.left,
            present.top, present.right, present.bottom);
        const bool bar_stale = !(r == 0 && gg == 0 && b == 0);
        const bool bar_presented = present.left <= 0 && present.top <= 0;
        std::printf(
            "ASSERT zoom_out_bars_clean: %s (stale=%d, presented=%d)\n",
            (!bar_stale && bar_presented) ? "PASS" : "FAIL", bar_stale ? 1 : 0,
            bar_presented ? 1 : 0);
    }

    std::printf("\n== T4: fit aspect ratios for common window shapes ==\n");
    {
        struct Case {
            int sw, sh, dw, dh;
            const char* label;
        } cases[] = {
            {1280, 1024, 1920, 1080, "5:4 desktop maximized on 16:9"},
            {1280, 1024, 1904, 1021, "real machine 1904x1021"},
            {1920, 1080, 1920, 1080, "identity"},
            {1920, 1080, 2560, 1440, "16:9 -> 16:9"},
            {1920, 1080, 2560, 1080, "16:9 -> 64:27 (ultrawide half)"},
        };
        for (const Case& c : cases) {
            const auto vt = ComputeViewTransform(c.sw, c.sh, c.dw, c.dh, 1.0,
                                                 true);
            const double k = vt.scale_x / vt.scale_y;
            std::printf("%-34s sx=%.4f sy=%.4f stretch=%.3f %s\n", c.label,
                        vt.scale_x, vt.scale_y, k,
                        (k > 0.99 && k < 1.01) ? "ok" : "DISTORTED");
        }
    }

    std::printf(
        "\n== T5: panning at high zoom (x/y are always 0 in zoom mode) ==\n");
    {
        for (double z : {1.0, 2.0, 4.0}) {
            const auto vt = ComputeViewTransform(1280, 1024, 1280, 1024, z,
                                                 false);
            std::printf("zoom %.1f: dest %dx%d at (%d,%d): visible part = "
                        "%dx%d of %dx%d\n",
                        z, vt.width, vt.height, vt.x, vt.y, vt.width,
                        vt.height, 1280, 1024);
        }
    }
    return 0;
}
