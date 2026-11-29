// RemoteFX 3-level 5/3 DWT ([MS-RDPRFX] 3.1.8.2.4).

#include "rtsc/proto/rfx.h"

#include <array>
#include <cstddef>

namespace rtsc::proto {

namespace {

// One level of the inverse 5/3 lifting transform. `buffer` holds the four
// sub-bands of one level in HL, LH, HH, LL order, each `size` x `size`,
// row-major. On return `buffer` holds the 2*size x 2*size spatial block.
// The intermediate L/H rows are staged in `tmp` (capacity 2 * size * 2size).
void InverseDwtBlock(int16_t* buffer, int16_t* tmp, size_t size) {
    const size_t total = size << 1;
    const int16_t* ll = buffer + size * size * 3;
    const int16_t* hl = buffer;
    const int16_t* lh = buffer + size * size;
    const int16_t* hh = buffer + size * size * 2;
    int16_t* l_dst = tmp;
    int16_t* h_dst = tmp + size * total;

    for (size_t y = 0; y < size; ++y) {
        l_dst[0] = static_cast<int16_t>(ll[0] - ((hl[0] + hl[0] + 1) >> 1));
        h_dst[0] = static_cast<int16_t>(lh[0] - ((hh[0] + hh[0] + 1) >> 1));
        h_dst[0] = static_cast<int16_t>(lh[0] - ((hh[0] + hh[0] + 1) >> 1));
        for (size_t n = 1; n < size; ++n) {
            const size_t x = n << 1;
            l_dst[x] =
                static_cast<int16_t>(ll[n] - ((hl[n - 1] + hl[n] + 1) >> 1));
            h_dst[x] =
                static_cast<int16_t>(lh[n] - ((hh[n - 1] + hh[n] + 1) >> 1));
        }
        size_t n = 0;
        for (; n + 1 < size; ++n) {
            const size_t x = n << 1;
            const int ld = (hl[n] << 1) + ((l_dst[x] + l_dst[x + 2]) >> 1);
            const int hd = (hh[n] << 1) + ((h_dst[x] + h_dst[x + 2]) >> 1);
            l_dst[x + 1] = static_cast<int16_t>(ld);
            h_dst[x + 1] = static_cast<int16_t>(hd);
        }
        if (n < size) {
            const size_t x = n << 1;
            const int ld = (hl[n] << 1) + ((l_dst[x] + l_dst[x]) >> 1);
            const int hd = (hh[n] << 1) + ((h_dst[x] + h_dst[x]) >> 1);
            l_dst[x + 1] = static_cast<int16_t>(ld);
            h_dst[x + 1] = static_cast<int16_t>(hd);
        }
        ll += size;
        hl += size;
        lh += size;
        hh += size;
        l_dst += total;
        h_dst += total;
    }

    // Vertical pass: combine the L and H rows back into the spatial tile.
    for (size_t x = 0; x < total; ++x) {
        const int16_t* l = tmp + x;
        const int16_t* h = tmp + x + size * total;
        int16_t* dst = buffer + x;
        *dst = static_cast<int16_t>(*l - ((*h * 2 + 1) >> 1));
        for (size_t n = 1; n < size; ++n) {
            l += total;
            h += total;
            const int d2 = *l - ((*(h - total) + *h + 1) >> 1);
            dst[2 * total] = static_cast<int16_t>(d2);
            const int d = (*(h - total) << 1) + ((*dst + dst[2 * total]) >> 1);
            dst[total] = static_cast<int16_t>(d);
            dst += 2 * total;
        }
        const int d = (*h << 1) + ((*dst * 2) >> 1);
        dst[total] = static_cast<int16_t>(d);
    }
}

// One level of the forward 5/3 lifting transform (the inverse of
// InverseDwtBlock). `buffer` holds a 2*size x 2*size spatial block; on return
// it holds the four sub-bands in HL, LH, HH, LL order.
void ForwardDwtBlock(int16_t* buffer, int16_t* tmp, size_t size) {
    const size_t total = size << 1;
    int16_t* src = buffer;

    // Vertical pass.
    for (size_t x = 0; x < total; ++x) {
        for (size_t n = 0; n < size; ++n) {
            const size_t y = n << 1;
            const int16_t* s = src + y * total + x;
            const int16_t* s_next = s + (n < size - 1 ? 2 * total : 0);
            int16_t* l_dst = tmp + n * total + x;
            int16_t* h_dst = l_dst + size * total;
            const int h_val = (s[total] - ((s[0] + *s_next) >> 1)) >> 1;
            *h_dst = static_cast<int16_t>(h_val);
            const int l_val =
                s[0] + (n == 0 ? *h_dst : (*(h_dst - total) + *h_dst) >> 1);
            *l_dst = static_cast<int16_t>(l_val);
        }
    }

    // Horizontal pass.
    const int16_t* l_src = tmp;
    const int16_t* h_src = tmp + size * total;
    int16_t* ll = buffer + 3 * size * size;
    int16_t* hl = buffer;
    int16_t* lh = buffer + size * size;
    int16_t* hh = buffer + 2 * size * size;

    for (size_t y = 0; y < size; ++y) {
        for (size_t n = 0; n < size; ++n) {
            const size_t x = n << 1;
            const int16_t l_next = l_src[n < size - 1 ? x + 2 : x];
            const int hl_val =
                (l_src[x + 1] - ((l_src[x] + l_next) >> 1)) >> 1;
            hl[n] = static_cast<int16_t>(hl_val);
            const int ll_val =
                l_src[x] + (n == 0 ? hl[n] : (hl[n - 1] + hl[n]) >> 1);
            ll[n] = static_cast<int16_t>(ll_val);

            const int16_t h_next = h_src[n < size - 1 ? x + 2 : x];
            const int hh_val =
                (h_src[x + 1] - ((h_src[x] + h_next) >> 1)) >> 1;
            hh[n] = static_cast<int16_t>(hh_val);
            const int lh_val =
                h_src[x] + (n == 0 ? hh[n] : (hh[n - 1] + hh[n]) >> 1);
            lh[n] = static_cast<int16_t>(lh_val);
        }
        l_src += total;
        h_src += total;
        ll += size;
        hl += size;
        lh += size;
        hh += size;
    }
}

}  // namespace

void RfxDwtDecode(int16_t* buffer) {
    if (buffer == nullptr) return;
    std::array<int16_t, kRfxTilePixels> tmp;
    InverseDwtBlock(buffer + 3840, tmp.data(), 8);
    InverseDwtBlock(buffer + 3072, tmp.data(), 16);
    InverseDwtBlock(buffer + 0, tmp.data(), 32);
}

void RfxDwtEncode(int16_t* buffer) {
    if (buffer == nullptr) return;
    std::array<int16_t, kRfxTilePixels> tmp;
    ForwardDwtBlock(buffer + 0, tmp.data(), 32);
    ForwardDwtBlock(buffer + 3072, tmp.data(), 16);
    ForwardDwtBlock(buffer + 3840, tmp.data(), 8);
}

}  // namespace rtsc::proto
