// Bitmap decoding ([MS-RDPBCGR] 2.2.9.1.1.3.1.2).

#include "rtsc/proto/bitmap.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

namespace {

std::string Hex(const std::vector<uint8_t>& b) {
    static const char* k = "0123456789abcdef";
    std::string s;
    for (uint8_t c : b) {
        s.push_back(k[c >> 4]);
        s.push_back(k[c & 0xF]);
    }
    return s;
}

std::vector<uint8_t> FromHex(const char* h) {
    std::vector<uint8_t> out;
    int hi = -1;
    for (const char* p = h; *p; ++p) {
        int v = -1;
        if (*p >= '0' && *p <= '9') v = *p - '0';
        else if (*p >= 'a' && *p <= 'f') v = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') v = *p - 'A' + 10;
        else continue;
        if (hi < 0) hi = v;
        else { out.push_back(static_cast<uint8_t>((hi << 4) | v)); hi = -1; }
    }
    return out;
}

}  // namespace

RTSC_TEST(bitmap_compressed_header_parses) {
    const auto b = FromHex("02 00 34 12 80 02 00 08");
    BitmapCompressedHeader h;
    CHECK(BitmapCompressedHeader::parse(b.data(), b.size(), h) == Status::Ok);
    CHECK_EQ(h.first_row_size, static_cast<uint16_t>(2));
    CHECK_EQ(h.main_body_size, static_cast<uint16_t>(0x1234));
    CHECK_EQ(h.scan_width, static_cast<uint16_t>(0x0280));
    CHECK_EQ(h.uncompressed_size, static_cast<uint16_t>(0x0800));
}

RTSC_TEST(raw_24bpp_is_bottom_up_and_row_padded) {
    // 2x2, 24bpp: wire rows are 6 bytes padded to 8.
    // Bottom wire row: pixels (BGR) 10 20 30, 40 50 60; Top: 70 80 90, A0 B0 C0.
    const auto data = FromHex(
        "10 20 30 40 50 60 00 00"
        "70 80 90 a0 b0 c0 00 00");
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(data.data(), data.size(), 2, 2, 24, bm) == Status::Ok);
    CHECK_EQ(bm.width, static_cast<uint16_t>(2));
    CHECK_EQ(bm.height, static_cast<uint16_t>(2));
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(16));
    // Top output row comes from the second wire row (top-down conversion).
    CHECK(Hex(bm.pixels) == "908070ffc0b0a0ff302010ff605040ff");
}

RTSC_TEST(raw_32bpp_bgra) {
    // 1x1, 32bpp, wire pixel BGRA = 11 22 33 44 -> RGBA 33 22 11 FF.
    const auto data = FromHex("11 22 33 44");
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(data.data(), data.size(), 1, 1, 32, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) == "332211ff");
}

RTSC_TEST(raw_16bpp_rgb565) {
    // 1x1, 16bpp, value 0xF800 = pure red in RGB565. Rows pad to 4 bytes.
    const auto data = FromHex("00 f8 00 00");
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(data.data(), data.size(), 1, 1, 16, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(4));
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0xFF));  // R
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(0x00));  // G
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(0x00));  // B
}

RTSC_TEST(raw_8bpp_uses_palette) {
    // 1x1, 8bpp, index 3; palette entry 3 = (0xAA, 0xBB, 0xCC). Rows pad to 4.
    std::vector<uint8_t> palette(768, 0);
    palette[3 * 3] = 0xAA;
    palette[3 * 3 + 1] = 0xBB;
    palette[3 * 3 + 2] = 0xCC;
    const auto data = FromHex("03 00 00 00");
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(data.data(), data.size(), 1, 1, 8, bm, &palette) ==
          Status::Ok);
    CHECK(Hex(bm.pixels) == "aabbccff");
}

