// RDP 6.0 bitmap compression framing ([MS-RDPEGDI] 2.2.2.5).

#include "rtsc/proto/rdp6.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

namespace {

// ---- Independent orientation oracle (D1) --------------------------------
//
// The production decoder must never be its own oracle. This is a literal
// transcription of FreeRDP's planar_decompress_plane_rle
// (libfreerdp/codec/planar.c), written from the reference implementation's
// control flow instead of from src/proto/rdp6.cpp: for bitmap updates FreeRDP
// passes vFlip=TRUE, so the loop starts at beg = height-1 and walks IMAGE rows
// downwards (inc = -1) while consuming the stream upwards; a delta row reads
// the scanline decoded immediately before, rows[nSrcY - inc] -- the image row
// BELOW. The production decoder uses the opposite formulation (ascending
// stream counter, dst = height-1-s), so a shared sign/orientation mistake
// cannot cancel out. Nothing here calls DecodeRdp6Bitmap / DecodeRdp6Plane.

bool ReferenceDecodePlane(const uint8_t* data, size_t size, bool rle,
                          uint16_t width, uint16_t height,
                          std::vector<uint8_t>& out, size_t& consumed) {
    consumed = 0;
    const size_t plane_size = static_cast<size_t>(width) * height;
    out.assign(plane_size, 0);
    const int32_t beg = static_cast<int32_t>(height) - 1;
    const int32_t end = -1;
    const int32_t inc = -1;
    if (!rle) {
        if (size < plane_size) return false;
        size_t s = 0;
        for (int32_t y = beg; y != end; y += inc, ++s) {
            std::memcpy(out.data() + static_cast<size_t>(y) * width,
                        data + s * width, width);
        }
        consumed = plane_size;
        return true;
    }
    const uint8_t* sptr = data;
    const uint8_t* const eptr = data + size;
    for (int32_t y = beg; y != end; y += inc) {
        uint8_t* const row = out.data() + static_cast<size_t>(y) * width;
        const uint8_t* const prev =
            (y == beg) ? nullptr
                       : out.data() + static_cast<size_t>(y - inc) * width;
        int32_t pixel = 0;  // FreeRDP resets the running pixel per scanline
        size_t x = 0;
        while (x < width) {
            if (sptr == eptr) return false;
            const uint32_t cb = *sptr++;
            if (cb == 0) return false;  // empty segment: FreeRDP would spin
            uint32_t run = cb & 0x0F;
            uint32_t raw = (cb >> 4) & 0x0F;
            if (run == 1) {
                run = raw + 16;
                raw = 0;
            } else if (run == 2) {
                run = raw + 32;
                raw = 0;
            }
            if (x + raw + run > static_cast<size_t>(width)) return false;
            for (uint32_t i = 0; i < raw; ++i) {
                if (sptr == eptr) return false;
                const uint8_t b = *sptr++;
                if (prev == nullptr) {
                    pixel = b;
                    row[x] = static_cast<uint8_t>(pixel);
                } else {
                    pixel = (b & 1) ? -(static_cast<int32_t>(b >> 1) + 1)
                                    : static_cast<int32_t>(b >> 1);
                    row[x] = static_cast<uint8_t>(
                        static_cast<int16_t>(prev[x] + pixel));
                }
                ++x;
            }
            for (uint32_t i = 0; i < run; ++i) {
                row[x] = (prev == nullptr)
                             ? static_cast<uint8_t>(pixel)
                             : static_cast<uint8_t>(
                                   static_cast<int16_t>(prev[x] + pixel));
                ++x;
            }
        }
    }
    consumed = static_cast<size_t>(sptr - data);
    return true;
}

// ARGB (CLL=0) plane assembly on top of the oracle, still production-free.
struct ReferencePlanes {
    std::vector<uint8_t> alpha;
    std::vector<uint8_t> r;
    std::vector<uint8_t> g;
    std::vector<uint8_t> b;
};

bool ReferenceDecodeArgb(const std::vector<uint8_t>& data, uint16_t width,
                         uint16_t height, ReferencePlanes& out) {
    if (data.empty()) return false;
    const uint8_t header = data[0];
    const bool chroma_subsampling = (header & 0x08) != 0;
    const bool rle = (header & 0x10) != 0;
    const bool no_alpha = (header & 0x20) != 0;
    if ((header & 0x07) != 0 || chroma_subsampling) return false;  // ARGB only
    size_t pos = 1;
    if (!no_alpha) {
        size_t used = 0;
        if (!ReferenceDecodePlane(data.data() + pos, data.size() - pos, rle,
                                  width, height, out.alpha, used)) {
            return false;
        }
        pos += used;
    } else {
        out.alpha.assign(static_cast<size_t>(width) * height, 0xFF);
    }
    std::vector<uint8_t>* const planes[3] = {&out.r, &out.g, &out.b};
    for (auto* plane : planes) {
        if (pos > data.size()) return false;
        size_t used = 0;
        if (!ReferenceDecodePlane(data.data() + pos, data.size() - pos, rle,
                                  width, height, *plane, used)) {
            return false;
        }
        pos += used;
    }
    return pos == data.size();
}

}  // namespace

RTSC_TEST(rdp6_format_header_round_trip) {
    // CLL=3, CS=1, RLE=1, NA=0, Reserved=0 -> 0x03 | 0x08 | 0x10 = 0x1B.
    Rdp6FormatHeader h;
    CHECK(Rdp6FormatHeader::parse(0x1B, h) == Status::Ok);
    CHECK_EQ(h.cll, static_cast<uint8_t>(3));
    CHECK(h.chroma_subsampling);
    CHECK(h.rle);
    CHECK(!h.no_alpha);
    CHECK_EQ(h.encode(), static_cast<uint8_t>(0x1B));
}

RTSC_TEST(rdp6_format_header_argb_no_alpha) {
    // CLL=0 (ARGB), NA=1 (no alpha plane) -> 0x20.
    Rdp6FormatHeader h;
    CHECK(Rdp6FormatHeader::parse(0x20, h) == Status::Ok);
    CHECK_EQ(h.cll, static_cast<uint8_t>(0));
    CHECK(h.no_alpha);
    CHECK(!h.rle);
    CHECK(!h.chroma_subsampling);
    CHECK_EQ(h.encode(), static_cast<uint8_t>(0x20));
}

RTSC_TEST(rdp6_format_header_rejects_cs_without_cll) {
    // Chroma subsampling with CLL=0 is invalid.
    Rdp6FormatHeader h;
    CHECK(Rdp6FormatHeader::parse(0x08, h) == Status::InvalidField);
}

// ---- RLE planes: per-scanline state machine ([MS-RDPEGDI] 2.2.2.5.1.2,
// oracle: FreeRDP libfreerdp/codec/planar.c planar_decompress_plane_rle) ----
//
// Each plane is a sequence of per-row segment lists, NOT one whole-plane RLE
// stream: row 0 carries absolute plane values, rows >= 1 carry signed-magnitude
// deltas against the same x of the reconstructed row above, and the running
// `pixel` resets to 0 at every row start (a run with no preceding raw byte in
// the row fills with that 0).

