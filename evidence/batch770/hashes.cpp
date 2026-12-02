#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "resample.h"
using namespace rtsc::client::detail;
static uint64_t Fnv(const std::vector<uint8_t>& v) {
    uint64_t h = 1469598103934665603ULL;
    for (uint8_t b : v) { h ^= b; h *= 1099511628211ULL; }
    return h;
}
int main() {
    struct C { int sw, sh, dw, dh; };
    static const C cases[] = {
        {1280,1024,1904,1021},{1280,1024,1904,1022},{1280,1024,1904,1024},
        {1920,1080,1536,864},{3840,2160,1536,864},{1280,1024,1904,1524},
        {1920,1080,2560,1075},{37,23,51,31},{8,11,8,5},{5,1,4,1},
        {16,8,8,4},{2,2,1,1},{1,200,1,38},{3,3,7,2},{3839,2159,1901,1077},
        {100,100,101,99},{1024,1024,1023,1023},{41,37,7,5},{8192,1,17,1},
        {1,8192,1,8192},{4096,4096,2048,2048},
    };
    for (const C& c : cases) {
        std::vector<uint8_t> src(static_cast<size_t>(c.sw) * c.sh * 4);
        uint32_t s = 0x12345678u;
        for (size_t i = 0; i < src.size(); ++i) { s = s * 1664525u + 1013904223u; src[i] = static_cast<uint8_t>(s >> 24); }
        std::vector<uint8_t> dst(static_cast<size_t>(c.dw) * c.dh * 4, 0xCD);
        ScaleRect r; r.sw=c.sw; r.sh=c.sh; r.dw=c.dw; r.dh=c.dh; r.x1=c.dw; r.y1=c.dh;
        ResampleArea(src.data(), r, dst.data(), c.dw);
        std::printf("%5d %5d -> %5d %5d  %016llx\n", c.sw, c.sh, c.dw, c.dh,
                    static_cast<unsigned long long>(Fnv(dst)));
    }
    // clip variants on the real geometry
    {
        std::vector<uint8_t> src(1280*1024*4); for (size_t i=0;i<src.size();++i) src[i]=static_cast<uint8_t>(i*2654435761u>>24);
        for (int y0 : {0, 3, 517, 1020}) for (int y1 : {y0+1, 1021}) {
            if (y1 > 1021) continue;
            for (int x0 : {0, 1, 950, 1903}) {
                int x1 = x0 + 1 <= 1904 ? x0 + 1 : 1904;
                std::vector<uint8_t> dst(1904*1021*4, 0);
                ScaleRect r; r.sw=1280; r.sh=1024; r.dw=1904; r.dh=1021; r.x0=x0; r.y0=y0; r.x1=x1; r.y1=y1;
                ResampleArea(src.data(), r, dst.data(), 1904);
                std::printf("clip %4d %4d %4d %4d  %016llx\n", x0, y0, x1, y1, static_cast<unsigned long long>(Fnv(dst)));
            }
        }
    }
    return 0;
}
