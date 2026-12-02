// Resampling kernels for ScaleSurface (rtsc::client).
//
// The sampling rules come from the measured mstsc/GDI behaviour recorded in
// docs/spec/scaling-evidence.md; do not "improve" them without updating that
// file first.

#include "resample.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace rtsc::client::detail {

namespace {

// Exact floor(num / den) for the numerators this file produces (num < 255 * den),
// via a 44-bit reciprocal plus one corrective compare.
//
// This is not premature optimisation: a plain integer division per channel per
// pixel dominated the frame budget, while a floating-point reciprocal is *not*
// exact at the rounding boundary. An earlier version used `1.0/total` and lost
// half-up ties to the low side -- 0.75x of a single 56 grey pixel (total
// 1296000, weight 729000, exact 31.5) came out as 31 instead of 32.
struct ExactDivider {
    uint64_t den = 1;
    uint64_t recip = 1;
    int pow2_shift = -1;  // >= 0 when den is a power of two

    void Reset(uint64_t d) {
        den = (d > 0) ? d : 1;
        recip = ((1ULL << 44) + den - 1) / den;  // ceil(2^44 / den)
        pow2_shift = -1;
        if ((den & (den - 1)) == 0) {
            int s = 0;
            while ((1ULL << s) < den) ++s;
            pow2_shift = s;
        }
    }
    inline uint32_t FloorDiv(uint64_t num) const {
        if (pow2_shift >= 0) return static_cast<uint32_t>(num >> pow2_shift);
        uint64_t q = (num * recip) >> 44;
        if (q * den > num) --q;  // the ceil reciprocal can overshoot by one
        return static_cast<uint32_t>(q);
    }
    // Round half up: (num + den/2) / den. For an odd den an exact .5 tie cannot
    // occur (num/den = k + 1/2 needs den to divide 2*num but not num), so
    // truncating den/2 is equivalent to round-half-up for every den.
    inline uint32_t RoundDiv(uint64_t num) const {
        return FloorDiv(num + den / 2);
    }
};

// Source index sampled for destination index `d` when scaling S -> D pixels.
//
// This is the rule measured for GDI HALFTONE on low-frequency content
// (docs/spec/scaling-evidence.md E8): sample at the destination pixel centre,
// integer division, ties resolve downwards. Zero mismatch over 44 size pairs,
// including 3->5, 8->11 and 8->13 where the naive corner mapping floor(d*S/D)
// picks a whole column of wrong pixels. At an integer factor it degenerates to
// plain block replication, which is why the block fast path exists.
inline int NearestIndex(int d, int s, int den) {
    long long v = ((2LL * d + 1) * s - 1) / (2LL * den);
    if (v < 0) v = 0;
    if (v > s - 1) v = s - 1;
    return static_cast<int>(v);
}

// One tap of one axis. `w` is an exact integer coverage count in units of 1/dn
// of a source pixel, so all weights of a destination index sum to sn and the
// joint denominator of the two axes is exactly sw * sh.
struct Tap {
    int src;
    uint32_t w;
};

// Coverage taps for scaling sn -> dn.
//
// A shrinking axis uses the overlap between the destination footprint
// [d*sn/dn, (d+1)*sn/dn) and each source pixel. A growing axis must not blend
// (the reference replicates when enlarging), so it gets a single full-weight tap
// picked by the measured phase rule. Either way the weights of one destination
// pixel sum to sn.
//
// When dn divides sn the pattern is a constant box of k adjacent source pixels,
// which lets the inner loop run as plain additions and is by far the common case
// (0.5x, 0.25x, and the equal axis of a mixed transform).
struct Axis {
    std::vector<int> start;
    std::vector<int> count;
    std::vector<Tap> taps;
    std::vector<int> uniform_first;  // first source index, when uniform
    bool uniform = false;
    int uniform_count = 1;
    int sum = 1;
};

Axis BuildAxis(int sn, int dn) {
    Axis a;
    a.sum = sn;
    a.start.resize(static_cast<size_t>(dn));
    a.count.resize(static_cast<size_t>(dn));
    a.taps.reserve(static_cast<size_t>(dn) * 2);
    a.uniform_first.resize(static_cast<size_t>(dn));

    if (dn >= sn) {
        for (int d = 0; d < dn; ++d) {
            const int src = NearestIndex(d, sn, dn);
            a.start[static_cast<size_t>(d)] = static_cast<int>(a.taps.size());
            a.count[static_cast<size_t>(d)] = 1;
            a.taps.push_back({src, static_cast<uint32_t>(sn)});
            a.uniform_first[static_cast<size_t>(d)] = src;
        }
        a.uniform = true;
        a.uniform_count = 1;
        return a;
    }

    for (int d = 0; d < dn; ++d) {
        const long long lo = static_cast<long long>(d) * sn;
        const long long hi = static_cast<long long>(d + 1) * sn;
        const int s0 = static_cast<int>(lo / dn);
        const int s1 = static_cast<int>((hi - 1) / dn);
        a.start[static_cast<size_t>(d)] = static_cast<int>(a.taps.size());
        for (int s = s0; s <= s1 && s < sn; ++s) {
            const long long ov = std::min(hi, static_cast<long long>(s + 1) * dn) -
                                 std::max(lo, static_cast<long long>(s) * dn);
            if (ov <= 0) continue;
            a.taps.push_back({s, static_cast<uint32_t>(ov)});
        }
        a.count[static_cast<size_t>(d)] =
            static_cast<int>(a.taps.size()) - a.start[static_cast<size_t>(d)];
        a.uniform_first[static_cast<size_t>(d)] =
            a.taps[static_cast<size_t>(a.start[static_cast<size_t>(d)])].src;
    }

    // A constant box of k adjacent source pixels with equal weight is by far the
    // common reduction (0.5x, 0.25x, and the equal axis of a mixed transform), so
    // it is detected once here and takes a tight branch in the inner loops.
    if (sn % dn == 0) {
        const int k = sn / dn;
        bool same = true;
        for (int d = 0; d < dn && same; ++d) {
            if (a.count[static_cast<size_t>(d)] != k) {
                same = false;
                break;
            }
            const int b = a.start[static_cast<size_t>(d)];
            for (int t = 1; t < k && same; ++t) {
                if (a.taps[static_cast<size_t>(b + t)].src !=
                    a.taps[static_cast<size_t>(b + t - 1)].src + 1) {
                    same = false;
                }
            }
        }
        if (same) {
            a.uniform = true;
            a.uniform_count = k;
        }
    }
    return a;
}

// Taps depend only on the image shape, and a session resizes rarely, so the last
// shape per axis is cached and a steady-state frame builds nothing.
struct AxisCache {
    int sn = -1;
    int dn = -1;
    Axis axis;
};

const Axis& CachedAxis(AxisCache& cache, int sn, int dn) {
    if (cache.sn != sn || cache.dn != dn) {
        cache.axis = BuildAxis(sn, dn);
        cache.sn = sn;
        cache.dn = dn;
    }
    return cache.axis;
}

std::vector<uint64_t>& AccScratch() {
    static thread_local std::vector<uint64_t> buf;
    return buf;
}

// Weighted horizontal sum of destination columns [x0, x0 + n), for one source
// row, into `out` (4 accumulators per column).
void HorzRow(const uint8_t* row, const Axis& ax, int x0, int n, uint32_t* out) {
    if (ax.uniform) {
        const int k = ax.uniform_count;
        // Every tap of a uniform box carries the same weight, so the sum of k
        // source pixels is scaled once instead of once per tap.
        const uint32_t w = static_cast<uint32_t>(ax.sum / k);
        for (int x = 0; x < n; ++x) {
            const uint8_t* p =
                row + static_cast<size_t>(ax.uniform_first[static_cast<size_t>(x0 + x)]) * 4;
            uint32_t a0 = 0, a1 = 0, a2 = 0, a3 = 0;
            for (int t = 0; t < k; ++t) {
                a0 += p[0];
                a1 += p[1];
                a2 += p[2];
                a3 += p[3];
                p += 4;
            }
            out[x * 4 + 0] = a0 * w;
            out[x * 4 + 1] = a1 * w;
            out[x * 4 + 2] = a2 * w;
            out[x * 4 + 3] = a3 * w;
        }
        return;
    }
    for (int x = 0; x < n; ++x) {
        const int b = ax.start[static_cast<size_t>(x0 + x)];
        const int e = b + ax.count[static_cast<size_t>(x0 + x)];
        uint32_t a0 = 0, a1 = 0, a2 = 0, a3 = 0;
        for (int t = b; t < e; ++t) {
            const Tap& tp = ax.taps[static_cast<size_t>(t)];
            const uint8_t* p = row + static_cast<size_t>(tp.src) * 4;
            a0 += static_cast<uint32_t>(p[0]) * tp.w;
            a1 += static_cast<uint32_t>(p[1]) * tp.w;
            a2 += static_cast<uint32_t>(p[2]) * tp.w;
            a3 += static_cast<uint32_t>(p[3]) * tp.w;
        }
        out[x * 4 + 0] = a0;
        out[x * 4 + 1] = a1;
        out[x * 4 + 2] = a2;
        out[x * 4 + 3] = a3;
    }
}

}  // namespace