RTSC_TEST(rdp6_rle_row0_raw_and_run) {
    // controlByte = cRawBytes (high nibble) | nRunLength (low nibble).
    // Plane R: cb=0x20 -> 2 raw bytes (A1 A2); cb=0x03 -> run 3 of pixel A2.
    // Row 0 only (height=1), so runs repeat the last raw value.
    // header 0x30 = CLL=0, CS=0, RLE=1, NA=1.
    const std::vector<uint8_t> data = {
        0x30, 0x20, 0xA1, 0xA2, 0x03, 0x20, 0xB1,
        0xB2, 0x03, 0x20, 0xC1, 0xC2, 0x03,
    };
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 5, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(20));
    for (int x = 0; x < 5; ++x) {
        const uint8_t r = (x == 0) ? 0xA1 : 0xA2;
        const uint8_t g = (x == 0) ? 0xB1 : 0xB2;
        const uint8_t b = (x == 0) ? 0xC1 : 0xC2;
        CHECK_EQ(bm.pixels[x * 4 + 0], r);
        CHECK_EQ(bm.pixels[x * 4 + 1], g);
        CHECK_EQ(bm.pixels[x * 4 + 2], b);
        CHECK_EQ(bm.pixels[x * 4 + 3], static_cast<uint8_t>(0xFF));
    }
}

RTSC_TEST(rdp6_rle_extended_run_lengths) {
    // Extended runs: low-nibble nRunLength==1 -> run = 16 + cRawBytes;
    // nRunLength==2 -> run = 32 + cRawBytes; the raw count becomes 0.
    // Width 48.
    // R: cb=0x10 (1 raw 0x77) + cb=0xF2 (run=32+15=47) -> 48 x 0x77.
    // G: cb=0x30 (3 raw 01 02 03) + cb=0xD2 (run=32+13=45) -> 48 pixels.
    // B: cb=0x10 (1 raw 0x55) + cb=0xF2 (run=47).
    const std::vector<uint8_t> data = {
        0x30, 0x10, 0x77, 0xF2, 0x30, 0x01, 0x02, 0x03, 0xD2, 0x10, 0x55, 0xF2,
    };
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 48, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(48 * 4));
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0x77));
    CHECK_EQ(bm.pixels[47 * 4 + 0], static_cast<uint8_t>(0x77));
    CHECK_EQ(bm.pixels[0 * 4 + 1], static_cast<uint8_t>(0x01));
    CHECK_EQ(bm.pixels[1 * 4 + 1], static_cast<uint8_t>(0x02));
    CHECK_EQ(bm.pixels[2 * 4 + 1], static_cast<uint8_t>(0x03));
    CHECK_EQ(bm.pixels[47 * 4 + 1], static_cast<uint8_t>(0x03));
    CHECK_EQ(bm.pixels[0 * 4 + 2], static_cast<uint8_t>(0x55));
    CHECK_EQ(bm.pixels[47 * 4 + 2], static_cast<uint8_t>(0x55));
}

RTSC_TEST(rdp6_rle_rejects_zero_control_byte) {
    // An empty segment (controlByte 0) can never advance the scanline.
    const std::vector<uint8_t> data = {0x30, 0x00, 0x04, 0x04, 0x04};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 1, bm) ==
          Status::InvalidField);
}

RTSC_TEST(rdp6_rle_run_without_base_byte_fills_running_pixel_zero) {
    // A run with no raw byte in front of it fills with the running pixel,
    // which is 0 at the start of every row (FreeRDP fills with pixel; the old
    // "run needs a base byte" reading made real 32bpp streams InvalidField).
    // 4x1, every plane a single pure run of 4 (cb=0x04) -> all black.
    const std::vector<uint8_t> data = {0x30, 0x04, 0x04, 0x04};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(16));
    for (size_t i = 0; i < 16; ++i) {
        const uint8_t expected = (i % 4 == 3) ? 0xFF : 0x00;
        CHECK_EQ(bm.pixels[i], expected);
    }
}

RTSC_TEST(rdp6_rle_rejects_truncated_raw) {
    // cb=0x20 claims 2 raw bytes but the buffer ends after 1.
    const std::vector<uint8_t> data = {0x30, 0x20, 0xAA};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 1, bm) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdp6_rle_row_delta_and_run_use_previous_scanline) {
    // The per-row state machine, including the two cases the whole-plane flat
    // model gets wrong:
    //  * row 1 opens with a pure run: the running pixel is 0 (reset per row),
    //    so the row copies the row above instead of repeating stale stream
    //    bytes as deltas;
    //  * a run on rows >= 1 repeats the running DELTA, adding it to each
    //    x's own previous-scanline value.
    // 4x3. Plane R (stream scanlines are BOTTOM-UP):
    //   stream row0: 0x10 (raw AB), 0x03 (run 3)     -> image row 2: AB AB AB AB
    //   stream row1: 0x04 (run 4, pixel=0)           -> image row 1: prev+0 = AB AB AB AB
    //   stream row2: 0x10 (delta 0x04 = +2), 0x03    -> image row 0: prev+2 = AD AD AD AD
    const std::vector<uint8_t> data = {
        0x30,                                          // RLE, no alpha
        0x10, 0xAB, 0x03, 0x04, 0x10, 0x04, 0x03,      // R
        0x10, 0x10, 0x03, 0x04, 0x10, 0x04, 0x03,      // G
        0x10, 0x20, 0x03, 0x04, 0x10, 0x04, 0x03,      // B
    };
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 3, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(4 * 3 * 4));
    // Image rows top->bottom = stream rows 2,1,0.
    const uint8_t r_rows[3] = {0xAD, 0xAB, 0xAB};
    const uint8_t g_rows[3] = {0x12, 0x10, 0x10};
    const uint8_t b_rows[3] = {0x22, 0x20, 0x20};
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 4; ++x) {
            const size_t i = (static_cast<size_t>(y) * 4 + x) * 4;
            CHECK_EQ(bm.pixels[i + 0], r_rows[y]);
            CHECK_EQ(bm.pixels[i + 1], g_rows[y]);
            CHECK_EQ(bm.pixels[i + 2], b_rows[y]);
            CHECK_EQ(bm.pixels[i + 3], static_cast<uint8_t>(0xFF));
        }
    }
}

