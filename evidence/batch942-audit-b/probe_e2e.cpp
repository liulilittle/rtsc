// batch942 audit B, probe 15: AI-1's three补强 (A/B/C) and the two evidence
// differences, supplied as measurements rather than assertions.
//  A) R14 end-to-end: banded ScaleSurfaceClipped + bar fill + RgbaToBgra.
//  B) "dirty covers painted" is vacuously true in the product (coarse).
//  R12) both baselines: 1-D separation (AI-1) vs 2-D diagonal (mine).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/proto/output.h"
#include "rtsc/ui/surface.h"

using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::client::ScaleSurfaceClipped;
using rtsc::client::ViewTransform;
using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdate;
using rtsc::proto::FastPathUpdateCode;
using rtsc::ui::RgbaToBgra;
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

void Bars(const ViewTransform& vt, Surface& dst) {
    // Mirrors RenderTo's clear_if_hit: the four bands outside the image.
    const int w = dst.width();
    const int h = dst.height();
    if (vt.x > 0) dst.FillRect(0, 0, vt.x, h, 0, 0, 0, 255);
    if (vt.x + vt.width < w) {
        dst.FillRect(vt.x + vt.width, 0, w - (vt.x + vt.width), h, 0, 0, 0, 255);
    }
    if (vt.y > 0) dst.FillRect(vt.x, 0, vt.width, vt.y, 0, 0, 0, 255);
    if (vt.y + vt.height < h) {
        dst.FillRect(vt.x, vt.y + vt.height, vt.width,
                     h - (vt.y + vt.height), 0, 0, 0, 255);
    }
}

double BestEndToEnd(const Surface& src, Surface& dst, const ViewTransform& vt,
                    int threads, int reps) {
    std::vector<uint8_t> bgra(static_cast<size_t>(dst.width()) * dst.height() *
                              4);
    double best = 1e9;
    for (int k = 0; k < 3; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) {
            if (threads <= 1) {
                ScaleSurfaceClipped(src, dst, vt, 0, vt.y, dst.width(),
                                    vt.y + vt.height);
            } else {
                std::vector<std::thread> pool;
                pool.reserve(static_cast<size_t>(threads));
                for (int b = 0; b < threads; ++b) {
                    const int y0 = vt.y + b * vt.height / threads;
                    const int y1 = vt.y + (b + 1) * vt.height / threads;
                    pool.emplace_back([&, y0, y1] {
                        ScaleSurfaceClipped(src, dst, vt, 0, y0, dst.width(),
                                            y1);
                    });
                }
                for (auto& t : pool) t.join();
            }
            Bars(vt, dst);
            RgbaToBgra(bgra.data(), dst.data(),
                       static_cast<size_t>(dst.width()) * dst.height());
        }
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - t0)
                              .count() /
                          reps;
        if (ms < best) best = ms;
    }
    return best;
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

}  // namespace

