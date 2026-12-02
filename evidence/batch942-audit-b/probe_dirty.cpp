// batch942 audit B: probes for view distortion, dirty-region escalation,
// letterbox staleness and cursor painting outside the reported present rect.
// Read-only harness: links the shipped libraries, modifies no product code.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/proto/output.h"

using rtsc::client::ComputeViewTransform;
using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::client::ViewTransform;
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

// One TS_BITMAP_DATA rectangle, 32bpp uncompressed, solid BGRA.
std::vector<uint8_t> SolidRect(int dx, int dy, uint16_t w, uint16_t h,
                               uint8_t b, uint8_t g, uint8_t r) {
    std::vector<uint8_t> d;
    auto u16 = [&d](uint16_t v) {
        d.push_back(static_cast<uint8_t>(v));
        d.push_back(static_cast<uint8_t>(v >> 8));
    };
    u16(static_cast<uint16_t>(dx));
    u16(static_cast<uint16_t>(dy));
    u16(static_cast<uint16_t>(dx + w - 1));
    u16(static_cast<uint16_t>(dy + h - 1));
    u16(w);
    u16(h);
    u16(32);
    u16(0);
    u16(static_cast<uint16_t>(static_cast<size_t>(w) * h * 4));
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        d.push_back(b);
        d.push_back(g);
        d.push_back(r);
        d.push_back(0xFF);
    }
    return d;
}

FastPathOutputPdu BitmapPdu(const std::vector<std::vector<uint8_t>>& rects) {
    std::vector<uint8_t> body;
    auto u16 = [&body](uint16_t v) {
        body.push_back(static_cast<uint8_t>(v));
        body.push_back(static_cast<uint8_t>(v >> 8));
    };
    u16(0x0001);  // UPDATETYPE_BITMAP
    u16(static_cast<uint16_t>(rects.size()));
    for (const auto& r : rects) body.insert(body.end(), r.begin(), r.end());
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kBitmap;
    u.data = body;
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    return p;
}