RTSC_TEST(rdp6_rle_row_delta_signed_magnitude) {
    // 2x2. Rows >= 1 carry signed-magnitude deltas (bit 0 = sign, value =
    // delta >> 1, negative adds one): 0x01 -> -1, 0x03 -> -2, 0x02 -> +1.
    // Stream rows are BOTTOM-UP: stream row0 (raw FF 0A) -> image row 1,
    // stream row1 (deltas 01 03 -> FE 08) -> image row 0.
    // R: stream row0 = FF 0A; stream row1 = FE 08.
    // G: all zero. B: stream row0 = 05 06; stream row1 = 06 06.
    const std::vector<uint8_t> data = {
        0x30, 0x20, 0xFF, 0x0A, 0x20, 0x01, 0x03, 0x20, 0x00,
        0x00, 0x20, 0x00, 0x00, 0x20, 0x05, 0x06, 0x20, 0x02,
        0x00,
    };
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 2, 2, bm) == Status::Ok);
    // Image row 0 = stream row1: R=FE 08, G=00 00, B=06 06.
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0xFE));
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(0x06));
    CHECK_EQ(bm.pixels[4], static_cast<uint8_t>(0x08));
    CHECK_EQ(bm.pixels[6], static_cast<uint8_t>(0x06));
    // Image row 1 = stream row0: R=FF 0A, G=00 00, B=05 06.
    CHECK_EQ(bm.pixels[8], static_cast<uint8_t>(0xFF));
    CHECK_EQ(bm.pixels[9], static_cast<uint8_t>(0x00));
    CHECK_EQ(bm.pixels[10], static_cast<uint8_t>(0x05));
    CHECK_EQ(bm.pixels[12], static_cast<uint8_t>(0x0A));
    CHECK_EQ(bm.pixels[14], static_cast<uint8_t>(0x06));
}

RTSC_TEST(rdp6_rle_delta_clamp_is_truncating) {
    // FreeRDP clamps via a plain cast ((UINT8)(INT16)value), i.e. modulo 256,
    // not saturation. 1x2: R row0 = 0xF0, row1 delta 0x7E (+63) -> 303 ->
    // (uint8_t)303 = 0x2F.
    const std::vector<uint8_t> data = {
        0x30, 0x10, 0xF0, 0x10, 0x7E,  // R
        0x10, 0x10, 0x10, 0x01,        // G: -1 -> 0x0F
        0x10, 0x00, 0x10, 0x00,        // B: +0
    };
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 2, bm) == Status::Ok);
    // Bottom-up: image row 0 = stream row1 (the +63 clamped row, and the G
    // -1 delta row); image row 1 = stream row0.
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0x2F));
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(0x0F));
    CHECK_EQ(bm.pixels[4], static_cast<uint8_t>(0xF0));
    CHECK_EQ(bm.pixels[5], static_cast<uint8_t>(0x10));
}

RTSC_TEST(rdp6_rle_segment_must_not_cross_row_boundary) {
    // A segment emitting more than the row width is rejected (FreeRDP: "too
    // many pixels in scanline"). 2x2, plane R opens with 4 raw bytes.
    const std::vector<uint8_t> data = {0x30, 0x24, 0x01, 0x02, 0x03, 0x04,
                                       0x04, 0x04, 0x04};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 2, 2, bm) ==
          Status::InvalidField);
}

RTSC_TEST(rdp6_rle_run_overflow_rejects) {
    // 4x1: a pure run of 5 exceeds the row width.
    const std::vector<uint8_t> data = {0x30, 0x05, 0x04, 0x04, 0x04};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 1, bm) ==
          Status::InvalidField);
}

RTSC_TEST(rdp6_rle_1x1_bitmap) {
    // Smallest plane: one raw byte per plane (cb=0x10).
    const std::vector<uint8_t> data = {0x30, 0x10, 0x11, 0x10, 0x22, 0x10, 0x33};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0x11));
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(0x22));
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(0x33));
    CHECK_EQ(bm.pixels[3], static_cast<uint8_t>(0xFF));
}

RTSC_TEST(rdp6_rle_aycocg_planes_use_same_state_machine) {
    // 1x2, CLL=1, NA=1, RLE (header 0x31). RLE Y/Co/Cg planes; row 1 delta 0.
    const std::vector<uint8_t> data = {
        0x31, 0x10, 0x80, 0x10, 0x00,  // Y
        0x10, 0x40, 0x10, 0x00,        // Co
        0x10, 0x00, 0x10, 0x00,        // Cg
    };
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 2, bm) == Status::Ok);
    for (int y = 0; y < 2; ++y) {
        CHECK_EQ(bm.pixels[y * 4 + 0], static_cast<uint8_t>(64));   // R
        CHECK_EQ(bm.pixels[y * 4 + 1], static_cast<uint8_t>(128));  // G
        CHECK_EQ(bm.pixels[y * 4 + 2], static_cast<uint8_t>(192));  // B
        CHECK_EQ(bm.pixels[y * 4 + 3], static_cast<uint8_t>(0xFF));
    }
}

RTSC_TEST(rdp6_bitmap_raw_argb_no_alpha) {
    // 2x1, ARGB, no alpha, raw planes: header + R + G + B + pad.
    const std::vector<uint8_t> data = {0x20, 0x10, 0x20, 0x30, 0x40,
                                       0x50, 0x60, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 2, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(8));
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0x10));  // R
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(0x30));  // G
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(0x50));  // B
    CHECK_EQ(bm.pixels[3], static_cast<uint8_t>(0xFF));  // A (default opaque)
    CHECK_EQ(bm.pixels[4], static_cast<uint8_t>(0x20));
    CHECK_EQ(bm.pixels[7], static_cast<uint8_t>(0xFF));
}

RTSC_TEST(rdp6_bitmap_raw_argb_with_alpha) {
    // 1x1 with alpha: header(NA=0) + A + R + G + B + pad.
    const std::vector<uint8_t> data = {0x00, 0x80, 0x10, 0x20, 0x30, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(4));
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0x10));
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(0x20));
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(0x30));
    CHECK_EQ(bm.pixels[3], static_cast<uint8_t>(0x80));  // alpha
}

RTSC_TEST(rdp6_bitmap_rle_with_row_delta) {
    // 1x2, ARGB, RLE planes. Stream rows are BOTTOM-UP: the first stream
    // scanline is the bottom image row, the second is the delta row above.
    // header 0x30 (CLL=0, RLE=1, NA=1). One segment per row (a segment never
    // crosses a scanline). Each plane: cb=0x10 -> 1 raw byte.
    // Delta byte d: bit0=sign, d>>1 magnitude.
    // R: {0x10, 0x10, 0x10, 0x0A} -> stream row0 0x10 (image bottom);
    //    stream row1 delta 0x0A -> +5 -> 0x15 (image top)
    // G: {0x10, 0x20, 0x10, 0x06} -> +3 -> {0x20, 0x23}
    // B: {0x10, 0x30, 0x10, 0x02} -> +1 -> {0x30, 0x31}
    const std::vector<uint8_t> data = {0x30, 0x10, 0x10, 0x10, 0x0A, 0x10, 0x20,
                                       0x10, 0x06, 0x10, 0x30, 0x10, 0x02};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 2, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(8));
    // Image row 0 (top) = stream row1 (delta row).
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0x15));
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(0x23));
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(0x31));
    // Image row 1 (bottom) = stream row0 (absolute row).
    CHECK_EQ(bm.pixels[4], static_cast<uint8_t>(0x10));
    CHECK_EQ(bm.pixels[5], static_cast<uint8_t>(0x20));
    CHECK_EQ(bm.pixels[6], static_cast<uint8_t>(0x30));
}