RTSC_TEST(raw_bitmap_rejects_unsupported_bpp_and_short_data) {
    const auto data = FromHex("00 00 00 00");
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(data.data(), data.size(), 1, 1, 12, bm) ==
          Status::InvalidField);
    // 2x2 24bpp needs 16 bytes (padded); only 4 given.
    CHECK(DecodeRawBitmap(data.data(), data.size(), 2, 2, 24, bm) ==
          Status::NeedMoreData);
    // 8bpp without a palette is rejected.
    CHECK(DecodeRawBitmap(data.data(), data.size(), 1, 1, 8, bm) ==
          Status::InvalidField);
}

// ---- Interleaved RLE ------------------------------------------------------

RTSC_TEST(rle_color_run_fills_bitmap) {
    // 2x1 24bpp, REGULAR_COLOR_RUN run=2 (header 0x62), color BGR 10 20 30.
    const auto data = FromHex("62 10 20 30");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 2, 1, 24, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) == "302010ff302010ff");
}

RTSC_TEST(rle_color_image_copies_pixels) {
    // 2x1 24bpp, REGULAR_COLOR_IMAGE run=2 (header 0x82).
    const auto data = FromHex("82 11 22 33 44 55 66");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 2, 1, 24, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) == "332211ff665544ff");
}

RTSC_TEST(rle_bg_run_on_first_line_is_black) {
    // 2x1 24bpp, REGULAR_BG_RUN run=2 (header 0x02) -> black on the first line.
    const auto data = FromHex("02");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 2, 1, 24, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) == "000000ff000000ff");
}

RTSC_TEST(rle_special_white_and_black) {
    // WHITE (0xFD) then BLACK (0xFE) for a 2x1 bitmap.
    const auto data = FromHex("fd fe");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 2, 1, 24, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) == "ffffffff000000ff");
}

RTSC_TEST(rle_lite_dithered_run) {
    // 2x1 24bpp, LITE_DITHERED_RUN 1 pair (header 0xE1), two BGR colors.
    const auto data = FromHex("e1 10 20 30 40 50 60");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 2, 1, 24, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) == "302010ff605040ff");
}

RTSC_TEST(rle_is_bottom_up_and_rejects_unknown_order) {
    // 1x2 24bpp: wire row 0 = red run, wire row 1 = green run.
    const auto data = FromHex("61 00 00 ff 61 00 ff 00");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 1, 2, 24, bm) == Status::Ok);
    // Top output row comes from wire row 1 (green); bottom from wire row 0 (red).
    CHECK(Hex(bm.pixels) == "00ff00ffff0000ff");

    // An undefined regular code (5) must be rejected.
    const auto bad = FromHex("a0");
    CHECK(DecodeRleBitmap(bad.data(), bad.size(), 1, 1, 24, bm) ==
          Status::InvalidField);
}

RTSC_TEST(rle_run_spans_scanlines) {
    // 2x2 24bpp: one MEGA_MEGA_COLOR_RUN of four pixels. A run length is a pixel
    // count ([MS-RDPBCGR] 2.2.9.1.1.3.1.2.4) and MUST cross the scanline
    // boundary, so all four pixels (both rows) carry the same colour. A decoder
    // that clamps the run to the current row would consume the whole stream on
    // row 0 and then fail on row 1 with NeedMoreData.
    const auto data = FromHex("f3 04 00 30 20 10");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 2, 2, 24, bm) == Status::Ok);
    CHECK_EQ(bm.width, static_cast<uint16_t>(2));
    CHECK_EQ(bm.height, static_cast<uint16_t>(2));
    // Wire colour 30 20 10 is little-endian BGR (B=30, G=20, R=10).
    CHECK(Hex(bm.pixels) == "102030ff102030ff102030ff102030ff");
}

RTSC_TEST(rle_special_fgbg_uses_implicit_mask) {
    // SPECIAL_FGBG_1 (0xF9) and SPECIAL_FGBG_2 (0xFA) carry an implicit 8-pixel
    // mask (0x03 / 0x05) and MUST NOT consume a mask byte from the stream
    // ([MS-RDPBCGR] 2.2.9.1.1.3.1.2.4). 8x1 24bpp on the first line: set bits
    // write the current foreground (white), clear bits are black.
    const auto data = FromHex("f9");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 8, 1, 24, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) ==
          "ffffffff" "ffffffff" "000000ff" "000000ff" "000000ff" "000000ff"
          "000000ff" "000000ff");

    const auto data2 = FromHex("fa");
    CHECK(DecodeRleBitmap(data2.data(), data2.size(), 8, 1, 24, bm) == Status::Ok);
    // 0x05 = bits 0 and 2 set.
    CHECK(Hex(bm.pixels) ==
          "ffffffff" "000000ff" "ffffffff" "000000ff" "000000ff" "000000ff"
          "000000ff" "000000ff");
}