double TimeRenderTo(const GraphicsPipeline& g, Surface& dst, const Rect& dirty,
                    int reps) {
    double best = 1e9;
    for (int k = 0; k < 3; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) {
            g.RenderTo(dst, dirty, nullptr);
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
    std::printf("== R4: fit aspect ratio ==\n");
    {
        // 1280x1024 (5:4) desktop in a 1920x1080 (16:9) window, fit mode.
        const ViewTransform vt =
            ComputeViewTransform(1280, 1024, 1920, 1080, 1.0, true);
        const double ratio = vt.scale_x / vt.scale_y;
        std::printf(
            "fit 1280x1024 -> 1920x1080: scale_x=%.6f scale_y=%.6f "
            "x/y=%.6f (1.0 = aspect preserved)\n",
            vt.scale_x, vt.scale_y, ratio);
        std::printf("ASSERT aspect_ratio_kept: %s\n",
                    (ratio > 0.999 && ratio < 1.001) ? "PASS" : "FAIL");
    }

    std::printf("\n== R1: pointer move escalates dirty to full surface ==\n");
    {
        GraphicsPipeline g(1920, 1080);
        g.clear_dirty();
        FastPathOutputPdu def = PtrDefault();
        g.ApplyFastPathOutput(def);
        // Warm-up: a real cursor moves in small increments; teleporting from
        // the initial (0,0) would make the old+new union huge by itself.
        g.ApplyFastPathOutput(PtrMove(799, 500));
        g.clear_dirty();
        FastPathOutputPdu mv = PtrMove(800, 500);
        const int drawn = g.ApplyFastPathOutput(mv);
        const Rect d = g.dirty_region();
        const long long area = static_cast<long long>(d.width()) * d.height();
        std::printf(
            "pointer move (799,500)->(800,500): applied=%d dirty=(%d,%d,%d,%d) "
            "area=%lld of %lld (%.1f%%)\n",
            drawn, d.left, d.top, d.right, d.bottom, area,
            static_cast<long long>(1920) * 1080,
            100.0 * static_cast<double>(area) / (1920.0 * 1080.0));
        std::printf("ASSERT pointer_move_dirty_is_small: %s\n",
                    area <= 64 * 64 ? "PASS" : "FAIL");
    }

    std::printf("\n== R5: single bounding rect amplifies ==");
    {
        GraphicsPipeline g(1920, 1080);
        g.clear_dirty();
        std::vector<std::vector<uint8_t>> rects;
        rects.push_back(SolidRect(0, 0, 64, 64, 0x10, 0x20, 0x30));
        rects.push_back(SolidRect(1800, 1000, 64, 64, 0x40, 0x50, 0x60));
        FastPathOutputPdu p = BitmapPdu(rects);
        g.ApplyFastPathOutput(p);
        const Rect d = g.dirty_region();
        const long long area = static_cast<long long>(d.width()) * d.height();
        std::printf("\ndirty=(%d,%d,%d,%d) area=%lld, touched=%d, "
                    "amplification=%.1fx\n",
                    d.left, d.top, d.right, d.bottom, area, 2 * 64 * 64,
                    static_cast<double>(area) / (2.0 * 64 * 64));
        std::printf("ASSERT two_small_rects_dirty_is_small: %s\n",
                    area <= 4 * 64 * 64 ? "PASS" : "FAIL");
    }

    std::printf(
        "\n== R2: letterbox bars survive a full RenderTo (zoom-out) ==\n");
    {
        GraphicsPipeline g(8, 8);
        g.surface().Fill(0xFF, 0, 0, 0xFF);
        g.set_zoom(1.0);
        g.set_fit(false);
        Surface dst(16, 16);
        dst.Fill(0xAA, 0xBB, 0xCC, 0xFF);  // marker in the bar area
        g.clear_dirty();
        Rect present{};
        g.RenderTo(dst, Rect{0, 0, 8, 8}, &present);
        uint8_t r = 0, gg = 0, b = 0, a = 0;
        dst.GetPixel(0, 0, r, gg, b, a);
        std::printf(
            "present=(%d,%d,%d,%d); bar pixel (0,0)=%02X%02X%02X%02X\n",
            present.left, present.top, present.right, present.bottom, r, gg, b,
            a);
        const bool bar_cleared =
            (r == 0 && gg == 0 && b == 0);
        const bool bar_presented = present.left <= 0 && present.top <= 0;
        std::printf("ASSERT bars_cleared_and_presented: %s (cleared=%d, "
                    "presented=%d)\n",
                    (bar_cleared && bar_presented) ? "PASS" : "FAIL", bar_cleared,
                    bar_presented);
    }

    std::printf("\n== R3: RenderTo paints outside its present rect ==\n");
    {
        GraphicsPipeline g(100, 100);
        g.surface().Fill(0, 0, 0, 0xFF);
        g.set_zoom(0.5);
        g.set_fit(false);
        g.clear_dirty();
        FastPathOutputPdu def = PtrDefault();
        g.ApplyFastPathOutput(def);
        FastPathOutputPdu mv = PtrMove(50, 50);
        g.ApplyFastPathOutput(mv);
        g.clear_dirty();
        Surface dst(50, 50);
        dst.Fill(0, 0, 0, 0xFF);
        Rect present{};
        g.RenderTo(dst, Rect{0, 0, 10, 10}, &present);
        long long outside = 0;
        for (int y = 0; y < 50; ++y) {
            for (int x = 0; x < 50; ++x) {
                if (x >= present.left && x < present.right && y >= present.top &&
                    y < present.bottom) {
                    continue;
                }
                uint8_t r = 0, gg = 0, b = 0, a = 0;
                dst.GetPixel(x, y, r, gg, b, a);
                if (r || gg || b) ++outside;
            }
        }
        std::printf("present=(%d,%d,%d,%d) non-black pixels outside=%lld\n",
                    present.left, present.top, present.right, present.bottom,
                    outside);
        std::printf("ASSERT draw_stays_inside_present: %s\n",
                    outside == 0 ? "PASS" : "FAIL");
    }

    std::printf("\n== timing: full frame vs small dirty (1920x1080) ==\n");
    {
        GraphicsPipeline g(1920, 1080);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        Surface full(1920, 1080);
        const double t_full =
            TimeRenderTo(g, full, Rect{0, 0, 1920, 1080}, 10);
        const double t_small =
            TimeRenderTo(g, full, Rect{100, 100, 132, 132}, 200);
        std::printf("1:1 full 1920x1080: %.3f ms; 32x32 dirty: %.4f ms; "
                    "ratio %.0fx\n",
                    t_full, t_small, t_full / t_small);
    }
    {
        GraphicsPipeline g(1920, 1080);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        Surface dst(1536, 864);
        const double t = TimeRenderTo(g, dst, Rect{0, 0, 1920, 1080}, 10);
        std::printf("0.8x full 1920x1080 -> 1536x864: %.3f ms\n", t);
    }
    {
        GraphicsPipeline g(1280, 1024);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_fit(true);
        Surface dst(1920, 1080);
        const double t = TimeRenderTo(g, dst, Rect{0, 0, 1280, 1024}, 10);
        std::printf("fit 1280x1024 -> 1920x1080 (1.5x/1.05x): %.3f ms\n", t);
    }
    return 0;
}