RTSC_TEST(rdp6_bitmap_rle_negative_delta) {
    // 1x2, ARGB, RLE. Stream rows are BOTTOM-UP: stream row0 (0x20) is the
    // bottom image row; stream row1 delta byte 0x07 -> bit0=1 ->
    // -((7>>1)+1) = -4 -> 0x20-4 = 0x1C is the TOP image row.
    // R: {0x10, 0x20, 0x10, 0x07} -> image rows (top,bottom) = {0x1C, 0x20};
    // G: {0x10, 0x20, 0x10, 0x00} -> {0x20, 0x20};
    // B: {0x10, 0x20, 0x10, 0x00} -> {0x20, 0x20}.
    const std::vector<uint8_t> data = {0x30, 0x10, 0x20, 0x10, 0x07, 0x10, 0x20,
                                       0x10, 0x00, 0x10, 0x20, 0x10, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 2, bm) == Status::Ok);
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(0x1C));  // 0x20 - 4, top row
    CHECK_EQ(bm.pixels[4], static_cast<uint8_t>(0x20));  // bottom row
}

RTSC_TEST(rdp6_rle_segment_crossing_rows_is_rejected) {
    // The old whole-plane flat model let one segment's raw bytes flow across a
    // scanline ({0x20, 0x10, 0x0A} for a 1x2 plane). The per-scanline model
    // rejects it exactly like FreeRDP's "too many pixels in scanline".
    const std::vector<uint8_t> data = {0x30, 0x20, 0x10, 0x0A, 0x10, 0x20,
                                       0x00, 0x10, 0x20, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 2, bm) ==
          Status::InvalidField);
}

RTSC_TEST(rdp6_bitmap_aycocg_no_subsampling) {
    // 1x1, CLL=1, no alpha (NA=1), no subsampling. header = 0x01 | 0x20 = 0x21.
    // Planes: Y=0x80, Co=0x40, Cg=0x00.
    // T = Y - Cg = 128; R = T - Co = 64; G = Y + Cg = 128; B = T + Co = 192.
    const std::vector<uint8_t> data = {0x21, 0x80, 0x40, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(64));   // R
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(128));  // G
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(192));  // B
    CHECK_EQ(bm.pixels[3], static_cast<uint8_t>(0xFF));
}

RTSC_TEST(rdp6_bitmap_aycocg_chroma_subsampling) {
    // 2x2, CLL=1, CS=1, NA=1. header = 0x01 | 0x08 | 0x20 = 0x29.
    // Y plane = 4 bytes; Co/Cg planes = 1 byte each (2x2 -> 1x1).
    const std::vector<uint8_t> data = {0x29, 0x80, 0x80, 0x80, 0x80,
                                       0x40, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 2, 2, bm) == Status::Ok);
    // The single chroma sample is upsampled to all four pixels.
    for (size_t i = 0; i < 4; ++i) {
        CHECK_EQ(bm.pixels[i * 4 + 0], static_cast<uint8_t>(64));
        CHECK_EQ(bm.pixels[i * 4 + 1], static_cast<uint8_t>(128));
        CHECK_EQ(bm.pixels[i * 4 + 2], static_cast<uint8_t>(192));
    }
}

RTSC_TEST(rdp6_bitmap_aycocg_negative_chroma_clamps) {
    // CLL=1, Co = 0x80 -> (int8_t)0x80 = -128. Y=0x10, Cg=0.
    // T = 16; R = 16 - (-128) = 144; G = 16; B = 16 + (-128) = -112 -> clamp 0.
    const std::vector<uint8_t> data = {0x21, 0x10, 0x80, 0x00};
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 1, 1, bm) == Status::Ok);
    CHECK_EQ(bm.pixels[0], static_cast<uint8_t>(144));  // R
    CHECK_EQ(bm.pixels[1], static_cast<uint8_t>(16));   // G
    CHECK_EQ(bm.pixels[2], static_cast<uint8_t>(0));    // B clamped
}

RTSC_TEST(rdp6_aycocg_chroma_2x2_with_odd_height) {
    // D2: AYCoCg + 2x2 chroma subsampling on an ODD 3x3 tile. Per
    // [MS-RDPEGDI] 2.2.2.5.1 the chroma planes are sampled at even
    // coordinates: pixel (x, y) reads chroma sample (x/2, y/2), and an odd
    // extent rounds the plane up to ceil(w/2) x ceil(h/2) = 2x2. Chroma is
    // therefore shared by each 2x2 block, and the bottom/right pixel (2,2)
    // still samples block (1,1) -> chroma slot 3. Luma stays full 3x3.
    // Raw planes are bottom-up like every RDP6 plane, so the luma stream rows
    // are image rows 2,1,0.
    //   Y  image rows: y0 = 16 17 18, y1 = 19 20 21, y2 = 22 23 24
    //   Co image rows: [2 4] (row0), [6 8] (row1) -> raster slots 0..3
    //   Cg: all 0
    // Header 0x29 = CLL=1, CS=1, RLE=0, NA=1.
    const std::vector<uint8_t> data = {
        0x29,
        22, 23, 24, 19, 20, 21, 16, 17, 18,  // Y, bottom-up
        6, 8, 2, 4,                          // Co, bottom-up (row1 then row0)
        0, 0, 0, 0,                          // Cg
    };
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 3, 3, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(3 * 3 * 4));

    // Expected values derived from the sampling coordinates, not from the
    // production output: with Cg = 0, t = Y, R = t - Co, G = Y, B = t + Co
    // (inverse AYCoCg; Co/Cg are signed bytes and CLL=1 means no shift).
    //   y=0: (0,0) Y=16 Co[s0]=2 -> 14,16,18
    //        (1,0) Y=17 Co[s0]=2 -> 15,17,19
    //        (2,0) Y=18 Co[s1]=4 -> 14,18,22
    //   y=1: (0,1) Y=19 Co[s0]=2 -> 17,19,21
    //        (1,1) Y=20 Co[s0]=2 -> 18,20,22
    //        (2,1) Y=21 Co[s1]=4 -> 17,21,25
    //   y=2: (0,2) Y=22 Co[s2]=6 -> 16,22,28
    //        (1,2) Y=23 Co[s2]=6 -> 17,23,29
    //        (2,2) Y=24 Co[s3]=8 -> 16,24,32   (edge pixel, last chroma block)
    const uint8_t want[3][3][3] = {
        {{14, 16, 18}, {15, 17, 19}, {14, 18, 22}},
        {{17, 19, 21}, {18, 20, 22}, {17, 21, 25}},
        {{16, 22, 28}, {17, 23, 29}, {16, 24, 32}},
    };
    for (size_t y = 0; y < 3; ++y) {
        for (size_t x = 0; x < 3; ++x) {
            const size_t i = (y * 3 + x) * 4;
            CHECK_EQ(bm.pixels[i + 0], want[y][x][0]);
            CHECK_EQ(bm.pixels[i + 1], want[y][x][1]);
            CHECK_EQ(bm.pixels[i + 2], want[y][x][2]);
            CHECK_EQ(bm.pixels[i + 3], static_cast<uint8_t>(0xFF));
        }
    }
}