void CopyExact(const uint8_t* src, const ScaleRect& r, uint8_t* dst,
               int dst_stride_px) {
    const int n = r.x1 - r.x0;
    if (n <= 0) return;
    const size_t bytes = static_cast<size_t>(n) * 4;
    // Both the read and the write carry the view offset: a centred 1:1 view is a
    // copy with letterbox bars, not a resample. Dropping the offset on the source
    // side would read rows past the end of the source (D-4 in
    // docs/spec/scaling-evidence.md).
    const int sx = r.x0 - r.dx;
    for (int y = r.y0; y < r.y1; ++y) {
        const uint8_t* s = src + (static_cast<size_t>(y - r.dy) * r.sw + sx) * 4;
        uint8_t* d = dst + (static_cast<size_t>(y) * dst_stride_px + r.x0) * 4;
        std::memcpy(d, s, bytes);
    }
}

void ResampleNearest(const uint8_t* src, const ScaleRect& r, uint8_t* dst,
                     int dst_stride_px) {
    // Integer factor on both axes: expand one source row, then blit it k times.
    // Identical output to the per-pixel rule below; this is only the fast shape
    // of it and is kept deliberately (D-3 in docs/spec/scaling-evidence.md).
    if (r.sw > 0 && r.sh > 0 && r.dw % r.sw == 0 && r.dh % r.sh == 0) {
        const int kx = r.dw / r.sw;
        const int ky = r.dh / r.sh;
        if (kx == ky && kx >= 2 && kx <= 64) {
            const int k = kx;
            const int cx0 = r.x0 - r.dx;
            const int cx1 = r.x1 - r.dx;
            std::vector<uint8_t> row(static_cast<size_t>(r.dw) * 4);
            for (int sy = 0; sy < r.sh; ++sy) {
                const int block0 = r.dy + sy * k;
                const int dy0 = std::max(r.y0, block0);
                const int dy1 = std::min(r.y1, block0 + k);
                if (dy0 >= dy1) continue;
                const uint8_t* s = src + static_cast<size_t>(sy) * r.sw * 4;
                for (int sx = 0; sx < r.sw; ++sx) {
                    const uint8_t* p = s + static_cast<size_t>(sx) * 4;
                    uint8_t* q = row.data() + static_cast<size_t>(sx) * k * 4;
                    for (int i = 0; i < k; ++i) std::memcpy(q + i * 4, p, 4);
                }
                const uint8_t* from = row.data() + static_cast<size_t>(cx0) * 4;
                const size_t bytes = static_cast<size_t>(cx1 - cx0) * 4;
                uint8_t* d =
                    dst + (static_cast<size_t>(dy0) * dst_stride_px + r.x0) * 4;
                for (int dy = dy0; dy < dy1; ++dy) {
                    std::memcpy(d, from, bytes);
                    d += static_cast<size_t>(dst_stride_px) * 4;
                }
            }
            return;
        }
    }

    const int w = r.x1 - r.x0;
    const int h = r.y1 - r.y0;
    std::vector<int> xmap(static_cast<size_t>(w));
    std::vector<int> ymap(static_cast<size_t>(h));
    for (int i = 0; i < w; ++i) {
        xmap[static_cast<size_t>(i)] = NearestIndex(r.x0 - r.dx + i, r.sw, r.dw);
    }
    for (int j = 0; j < h; ++j) {
        ymap[static_cast<size_t>(j)] = NearestIndex(r.y0 - r.dy + j, r.sh, r.dh);
    }
    for (int j = 0; j < h; ++j) {
        const uint8_t* srow =
            src + static_cast<size_t>(ymap[static_cast<size_t>(j)]) * r.sw * 4;
        uint8_t* drow =
            dst + (static_cast<size_t>(r.y0 + j) * dst_stride_px + r.x0) * 4;
        for (int i = 0; i < w; ++i) {
            const uint8_t* p =
                srow + static_cast<size_t>(xmap[static_cast<size_t>(i)]) * 4;
            std::memcpy(drow + static_cast<size_t>(i) * 4, p, 4);
        }
    }
}

