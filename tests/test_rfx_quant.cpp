// RemoteFX quantization + YCbCr conversion ([MS-RDPRFX] 3.1.8.2.3 / 3.1.8.2.5).

#include "rtsc/proto/rfx.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::kRfxTilePixels;
using rtsc::proto::RfxDequantize;
using rtsc::proto::RfxQuant;
using rtsc::proto::RfxYcbcrToRgba;

namespace {

constexpr size_t kOffHL1 = 0;
constexpr size_t kOffLH1 = 1024;
constexpr size_t kOffHH1 = 2048;
constexpr size_t kOffHL2 = 3072;
constexpr size_t kOffLH2 = 3328;
constexpr size_t kOffHH2 = 3584;
constexpr size_t kOffHL3 = 3840;
constexpr size_t kOffLH3 = 3904;
constexpr size_t kOffHH3 = 3968;
constexpr size_t kOffLL3 = 4032;

}  // namespace

RTSC_TEST(rfx_dequantize_all_six_is_noop) {
    // quant 6 -> shift 5, but a coefficient of 0 stays 0; the default quant
    // must leave a zero buffer untouched.
    std::vector<int16_t> buffer(kRfxTilePixels, 0);
    RfxQuant quant;  // all 6
    RfxDequantize(buffer.data(), quant);
    for (size_t i = 0; i < kRfxTilePixels; ++i) {
        CHECK_EQ(buffer[i], static_cast<int16_t>(0));
    }
}

RTSC_TEST(rfx_dequantize_shifts_by_quant_minus_one) {
    // A single coefficient in the LL3 band (index 4032) with quant 2 must be
    // left-shifted by 1.
    std::vector<int16_t> buffer(kRfxTilePixels, 0);
    buffer[kOffLL3] = 3;
    RfxQuant quant;
    quant.values[0] = 2;  // LL3
    RfxDequantize(buffer.data(), quant);
    CHECK_EQ(buffer[kOffLL3], static_cast<int16_t>(6));
}

RTSC_TEST(rfx_dequantize_quant_one_is_noop) {
    std::vector<int16_t> buffer(kRfxTilePixels, 0);
    buffer[kOffHL1] = 5;
    RfxQuant quant;
    quant.values[8] = 1;  // HL1
    RfxDequantize(buffer.data(), quant);
    CHECK_EQ(buffer[kOffHL1], static_cast<int16_t>(5));
}

RTSC_TEST(rfx_dequantize_only_target_band_changes) {
    // Setting the LL3 quant must not touch the other bands.
    std::vector<int16_t> buffer(kRfxTilePixels, 0);
    buffer[kOffLL3] = 1;
    buffer[kOffHL1] = 1;
    RfxQuant quant;
    quant.values[0] = 4;  // LL3 -> shift 3
    RfxDequantize(buffer.data(), quant);
    CHECK_EQ(buffer[kOffLL3], static_cast<int16_t>(8));
    CHECK_EQ(buffer[kOffHL1], static_cast<int16_t>(32));  // default 6 -> shift 5
}

RTSC_TEST(rfx_ycbcr_identity_is_gray) {
    // Y = 0 in 11.5 format plus the DC level shift (128 << 5) must decode to
    // medium gray.
    std::vector<int16_t> y(kRfxTilePixels, 0);
    std::vector<int16_t> cb(kRfxTilePixels, 0);
    std::vector<int16_t> cr(kRfxTilePixels, 0);
    std::vector<uint8_t> out(kRfxTilePixels * 4, 0);
    RfxYcbcrToRgba(y.data(), cb.data(), cr.data(), out.data());
    for (size_t i = 0; i < kRfxTilePixels; ++i) {
        CHECK_EQ(out[i * 4 + 0], static_cast<uint8_t>(128));
        CHECK_EQ(out[i * 4 + 1], static_cast<uint8_t>(128));
        CHECK_EQ(out[i * 4 + 2], static_cast<uint8_t>(128));
        CHECK_EQ(out[i * 4 + 3], static_cast<uint8_t>(0xFF));
    }
}

RTSC_TEST(rfx_ycbcr_red_primary) {
    // Cr positive drives R up and B down (the ICT mixes the channels).
    std::vector<int16_t> y(kRfxTilePixels, 0);
    std::vector<int16_t> cb(kRfxTilePixels, 0);
    std::vector<int16_t> cr(kRfxTilePixels, 2048);
    std::vector<uint8_t> out(kRfxTilePixels * 4, 0);
    RfxYcbcrToRgba(y.data(), cb.data(), cr.data(), out.data());
    CHECK(out[0] > 128);
    CHECK(out[1] < 128);
}

RTSC_TEST(rfx_ycbcr_blue_primary) {
    // Cb positive drives B up and R down.
    std::vector<int16_t> y(kRfxTilePixels, 0);
    std::vector<int16_t> cb(kRfxTilePixels, 2048);
    std::vector<int16_t> cr(kRfxTilePixels, 0);
    std::vector<uint8_t> out(kRfxTilePixels * 4, 0);
    RfxYcbcrToRgba(y.data(), cb.data(), cr.data(), out.data());
    CHECK(out[2] > 128);
    CHECK(out[1] < 128);
}

RTSC_TEST(rfx_ycbcr_null_is_noop) {
    RfxYcbcrToRgba(nullptr, nullptr, nullptr, nullptr);
}

int main() { return ::rtsc::test::run_all("rtsc_rfx_quant_tests"); }

// `RfxQuant::values` is a uint8_t per band ([MS-RDPRFX] 3.1.8.2.3 packs each
// component quantizer into a nibble, but RfxParseQuant widens it to a byte, so
// 0..255 are representable). DequantBlock only skips values <= 1 and then
// shifts an int16_t promoted to int by `quant - 1`, so quant 18 already shifts
// by 17 -- signed overflow, i.e. undefined behaviour -- and quant 255 shifts by
// 254. The dequantizer must reject a shift it cannot represent instead of
// invoking UB on peer-controlled data.
RTSC_TEST(rfx_dequantize_rejects_out_of_range_quant) {
    std::vector<int16_t> buffer(kRfxTilePixels, 0);
    buffer[kOffLL3] = 1;
    for (uint8_t q : {static_cast<uint8_t>(18), static_cast<uint8_t>(64),
                      static_cast<uint8_t>(255)}) {
        RfxQuant quant;
        for (int b = 0; b < 10; ++b) quant.values[b] = q;
        RfxDequantize(buffer.data(), quant);
        if (buffer[kOffLL3] != 1) {
            std::printf("  quant %u changed the buffer to %d\n",
                        static_cast<unsigned>(q),
                        static_cast<int>(buffer[kOffLL3]));
        }
        CHECK_EQ(buffer[kOffLL3], static_cast<int16_t>(1));
    }
}

// 15 is the largest 4-bit quantizer the wire can carry, so it is the widest
// shift the decoder must still perform: 1 << 14 = 16384 fits in int16_t.
RTSC_TEST(rfx_dequantize_accepts_the_widest_legal_quant) {
    std::vector<int16_t> buffer(kRfxTilePixels, 0);
    buffer[kOffLL3] = 1;
    RfxQuant quant;
    for (int b = 0; b < 10; ++b) quant.values[b] = 1;
    quant.values[0] = 15;  // shift 14, the nibble maximum
    RfxDequantize(buffer.data(), quant);
    CHECK_EQ(buffer[kOffLL3], static_cast<int16_t>(16384));
}