// ---- Real-machine vectors (captured from 192.168.1.7, 32bpp session) ------
// Both tiles are 64x64 bpp=32 flags=0x0001 (BITMAP_COMPRESSION, no
// NO_BITMAP_COMPRESSION_HDR) RDP6 planar streams: the stream starts at the
// format header 0x10 (CLL=0, CS=0, RLE=1, alpha plane present) with no
// TS_CD_HEADER. The old whole-plane decoder returned InvalidField on them.

RTSC_TEST(rdp6_real_machine_tile_all_black_513B) {
    // Canonical vector from the defect report (head 10 f2 11 f2 ...). Every
    // row of every plane is two extended runs (47 + 17 = 64), so each plane
    // occupies exactly 128 bytes: 4 planes + 1 format header = 513. The tile
    // decodes to a fully transparent black region (the server's desktop tiles
    // carry alpha byte 0), which is exactly what the bytes say.
    const std::vector<uint8_t> data = {
        0x10, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11,    };
    CHECK_EQ(data.size(), static_cast<size_t>(513));
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 64, 64, bm) == Status::Ok);
    CHECK_EQ(bm.width, static_cast<uint16_t>(64));
    CHECK_EQ(bm.height, static_cast<uint16_t>(64));
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(64 * 64 * 4));
    for (size_t i = 0; i < bm.pixels.size(); ++i) {
        CHECK_EQ(bm.pixels[i], static_cast<uint8_t>(0x00));
    }
}

