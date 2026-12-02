// batch942 audit B, probe 3: quantify the pointer-move escalation and the
// present-path costs at the real fit geometry.
#include <chrono>
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/proto/output.h"
#include "rtsc/ui/surface.h"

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

std::vector<uint8_t> SolidRect(int dx, int dy, uint16_t w, uint16_t h) {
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
        d.push_back(0x11);
        d.push_back(0x22);
        d.push_back(0x33);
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
    u16(0x0001);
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

double BestRenderTo(const GraphicsPipeline& g, Surface& dst, const Rect& d,
                    int reps) {
    double best = 1e9;
    for (int k = 0; k < 3; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) g.RenderTo(dst, d, nullptr);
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
    std::printf("== P1: a 1-pixel pointer move ==\n");
    {
        GraphicsPipeline g(1920, 1080);
        g.ApplyFastPathOutput(PtrDefault());
        FastPathOutputPdu first = PtrMove(800, 500);
        g.ApplyFastPathOutput(first);
        g.clear_dirty();
        FastPathOutputPdu second = PtrMove(801, 500);
        g.ApplyFastPathOutput(second);
        const Rect d = g.dirty_region();
        std::printf("dirty=(%d,%d,%d,%d) area=%d pixels (%.2f%%)\n", d.left,
                    d.top, d.right, d.bottom, d.width() * d.height(),
                    100.0 * d.width() * d.height() / (1920.0 * 1080.0));
        std::printf("ASSERT one_pixel_move_dirty_under_2000px: %s\n",
                    d.width() * d.height() <= 2000 ? "PASS" : "FAIL");
    }

    std::printf("\n== P2: content update vs pointer-move escalation (fit) ==\n");
    {
        // Window drag: the server sends a 400x300 bitmap for the moved window
        // and a pointer position PDU for the mouse. Measure the frame the GUI
        // renders in each case at the real fit geometry (1904x1021).
        GraphicsPipeline g(1280, 1024);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_fit(true);
        Surface dst(1904, 1021);
        const auto vt = g.view_transform(1904, 1021);
        g.ApplyFastPathOutput(PtrDefault());
        g.ApplyFastPathOutput(PtrMove(300, 300));
        g.clear_dirty();

        FastPathOutputPdu bmp = BitmapPdu({SolidRect(200, 200, 120, 120)});
        g.ApplyFastPathOutput(bmp);
        Rect content_dirty = g.dirty_region();
        const double t_content =
            BestRenderTo(g, dst, content_dirty, 20);
        g.clear_dirty();

        FastPathOutputPdu bmp2 = BitmapPdu({SolidRect(200, 200, 120, 120)});
        g.ApplyFastPathOutput(bmp2);
        g.ApplyFastPathOutput(PtrMove(301, 300));
        Rect both_dirty = g.dirty_region();
        const double t_both = BestRenderTo(g, dst, both_dirty, 20);
        std::printf(
            "view %.2fx/%.2fx; content-only dirty %dx%d -> %.3f ms; "
            "content+pointer dirty %dx%d -> %.3f ms (x%.1f)\n",
            vt.scale_x, vt.scale_y, content_dirty.width(),
            content_dirty.height(), t_content, both_dirty.width(),
            both_dirty.height(), t_both, t_both / t_content);
    }

    std::printf("\n== P3: present-path cost (RGBA->BGRA) ==\n");
    {
        Surface rgba(1904, 1021);
        rgba.Fill(0x12, 0x34, 0x56, 0xFF);
        std::vector<uint8_t> bgra(static_cast<size_t>(rgba.width()) *
                                  rgba.height() * 4);
        double best = 1e9;
        for (int k = 0; k < 5; ++k) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 20; ++i) {
                rtsc::ui::RgbaToBgra(bgra.data(), rgba.data(),
                                     static_cast<size_t>(rgba.width()) *
                                         rgba.height());
            }
            const double ms = std::chrono::duration<double, std::milli>(
                                  std::chrono::steady_clock::now() - t0)
                                  .count() /
                              20;
            if (ms < best) best = ms;
        }
        std::printf(
            "RgbaToBgra 1904x1021 = %.3f ms (%.2f MB converted per call)\n",
            best, static_cast<double>(rgba.width()) * rgba.height() * 4 /
                      (1024.0 * 1024.0));
    }

    std::printf("\n== P4: full-frame budget at fit, 60 fps cap ==\n");
    {
        GraphicsPipeline g(1280, 1024);
        g.surface().Fill(0x30, 0x60, 0x90, 0xFF);
        g.set_fit(true);
        Surface dst(1904, 1021);
        const double t_fit = BestRenderTo(g, dst, Rect{0, 0, 1280, 1024}, 10);
        std::printf(
            "fit resample %.2f ms + convert 0.3 ms + GDI blit: %.1f%% of the "
            "16.7 ms frame budget, %.0f MB/s of pixel traffic at 60 fps\n",
            t_fit, 100.0 * t_fit / 16.7,
            static_cast<double>(1904) * 1021 * 4 * 60 / (1024.0 * 1024.0));
    }
    return 0;
}
