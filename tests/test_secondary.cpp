// Secondary drawing order parsing: SECONDARY_DRAWING_ORDER_HEADER and
// CACHE_BRUSH_ORDER ([MS-RDPEGDI] 2.2.2.2.1.2.1 / 2.2.2.2.1.2.7).
//
// The length facts are checked against the official annotated dumps recorded in
// docs/spec/orders-cache.md (orderLength 0x37 -> actual 68; the Cache Brush dump
// 00 01 08 08 81 08 aa55...).

#include "rtsc/proto/secondary.h"

#include <cstdint>

#include "test_framework.h"

using namespace rtsc::proto;

namespace {

// The official Cache Bitmap Rev3 dump header: 03 37 00 30 0c 08.
//   controlFlags 0x03, orderLength 0x37 (=55), extraFlags 0x0c30, orderType 0x08.
const uint8_t kOfficialHeader[] = {0x03, 0x37, 0x00, 0x30, 0x0c, 0x08};

// The official Cache Brush dump body: 00 01 08 08 81 08 aa 55 aa 55 aa 55 aa 55.
const uint8_t kOfficialBrush[] = {0x00, 0x01, 0x08, 0x08, 0x81, 0x08,
                                 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55,
                                 0xaa, 0x55};

}  // namespace

RTSC_TEST(secondary_header_length_plus_13) {
    SecondaryOrderHeader h;
    size_t used = 0;
    CHECK(ParseSecondaryOrderHeader(kOfficialHeader, sizeof(kOfficialHeader), h,
                                    used) == Status::Ok);
    CHECK_EQ(used, static_cast<size_t>(6));
    CHECK_EQ(h.control_flags, static_cast<uint8_t>(0x03));
    CHECK_EQ(h.order_length, static_cast<int16_t>(0x37));
    CHECK_EQ(h.extra_flags, static_cast<uint16_t>(0x0c30));
    CHECK_EQ(h.order_type, static_cast<uint8_t>(0x08));
    // The spec: actual = orderLength + 13.
    CHECK_EQ(static_cast<size_t>(h.order_length) + 13, static_cast<size_t>(68));
}

RTSC_TEST(secondary_header_rejects_primary_only) {
    const uint8_t b[] = {0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    SecondaryOrderHeader h;
    size_t used = 0;
    CHECK(ParseSecondaryOrderHeader(b, sizeof(b), h, used) == Status::InvalidField);
}

RTSC_TEST(secondary_header_rejects_alternate_only) {
    // A real alternate secondary order: controlFlags 0x02 is the 1-byte ALTSEC
    // header, followed by the order data. The ALTSEC header is not modelled, so
    // it is rejected regardless of how many bytes follow.
    const uint8_t b[] = {0x02, 0x01, 0x02, 0x03};
    SecondaryOrderHeader h;
    size_t used = 0;
    CHECK(ParseSecondaryOrderHeader(b, sizeof(b), h, used) == Status::InvalidField);
}

RTSC_TEST(secondary_header_alternate_single_byte_rejected) {
    // A lone ALTSEC control byte at the end of the buffer is still recognised and
    // refused: the flag check precedes the length check.
    const uint8_t b[] = {0x02};
    SecondaryOrderHeader h;
    size_t used = 0;
    CHECK(ParseSecondaryOrderHeader(b, sizeof(b), h, used) == Status::InvalidField);
}

RTSC_TEST(secondary_header_needs_more_data) {
    const uint8_t b[] = {0x03, 0x00};
    SecondaryOrderHeader h;
    size_t used = 0;
    CHECK(ParseSecondaryOrderHeader(b, sizeof(b), h, used) == Status::NeedMoreData);
}

RTSC_TEST(secondary_header_rejects_short_adjusted_length) {
    // orderLength = -7 -> actual = 6; one less (-8 -> 5) is invalid.
    const uint8_t b[] = {0x03, 0xF8, 0xFF, 0x00, 0x00, 0x00};
    SecondaryOrderHeader h;
    size_t used = 0;
    CHECK(ParseSecondaryOrderHeader(b, sizeof(b), h, used) == Status::InvalidField);
}

RTSC_TEST(cache_brush_parse_official_dump) {
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(kOfficialBrush, sizeof(kOfficialBrush), o, used) ==
          Status::Ok);
    CHECK_EQ(used, sizeof(kOfficialBrush));
    CHECK_EQ(o.cache_entry, static_cast<uint8_t>(0x00));
    CHECK_EQ(o.bitmap_format, static_cast<uint8_t>(kBMF1BPP));
    CHECK_EQ(o.cx, static_cast<uint8_t>(8));
    CHECK_EQ(o.cy, static_cast<uint8_t>(8));
    CHECK_EQ(o.style, static_cast<uint8_t>(0x81));
    CHECK_EQ(o.bytes, static_cast<uint8_t>(8));
    CHECK_EQ(o.brush_data.size(), static_cast<size_t>(8));
    CHECK_EQ(o.brush_data[0], static_cast<uint8_t>(0xaa));
    CHECK_EQ(o.brush_data[7], static_cast<uint8_t>(0x55));
}

