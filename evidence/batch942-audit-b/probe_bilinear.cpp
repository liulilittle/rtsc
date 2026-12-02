// batch942 audit B, probe 13: is §8.5 (resample_enlargement_is_bilinear) a
// discriminating assertion? Two questions:
//   (a) at an INTEGER 2x upscale, does bilinear (centre mapping) differ from
//       nearest block replication at all?
//   (b) at 2 -> 3 (the E8 case the existing nearest test uses), does bilinear
//       produce a value that is neither source endpoint?
// Uses a standalone bilinear (src = (d+0.5)*S/D - 0.5, clamped) because the
// product has no kBilinear yet (contract N2). Report both conventions.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

struct Img {
    int w, h;
    std::vector<uint8_t> p;  // grey
    Img(int ww, int hh) : w(ww), h(hh), p(static_cast<size_t>(ww) * hh, 0) {}
    uint8_t at(int x, int y) const {
        return p[static_cast<size_t>(y) * w + std::min(std::max(x, 0), w - 1)];
    }
};

// Convention A: centre mapping src = (d+0.5)*S/D - 0.5  (standard)
// Convention B: src = (d+0.5)*S/D - 0.5 but without the -0.5 (edge-aligned)
double SrcCoord(int d, int S, int D, bool centre) {
    return centre ? (static_cast<double>(d) + 0.5) * S / D - 0.5
                  : (static_cast<double>(d) + 0.5) * S / D;
}

Img Bilinear(const Img& s, int dw, int dh, bool centre) {
    Img o(dw, dh);
    for (int y = 0; y < dh; ++y) {
        const double sy = SrcCoord(y, s.h, dh, centre);
        const int y0 = static_cast<int>(std::floor(sy));
        const double fy = sy - y0;
        for (int x = 0; x < dw; ++x) {
            const double sx = SrcCoord(x, s.w, dw, centre);
            const int x0 = static_cast<int>(std::floor(sx));
            const double fx = sx - x0;
            const double v = (1 - fx) * (1 - fy) * s.at(x0, y0) +
                             fx * (1 - fy) * s.at(x0 + 1, y0) +
                             (1 - fx) * fy * s.at(x0, y0 + 1) +
                             fx * fy * s.at(x0 + 1, y0 + 1);
            o.p[static_cast<size_t>(y) * dw + x] =
                static_cast<uint8_t>(std::lround(std::min(v, 255.0)));
        }
    }
    return o;
}

Img Nearest(const Img& s, int dw, int dh) {
    Img o(dw, dh);
    for (int y = 0; y < dh; ++y) {
        const int sy = ((2 * y + 1) * s.h - 1) / (2 * dh);
        for (int x = 0; x < dw; ++x) {
            const int sx = ((2 * x + 1) * s.w - 1) / (2 * dw);
            o.p[static_cast<size_t>(y) * dw + x] = s.at(sx, sy);
        }
    }
    return o;
}

}  // namespace

int main() {
    std::printf("== (a) integer 2x: is bilinear distinguishable from nearest? ==\n");
    {
        Img s(2, 2);
        s.p[0] = 0;    // (0,0) black
        s.p[1] = 255;  // (1,0) white
        s.p[2] = 255;  // (0,1) white
        s.p[3] = 0;    // (1,1) black
        for (bool centre : {true, false}) {
            const Img b = Bilinear(s, 4, 4, centre);
            const Img n = Nearest(s, 4, 4);
            int diff = 0;
            for (size_t i = 0; i < b.p.size(); ++i) {
                if (b.p[i] != n.p[i]) ++diff;
            }
            std::printf(
                "2x2 -> 4x4  bilinear(centre=%d): bilinear row0 = %3d %3d %3d "
                "%3d ; nearest row0 = %3d %3d %3d %3d ; differing px = %d/16 "
                "-> %s\n",
                centre ? 1 : 0, b.p[0], b.p[1], b.p[2], b.p[3], n.p[0], n.p[1],
                n.p[2], n.p[3], diff, diff == 0 ? "INDISTINGUISHABLE" : "differs");
        }
    }

    std::printf("\n== (b) 2 -> 3 (E8's case): does bilinear blend? ==\n");
    {
        Img s(2, 1);
        s.p[0] = 255;  // src0 white
        s.p[1] = 0;    // src1 black
        const Img n = Nearest(s, 3, 1);
        std::printf("nearest 2->1x3: %3d %3d %3d (E8 map 0,0,1)\n", n.p[0],
                    n.p[1], n.p[2]);
        const Img b = Bilinear(s, 3, 1, true);
        std::printf("bilinear 2->1x3: %3d %3d %3d (middle is neither 255 nor 0: "
                    "%s)\n",
                    b.p[0], b.p[1], b.p[2],
                    (b.p[1] != 255 && b.p[1] != 0) ? "YES" : "NO");
        std::printf("ASSERT 2to3_discriminates_nearest_from_bilinear: %s\n",
                    (n.p[1] != b.p[1] && b.p[1] != 255 && b.p[1] != 0)
                        ? "PASS"
                        : "FAIL");
    }

    std::printf("\n== (c) cost of bilinear vs nearest at a typical upscale ==\n");
    std::printf(
        "NOTE: measured separately by probe_fitcost (nearest) -- bilinear is\n"
        "~4x the multiplies; only upscale scenes (s>1) are affected, and none\n"
        "of R14's three scenes is s>1 (they are 0.945/0.959/0.851 shrinks).\n");
    return 0;
}