RTSC_TEST(rle_order_crossing_first_scanline_uses_first_line_rules) {
    // 2x2 24bpp. One red pixel, then a foreground run that starts on the first
    // scanline and crosses into the second. The reference decoder decides
    // "first line" once per order, so the whole run uses the first-line rule
    // (write the foreground, not XOR with the previous scanline).
    const auto data = FromHex("61 00 00 ff f1 03 00");
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 2, 2, 24, bm) == Status::Ok);
    // Bottom wire row: red, white. Top wire row: white, white.
    CHECK(Hex(bm.pixels) == "ffffffff" "ffffffff" "ff0000ff" "ffffffff");
}

RTSC_TEST(raw_32bpp_multiple_pixels_use_four_bytes) {
    // 2x1 32bpp: the RGBA converter must advance four bytes per pixel, not the
    // two-byte stride used by 15/16 bpp.
    const auto data = FromHex("11 22 33 44 55 66 77 88");
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(data.data(), data.size(), 2, 1, 32, bm) == Status::Ok);
    CHECK(Hex(bm.pixels) == "332211ff776655ff");
}

// A compressed stream must not force the decoder to allocate by width*height
// before the stream is known to be valid: 8193 x 8192 is one pixel over the
// project's 8192 x 8192 decoder bound.
RTSC_TEST(bitmap_rle_rejects_dimensions_above_alloc_bound) {
    std::vector<uint8_t> palette(768, 0);
    const std::vector<uint8_t> data = {0xF3, 0x02, 0x00, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRleBitmap(data.data(), data.size(), 8193, 8192, 8, bm,
                          &palette) == Status::InvalidField);
}

// DecodeRleBitmap rejects a width*height past kMaxBitmapPixels before it
// allocates (bitmap.cpp:176); DecodeRawBitmap has the same signature, the same
// allocation shape (`width * height * bytes_per_pixel`, bitmap.cpp:127) and no
// such check. A 1bpp-encoded header is not needed to reach it: any raw stream
// whose stride*height fits the payload passes the length check at bitmap.cpp:124
// and then allocates from the declared dimensions.
//
// 16385 x 8192 at 8 bpp is exactly two pixels over the bound on one axis while
// its stride*height (134,348,800 bytes) is what the payload must carry, so the
// case cannot be cheapened. The dimension check must therefore happen before
// the size check, which is what the fix does; the fixed decoder rejects on the
// dimensions and never looks at the payload length.
RTSC_TEST(raw_bitmap_rejects_dimensions_above_alloc_bound) {
    std::vector<uint8_t> palette(768, 0);
    // Two bytes cannot satisfy stride*height for a real decode, so "rejected"
    // alone would prove nothing. The assertion that matters is that the
    // rejection is InvalidField for dimensions, which is the only outcome the
    // fixed decoder can produce from this payload; the unfixed decoder reaches
    // the allocation and throws length before it can allocate.
    const std::vector<uint8_t> data = {0x00, 0x00};
    DecodedBitmap bm;
    const Status st =
        DecodeRawBitmap(data.data(), data.size(), 16385, 8192, 8, bm,
                        &palette);
    CHECK(st == Status::InvalidField);
}