namespace {

// The 1320-byte content tile from the 192.168.1.7 capture, shared by the
// content test and the orientation-oracle tests below.
const std::vector<uint8_t>& RealMachineTile1320B() {
    // Content tile captured in the same session: rich RGB planes (4042/4096
    // non-black pixels, 43 distinct colours), all-zero alpha plane.
    static const std::vector<uint8_t> kData = {
        0x10, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0x1f, 0xff, 0xd2, 0x03, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0x22, 0x14, 0x02, 0x7f, 0x00, 0x00, 0x02, 0x00, 0x00, 0x02, 0x00,
        0x03, 0x32, 0x13, 0x01, 0x13, 0x00, 0x4d, 0x02, 0x01, 0x02, 0x00, 0x04, 0x22, 0x34, 0x01, 0x02,
        0x00, 0x3f, 0x01, 0x02, 0x00, 0x05, 0x32, 0x33, 0x01, 0x02, 0x00, 0x2f, 0x02, 0x00, 0x06, 0x42,
        0xbd, 0x01, 0x02, 0x00, 0x00, 0x02, 0x01, 0x00, 0x01, 0x02, 0x01, 0x00, 0x04, 0x22, 0x63, 0x02,
        0x00, 0x00, 0x01, 0x02, 0x00, 0x3f, 0x02, 0x01, 0x00, 0x03, 0xb2, 0x3f, 0x01, 0x02, 0x00, 0x03,
        0x22, 0xaf, 0x01, 0x02, 0x02, 0x02, 0x01, 0x00, 0x01, 0x02, 0x01, 0x00, 0x05, 0x32, 0xbf, 0x01,
        0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00, 0x03, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xb1, 0x2f, 0x33, 0x00, 0x41, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11,
        0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0x52, 0x13, 0x02, 0x55, 0x00, 0x00, 0xdd, 0xdd,
        0x00, 0x67, 0x91, 0x02, 0x02, 0x02, 0x76, 0x00, 0x32, 0x87, 0x47, 0x02, 0xdf, 0x01, 0x01, 0x01,
        0x76, 0x00, 0x86, 0x47, 0x94, 0x93, 0x01, 0x01, 0x58, 0x76, 0x00, 0x32, 0x87, 0xe9, 0xdf, 0xde,
        0x00, 0x00, 0x00, 0x75, 0x00, 0x95, 0x95, 0xcc, 0x92, 0x00, 0x00, 0xcd, 0x73, 0x47, 0x00, 0x32,
        0x36, 0xcb, 0x96, 0x00, 0x93, 0xe0, 0x02, 0x02, 0xdd, 0x00, 0x00, 0x53, 0x54, 0x00, 0x26, 0x74,
        0x00, 0xc2, 0x6c, 0xdf, 0x01, 0x01, 0xab, 0xdd, 0x00, 0x20, 0x91, 0x91, 0xf2, 0x3c, 0xf8, 0xab,
        0x00, 0x20, 0x4a, 0x94, 0x32, 0x3f, 0xcc, 0xe9, 0x00, 0x09, 0x20, 0x48, 0xdf, 0x32, 0x84, 0xcd,
        0xcb, 0xce, 0x00, 0x00, 0x00, 0x76, 0x00, 0x3d, 0xf7, 0xac, 0x00, 0x10, 0xde, 0x42, 0xee, 0x01,
        0x00, 0x02, 0x02, 0x02, 0x75, 0x00, 0x00, 0xe0, 0x02, 0x02, 0x58, 0xde, 0x00, 0x52, 0xf0, 0xcd,
        0x01, 0x01, 0x01, 0x00, 0x00, 0xde, 0x01, 0x01, 0x01, 0xcd, 0x00, 0x00, 0xcd, 0xde, 0x13, 0x00,
        0x35, 0x75, 0x48, 0x00, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11,
        0x1f, 0xbd, 0x0b, 0x2f, 0x89, 0xbd, 0x41, 0x1f, 0x6c, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f,
        0x04, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f,
        0x02, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f,
        0x04, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f,
        0x02, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0xff, 0xd2, 0x03, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0x22, 0x14, 0x02, 0x7f, 0x00,
        0x00, 0x02, 0x00, 0x00, 0x02, 0x00, 0x03, 0x32, 0x13, 0x01, 0x13, 0x00, 0x4d, 0x02, 0x01, 0x02,
        0x00, 0x04, 0x22, 0x34, 0x01, 0x02, 0x00, 0x3f, 0x01, 0x02, 0x00, 0x05, 0x32, 0x33, 0x01, 0x02,
        0x00, 0x2f, 0x02, 0x00, 0x06, 0x42, 0xbd, 0x01, 0x02, 0x00, 0x00, 0x02, 0x01, 0x00, 0x01, 0x02,
        0x01, 0x00, 0x04, 0x22, 0x63, 0x02, 0x00, 0x00, 0x01, 0x02, 0x00, 0x3f, 0x02, 0x01, 0x00, 0x03,
        0xb2, 0x3f, 0x01, 0x02, 0x00, 0x03, 0x22, 0xaf, 0x01, 0x02, 0x02, 0x02, 0x01, 0x00, 0x01, 0x02,
        0x01, 0x00, 0x05, 0x32, 0xbf, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00,
        0x03, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xb1, 0x2f, 0x33, 0x00, 0x41,
        0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x01, 0x10, 0x91,
        0x42, 0xa5, 0x91, 0x02, 0x02, 0x02, 0xce, 0x00, 0x00, 0x76, 0x47, 0x00, 0x67, 0xce, 0x02, 0x02,
        0x02, 0xdd, 0x00, 0x32, 0x87, 0xdd, 0x94, 0x49, 0x01, 0x01, 0xa0, 0xdd, 0x00, 0x86, 0xdd, 0xcb,
        0x01, 0x01, 0x01, 0xe0, 0xdd, 0x00, 0x32, 0x87, 0xe0, 0x49, 0x48, 0x00, 0x00, 0x92, 0xde, 0x00,
        0x86, 0xab, 0x93, 0x00, 0x00, 0x00, 0x93, 0xab, 0x00, 0x22, 0x46, 0x91, 0x74, 0x48, 0x00, 0xd7,
        0x4a, 0x02, 0x02, 0x47, 0x00, 0x00, 0x73, 0x4a, 0x00, 0x00, 0x00, 0x4a, 0x00, 0xc2, 0x6c, 0x49,
        0x01, 0x49, 0x4a, 0x47, 0x00, 0x20, 0xce, 0x00, 0xe2, 0x4c, 0x48, 0xcc, 0x95, 0x00, 0x20, 0x54,
        0x94, 0x22, 0x4f, 0x92, 0x73, 0x91, 0x00, 0x09, 0x20, 0xde, 0x74, 0x32, 0x83, 0x93, 0x94, 0x91,
        0x00, 0x00, 0x91, 0xdd, 0x00, 0x4d, 0x47, 0xcb, 0x96, 0x00, 0x10, 0xf8, 0x32, 0xfd, 0x92, 0x01,
        0x94, 0x02, 0x02, 0x9f, 0xde, 0x00, 0x00, 0x4a, 0x02, 0x4a, 0x93, 0x48, 0x00, 0x10, 0x92, 0x52,
        0xf0, 0x01, 0x01, 0x01, 0xcd, 0x00, 0x00, 0x75, 0x01, 0x01, 0x01, 0x92, 0x00, 0x00, 0x01, 0x48,
        0x66, 0x00, 0x00, 0x00, 0x48, 0x75, 0x00, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0xf2, 0x11, 0x1f, 0xbd, 0x0b, 0x2f, 0x89, 0xbd, 0x41, 0x1f, 0x64, 0xd2, 0x03, 0x1f, 0x04,
        0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04,
        0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04,
        0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04,
        0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0xff, 0xd2, 0x03, 0xf2, 0x11,
        0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0x22, 0x14,
        0x02, 0x7f, 0x00, 0x00, 0x02, 0x00, 0x00, 0x02, 0x00, 0x03, 0x32, 0x13, 0x01, 0x13, 0x00, 0x4d,
        0x02, 0x01, 0x02, 0x00, 0x04, 0x22, 0x34, 0x01, 0x02, 0x00, 0x3f, 0x01, 0x02, 0x00, 0x05, 0x32,
        0x33, 0x01, 0x02, 0x00, 0x2f, 0x02, 0x00, 0x06, 0x42, 0xbd, 0x01, 0x02, 0x00, 0x00, 0x02, 0x01,
        0x00, 0x01, 0x02, 0x01, 0x00, 0x04, 0x22, 0x63, 0x02, 0x00, 0x00, 0x01, 0x02, 0x00, 0x3f, 0x02,
        0x01, 0x00, 0x03, 0xb2, 0x3f, 0x01, 0x02, 0x00, 0x03, 0x22, 0xaf, 0x01, 0x02, 0x02, 0x02, 0x01,
        0x00, 0x01, 0x02, 0x01, 0x00, 0x05, 0x32, 0xbf, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x00, 0x01, 0x00, 0x03, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xb1, 0x2f,
        0x33, 0x00, 0x41, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x01, 0x10, 0xce, 0x42, 0x96, 0xce, 0x02, 0x02, 0x02, 0x91, 0x00, 0x47, 0x76, 0x00, 0x13, 0x02,
        0x27, 0x47, 0x00, 0x32, 0x87, 0x76, 0x57, 0x01, 0x01, 0x01, 0x9f, 0x47, 0x00, 0x86, 0x76, 0xcc,
        0x01, 0x01, 0x93, 0x4a, 0x47, 0x00, 0x22, 0x96, 0x91, 0x00, 0x75, 0x00, 0x00, 0x00, 0xcd, 0x48,
        0x00, 0x96, 0x47, 0x73, 0xcd, 0x00, 0x00, 0x92, 0xcc, 0x95, 0x00, 0x22, 0x36, 0x9f, 0xac, 0x00,
        0x93, 0x73, 0x02, 0x02, 0x76, 0x00, 0x00, 0x49, 0x74, 0x00, 0x27, 0x54, 0x00, 0xb2, 0x6d, 0x74,
        0x01, 0x01, 0xac, 0x76, 0x00, 0x20, 0xce, 0x00, 0xe2, 0x4c, 0xde, 0x73, 0x47, 0x00, 0x20, 0x57,
        0xcb, 0x22, 0x3f, 0xa0, 0xe0, 0x00, 0x0a, 0x20, 0xbd, 0x00, 0x22, 0x93, 0x92, 0xcc, 0x02, 0x00,
        0x00, 0x00, 0xce, 0x47, 0x00, 0x4c, 0xdd, 0x74, 0x48, 0x00, 0x20, 0x48, 0xcc, 0x32, 0xee, 0xcd,
        0x93, 0x02, 0x02, 0x02, 0xa0, 0x48, 0x00, 0x73, 0x02, 0x02, 0xe0, 0x75, 0x00, 0x10, 0xea, 0x42,
        0x83, 0x92, 0x01, 0x01, 0x01, 0x92, 0x00, 0x48, 0x01, 0x53, 0x00, 0x00, 0x92, 0x75, 0x00, 0x35,
        0xde, 0xde, 0x00, 0x10, 0x48, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2, 0x11, 0xf2,
        0x11, 0x1f, 0xbd, 0x0b, 0x2f, 0x89, 0xbd, 0x41, 0x1f, 0x54, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03,
        0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03,
        0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x06, 0xd2, 0x03,
        0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03, 0x1f, 0x06, 0xd2, 0x03, 0x1f, 0x04, 0xd2, 0x03,
        0x1f, 0x04, 0xd2, 0x03, 0x1f, 0x02, 0xd2, 0x03,    };
    return kData;
}

}  // namespace

