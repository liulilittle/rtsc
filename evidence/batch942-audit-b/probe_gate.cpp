// batch942 audit B, probe 14: two round-2 assertions that were stated without
// a red probe. This file supplies them (or retracts them).
//
// Part 1 (R11): is "<2000 px per 1px pointer move" reachable for a NON-default
//   cursor? Isolates the cursor rectangles with the no-coarse mutant
//   (mut_graphics.obj), because the product's coarse_dirty hides them.
// Part 2 (R9): if the equal-fit implementation reuses the zoom path's
//   "round the integer size, then recompute scale_x/scale_y" idiom
//   (view.cpp:101-108), does |sx-sy| stay under the contract's 1e-9?
#include <cmath>
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/proto/output.h"
#include "rtsc/ui/surface.h"

using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdate;
using rtsc::proto::FastPathUpdateCode;

namespace {

// A square 16bpp colour pointer with a zero hotspot.
void SendColorPointer(GraphicsPipeline& g, int w, int h) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPointer;
    std::vector<uint8_t> d;
    auto u16 = [&d](uint16_t v) {
        d.push_back(static_cast<uint8_t>(v));
        d.push_back(static_cast<uint8_t>(v >> 8));
    };
    const size_t xor_stride = ((static_cast<size_t>(16) * w + 7) / 8 + 1) & ~1u;
    const size_t and_stride = ((static_cast<size_t>(w) + 7) / 8 + 1) & ~1u;
    u16(16);  // xorBpp
    u16(0);   // cacheIndex
    u16(0);
    u16(0);  // hotspot
    u16(static_cast<uint16_t>(w));
    u16(static_cast<uint16_t>(h));
    u16(static_cast<uint16_t>(and_stride * h));
    u16(static_cast<uint16_t>(xor_stride * h));
    d.insert(d.end(), xor_stride * h, 0x00);  // XOR: black
    d.insert(d.end(), and_stride * h, 0x00);  // AND: opaque
    u.data = d;
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    g.ApplyFastPathOutput(p);
}

void PtrDefault(GraphicsPipeline& g) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPtrDefault;
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    g.ApplyFastPathOutput(p);
}

void MovePointer(GraphicsPipeline& g, int x, int y) {
    FastPathUpdate u;
    u.code = FastPathUpdateCode::kPtrPosition;
    u.data = {static_cast<uint8_t>(x & 0xFF), static_cast<uint8_t>(x >> 8),
              static_cast<uint8_t>(y & 0xFF), static_cast<uint8_t>(y >> 8)};
    FastPathOutputPdu p;
    p.flags = 0;
    p.updates.push_back(u);
    g.ApplyFastPathOutput(p);
}

void Part1(int w, int h) {
    GraphicsPipeline g(1920, 1080);
    g.surface().Fill(0, 0, 0, 0xFF);
    PtrDefault(g);
    SendColorPointer(g, w, h);  // this update is coarse; clear it below
    MovePointer(g, 800, 500);
    g.clear_dirty();
    MovePointer(g, 801, 500);  // 1 px move, same size
    const Rect d = g.dirty_region();
    const long long area = static_cast<long long>(d.width()) * d.height();
    std::printf(
        "cursor %dx%d + 1px move: dirty=(%d,%d,%d,%d) area=%lld  "
        "<2000? %s\n",
        w, h, d.left, d.top, d.right, d.bottom, area,
        area < 2000 ? "YES" : "NO");
    std::printf("  ASSERT pointer_move_dirty_below_2000: %s\n",
                area < 2000 ? "PASS" : "FAIL");
}

}  // namespace

int main() {
    std::printf("== Part 1 (R11): pointer-move dirty by cursor size ==\n");
    std::printf(
        "NOTE: linked against mut_graphics.obj (coarse removed) so the cursor\n"
        "rectangles are visible; the shipped product marks the whole surface\n"
        "instead (probe_perf P1: 2,073,600 px).\n\n");
    Part1(12, 19);   // default arrow
    Part1(32, 32);   // typical app cursor
    Part1(64, 64);   // large cursor
    Part1(128, 128); // very large / magnified cursor

    std::printf("\n== Part 2 (R9): naive equal-fit that re-rounds the size ==\n");
    std::printf(
        "Simulating the zoom idiom (view.cpp:101-108) applied to fit:\n"
        "  s = min(dw/sw, dh/sh); w = lround(sw*s); h = lround(sh*s);\n"
        "  sx = w/sw; sy = h/sh\n");
    struct C {
        int sw, sh, dw, dh;
        const char* label;
    } cases[] = {
        {1280, 1024, 1904, 1021, "1280x1024 -> 1904x1021"},
        {1920, 1080, 1904, 1021, "1080p -> 1904x1021"},
        {2560, 1440, 2544, 1381, "1440p -> 2544x1381"},
        {1920, 1200, 1904, 1021, "1920x1200 -> 1904x1021"},
    };
    int fails = 0;
    for (const C& c : cases) {
        const double s = std::min(static_cast<double>(c.dw) / c.sw,
                                  static_cast<double>(c.dh) / c.sh);
        const int w = static_cast<int>(std::lround(c.sw * s));
        const int h = static_cast<int>(std::lround(c.sh * s));
        const double sx = static_cast<double>(w) / c.sw;
        const double sy = static_cast<double>(h) / c.sh;
        const double err = std::fabs(sx - sy);
        if (err >= 1e-9) ++fails;
        std::printf("%-26s s=%.9f size=%dx%d sx=%.9f sy=%.9f |sx-sy|=%.3e %s\n",
                    c.label, s, w, h, sx, sy, err,
                    err < 1e-9 ? "PASS" : "FAIL(>1e-9)");
    }
    std::printf("ASSERT recomputed_equal_fit_meets_1e-9: %s (%d/%d fail)\n",
                fails == 0 ? "PASS" : "FAIL", fails, 4);
    std::printf(
        "NOTE: the CURRENT fit branch returns before the recompute "
        "(view.cpp:82-97), so this is a HAZARD for the proposed fix, not a "
        "current product defect.\n");
    return 0;
}
