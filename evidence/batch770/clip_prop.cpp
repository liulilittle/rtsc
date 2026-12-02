// Property test: ScaleSurfaceClipped on the real geometry must equal the
// corresponding window of a full ScaleSurface, for every clip origin/length
// combination (including origins that land mid source column / mid tap band).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "resample.h"
using namespace rtsc::client::detail;

int main() {
    const int sw = 1280, sh = 1024, dw = 1904, dh = 1021;
    std::vector<uint8_t> src(static_cast<size_t>(sw) * sh * 4);
    uint32_t s = 0x9e3779b9u;
    for (size_t i = 0; i < src.size(); ++i) { s = s * 1664525u + 1013904223u; src[i] = static_cast<uint8_t>(s >> 24); }
    std::vector<uint8_t> full(static_cast<size_t>(dw) * dh * 4, 0);
    ScaleRect r; r.sw=sw; r.sh=sh; r.dw=dw; r.dh=dh; r.x1=dw; r.y1=dh;
    ResampleArea(src.data(), r, full.data(), dw);

    int checks = 0, bad = 0;
    const int xs[] = {0,1,2,5,17,341,950,1279,1280,1500,1902,1903};
    for (int x0 : xs) {
        for (int len : {1, 2, 7, 64, 513}) {
            int x1 = x0 + len > dw ? dw : x0 + len;
            if (x0 >= dw) continue;
            std::vector<uint8_t> part(static_cast<size_t>(dw) * dh * 4, 0x5A);
            ScaleRect c = r; c.x0 = x0; c.y0 = 0; c.y1 = dh; c.x1 = x1;
            ResampleArea(src.data(), c, part.data(), dw);
            for (int y = 0; y < dh; ++y) {
                for (int x = x0; x < x1; ++x) {
                    ++checks;
                    const size_t off = (static_cast<size_t>(y) * dw + x) * 4;
                    if (std::memcmp(part.data() + off, full.data() + off, 4) != 0) ++bad;
                }
            }
            // nothing outside the clip may be written
            for (int y = 0; y < dh; ++y) {
                for (int x = 0; x < dw; ++x) {
                    if (x >= x0 && x < x1) continue;
                    const size_t off = (static_cast<size_t>(y) * dw + x) * 4;
                    if (part[off] != 0x5A) ++bad;
                }
            }
        }
    }
    std::printf("x-clip checks=%d bad=%d\n", checks, bad);

    // y clip windows on the same geometry (this is where the verbatim-row
    // shortcut and the two-tap bands alternate).
    checks = 0;
    for (int y0 : {0,1,2,3,4,500,1019,1020}) {
        for (int len : {1,2,3,17,521}) {
            int y1 = y0 + len > dh ? dh : y0 + len;
            if (y0 >= dh) continue;
            std::vector<uint8_t> part(static_cast<size_t>(dw) * dh * 4, 0x5A);
            ScaleRect c = r; c.x0 = 0; c.x1 = dw; c.y0 = y0; c.y1 = y1;
            ResampleArea(src.data(), c, part.data(), dw);
            for (int y = y0; y < y1; ++y)
                for (int x = 0; x < dw; ++x) {
                    ++checks;
                    const size_t off = (static_cast<size_t>(y) * dw + x) * 4;
                    if (std::memcmp(part.data() + off, full.data() + off, 4) != 0) ++bad;
                }
        }
    }
    std::printf("y-clip checks=%d bad=%d\n", checks, bad);
    return bad == 0 ? 0 : 1;
}
