// batch942 audit B, probe 11: R9's "aspect error < 1e-9" gate versus integer
// destination rounding. Uses the equal-ratio ComputeViewTransform from
// mut_view_fit.obj (owner decision A), so the numbers are the post-fix ones.
#include <cmath>
#include <cstdio>

#include "rtsc/client/view.h"

using rtsc::client::ComputeViewTransform;

int main() {
    struct Case {
        int sw, sh, dw, dh;
        const char* label;
    } cases[] = {
        {1280, 1024, 1904, 1021, "real machine 1280x1024 -> 1904x1021"},
        {1920, 1080, 1904, 1021, "1080p maximized (client 1904x1021)"},
        {2560, 1440, 2544, 1381, "1440p maximized (client 2544x1381)"},
    };
    for (const Case& c : cases) {
        const auto vt = ComputeViewTransform(c.sw, c.sh, c.dw, c.dh, 1.0, true);
        const double err = std::fabs(vt.scale_x - vt.scale_y);
        std::printf(
            "%-44s scale=%.9f dest=%dx%d at (%d,%d) sx=%.9f sy=%.9f "
            "|sx-sy|=%.3e\n",
            c.label, vt.scale, vt.width, vt.height, vt.x, vt.y, vt.scale_x,
            vt.scale_y, err);
        std::printf("  ASSERT aspect_error_below_1e-9: %s (bound=%.3e)\n",
                    err < 1e-9 ? "PASS" : "FAIL", err);
        // What a *one-destination-pixel* rounding bound would allow:
        const double px_bound = 1.0 / static_cast<double>(
                                          c.sw < c.sh ? c.sw : c.sh);
        std::printf("  one-pixel rounding bound = %.3e -> %s\n", px_bound,
                    err <= px_bound ? "within" : "EXCEEDED");
    }
    return 0;
}
