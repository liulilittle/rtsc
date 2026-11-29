// RemoteFX quantization + YCbCr conversion ([MS-RDPRFX] 3.1.8.2.3 / 3.1.8.2.5).

#include "rtsc/proto/rfx.h"

#include <cstddef>
#include <cstdint>

namespace rtsc::proto {

namespace {

// Packed sub-band offsets in the 4096-coefficient tile.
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

void DequantBlock(int16_t* data, size_t count, uint8_t quant) {
    // quant is a 4-bit wire field: [MS-RDPRFX] 3.1.8.2.3 packs each band
    // quantizer into a nibble, so 0..15 are the only representable values.
    // RfxQuant widens them to uint8_t, which makes 18..255 reachable, and the
    // shift below is applied to an int16_t promoted to int: quant 18 already
    // shifts by 17 and overflows, which is undefined behaviour on
    // peer-controlled input.
    if (quant <= 1 || quant > 15) return;
    const int shift = static_cast<int>(quant) - 1;
    for (size_t i = 0; i < count; ++i) {
        data[i] = static_cast<int16_t>(data[i] << shift);
    }
}

int32_t ClampByte(int32_t v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return v;
}

// 11.5 fixed-point ICT ([MS-RDPRFX] 3.1.8.2.5), matching FreeRDP prim_colors.c.
constexpr int32_t kYLevelShift = 4096;  // 128 << 5
constexpr int32_t kFpDivisor = 16;
constexpr int32_t kFpShift = kFpDivisor + 5;
constexpr int32_t kCrToR = 91916;
constexpr int32_t kCbToG = 22527;
constexpr int32_t kCrToG = 46819;
constexpr int32_t kCbToB = 115992;
constexpr int32_t kFpRound = 1 << (kFpShift - 1);

int32_t FixedPointRound(int32_t value) {
    if (value >= 0) return (value + kFpRound) >> kFpShift;
    return (value - kFpRound) >> kFpShift;
}

}  // namespace

void RfxDequantize(int16_t* buffer, const RfxQuant& quant) {
    if (buffer == nullptr) return;
    // Index order: LL3, LH3, HL3, HH3, LH2, HL2, HH2, LH1, HL1, HH1.
    DequantBlock(buffer + kOffLL3, kRfxL3Size, quant.values[0]);
    DequantBlock(buffer + kOffLH3, kRfxL3Size, quant.values[1]);
    DequantBlock(buffer + kOffHL3, kRfxL3Size, quant.values[2]);
    DequantBlock(buffer + kOffHH3, kRfxL3Size, quant.values[3]);
    DequantBlock(buffer + kOffLH2, kRfxL2Size, quant.values[4]);
    DequantBlock(buffer + kOffHL2, kRfxL2Size, quant.values[5]);
    DequantBlock(buffer + kOffHH2, kRfxL2Size, quant.values[6]);
    DequantBlock(buffer + kOffLH1, kRfxL1Size, quant.values[7]);
    DequantBlock(buffer + kOffHL1, kRfxL1Size, quant.values[8]);
    DequantBlock(buffer + kOffHH1, kRfxL1Size, quant.values[9]);
}

void RfxYcbcrToRgba(const int16_t* y, const int16_t* cb, const int16_t* cr,
                    uint8_t* out) {
    if (y == nullptr || cb == nullptr || cr == nullptr || out == nullptr) {
        return;
    }
    for (size_t i = 0; i < kRfxTilePixels; ++i) {
        const int32_t y_val =
            (static_cast<int32_t>(y[i]) + kYLevelShift) << kFpDivisor;
        const int32_t cb_val = cb[i];
        const int32_t cr_val = cr[i];
        const int32_t r = FixedPointRound(y_val + kCrToR * cr_val);
        const int32_t g = FixedPointRound(y_val - kCbToG * cb_val - kCrToG * cr_val);
        const int32_t b = FixedPointRound(y_val + kCbToB * cb_val);
        out[i * 4 + 0] = static_cast<uint8_t>(ClampByte(r));
        out[i * 4 + 1] = static_cast<uint8_t>(ClampByte(g));
        out[i * 4 + 2] = static_cast<uint8_t>(ClampByte(b));
        out[i * 4 + 3] = 0xFF;
    }
}

}  // namespace rtsc::proto
