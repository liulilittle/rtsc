// RemoteFX RLGR1 entropy codec ([MS-RDPRFX] 3.1.8.1.7).

#include "rtsc/proto/rfx.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::RfxRlgr1Decode;
using rtsc::proto::RfxRlgr1Encode;
using rtsc::proto::RfxRlgr3Decode;
using rtsc::proto::RfxRlgr3Encode;
using rtsc::proto::Status;

RTSC_TEST(rfx_rlgr1_round_trip_basic) {
    const std::vector<int16_t> input = {0, 0, 5, -3, 0, 0, 0, 0, 7};
    std::vector<uint8_t> stream;
    RfxRlgr1Encode(input, stream);

    std::vector<int16_t> decoded;
    CHECK(RfxRlgr1Decode(stream.data(), stream.size(), input.size(), decoded) ==
          Status::Ok);
    CHECK_EQ(decoded.size(), input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        CHECK_EQ(decoded[i], input[i]);
    }
}

RTSC_TEST(rfx_rlgr1_round_trip_with_runs) {
    std::vector<int16_t> input;
    for (int i = 0; i < 300; ++i) input.push_back(0);
    input.push_back(1);
    input.push_back(-1);
    input.push_back(2);
    for (int i = 0; i < 100; ++i) input.push_back(0);
    input.push_back(-7);

    std::vector<uint8_t> stream;
    RfxRlgr1Encode(input, stream);

    std::vector<int16_t> decoded;
    CHECK(RfxRlgr1Decode(stream.data(), stream.size(), input.size(), decoded) ==
          Status::Ok);
    CHECK_EQ(decoded.size(), input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        CHECK_EQ(decoded[i], input[i]);
    }
}

RTSC_TEST(rfx_rlgr1_truncated_need_more_data) {
    const std::vector<uint8_t> stream = {0x00};
    std::vector<int16_t> decoded;
    CHECK(RfxRlgr1Decode(stream.data(), stream.size(), 10, decoded) ==
          Status::NeedMoreData);
}

RTSC_TEST(rfx_rlgr1_empty_output_ok) {
    const std::vector<uint8_t> stream = {0xFF};
    std::vector<int16_t> decoded;
    CHECK(RfxRlgr1Decode(stream.data(), stream.size(), 0, decoded) ==
          Status::Ok);
    CHECK_EQ(decoded.size(), static_cast<size_t>(0));
}

RTSC_TEST(rfx_rlgr1_known_vector) {
    // RLGR1: k starts at 1 (RL mode). Bit 1 terminates the zero run with no
    // escape; k=1 run remainder = 0. sign=0, GR code: zero leading 1s,
    // kr=1 -> remainder bit 0 => mag = 0. value = mag + 1 = 1.
    const std::vector<uint8_t> stream = {0x80, 0x00};
    std::vector<int16_t> decoded;
    CHECK(RfxRlgr1Decode(stream.data(), stream.size(), 1, decoded) ==
          Status::Ok);
    CHECK_EQ(decoded.size(), static_cast<size_t>(1));
    CHECK_EQ(decoded[0], static_cast<int16_t>(1));

    // The encoder must produce the same stream for the same coefficient (the
    // trailing zero bits are not emitted, so the stream is one byte).
    std::vector<uint8_t> encoded;
    RfxRlgr1Encode({1}, encoded);
    CHECK_BYTES(encoded, 0x80);
}

RTSC_TEST(rfx_rlgr3_round_trip_basic) {
    const std::vector<int16_t> input = {0, 0, 5, -3, 0, 0, 0, 0, 7};
    std::vector<uint8_t> stream;
    RfxRlgr3Encode(input, stream);

    std::vector<int16_t> decoded;
    CHECK(RfxRlgr3Decode(stream.data(), stream.size(), input.size(), decoded) ==
          Status::Ok);
    CHECK_EQ(decoded.size(), input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        CHECK_EQ(decoded[i], input[i]);
    }
}