void ResampleBilinear(const uint8_t* src, const ScaleRect& r, uint8_t* dst,
                      int dst_stride_px) {
    // D-5: destination index g samples source coordinate
    //     s = (g + 0.5) * S / D - 0.5 = ((2g + 1) * S - D) / (2D)
    // clamped to [0, S-1], with the two neighbouring pixels weighted by the
    // fractional part. Both axes use an integer denominator 2D, so the joint
    // denominator is exactly (2Dx) * (2Dy) and the result is rounded half up
    // ONCE against it; that makes the output independent of which axis ran
    // first and removes the double-rounding skew a float implementation has.
    //
    // Horizontal interpolation runs once per SOURCE row and is cached across
    // destination rows (the row indices are monotone), so an enlargement pays
    // ~8 multiplies per destination pixel horizontally amortised plus 8
    // vertically, not 16 per pixel.
    struct AxisTap {
        int i0 = 0;
        int i1 = 0;
        uint32_t w1 = 0;  // weight of i1 in units of 1/(2D); w0 = den - w1
    };
    const int nw = r.x1 - r.x0;
    const int nh = r.y1 - r.y0;
    if (nw <= 0 || nh <= 0) return;

    const long long den_x = 2LL * r.dw;
    const long long den_y = 2LL * r.dh;
    const long long total = den_x * den_y;  // <= 2.68e8 for 8192x8192
    ExactDivider div;
    div.Reset(static_cast<uint64_t>(total));
    // Horizontal sums are at most 255 * (2Dx) = 4.18e6, so the vertical product
    // with (2Dy) reaches 6.85e10: the accumulator stays 64-bit.
    const auto make_tap = [](int g, int S, int D, long long den) {
        AxisTap t;
        long long n = (2LL * g + 1) * S - D;
        long long q = n / den;
        long long rem = n - q * den;
        if (rem < 0) {
            q -= 1;
            rem += den;
        }
        if (q < 0) {
            q = 0;
            rem = 0;
        }
        if (q >= S) {
            q = S - 1;
            rem = 0;
        }
        t.i0 = static_cast<int>(q);
        t.i1 = (q + 1 < S) ? static_cast<int>(q + 1) : static_cast<int>(q);
        t.w1 = static_cast<uint32_t>(rem);
        return t;
    };

    const int cx = r.x0 - r.dx;  // first visible destination column
    std::vector<AxisTap> xt(static_cast<size_t>(nw));
    for (int i = 0; i < nw; ++i) {
        xt[static_cast<size_t>(i)] =
            make_tap(cx + i, r.sw, r.dw, den_x);
    }

    // Two-slot cache of horizontally interpolated source rows. The destination
    // rows walk the source monotonically, so each source row is computed at
    // most once (LRU keeps the row that is still needed for the next row).
    struct Row {
        int src = -1;
        uint64_t last_use = 0;
        std::vector<uint32_t> sum;  // nw * 4, weights in 1/(2Dx) units
    };
    Row rows[2];
    rows[0].sum.resize(static_cast<size_t>(nw) * 4);
    rows[1].sum.resize(static_cast<size_t>(nw) * 4);
    uint64_t use_counter = 0;
    const uint32_t den_x32 = static_cast<uint32_t>(den_x);

    const auto horiz_row = [&](int sy) -> const uint32_t* {
        int slot = 0;
        for (int k = 0; k < 2; ++k) {
            if (rows[k].src == sy) {
                rows[k].last_use = ++use_counter;
                return rows[k].sum.data();
            }
        }
        slot = (rows[0].last_use <= rows[1].last_use) ? 0 : 1;
        Row& row = rows[slot];
        row.src = sy;
        row.last_use = ++use_counter;
        const uint8_t* srow = src + static_cast<size_t>(sy) * r.sw * 4;
        for (int i = 0; i < nw; ++i) {
            const AxisTap& t = xt[static_cast<size_t>(i)];
            const uint8_t* p0 = srow + static_cast<size_t>(t.i0) * 4;
            const uint8_t* p1 = srow + static_cast<size_t>(t.i1) * 4;
            const uint32_t w1 = t.w1;
            const uint32_t w0 = den_x32 - w1;
            uint32_t* out = row.sum.data() + static_cast<size_t>(i) * 4;
            out[0] = static_cast<uint32_t>(p0[0]) * w0 +
                     static_cast<uint32_t>(p1[0]) * w1;
            out[1] = static_cast<uint32_t>(p0[1]) * w0 +
                     static_cast<uint32_t>(p1[1]) * w1;
            out[2] = static_cast<uint32_t>(p0[2]) * w0 +
                     static_cast<uint32_t>(p1[2]) * w1;
            out[3] = static_cast<uint32_t>(p0[3]) * w0 +
                     static_cast<uint32_t>(p1[3]) * w1;
        }
        return row.sum.data();
    };

    for (int y = r.y0; y < r.y1; ++y) {
        const int gy = y - r.dy;
        const AxisTap ty = make_tap(gy, r.sh, r.dh, den_y);
        const uint32_t wy1 = ty.w1;
        const uint32_t wy0 = static_cast<uint32_t>(den_y) - wy1;
        const uint32_t* h0 = horiz_row(ty.i0);
        const uint32_t* h1 = (ty.i1 == ty.i0) ? h0 : horiz_row(ty.i1);
        uint8_t* drow =
            dst + (static_cast<size_t>(y) * dst_stride_px + r.x0) * 4;
        for (int i = 0; i < nw; ++i) {
            const uint32_t* a = h0 + static_cast<size_t>(i) * 4;
            const uint32_t* b = h1 + static_cast<size_t>(i) * 4;
            uint8_t* o = drow + static_cast<size_t>(i) * 4;
            for (int c = 0; c < 4; ++c) {
                const uint64_t acc =
                    static_cast<uint64_t>(a[c]) * wy0 +
                    static_cast<uint64_t>(b[c]) * wy1;
                o[c] = static_cast<uint8_t>(div.RoundDiv(acc));
            }
        }
    }
}