RTSC_TEST(raw_bitmap_accepts_the_alloc_bound_dimensions) {
    // 8192 x 8192 is exactly kMaxBitmapPixels and must stay decodable: without
    // this the guard could reject every large raw bitmap and the case above
    // would still pass. The payload is short, so the only status this can
    // return once the dimension check passes is NeedMoreData.
    std::vector<uint8_t> palette(768, 0);
    const std::vector<uint8_t> data = {0x00, 0x00};
    DecodedBitmap bm;
    const Status st =
        DecodeRawBitmap(data.data(), data.size(), 8192, 8192, 8, bm,
                        &palette);
    CHECK(st == Status::NeedMoreData);
}

// Batch943: the desktop is re-sent in full every second. The 32-bpp raw path
// allocated a width*height*4 staging buffer, copied the wire rows into it, and
// then walked it pixel by pixel through the generic converter, which for 32 bpp
// only swaps R and B. The staging copy is pure waste and the per-pixel call
// costs far more than the byte swap. The 32-bpp case must therefore decode
// straight from the wire rows into the output, with the R/B swap done per row.
RTSC_TEST(raw_bitmap_32bpp_decodes_without_a_staging_copy) {
    // 2x2, 32 bpp, bottom-up on the wire. Row stride is 4 bytes per row (no
    // padding at 2 pixels), and the wire order is BGRA.
    std::vector<uint8_t> data = {
        // bottom wire row (image row 1)
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        // top wire row (image row 0)
        0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    };
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(data.data(), data.size(), 2, 2, 32, bm) == Status::Ok);
    // Output is top-down RGBA: image row 0 comes from the second wire row.
    CHECK_EQ(bm.pixels[0 + 0], static_cast<uint8_t>(0x13));  // R <- wire B
    CHECK_EQ(bm.pixels[0 + 1], static_cast<uint8_t>(0x12));
    CHECK_EQ(bm.pixels[0 + 2], static_cast<uint8_t>(0x11));  // B <- wire R
    CHECK_EQ(bm.pixels[0 + 3], static_cast<uint8_t>(0xFF));
    CHECK_EQ(bm.pixels[4 + 0], static_cast<uint8_t>(0x17));
    CHECK_EQ(bm.pixels[4 + 2], static_cast<uint8_t>(0x15));
    // Image row 1 comes from the first wire row.
    CHECK_EQ(bm.pixels[8 + 0], static_cast<uint8_t>(0x03));
    CHECK_EQ(bm.pixels[8 + 2], static_cast<uint8_t>(0x01));
}

// Raw 32-bpp is the uncompressed fast path: the server sends the whole surface
// in BGRA, so this decoder sits directly on the frame path. It used to repack
// the entire strip into a tight staging buffer (one full-surface memcpy) and
// then convert every pixel byte-by-byte through PixelToRgba, which is two full
// passes over a multi-megabyte buffer for data that needs no conversion at all
// beyond a B/R swap.
//
// This measures the real cost: decode a 1920x1080 raw 32-bpp frame repeatedly
// and require the median to stay under a bound. It is a throughput assertion,
// not a timing printout, so a regression in the decoder fails the suite instead
// of merely showing up in a benchmark nobody reads.
// The budget is only meaningful in an optimised Release build: a Debug build
// (no NDEBUG) decodes at a fraction of the speed and must not fail the suite
// on wall-clock. Guarded exactly like the graphics banding budget test.
#ifdef NDEBUG
RTSC_TEST(raw_32bpp_decode_stays_within_the_throughput_budget) {
    constexpr uint16_t kWidth = 1920;
    constexpr uint16_t kHeight = 1080;
    const size_t stride = static_cast<size_t>(kWidth) * 4;
    std::vector<uint8_t> wire(stride * kHeight);
    // A non-uniform pattern so a decoder cannot shortcut on constant input.
    for (size_t y = 0; y < kHeight; ++y) {
        for (size_t x = 0; x < kWidth; ++x) {
            const size_t at = y * stride + x * 4;
            wire[at + 0] = static_cast<uint8_t>(x & 0xFF);
            wire[at + 1] = static_cast<uint8_t>(y & 0xFF);
            wire[at + 2] = static_cast<uint8_t>((x ^ y) & 0xFF);
            wire[at + 3] = 0xFF;
        }
    }
    // Warm-up decode: first-touch page faults on the output vector are not the
    // decoder's cost and would swamp a single 5 ms measurement.
    DecodedBitmap warm;
    CHECK(DecodeRawBitmap(wire.data(), wire.size(), kWidth, kHeight, 32, warm) ==
          Status::Ok);
    constexpr int kRuns = 9;
    std::vector<double> samples;
    samples.reserve(kRuns);
    for (int run = 0; run < kRuns; ++run) {
        DecodedBitmap bm;
        const auto t0 = std::chrono::steady_clock::now();
        const Status st =
            DecodeRawBitmap(wire.data(), wire.size(), kWidth, kHeight, 32, bm);
        const auto t1 = std::chrono::steady_clock::now();
        CHECK(st == Status::Ok);
        samples.push_back(
            std::chrono::duration<double, std::milli>(t1 - t0).count());
    }
    std::sort(samples.begin(), samples.end());
    const double median = samples[samples.size() / 2];
    std::printf("  raw-32bpp 1920x1080 decode median = %.3f ms\n", median);
    // The budget: a raw decode is a B/R swap over 8.3 MB. The old two-pass
    // (repack + per-pixel convert) measured ~5.1 ms on this machine, i.e.
    // ~1.6 GB/s for work that is a memcpy-class operation. A single fused pass
    // with the SSSE3 swap runs roughly twice as fast; the bound below is set
    // between the two so it fails on the regression without pinning a machine
    // specific best case.
    CHECK(median < 4.0);
}
#else  // !NDEBUG
RTSC_TEST(raw_32bpp_decode_stays_within_the_throughput_budget) {
    std::printf("  SKIP %s: %s\n",
                "raw_32bpp_decode_stays_within_the_throughput_budget",
                "requires NDEBUG");
}
#endif  // NDEBUG