RTSC_TEST(rdp6_real_machine_tile_content_1320B) {
    const std::vector<uint8_t>& data = RealMachineTile1320B();
    CHECK_EQ(data.size(), static_cast<size_t>(1320));
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 64, 64, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(64 * 64 * 4));
    size_t non_black = 0;
    std::vector<uint32_t> colours;
    for (size_t i = 0; i < bm.pixels.size(); i += 4) {
        const uint32_t v = (static_cast<uint32_t>(bm.pixels[i]) << 24) |
                           (static_cast<uint32_t>(bm.pixels[i + 1]) << 16) |
                           (static_cast<uint32_t>(bm.pixels[i + 2]) << 8) |
                           bm.pixels[i + 3];
        if (v != 0) ++non_black;
        colours.push_back(v);
        CHECK_EQ(bm.pixels[i + 3], static_cast<uint8_t>(0x00));  // alpha plane
    }
    CHECK_EQ(non_black, static_cast<size_t>(4042));
    std::sort(colours.begin(), colours.end());
    colours.erase(std::unique(colours.begin(), colours.end()), colours.end());
    CHECK_EQ(colours.size(), static_cast<size_t>(43));
    // Bottom-up: the LAST image row carries the first stream scanline, and
    // the live desktop screenshot confirms the bottom edge is the white
    // content edge (the top-down reading mirrored the whole desktop).
    const size_t last_row = (4096 - 4) * 4;
    CHECK_EQ(bm.pixels[last_row + 0], static_cast<uint8_t>(0xFF));
    CHECK_EQ(bm.pixels[last_row + 1], static_cast<uint8_t>(0xFF));
    CHECK_EQ(bm.pixels[last_row + 2], static_cast<uint8_t>(0xFF));
}

// ---- D1: orientation pinned by the real capture + an independent oracle ----
//
// The 1320B tile is vertically ASYMMETRIC, which is what makes it usable as a
// direction oracle (the 513B all-black tile is not: every scanline is 0).
// Every colour plane's FIRST RLE segment is `1f ff ...`: one raw 0xFF followed
// by a 47+17 extended run = 64 white pixels, while the LAST stream scanline
// decodes to 0xED / 0xEB / 0xE8. The captured desktop's white content edge is
// at the BOTTOM of it (evidence/interaction-batch/v2/a1-window-correct.jpg is
// the corrected, unmirrored session), so a correct decode puts that all-white
// first scanline in image row 63 and the delta rows above it.

RTSC_TEST(rdp6_real_tile_1320B_oracle_matches_production) {
    const std::vector<uint8_t>& data = RealMachineTile1320B();
    ReferencePlanes ref;
    CHECK(ReferenceDecodeArgb(data, 64, 64, ref));

    // The oracle consumed the whole tile: 4 planes + the format header.
    // (ReferenceDecodeArgb only returns true on exact consumption.)
    CHECK_EQ(ref.r.size(), static_cast<size_t>(64 * 64));

    // The capture can decide orientation: first stream scanline = 0xFF,
    // last stream scanline = 0xED -- not symmetric.
    CHECK_EQ(ref.r[(64 - 1) * 64 + 0], static_cast<uint8_t>(0xFF));
    CHECK_EQ(ref.r[0 * 64 + 0], static_cast<uint8_t>(0xED));
    CHECK(ref.r[(64 - 1) * 64 + 0] != ref.r[0 * 64 + 0]);

    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 64, 64, bm) == Status::Ok);
    CHECK_EQ(bm.pixels.size(), static_cast<size_t>(64 * 64 * 4));
    // Cross-check: the production decoder must agree with the oracle on every
    // plane of the real tile. An orientation sign error in either direction
    // shows up as a byte mismatch somewhere in this tile.
    size_t r_mismatch = 0;
    size_t g_mismatch = 0;
    size_t b_mismatch = 0;
    size_t a_mismatch = 0;
    for (size_t i = 0; i < static_cast<size_t>(64 * 64); ++i) {
        if (bm.pixels[i * 4 + 0] != ref.r[i]) ++r_mismatch;
        if (bm.pixels[i * 4 + 1] != ref.g[i]) ++g_mismatch;
        if (bm.pixels[i * 4 + 2] != ref.b[i]) ++b_mismatch;
        if (bm.pixels[i * 4 + 3] != ref.alpha[i]) ++a_mismatch;
    }
    CHECK_EQ(r_mismatch, static_cast<size_t>(0));
    CHECK_EQ(g_mismatch, static_cast<size_t>(0));
    CHECK_EQ(b_mismatch, static_cast<size_t>(0));
    CHECK_EQ(a_mismatch, static_cast<size_t>(0));
}

RTSC_TEST(planar_stream_scanline_zero_is_image_bottom_row) {
    // ③ Explicit direction on the real capture: the wire's first scanline is
    // all-white and must land in the BOTTOM image row; the last stream
    // scanline (0xED/0xEB/0xE8) must land in the TOP row. A top-down read
    // would swap the two and mirror the captured desktop.
    const std::vector<uint8_t>& data = RealMachineTile1320B();
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 64, 64, bm) == Status::Ok);
    for (size_t x = 0; x < 64; ++x) {
        const size_t bottom = (static_cast<size_t>(64 - 1) * 64 + x) * 4;
        CHECK_EQ(bm.pixels[bottom + 0], static_cast<uint8_t>(0xFF));
        CHECK_EQ(bm.pixels[bottom + 1], static_cast<uint8_t>(0xFF));
        CHECK_EQ(bm.pixels[bottom + 2], static_cast<uint8_t>(0xFF));
        const size_t top = x * 4;
        CHECK_EQ(bm.pixels[top + 0], static_cast<uint8_t>(0xED));
        CHECK_EQ(bm.pixels[top + 1], static_cast<uint8_t>(0xEB));
        CHECK_EQ(bm.pixels[top + 2], static_cast<uint8_t>(0xE8));
    }
}