RTSC_TEST(cache_brush_rejects_non_8x8) {
    // cx = 4 is not an 8x8 brush.
    const uint8_t b[] = {0x00, 0x01, 0x04, 0x08, 0x81, 0x08,
                         0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55};
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(b, sizeof(b), o, used) == Status::InvalidField);
}

RTSC_TEST(cache_brush_rejects_bytes_mismatch) {
    // iBytes declares 4 but 8 bytes are present.
    const uint8_t b[] = {0x00, 0x01, 0x08, 0x08, 0x81, 0x04,
                         0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55};
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(b, sizeof(b), o, used) == Status::InvalidField);
}

RTSC_TEST(cache_brush_rejects_entry_out_of_range) {
    // cacheEntry MUST be 0..63.
    const uint8_t b[] = {0x40, 0x01, 0x08, 0x08, 0x81, 0x08,
                         0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55};
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(b, sizeof(b), o, used) == Status::InvalidField);
}

RTSC_TEST(alternate_secondary_order_flag) {
    CHECK(IsAlternateSecondaryOrder(0x02));  // only TS_SECONDARY
    CHECK(!IsAlternateSecondaryOrder(0x01));  // primary
    CHECK(!IsAlternateSecondaryOrder(0x03));  // secondary
    CHECK(!IsAlternateSecondaryOrder(0x00));
    CHECK(IsAlternateSecondaryOrder(0x82));  // TS_SECONDARY | orderType bits
}

RTSC_TEST(cache_brush_needs_more_data) {
    const uint8_t b[] = {0x00, 0x01, 0x08, 0x08, 0x81, 0x20, 0xaa, 0x55};
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(b, sizeof(b), o, used) == Status::InvalidField);
}

// ---------------------------------------------------------------------------
// Cache Bitmap - Revision 3 ([MS-RDPEGDI] 2.2.2.2.1.2.8)
// ---------------------------------------------------------------------------

// Hand-computed: extraFlags = cacheId(3b) | bitsPerPixelId(4b) | flags(9b).
//   cacheId = 1, bitsPerPixelId = 6 (32bpp), flags = 0 ->
//   extraFlags = 1 | (6 << 3) = 0x31.
// body = cacheIndex(2) + key1(4) + key2(4) + TS_BITMAP_DATA_EX(12+data).
RTSC_TEST(cache_bitmap_rev3_parses) {
    const uint16_t extra = 0x31;
    std::vector<uint8_t> body = {
        0x05, 0x00,                    // cacheIndex = 5
        0x01, 0x00, 0x00, 0x00,        // key1
        0x02, 0x00, 0x00, 0x00,        // key2
        0x20, 0x00, 0x00, 0x01,        // bpp=32, flags=0, reserved=0, codecID=1
        0x02, 0x00, 0x02, 0x00,        // width=2, height=2
        0x04, 0x00, 0x00, 0x00,        // bitmapDataLength = 4
        0xAA, 0xBB, 0xCC, 0xDD,        // bitmapData
    };
    CacheBitmapRev3Order o;
    CHECK(CacheBitmapRev3Order::parse(extra, body.data(), body.size(), o) ==
          Status::Ok);
    CHECK_EQ(o.cache_id, static_cast<uint8_t>(1));
    CHECK_EQ(o.bits_per_pixel_id, static_cast<uint8_t>(0x6));
    CHECK_EQ(o.bits_per_pixel(), static_cast<uint16_t>(32));
    CHECK_EQ(o.flags, static_cast<uint16_t>(0));
    CHECK_EQ(o.cache_index, static_cast<uint16_t>(5));
    CHECK_EQ(o.key1, static_cast<uint32_t>(1));
    CHECK_EQ(o.key2, static_cast<uint32_t>(2));
    CHECK_EQ(o.bitmap_data.size(), static_cast<size_t>(16));
    CHECK_EQ(o.bitmap_data[0], static_cast<uint8_t>(0x20));
    CHECK_EQ(o.bitmap_data[15], static_cast<uint8_t>(0xDD));
}