RTSC_TEST(rfx_rlgr3_round_trip_with_runs) {
    std::vector<int16_t> input;
    for (int i = 0; i < 300; ++i) input.push_back(0);
    input.push_back(1);
    input.push_back(-1);
    input.push_back(2);
    for (int i = 0; i < 100; ++i) input.push_back(0);
    input.push_back(-7);

    std::vector<uint8_t> stream;
    RfxRlgr3Encode(input, stream);

    std::vector<int16_t> decoded;
    CHECK(RfxRlgr3Decode(stream.data(), stream.size(), input.size(), decoded) ==
          Status::Ok);
    CHECK_EQ(decoded.size(), input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        CHECK_EQ(decoded[i], input[i]);
    }
}

RTSC_TEST(rfx_rlgr3_truncated_need_more_data) {
    const std::vector<uint8_t> stream = {0x00};
    std::vector<int16_t> decoded;
    CHECK(RfxRlgr3Decode(stream.data(), stream.size(), 10, decoded) ==
          Status::NeedMoreData);
}

int main() { return ::rtsc::test::run_all("rtsc_rfx_rlgr_tests"); }

// A Golomb-Rice magnitude is unbounded in the bitstream: `vk` counts
// continuation ones and `mag = (vk << kr) | suffix`. RfxRlgr1Decode checks the
// RL-mode level against 32767 (rfx_rlgr.cpp:162) but the GR-mode branch feeds
// `mag` straight into GetIntFrom2MagSign, whose int16_t return silently wraps.
// A peer that emits a large GR code therefore yields a plausible-looking
// coefficient that was never encoded. Build such a stream by driving kp to 0
// (six nonzero RL symbols) and then emitting a huge GR code.
// A Golomb-Rice magnitude is unbounded in the bitstream: `vk` counts
// continuation ones and `mag = (vk << kr) | suffix`. RfxRlgr1Decode bounds the
// RL-mode level (rfx_rlgr.cpp:162 compares the magnitude+1 against 32767) but
// the GR branch feeds `mag` straight into GetIntFrom2MagSign, whose int16_t
// return wraps silently -- so a peer can inject a coefficient that was never
// encoded. Drive kp to 0 with six nonzero RL symbols, then emit a GR code whose
// magnitude is 65535: 2 * 32767 + 1, one past the largest representable level.
// A Golomb-Rice magnitude is unbounded in the bitstream: `vk` counts
// continuation ones, so `mag` can reach any 32-bit value. The decoder maps it
// back with GetIntFrom2MagSign, which returns int16_t: an even `mag` becomes
// +mag/2 and an odd one -(mag+1)/2. That makes 65535 (-> -32768) the largest
// representable code, but nothing checks it -- unlike the RL branch, which
// bounds its own level at 32767. A peer can therefore inject a coefficient
// that was never encoded. One RL symbol drives kp from 8 to 2 (k == 0) so the
// next symbol is decoded in Golomb-Rice mode with kr == 0; a 65536-bit unary
// code then yields mag == 65536, one past the limit.
RTSC_TEST(rfx_rlgr1_rejects_an_out_of_range_golomb_magnitude) {
    std::vector<uint32_t> bits;
    auto put = [&bits](uint32_t v, int n) {
        for (int i = n - 1; i >= 0; --i) bits.push_back((v >> i) & 1u);
    };
    // RL symbol: run terminator, run = 0 (k == 1 so one bit), sign, then a
    // Golomb-Rice code for magnitude-1 = 0 (vk = 0, then kr == 1 suffix bit).
    bits.push_back(1);
    put(0, 1);
    bits.push_back(0);
    bits.push_back(0);
    put(0, 1);
    // kp: 8 - 6 = 2, so k = 0 -- Golomb-Rice mode. krp: 8 - 2 = 6, kr = 0.
    for (uint32_t i = 0; i < 65536; ++i) bits.push_back(1);
    bits.push_back(0);

    std::vector<uint8_t> stream((bits.size() + 7) / 8, 0);
    for (size_t i = 0; i < bits.size(); ++i) {
        if (bits[i] != 0) stream[i / 8] |= static_cast<uint8_t>(0x80u >> (i % 8));
    }

    std::vector<int16_t> decoded;
    const Status st = RfxRlgr1Decode(stream.data(), stream.size(), 4, decoded);
    if (st == Status::Ok) {
        std::printf("  accepted GR magnitude, decoded %zu values, last %d\n",
                    decoded.size(),
                    decoded.empty() ? 0 : static_cast<int>(decoded.back()));
    }
    CHECK(st == Status::InvalidField);
}