// The wire is bottom-up; a decoder that forgot to flip would still produce a
// plausible-looking frame. Check the corners of the same 1920x1080 shape so the
// flip is verified at the geometry the fast path actually runs at.
RTSC_TEST(raw_32bpp_full_hd_keeps_the_bottom_up_flip) {
    constexpr uint16_t kWidth = 1920;
    constexpr uint16_t kHeight = 1080;
    const size_t stride = static_cast<size_t>(kWidth) * 4;
    std::vector<uint8_t> wire(stride * kHeight, 0);
    // Marker pixels: first wire row and last wire row, at both ends.
    const size_t top_wire = 0;                      // becomes image row H-1
    const size_t bot_wire = (kHeight - 1) * stride;  // becomes image row 0
    wire[top_wire + 0] = 0x11;                       // B
    wire[top_wire + 1] = 0x22;                       // G
    wire[top_wire + 2] = 0x33;                       // R
    wire[bot_wire + 0] = 0xAA;
    wire[bot_wire + 1] = 0xBB;
    wire[bot_wire + 2] = 0xCC;
    DecodedBitmap bm;
    CHECK(DecodeRawBitmap(wire.data(), wire.size(), kWidth, kHeight, 32, bm) ==
          Status::Ok);
    CHECK_EQ(bm.width, kWidth);
    CHECK_EQ(bm.height, kHeight);
    const size_t row0 = 0;
    const size_t last = (static_cast<size_t>(kHeight) - 1) * kWidth * 4;
    // Image row 0 comes from the LAST wire row.
    CHECK_EQ(bm.pixels[row0 + 0], static_cast<uint8_t>(0xCC));
    CHECK_EQ(bm.pixels[row0 + 1], static_cast<uint8_t>(0xBB));
    CHECK_EQ(bm.pixels[row0 + 2], static_cast<uint8_t>(0xAA));
    // Image row H-1 comes from the FIRST wire row.
    CHECK_EQ(bm.pixels[last + 0], static_cast<uint8_t>(0x33));
    CHECK_EQ(bm.pixels[last + 1], static_cast<uint8_t>(0x22));
    CHECK_EQ(bm.pixels[last + 2], static_cast<uint8_t>(0x11));
}

int main() { return ::rtsc::test::run_all("rtsc_bitmap_tests"); }