int main() {
    std::printf("== A) R14 END-TO-END: banded resample + bars + RgbaToBgra ==\n");
    struct C {
        int sw, sh, dw, dh;
        const char* label;
    } cases[] = {
        {1920, 1080, 1904, 1021, "1080p maximized"},
        {2560, 1440, 2544, 1381, "1440p maximized"},
        {1920, 1200, 1904, 1021, "1920x1200 -> 1080p"},
        {1280, 1024, 1904, 1021, "1280x1024 windowed (worst)"},
    };
    for (const C& c : cases) {
        Surface src(static_cast<uint16_t>(c.sw), static_cast<uint16_t>(c.sh));
        src.Fill(0x30, 0x60, 0x90, 0xFF);
        Surface dst(static_cast<uint16_t>(c.dw), static_cast<uint16_t>(c.dh));
        const ViewTransform vt = EqualFit(c.sw, c.sh, c.dw, c.dh);
        std::printf("%s  s=%.4f dest=%dx%d bars=(%d,%d)\n", c.label, vt.scale,
                    vt.width, vt.height, vt.x, vt.y);
        for (int t : {1, 2, 4, 8}) {
            const double ms = BestEndToEnd(src, dst, vt, t, t == 1 ? 6 : 4);
            std::printf("  e2e threads=%-2d %7.3f ms  %s\n", t, ms,
                        ms < 16.7 ? "R14 PASS" : "R14 FAIL");
        }
        std::printf(
            "  NOTE: DrawCursor (graphics.cpp:2361) is 12x19 px, sub-0.01 ms; "
            "GDI blit is PresentRect's BitBlt, not measurable headlessly.\n");
    }

    std::printf(
        "\n== B) does dirty cover painted? (product coarse vs no-coarse) ==\n");
    {
        // Product: a 1px pointer move sets coarse -> dirty == whole surface, so
        // "dirty covers painted" is trivially true and cannot discriminate.
        GraphicsPipeline g(1920, 1080);
        g.clear_dirty();
        FastPathUpdate def;
        def.code = FastPathUpdateCode::kPtrDefault;
        FastPathOutputPdu pd;
        pd.updates.push_back(def);
        g.ApplyFastPathOutput(pd);
        g.ApplyFastPathOutput([] {
            FastPathUpdate u;
            u.code = FastPathUpdateCode::kPtrPosition;
            u.data = {0x40, 0x03, 0xF4, 0x01};  // (832, 500)
            FastPathOutputPdu p;
            p.updates.push_back(u);
            return p;
        }());
        g.clear_dirty();
        g.ApplyFastPathOutput([] {
            FastPathUpdate u;
            u.code = FastPathUpdateCode::kPtrPosition;
            u.data = {0x41, 0x03, 0xF4, 0x01};  // (833, 500)
            FastPathOutputPdu p;
            p.updates.push_back(u);
            return p;
        }());
        const Rect d = g.dirty_region();
        const bool full = d.left == 0 && d.top == 0 && d.right == 1920 &&
                          d.bottom == 1080;
        std::printf(
            "product 1px move: dirty=(%d,%d,%d,%d) full_surface=%d -> "
            "dirty_covers_painted is VACUOUSLY true (%s)\n",
            d.left, d.top, d.right, d.bottom, full ? 1 : 0,
            full ? "guard needed" : "guard meaningful");
        std::printf(
            "ASSERT dirty_covers_painted_is_discriminating: %s "
            "(product version is a false-green assertion)\n",
            full ? "FAIL(fake-green)" : "PASS");
    }

    std::printf("\n== R12) both baselines for the same 'far apart' update ==\n");
    {
        std::printf(
            "baseline A (AI-1, 1-D separation d, horizontal): (d+64)*64\n");
        for (int d : {100, 163, 320, 1920}) {
            const double amp = static_cast<double>(d + 64) * 64.0 / 8192.0;
            std::printf("  d=%-5d amp=%5.2fx\n", d, amp);
        }
        std::printf(
            "baseline B (AI-2, 2-D diagonal placement dy also spans): "
            "(dx+64)*(dy+64)\n");
        for (int dx : {320, 1736}) {
            const int dy = dx == 320 ? 0 : 1016;
            const double amp = static_cast<double>(dx + 64) * (dy + 64) / 8192.0;
            std::printf("  dx=%-5d dy=%-5d amp=%7.2fx\n", dx, dy, amp);
        }
        // Both measured through the shipped pipeline, not formula-only:
        GraphicsPipeline g(1920, 1080);
        for (auto pr : {std::pair<int, int>{320, 0}, std::pair<int, int>{1736, 1016}}) {
            g.clear_dirty();
            g.ApplyFastPathOutput(
                BitmapPdu({SolidRect(0, 0, 64, 64), SolidRect(pr.first, pr.second, 64, 64)}));
            const Rect d = g.dirty_region();
            const double amp = static_cast<double>(d.width()) * d.height() / 8192.0;
            std::printf("  measured (dx=%d,dy=%d): dirty=%dx%d amp=%.2fx\n",
                        pr.first, pr.second, d.width(), d.height(), amp);
        }
        std::printf(
            "CONCLUSION: both baselines are correct for their own placement; "
            "the contract MUST pin the baseline (e.g. '1-D separation d, "
            "bbox/dirty-union-ideal').\n");
    }
    return 0;
}