// The bound sits exactly at the int16_t limit: mag == 65535 decodes to -32768
// and mag == 65534 to +32767, so a guard one tighter would drop legal data.
// RLGR3 splits one Golomb-Rice code into two halves: `sum` is decoded, then
// val1 is read with GetMinBits(sum) bits and val2 = sum - val1. Both halves go
// through GetIntFrom2MagSign, whose int16_t return makes 65535 the largest
// representable 2*mag-sign value. Nothing in the RLGR3 branch checked that, so
// a peer could inject two coefficients that were never encoded. One RL symbol
// drops kp from 8 to 2 (k == 0) so the next symbol is decoded in Golomb-Rice
// mode; a 131070-bit unary code then yields sum == 131070, i.e. two halves of
// 65535 once the binary part is read.
RTSC_TEST(rfx_rlgr3_rejects_an_out_of_range_pair) {
    std::vector<uint32_t> bits;
    auto put = [&bits](uint32_t v, int n) {
        for (int i = n - 1; i >= 0; --i) bits.push_back((v >> i) & 1u);
    };
    // RL symbol identical to RLGR1: run terminator, run = 0, sign, then a
    // Golomb-Rice code for magnitude-1 = 0 (vk = 0, one kr-bit suffix).
    bits.push_back(1);
    put(0, 1);
    bits.push_back(0);
    bits.push_back(0);
    put(0, 1);
    // kp: 8 - 6 = 2 -> k = 0. krp: 8 - 2 = 6 -> kr = 0.
    for (uint32_t i = 0; i < 131070; ++i) bits.push_back(1);
    bits.push_back(0);
    // sum = 131070 has 17 significant bits, so val1 needs 17 suffix bits.
    for (int i = 0; i < 24; ++i) bits.push_back(0);

    std::vector<uint8_t> stream((bits.size() + 7) / 8, 0);
    for (size_t i = 0; i < bits.size(); ++i) {
        if (bits[i] != 0) stream[i / 8] |= static_cast<uint8_t>(0x80u >> (i % 8));
    }

    std::vector<int16_t> decoded;
    const Status st = RfxRlgr3Decode(stream.data(), stream.size(), 4, decoded);
    if (st == Status::Ok) {
        std::printf("  accepted RLGR3 pair, decoded %zu values\n",
                    decoded.size());
    }
    CHECK(st == Status::InvalidField);
}

// The pair bound must not reject legal extremes: +32767 and -32768 must survive
// the RLGR3 round trip.
RTSC_TEST(rfx_rlgr3_accepts_the_largest_legal_level) {
    const std::vector<int16_t> input = {0, 0, 32767, -32768, 0, 5};
    std::vector<uint8_t> stream;
    RfxRlgr3Encode(input, stream);
    std::vector<int16_t> decoded;
    CHECK(RfxRlgr3Decode(stream.data(), stream.size(), input.size(), decoded) ==
          Status::Ok);
    CHECK(decoded == input);
}
RTSC_TEST(rfx_rlgr1_accepts_the_largest_legal_level) {
    const std::vector<int16_t> input = {0, 0, 32767, -32768, 0, 5};
    std::vector<uint8_t> stream;
    RfxRlgr1Encode(input, stream);
    std::vector<int16_t> decoded;
    CHECK(RfxRlgr1Decode(stream.data(), stream.size(), input.size(), decoded) ==
          Status::Ok);
    CHECK(decoded == input);
}

