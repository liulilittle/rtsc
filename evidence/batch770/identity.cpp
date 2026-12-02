#include <cstdint>
#include <cstdio>
int main() {
    // R1 = round_half_up(sw*A, sw*sh) as the shipped generic path computes it;
    // R2 = round_half_up(A, sh) as the single-tap path proposes. A is bounded by
    // 255*sh because the y weights sum to sh.
    long long bad = 0, checked = 0;
    const int shs[] = {1,2,3,5,31,32,33,37,100,255,1000,1021,1022,1024,1080,1081,1075,1904,2160,4095,4096,8191,8192,65535};
    const int sws[] = {1,2,3,4,7,8,16,17,100,511,512,1021,1280,1904,2048,3840,4096,8192,65535};
    for (int sh : shs) {
        for (int sw : sws) {
            const uint64_t total = static_cast<uint64_t>(sw) * sh;
            const uint64_t hi = 255ULL * sh;
            for (uint64_t A = 0; A <= hi; ++A) {
                const uint64_t r1 = (sw * A + total / 2) / total;
                const uint64_t r2 = (A + static_cast<uint64_t>(sh) / 2) / sh;
                ++checked;
                if (r1 != r2) {
                    if (bad < 5) std::printf("BAD sw=%d sh=%d A=%llu r1=%llu r2=%llu\n", sw, sh,
                        static_cast<unsigned long long>(A), static_cast<unsigned long long>(r1), static_cast<unsigned long long>(r2));
                    ++bad;
                }
            }
        }
    }
    std::printf("checked=%lld bad=%lld\n", checked, bad);
    return 0;
}