// CBR3_DO_NOT_CACHE forces cacheIndex = BITMAPCACHE_WAITING_LIST_INDEX (32767);
// any other index is invalid ([MS-RDPEGDI] 2.2.2.2.1.2.8).
RTSC_TEST(cache_bitmap_rev3_do_not_cache_requires_waiting_list_index) {
    const uint16_t do_not_cache =
        static_cast<uint16_t>(0x31 | (kCbr3DoNotCache << 7));
    const std::vector<uint8_t> base = {
        0x05, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
        0x20, 0x00, 0x00, 0x01, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    // A regular index with DO_NOT_CACHE is invalid.
    CacheBitmapRev3Order o;
    CHECK(CacheBitmapRev3Order::parse(do_not_cache, base.data(), base.size(),
                                      o) == Status::InvalidField);

    // The waiting-list sentinel (32767 = 0x7FFF) is accepted.
    std::vector<uint8_t> sentinel = base;
    sentinel[0] = 0xFF;
    sentinel[1] = 0x7F;
    CHECK(CacheBitmapRev3Order::parse(do_not_cache, sentinel.data(),
                                      sentinel.size(), o) == Status::Ok);
    CHECK_EQ(o.cache_index, static_cast<uint16_t>(32767));

    // The sentinel without DO_NOT_CACHE is invalid.
    const uint16_t normal = 0x31;
    CHECK(CacheBitmapRev3Order::parse(normal, sentinel.data(), sentinel.size(),
                                      o) == Status::InvalidField);
}

// CBR3_IGNORABLE has no meaning and its value is ignored: an order with it set
// still parses identically to the same order without it.
RTSC_TEST(cache_bitmap_rev3_ignorable_flag_is_ignored) {
    const uint16_t ignorable =
        static_cast<uint16_t>(0x31 | (kCbr3Ignorable << 7));
    const std::vector<uint8_t> body = {
        0x05, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
        0x20, 0x00, 0x00, 0x01, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    CacheBitmapRev3Order o;
    CHECK(CacheBitmapRev3Order::parse(ignorable, body.data(), body.size(), o) ==
          Status::Ok);
    CHECK_EQ(o.cache_id, static_cast<uint8_t>(1));
    CHECK_EQ(o.cache_index, static_cast<uint16_t>(5));

    // CBR3_IGNORABLE combined with CBR3_DO_NOT_CACHE: the ignorable bit is
    // ignored, so the DO_NOT_CACHE/index invariant still holds and a regular
    // index is rejected.
    const uint16_t both =
        static_cast<uint16_t>(0x31 | (kCbr3Ignorable << 7) |
                              (kCbr3DoNotCache << 7));
    CHECK(CacheBitmapRev3Order::parse(both, body.data(), body.size(), o) ==
          Status::InvalidField);
}

// A DO_NOT_CACHE order whose cacheIndex is a regular index must be rejected
// even when CBR3_IGNORABLE is also set: the ignorable bit has no effect on the
// DO_NOT_CACHE invariant.
RTSC_TEST(cache_bitmap_rev3_do_not_cache_with_ignorable_still_rejected) {
    const uint16_t both =
        static_cast<uint16_t>(0x31 | (kCbr3Ignorable << 7) |
                              (kCbr3DoNotCache << 7));
    const std::vector<uint8_t> regular = {
        0x05, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
        0x20, 0x00, 0x00, 0x01, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    CacheBitmapRev3Order o;
    CHECK(CacheBitmapRev3Order::parse(both, regular.data(), regular.size(), o) ==
          Status::InvalidField);
}

// bitsPerPixelId has exactly four defined values (CBR23_8BPP 0x3 .. 0x6).
RTSC_TEST(cache_bitmap_rev3_rejects_unknown_bits_per_pixel) {
    const uint16_t extra = static_cast<uint16_t>(0x7 << 3);  // 0x7 undefined
    const std::vector<uint8_t> empty;
    CacheBitmapRev3Order o;
    CHECK(CacheBitmapRev3Order::parse(extra, empty.data(), empty.size(), o) ==
          Status::InvalidField);
}

// A truncated body (fewer than cacheIndex+key1+key2) is NeedMoreData; a body
// that has the fixed fields but no TS_BITMAP_DATA_EX is also NeedMoreData.
RTSC_TEST(cache_bitmap_rev3_rejects_truncated) {
    const uint16_t extra = 0x31;
    CacheBitmapRev3Order o;
    const std::vector<uint8_t> short_body = {0x05, 0x00, 0x01};
    CHECK(CacheBitmapRev3Order::parse(extra, short_body.data(),
                                      short_body.size(), o) ==
          Status::NeedMoreData);

    std::vector<uint8_t> fixed_only = {
        0x05, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    };
    CHECK(CacheBitmapRev3Order::parse(extra, fixed_only.data(),
                                      fixed_only.size(), o) ==
          Status::NeedMoreData);
}

// ---------------------------------------------------------------------------
// Brush form classification ([MS-RDPEGDI] 2.2.2.2.1.2.7 / 2.2.2.2.1.2.7.1)
// ---------------------------------------------------------------------------

RTSC_TEST(brush_bytes_per_pixel_map) {
    CHECK_EQ(BrushBytesPerPixel(kBMF8BPP), static_cast<uint8_t>(1));
    CHECK_EQ(BrushBytesPerPixel(kBMF16BPP), static_cast<uint8_t>(2));
    CHECK_EQ(BrushBytesPerPixel(kBMF24BPP), static_cast<uint8_t>(3));
    CHECK_EQ(BrushBytesPerPixel(kBMF32BPP), static_cast<uint8_t>(4));
    // BMF_1BPP is monochrome, not a byte-packed color depth.
    CHECK_EQ(BrushBytesPerPixel(kBMF1BPP), static_cast<uint8_t>(0));
    CHECK_EQ(BrushBytesPerPixel(0x00), static_cast<uint8_t>(0));
    CHECK_EQ(BrushBytesPerPixel(0xFF), static_cast<uint8_t>(0));
}

RTSC_TEST(classify_brush_form_mono) {
    BrushForm f = BrushForm::kUncompressed;
    CHECK(ClassifyBrushForm(kBMF1BPP, 8, f) == Status::Ok);
    CHECK(f == BrushForm::kMono);
    // A monochrome brush that is not exactly 8 bytes is invalid.
    CHECK(ClassifyBrushForm(kBMF1BPP, 7, f) == Status::InvalidField);
    CHECK(ClassifyBrushForm(kBMF1BPP, 9, f) == Status::InvalidField);
}

RTSC_TEST(classify_brush_form_compressed4) {
    BrushForm f = BrushForm::kMono;
    // 8BPP:  16 + 4*1 = 20
    CHECK(ClassifyBrushForm(kBMF8BPP, 20, f) == Status::Ok);
    CHECK(f == BrushForm::kCompressed4);
    // 16BPP: 16 + 4*2 = 24
    CHECK(ClassifyBrushForm(kBMF16BPP, 24, f) == Status::Ok);
    CHECK(f == BrushForm::kCompressed4);
    // 24BPP: 16 + 4*3 = 28
    CHECK(ClassifyBrushForm(kBMF24BPP, 28, f) == Status::Ok);
    CHECK(f == BrushForm::kCompressed4);
    // 32BPP: 16 + 4*4 = 32
    CHECK(ClassifyBrushForm(kBMF32BPP, 32, f) == Status::Ok);
    CHECK(f == BrushForm::kCompressed4);
}

RTSC_TEST(classify_brush_form_uncompressed) {
    BrushForm f = BrushForm::kMono;
    // 8BPP:  64*1 = 64
    CHECK(ClassifyBrushForm(kBMF8BPP, 64, f) == Status::Ok);
    CHECK(f == BrushForm::kUncompressed);
    // 16BPP: 64*2 = 128
    CHECK(ClassifyBrushForm(kBMF16BPP, 128, f) == Status::Ok);
    CHECK(f == BrushForm::kUncompressed);
    // 24BPP: 64*3 = 192
    CHECK(ClassifyBrushForm(kBMF24BPP, 192, f) == Status::Ok);
    CHECK(f == BrushForm::kUncompressed);
    // 32BPP: 64*4 = 256
    CHECK(ClassifyBrushForm(kBMF32BPP, 256, f) == Status::Ok);
    CHECK(f == BrushForm::kUncompressed);
}

RTSC_TEST(classify_brush_form_fail_closed) {
    BrushForm f = BrushForm::kMono;
    // Unknown color depths.
    CHECK(ClassifyBrushForm(0x00, 8, f) == Status::InvalidField);
    CHECK(ClassifyBrushForm(0x02, 8, f) == Status::InvalidField);
    CHECK(ClassifyBrushForm(0x07, 8, f) == Status::InvalidField);
    // 24BPP iBytes that matches neither 28 nor 192.
    CHECK(ClassifyBrushForm(kBMF24BPP, 27, f) == Status::InvalidField);
    CHECK(ClassifyBrushForm(kBMF24BPP, 29, f) == Status::InvalidField);
    CHECK(ClassifyBrushForm(kBMF24BPP, 100, f) == Status::InvalidField);
    CHECK(ClassifyBrushForm(kBMF24BPP, 191, f) == Status::InvalidField);
}

// Hand-computed COMPRESSED_COLOR_BRUSH: 24BPP, iBytes = 16 + 4*3 = 28. The 16
// index bytes are all zero (P1..P64 -> color1) and the four colors follow.
RTSC_TEST(cache_brush_parse_compressed_color_24bpp) {
    const uint8_t b[] = {
        0x00, 0x05, 0x08, 0x08, 0x81, 0x1C,  // header, iBytes = 28
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // P1..P64 = 0
        0x11, 0x22, 0x33,  // color1
        0x44, 0x55, 0x66,  // color2
        0x77, 0x88, 0x99,  // color3
        0xAA, 0xBB, 0xCC,  // color4
    };
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(b, sizeof(b), o, used) == Status::Ok);
    CHECK_EQ(used, sizeof(b));
    CHECK_EQ(o.bitmap_format, static_cast<uint8_t>(kBMF24BPP));
    CHECK_EQ(o.bytes, static_cast<uint8_t>(28));
    CHECK_EQ(o.brush_data.size(), static_cast<size_t>(28));
}

RTSC_TEST(cache_brush_parse_uncompressed_24bpp) {
    // iBytes = 64*3 = 192.
    std::vector<uint8_t> b(6 + 192, 0x00);
    b[0] = 0x00;
    b[1] = kBMF24BPP;
    b[2] = 8;
    b[3] = 8;
    b[4] = 0x81;
    b[5] = 192;
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(b.data(), b.size(), o, used) == Status::Ok);
    CHECK_EQ(used, static_cast<size_t>(198));
    CHECK_EQ(o.bytes, static_cast<uint8_t>(192));
}

RTSC_TEST(cache_brush_rejects_unknown_form) {
    // 24BPP with iBytes = 100 matches neither the compressed (28) nor the
    // uncompressed (192) encoding: fail closed.
    std::vector<uint8_t> b(6 + 100, 0x00);
    b[0] = 0x00;
    b[1] = kBMF24BPP;
    b[2] = 8;
    b[3] = 8;
    b[4] = 0x81;
    b[5] = 100;
    CacheBrushOrder o;
    size_t used = 0;
    CHECK(ParseCacheBrushOrder(b.data(), b.size(), o, used) ==
          Status::InvalidField);
}
