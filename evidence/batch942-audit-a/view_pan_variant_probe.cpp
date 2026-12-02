// R15 fix/mutation discriminator.
//
// Builds against one of:
//   variants/view_pan_fix.cpp         (carries a clamped pan origin)
//   variants/view_pan_mut_no_pan.cpp  (ignores the requested pan: the mutation)
//
// The probe asserts BOTH directions, so a mutation that is accidentally green
// fails here instead of passing silently:
//   fix  : requested pan (-1280,-1024) at 2x -> far corner reachable
//   mut  : same request -> origin still pinned, far corner unreachable
//
// Exit 0 only when the compiled variant behaves as expected for its kind,
// selected by RTSC_EXPECT=fix|mut.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_MSC_VER)
#pragma warning(disable : 4996)  // getenv: evidence probe, not ship code
#endif

#include "rtsc/client/view.h"

namespace rtsc::client {
ViewTransform ComputeViewTransformPanned(int src_w, int src_h, int dst_w,
                                        int dst_h, double zoom, bool fit,
                                        int pan_x, int pan_y);
}

using namespace rtsc::client;

int main() {
    const char* expect = std::getenv("RTSC_EXPECT");
    const bool want_fix = (expect != nullptr && std::strcmp(expect, "fix") == 0);
    std::printf("== R15 variant probe: expect=%s ==\n",
                expect != nullptr ? expect : "(unset)");

    const int sw = 1280;
    const int sh = 1024;
    const int dw = 1280;
    const int dh = 1024;

    // Product reference: no pan argument exists at all.
    const ViewTransform prod = ComputeViewTransform(sw, sh, dw, dh, 2.0, false);
    std::printf("P1 product      vt=(%d,%d) %dx%d\n", prod.x, prod.y, prod.width,
                prod.height);

    // Pan to the bottom-right quadrant of the 2x image.
    const ViewTransform panned = ComputeViewTransformPanned(
        sw, sh, dw, dh, 2.0, false, -1280, -1024);
    std::printf("P2 panned       vt=(%d,%d) %dx%d\n", panned.x, panned.y,
                panned.width, panned.height);

    int rx = 0;
    int ry = 0;
    MapViewportPoint(panned, sw, sh, dw - 1, dh - 1, rx, ry);
    const bool far_corner = (rx >= sw - 1 && ry >= sh - 1);
    std::printf("P3 bottom-right viewport pixel -> source (%d,%d) "
                "far_corner_reachable=%d\n",
                rx, ry, far_corner ? 1 : 0);

    // The pan must not expose bars: the image still covers the viewport.
    const bool covers = (panned.x <= 0 && panned.y <= 0 &&
                         panned.x + panned.width >= dw &&
                         panned.y + panned.height >= dh);
    std::printf("P4 covers_viewport=%d (no bars introduced by pan)\n",
                covers ? 1 : 0);

    const bool pan_effect = (panned.x != prod.x || panned.y != prod.y);
    std::printf("P5 pan_changes_origin=%d\n", pan_effect ? 1 : 0);

    if (want_fix) {
        const bool ok = far_corner && covers && pan_effect;
        std::printf("R15_FIX %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
    // Expect the mutation: it must NOT satisfy R15.
    const bool ok = !far_corner && !pan_effect;
    std::printf("R15_MUT %s (mutation rejected as required)\n",
                ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