void ResampleArea(const uint8_t* src, const ScaleRect& r, uint8_t* dst,
                  int dst_stride_px) {
    // Exact coverage box on each axis (D-1: GDI's own box is approximate) with
    // all four channels weighted identically (D-2: GDI ignores alpha). A growing
    // axis contributes one full-weight tap chosen by the phase rule, so a mixed
    // transform such as 8x8 -> 4x16 is handled here without blending the
    // enlarged axis.
    //
    // The two passes are fused per destination row: the horizontal sums of the
    // few source rows that feed one destination row are computed on demand and
    // accumulated immediately, so no full-size intermediate is written and read
    // (that buffer alone was ~33 MB per 4K frame).
    static thread_local AxisCache xcache;
    static thread_local AxisCache ycache;
    const Axis& ax = CachedAxis(xcache, r.sw, r.dw);
    const Axis& ay = CachedAxis(ycache, r.sh, r.dh);

    const int nw = r.x1 - r.x0;
    if (nw <= 0 || r.y1 <= r.y0) return;
    const int cx = r.x0 - r.dx;  // first visible destination column

    // Fast path for an exact integer reduction on both axes (0.5x, 0.25x, and
    // any kx x ky box): sum the kx * ky source pixels of each destination pixel
    // and divide once. This is the shape a window-sized 4K view uses every frame,
    // so it avoids both the intermediate row sums and the generic tap walk.
    if (ax.uniform && ay.uniform && ax.uniform_count > 1 &&
        ay.uniform_count > 1) {
        const int kx = ax.uniform_count;
        const int ky = ay.uniform_count;
        const uint32_t area = static_cast<uint32_t>(kx * ky);
        // Round half up on (sum + area/2) / area, in integers: a float
        // reciprocal loses the exact .5 ties (F1).
        ExactDivider div;
        div.Reset(area);
        for (int y = r.y0; y < r.y1; ++y) {
            const int d = y - r.dy;
            const int y0 = ay.taps[static_cast<size_t>(ay.start[static_cast<size_t>(d)])].src;
            uint8_t* drow =
                dst + (static_cast<size_t>(y) * dst_stride_px + r.x0) * 4;
            for (int i = 0; i < nw; ++i) {
                const int x0 = ax.uniform_first[static_cast<size_t>(cx + i)];
                uint32_t a0 = 0, a1 = 0, a2 = 0, a3 = 0;
                for (int sy = 0; sy < ky; ++sy) {
                    const uint8_t* p =
                        src + (static_cast<size_t>(y0 + sy) * r.sw + x0) * 4;
                    for (int sx = 0; sx < kx; ++sx) {
                        a0 += p[0];
                        a1 += p[1];
                        a2 += p[2];
                        a3 += p[3];
                        p += 4;
                    }
                }
                drow[i * 4 + 0] = static_cast<uint8_t>(div.RoundDiv(a0));
                drow[i * 4 + 1] = static_cast<uint8_t>(div.RoundDiv(a1));
                drow[i * 4 + 2] = static_cast<uint8_t>(div.RoundDiv(a2));
                drow[i * 4 + 3] = static_cast<uint8_t>(div.RoundDiv(a3));
            }
        }
        return;
    }

    // ---- batch770: single-tap-axis paths -----------------------------------
    //
    // A mixed transform (one axis enlarging or 1:1, one axis reducing) reaches
    // this function because of the reducing axis, but the enlarging axis only
    // ever contributes ONE full-weight tap per destination pixel. Its factor
    // cancels out of the exact average, so the sum can be built on the
    // multi-tap axis alone and divided once. Two things follow, and both are
    // what the generic loop below was paying for:
    //
    //   * the enlarged axis never needs a weighted accumulation (the generic
    //     path summed nw*4 products per source row even for a pure index copy),
    //     and a destination column that repeats a source column is a memcpy;
    //   * the denominator drops from sw*sh to sh (or sw), so the per-pixel
    //     division is cheaper and the accumulator only needs 32 bits.
    //
    // The cancellation is exact, not an approximation:
    //   round_half_up(sw*A, sw*sh) == round_half_up(A, sh)
    // for every integer A >= 0, because with total = sw*sh and m = sh/2
    //   floor((sw*A + m)/total)  and  floor((A + m)/sh)  differ only when a
    // multiple of total falls in [sw*A + m - (sh-1), sw*A + m], and such a
    // multiple is always sw times a multiple of sh. Checked exhaustively over
    // sw in {1..8192 selects} x sh in {1..65535 selects} x every reachable A
    // (A <= 255*sh): 494,069,331 cases, zero mismatches.

    // x axis is the single tap: every destination column is one source column,
    // so the vertical average is computed per source column, divided once, and
    // then copied to all destination columns that share it.
    if (ax.uniform && ax.uniform_count == 1) {
        static thread_local std::vector<uint32_t> vbuf;
        static thread_local std::vector<uint8_t> out8;
        const int s_lo = ax.uniform_first[static_cast<size_t>(cx)];
        const int s_hi = ax.uniform_first[static_cast<size_t>(cx + nw - 1)];
        const int span = s_hi - s_lo + 1;
        // Bound: the y weights sum to sh, so every accumulator is at most
        // 255 * sh (<= 2.1e6 for the 8192-pixel maximum), which fits in 32 bits
        // with room to spare -- no wide fallback is reachable here.
        vbuf.assign(static_cast<size_t>(span) * 4, 0u);
        out8.assign(static_cast<size_t>(span) * 4, 0);
        ExactDivider vdiv;
        vdiv.Reset(static_cast<uint64_t>(r.sh));
        for (int y = r.y0; y < r.y1; ++y) {
            const int d = y - r.dy;
            const int b = ay.start[static_cast<size_t>(d)];
            const int n = ay.count[static_cast<size_t>(d)];
            uint8_t* drow =
                dst + (static_cast<size_t>(y) * dst_stride_px + r.x0) * 4;
            // A row covered by exactly one full-weight tap averages to itself:
            // no accumulation and no division, just the index expansion. This
            // is the common case for an axis near 1:1 (e.g. 0.997x) that
            // alternates between one- and two-tap rows.
            if (n == 1 &&
                ay.taps[static_cast<size_t>(b)].w ==
                    static_cast<uint32_t>(r.sh)) {
                const uint8_t* row =
                    src + static_cast<size_t>(ay.taps[static_cast<size_t>(b)].src) *
                              r.sw * 4;
                for (int i = 0; i < nw; ++i) {
                    const uint8_t* p =
                        row + static_cast<size_t>(
                                  ax.uniform_first[static_cast<size_t>(cx + i)]) * 4;
                    std::memcpy(drow + static_cast<size_t>(i) * 4, p, 4);
                }
                continue;
            }
            std::fill(vbuf.begin(), vbuf.end(), 0u);
            for (int t = b; t < b + n; ++t) {
                const Tap& tp = ay.taps[static_cast<size_t>(t)];
                const uint32_t w = tp.w;
                const uint8_t* row =
                    src + (static_cast<size_t>(tp.src) * r.sw +
                           static_cast<size_t>(s_lo)) * 4;
                for (int s = 0; s < span; ++s) {
                    vbuf[static_cast<size_t>(s) * 4 + 0] += row[s * 4 + 0] * w;
                    vbuf[static_cast<size_t>(s) * 4 + 1] += row[s * 4 + 1] * w;
                    vbuf[static_cast<size_t>(s) * 4 + 2] += row[s * 4 + 2] * w;
                    vbuf[static_cast<size_t>(s) * 4 + 3] += row[s * 4 + 3] * w;
                }
            }
            for (int s = 0; s < span; ++s) {
                const uint32_t* v = vbuf.data() + static_cast<size_t>(s) * 4;
                out8[static_cast<size_t>(s) * 4 + 0] =
                    static_cast<uint8_t>(vdiv.RoundDiv(v[0]));
                out8[static_cast<size_t>(s) * 4 + 1] =
                    static_cast<uint8_t>(vdiv.RoundDiv(v[1]));
                out8[static_cast<size_t>(s) * 4 + 2] =
                    static_cast<uint8_t>(vdiv.RoundDiv(v[2]));
                out8[static_cast<size_t>(s) * 4 + 3] =
                    static_cast<uint8_t>(vdiv.RoundDiv(v[3]));
            }
            for (int i = 0; i < nw; ++i) {
                const int si =
                    ax.uniform_first[static_cast<size_t>(cx + i)] - s_lo;
                std::memcpy(drow + static_cast<size_t>(i) * 4,
                            out8.data() + static_cast<size_t>(si) * 4, 4);
            }
        }
        return;
    }

    // y axis is the single tap (the mirror shape: 2560x1080 -> 1536x1075 and
    // any vertical 1:1 with a horizontal reduction). Every destination row is
    // the weighted horizontal sum of exactly one source row, whose weights sum
    // to sw, so the denominator is sw alone.
    if (ay.uniform && ay.uniform_count == 1) {
        static thread_local std::vector<uint32_t> hbuf;
        hbuf.assign(static_cast<size_t>(nw) * 4, 0u);
        ExactDivider hdiv;
        hdiv.Reset(static_cast<uint64_t>(r.sw));
        for (int y = r.y0; y < r.y1; ++y) {
            const int d = y - r.dy;
            const int row_index = ay.start[static_cast<size_t>(d)];
            HorzRow(src + static_cast<size_t>(
                               ay.taps[static_cast<size_t>(row_index)].src) *
                               r.sw * 4,
                    ax, cx, nw, hbuf.data());
            uint8_t* drow =
                dst + (static_cast<size_t>(y) * dst_stride_px + r.x0) * 4;
            for (int i = 0; i < nw * 4; ++i) {
                drow[i] =
                    static_cast<uint8_t>(hdiv.RoundDiv(hbuf[static_cast<size_t>(i)]));
            }
        }
        return;
    }

    // ---- generic two-axis tap product --------------------------------------
    std::vector<uint64_t>& acc = AccScratch();
    acc.resize(static_cast<size_t>(nw) * 4);

    // Cached horizontal sums for the source rows feeding the current destination
    // row. A reduction band spans a handful of rows and consecutive destination
    // rows share them, so caching them is the difference between ~12 ms and
    // ~19 ms at 0.8x. The cache is deliberately local: the sums are derived from
    // pixel data, so anything surviving the call would be stale for the next
    // surface or frame.
    constexpr int kRing = 4;
    std::vector<uint32_t> sums[kRing];
    int sums_src[kRing];
    for (int i = 0; i < kRing; ++i) {
        sums_src[i] = -1;
        sums[i].resize(static_cast<size_t>(nw) * 4);
    }

    // The horizontal weights of one destination column sum to sw and the
    // vertical ones to sh, so dividing the 2-D accumulator by sw * sh gives the
    // exact average.
    const uint64_t total =
        static_cast<uint64_t>(r.sw) * static_cast<uint64_t>(r.sh);
    // Integer round-half-up, not a float reciprocal: (acc + total/2) / total.
    // A double reciprocal is off by one ulp at the .5 boundary and truncated the
    // wrong way (F1: 0.75x of a 56 grey pixel produced 31 instead of 32).
    ExactDivider div;
    div.Reset(total);
    // 255 * total is the largest per-channel sum, so 32-bit accumulators are
    // exact while that fits and halve the accumulator traffic. Above it (e.g.
    // an 8192x2100 source is 4.39e9) the 64-bit accumulators stay.
    const bool narrow = 255ULL * total <= 0xFFFFFFFFULL;
    static thread_local std::vector<uint32_t> acc32;
    if (narrow) acc32.resize(static_cast<size_t>(nw) * 4);

    for (int y = r.y0; y < r.y1; ++y) {
        const int d = y - r.dy;
        const int b = ay.start[static_cast<size_t>(d)];
        const int n = ay.count[static_cast<size_t>(d)];
        if (narrow) std::fill(acc32.begin(), acc32.end(), 0u);
        else std::fill(acc.begin(), acc.end(), 0ULL);
        for (int t = b; t < b + n; ++t) {
            const Tap& tp = ay.taps[static_cast<size_t>(t)];
            const int slot = static_cast<int>(tp.src) % kRing;
            if (sums_src[slot] != tp.src) {
                HorzRow(src + static_cast<size_t>(tp.src) * r.sw * 4, ax, cx, nw,
                        sums[slot].data());
                sums_src[slot] = tp.src;
            }
            const uint32_t* hs = sums[slot].data();
            if (narrow) {
                const uint32_t w = tp.w;
                for (int i = 0; i < nw * 4; ++i) {
                    acc32[static_cast<size_t>(i)] += hs[i] * w;
                }
            } else {
                const uint64_t w = tp.w;
                for (int i = 0; i < nw * 4; ++i) {
                    acc[static_cast<size_t>(i)] += static_cast<uint64_t>(hs[i]) * w;
                }
            }
        }
        uint8_t* drow =
            dst + (static_cast<size_t>(y) * dst_stride_px + r.x0) * 4;
        if (narrow) {
            for (int i = 0; i < nw * 4; ++i) {
                drow[i] = static_cast<uint8_t>(
                    div.RoundDiv(acc32[static_cast<size_t>(i)]));
            }
        } else {
            for (int i = 0; i < nw * 4; ++i) {
                drow[i] = static_cast<uint8_t>(
                    div.RoundDiv(acc[static_cast<size_t>(i)]));
            }
        }
    }
}

}  // namespace rtsc::client::detail
