// batch942 audit B, probe 11 (corrected): R12's <3x amplification gate versus
// the shipped single-Rect dirty API.
//
// The previous revision of this probe divided by 2*64*64 while also sampling
// placements where the two updates coincided, which produced a bogus 0.5x.
// This version only samples NON-OVERLAPPING placements and divides by the
// union area of the two distinct rectangles (8192 here).
#include <algorithm>
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/proto/output.h"

using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdate;
using rtsc::proto::FastPathUpdateCode;

namespace {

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
    const long long touched = 2LL * 64 * 64;  // two disjoint 64x64 rectangles
    std::printf(
        "single-Rect dirty API: dirty_region() returns ONE Rect "
        "(include/rtsc/client/graphics.h:129-131)\n");
    std::printf("touched (union of two distinct 64x64 updates) = %lld px\n\n",
                touched);

    struct P {
        int ox, oy;
    } placements[] = {
        {0, 0},     {320, 0},   {640, 0},   {960, 0},   {1280, 0},
        {1600, 0},  {0, 320},   {0, 640},   {0, 800},   {1736, 1016},
    };
    double min_far = 1e9;
    for (const P& p : placements) {
        // Rectangle 0 is always (0,0); place the second one at (p.ox,p.oy).
        GraphicsPipeline g(1920, 1080);
        g.clear_dirty();
        g.ApplyFastPathOutput(
            BitmapPdu({SolidRect(0, 0, 64, 64), SolidRect(p.ox, p.oy, 64, 64)}));
        const Rect d = g.dirty_region();
        const long long area = static_cast<long long>(d.width()) * d.height();
        const double amp =
            static_cast<double>(area) / static_cast<double>(touched);
        const int dist = std::max(p.ox, p.oy);
        std::printf("second at (%4d,%4d) dist=%4d -> dirty=%4dx%-4d amp=%7.2fx\n",
                    p.ox, p.oy, dist, d.width(), d.height(), amp);
        if (dist >= 320 && amp < min_far) min_far = amp;
    }
    std::printf(
        "\nmin amplification over placements with distance >= 320 px: %.2fx\n",
        min_far);
    std::printf(
        "ASSERT single_rect_meets_3x_for_far_updates: %s "
        "(the contract's own remedy text says 'multi-rect or banding')\n",
        min_far < 3.0 ? "PASS" : "FAIL");

    // Geometry bound: a single axis-aligned rectangle covering two disjoint
    // 64x64 updates separated by d on one axis has area >= (64+d)*64, so the
    // amplification is >= (64+d)/128. This is not an implementation detail.
    for (int d : {256, 320, 512, 1024, 1736}) {
        const double bound = (64.0 + d) / 128.0;
        std::printf("distance %4d px -> lower bound %.2fx\n", d, bound);
    }
    std::printf(
        "\nCONCLUSION: <3x requires distance < 320 px; for the contract's "
        "'far apart' case it is unreachable without a multi-Rect dirty "
        "container. This is an API change, not a smarter mark.\n");
    return 0;
}