RTSC_TEST(planar_synthetic_asymmetric_stream_matches_reference_oracle) {
    // A synthetic stream whose four scanlines each carry a DIFFERENT absolute
    // value, so only the row mapping can make top and bottom differ. Each row
    // is one raw byte + a run of 3; rows >= 1 are signed-magnitude deltas
    // (delta byte 0x20 = +16, 0x02 = +1, 0x04 = +2).
    //   R stream rows: 0x30 0x40 0x50 0x60
    //   G stream rows: 0x80 0x81 0x82 0x83
    //   B stream rows: 0x01 0x03 0x05 0x07
    const std::vector<uint8_t> r_plane = {0x10, 0x30, 0x03, 0x10, 0x20, 0x03,
                                          0x10, 0x20, 0x03, 0x10, 0x20, 0x03};
    const std::vector<uint8_t> g_plane = {0x10, 0x80, 0x03, 0x10, 0x02, 0x03,
                                          0x10, 0x02, 0x03, 0x10, 0x02, 0x03};
    const std::vector<uint8_t> b_plane = {0x10, 0x01, 0x03, 0x10, 0x04, 0x03,
                                          0x10, 0x04, 0x03, 0x10, 0x04, 0x03};
    std::vector<uint8_t> data = {0x30};  // RLE, no alpha
    data.insert(data.end(), r_plane.begin(), r_plane.end());
    data.insert(data.end(), g_plane.begin(), g_plane.end());
    data.insert(data.end(), b_plane.begin(), b_plane.end());

    std::vector<uint8_t> ref_r, ref_g, ref_b;
    size_t used = 0;
    CHECK(ReferenceDecodePlane(r_plane.data(), r_plane.size(), true, 4, 4,
                               ref_r, used));
    CHECK_EQ(used, r_plane.size());
    CHECK(ReferenceDecodePlane(g_plane.data(), g_plane.size(), true, 4, 4,
                               ref_g, used));
    CHECK_EQ(used, g_plane.size());
    CHECK(ReferenceDecodePlane(b_plane.data(), b_plane.size(), true, 4, 4,
                               ref_b, used));
    CHECK_EQ(used, b_plane.size());

    // The oracle says: stream row 0 (0x30) is the BOTTOM image row (y=3) and
    // stream row 3 (0x60) is the TOP image row (y=0).
    CHECK_EQ(ref_r[3 * 4 + 0], static_cast<uint8_t>(0x30));
    CHECK_EQ(ref_r[0 * 4 + 0], static_cast<uint8_t>(0x60));

    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 4, bm) == Status::Ok);
    for (size_t y = 0; y < 4; ++y) {
        for (size_t x = 0; x < 4; ++x) {
            const size_t i = y * 4 + x;
            CHECK_EQ(bm.pixels[i * 4 + 0], ref_r[i]);
            CHECK_EQ(bm.pixels[i * 4 + 1], ref_g[i]);
            CHECK_EQ(bm.pixels[i * 4 + 2], ref_b[i]);
        }
    }
    // ③ The same claim in literal form: stream scanline 0 -> image row 3.
    CHECK_EQ(bm.pixels[(3 * 4 + 0) * 4 + 0], static_cast<uint8_t>(0x30));
    CHECK_EQ(bm.pixels[(3 * 4 + 0) * 4 + 1], static_cast<uint8_t>(0x80));
    CHECK_EQ(bm.pixels[(3 * 4 + 0) * 4 + 2], static_cast<uint8_t>(0x01));
    CHECK_EQ(bm.pixels[(0 * 4 + 0) * 4 + 0], static_cast<uint8_t>(0x60));
    CHECK_EQ(bm.pixels[(0 * 4 + 0) * 4 + 1], static_cast<uint8_t>(0x83));
    CHECK_EQ(bm.pixels[(0 * 4 + 0) * 4 + 2], static_cast<uint8_t>(0x07));
}

RTSC_TEST(planar_decodes_bottom_up_scanline_order) {
    // RDP bitmaps are bottom-up: the FIRST stream scanline is the BOTTOM
    // image row (FreeRDP planar_decompress_plane_rle vFlip=TRUE for bitmap
    // updates; the shipped compressor walks source rows bottom-up). A stream
    // whose first scanline is 0xFF and whose later scanlines decode to 0x7E
    // must therefore paint the BOTTOM image row white and the rows above
    // 0x7E — a top-down read mirrors the whole desktop (live-machine bug).
    const uint8_t header = 0x30;  // RLE | NA
    // Plane stream: row0 = 4x 0xFF (absolute), row1 = 4x delta +127
    // (0xFE -> 0xFF+127 = 0x7E mod 256), rows 2-3 = run of pixel 0
    // (previous + 0 = 0x7E).
    const uint8_t plane[] = {0x40, 0xFF, 0xFF, 0xFF, 0xFF, 0x40, 0xFE, 0xFE,
                             0xFE, 0xFE, 0x04, 0x04};
    std::vector<uint8_t> data;
    data.push_back(header);
    for (int i = 0; i < 3; ++i) {
        const size_t at = data.size();
        data.resize(at + sizeof(plane));
        std::memcpy(data.data() + at, plane, sizeof(plane));
    }

    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 4, bm) == Status::Ok);

    // Image bottom row (y=3) carries the first stream scanline: white.
    CHECK_EQ(bm.pixels[(3 * 4 + 0) * 4 + 0], static_cast<uint8_t>(0xFF));
    CHECK_EQ(bm.pixels[(3 * 4 + 1) * 4 + 0], static_cast<uint8_t>(0xFF));
    // Image rows 0..2 carry the delta rows: 0x7E.
    for (int y = 0; y < 3; ++y) {
        CHECK_EQ(bm.pixels[(y * 4 + 0) * 4 + 0], static_cast<uint8_t>(0x7E));
    }
}

// One pixel over the 8192 x 8192 decoder bound must be rejected before the
// four plane buffers are allocated.
RTSC_TEST(rdp6_rejects_dimensions_above_alloc_bound) {
    const std::vector<uint8_t> header = {0x20};  // no_alpha=1, RLE=0
    DecodedBitmap bm;
    CHECK(DecodeRdp6Bitmap(header.data(), header.size(), 8193, 8192, bm) ==
          Status::InvalidField);
}

// Batch943: the desktop is re-sent in full every second, and each decode
// allocated four fresh plane buffers plus the output vector, each sized
// width*height (5 MB for 1280x1024). That allocation/zero-fill dominated the
// session's idle CPU. Decoding the same bitmap twice must therefore not
// allocate again: the scratch planes are reused across calls.
RTSC_TEST(rdp6_decode_reuses_scratch_buffers) {
    // 4x4, no_alpha, RLE off: 3 raw planes of 16 bytes.
    uint8_t plane[16];
    for (int i = 0; i < 16; ++i) plane[i] = static_cast<uint8_t>(i * 8);
    std::vector<uint8_t> data;
    data.push_back(0x20);  // no_alpha=1, cll=0, rle=0
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 16; ++k) data.push_back(plane[k]);
    }
    // Warm the scratch buffers, then record their capacity.
    DecodedBitmap first;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 4, first) == Status::Ok);
    DecodedBitmap second;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 4, second) == Status::Ok);
    // Both decodes produce the same pixels, and the second call must not have
    // grown the reusable scratch beyond the first (it is reused, not re-alloc'd).
    CHECK(second.width == first.width);
    CHECK(second.height == first.height);
    CHECK(second.pixels == first.pixels);
    // The retained scratch covers alpha plus three colour planes, one 4x4
    // plane each, and a further same-size decode must not grow it again.
    CHECK(Rdp6ScratchBytesForTest() >= 4u * 4u * 4u);
    const size_t scratch_after_second = Rdp6ScratchBytesForTest();
    DecodedBitmap third;
    CHECK(DecodeRdp6Bitmap(data.data(), data.size(), 4, 4, third) == Status::Ok);
    CHECK(Rdp6ScratchBytesForTest() == scratch_after_second);
}

int main() { return ::rtsc::test::run_all("rtsc_rdp6_tests"); }
