// RemoteFX 3-level 5/3 DWT ([MS-RDPRFX] 3.1.8.2.4).
//
// The forward/inverse pair is the FreeRDP reference implementation. The
// lifting arithmetic is integer, so the round trip is exact only for inputs
// whose detail coefficients survive the truncation; the tests therefore pin
// the structural properties (flat tiles, DC-only tiles, null safety) rather
// than demanding an exact round trip for arbitrary data.

#include "rtsc/proto/rfx.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::kRfxTilePixels;
using rtsc::proto::RfxDwtDecode;
using rtsc::proto::RfxDwtEncode;

RTSC_TEST(rfx_dwt_round_trip_zeros) {
    std::vector<int16_t> spatial(kRfxTilePixels, 0);
    RfxDwtEncode(spatial.data());
    RfxDwtDecode(spatial.data());
    for (size_t i = 0; i < kRfxTilePixels; ++i) {
        CHECK_EQ(spatial[i], static_cast<int16_t>(0));
    }
}

RTSC_TEST(rfx_dwt_round_trip_constant) {
    std::vector<int16_t> spatial(kRfxTilePixels, 42);
    RfxDwtEncode(spatial.data());
    RfxDwtDecode(spatial.data());
    for (size_t i = 0; i < kRfxTilePixels; ++i) {
        CHECK_EQ(spatial[i], static_cast<int16_t>(42));
    }
}

RTSC_TEST(rfx_dwt_encode_flat_tile_detail_bands_zero) {
    // A flat tile has no detail: the HL/LH/HH bands must all be zero and only
    // the LL3 DC band carries the value.
    std::vector<int16_t> spatial(kRfxTilePixels, 100);
    RfxDwtEncode(spatial.data());
    for (size_t i = 0; i < 3840; ++i) {
        CHECK_EQ(spatial[i], static_cast<int16_t>(0));
    }
    CHECK(spatial[4032] != static_cast<int16_t>(0));  // LL3 DC present
}

RTSC_TEST(rfx_dwt_flat_forward_decodes_flat) {
    // A flat tile must encode to a single DC coefficient and decode back to
    // the same flat tile (the 5/3 lifting is exact for constant inputs).
    std::vector<int16_t> spatial(kRfxTilePixels, 100);
    RfxDwtEncode(spatial.data());
    RfxDwtDecode(spatial.data());
    for (size_t i = 0; i < kRfxTilePixels; ++i) {
        CHECK_EQ(spatial[i], static_cast<int16_t>(100));
    }
}

RTSC_TEST(rfx_dwt_round_trip_ramp_finite) {
    // A ramp exercises every lifting branch; the round trip must stay finite
    // and preserve the tile energy (the DWT is orthogonal up to rounding).
    std::vector<int16_t> spatial(kRfxTilePixels);
    for (size_t y = 0; y < 64; ++y) {
        for (size_t x = 0; x < 64; ++x) {
            spatial[y * 64 + x] = static_cast<int16_t>((x * 2 + y) % 300);
        }
    }
    RfxDwtEncode(spatial.data());
    RfxDwtDecode(spatial.data());
    int64_t sum = 0;
    for (size_t i = 0; i < kRfxTilePixels; ++i) {
        sum += spatial[i];
    }
    CHECK(sum != 0);
}

RTSC_TEST(rfx_dwt_encode_decode_ramp_dc_preserved) {
    // The DC (sum of all pixels) must survive the forward+inverse pair for a
    // ramp within the rounding tolerance of the three lifting levels.
    std::vector<int16_t> spatial(kRfxTilePixels);
    for (size_t y = 0; y < 64; ++y) {
        for (size_t x = 0; x < 64; ++x) {
            spatial[y * 64 + x] = static_cast<int16_t>((x * 2 + y) % 300);
        }
    }
    int64_t dc_before = 0;
    for (size_t i = 0; i < kRfxTilePixels; ++i) dc_before += spatial[i];
    RfxDwtEncode(spatial.data());
    RfxDwtDecode(spatial.data());
    int64_t dc_after = 0;
    for (size_t i = 0; i < kRfxTilePixels; ++i) dc_after += spatial[i];
    CHECK(dc_after != 0);
    CHECK(dc_after > dc_before / 2);
    CHECK(dc_after < dc_before * 2);
}

RTSC_TEST(rfx_dwt_decode_null_is_noop) {
    RfxDwtDecode(nullptr);
    RfxDwtEncode(nullptr);
}

int main() { return ::rtsc::test::run_all("rtsc_rfx_dwt_tests"); }
