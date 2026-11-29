// Surface Commands framing ([MS-RDPBCGR] 2.2.9.2) and the ui::Surface pixel API.

#include "rtsc/proto/surface.h"
#include "rtsc/ui/surface.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;
using rtsc::ui::Surface;

namespace {

// TS_FRAME_MARKER cmdData: frameAction(2) + frameId(4).
std::vector<uint8_t> FrameMarker(uint16_t action, uint32_t id) {
    ByteWriter w;
    w.u16le(kFrameMarker);
    w.u16le(action);
    w.u32le(id);
    return w.take();
}

// TS_BITMAP_DATA_EX: bpp, flags, reserved, codecID, width, height,
// bitmapDataLength, then the bitmap data (and the optional 24-byte extended
// header when EX_COMPRESSED_BITMAP_HEADER_PRESENT is set).
std::vector<uint8_t> ExtendedBitmap(uint8_t bpp, uint8_t flags, uint8_t codec,
                                    uint16_t width, uint16_t height,
                                    const std::vector<uint8_t>& data) {
    ByteWriter w;
    w.u8(bpp);
    w.u8(flags);
    w.u8(0);  // reserved
    w.u8(codec);
    w.u16le(width);
    w.u16le(height);
    w.u32le(static_cast<uint32_t>(data.size()));
    if ((flags & 0x01) != 0) {
        // TS_COMPRESSED_BITMAP_HEADER_EX: highUniqueId(4) + lowUniqueId(4) +
        // tmMilliseconds(8) + tmSeconds(8).
        w.u32le(0);
        w.u32le(0);
        w.u32le(0);
        w.u32le(0);
        w.u32le(0);
        w.u32le(0);
    }
    w.bytes(data.data(), data.size());
    return w.take();
}

// TS_SURFCMD_SET_SURF_BITS cmdData: destLeft/Top/Right/Bottom + bitmapData.
std::vector<uint8_t> SetSurfaceBits(uint16_t left, uint16_t top,
                                    uint16_t right, uint16_t bottom,
                                    const std::vector<uint8_t>& bitmap) {
    ByteWriter w;
    w.u16le(kSetSurfaceBits);
    w.u16le(left);
    w.u16le(top);
    w.u16le(right);
    w.u16le(bottom);
    w.bytes(bitmap.data(), bitmap.size());
    return w.take();
}

}  // namespace

RTSC_TEST(surface_frame_marker_parses) {
    const auto buf = FrameMarker(0x0000, 0x12345678);
    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(buf.data(), buf.size(), cmds) == Status::Ok);
    CHECK_EQ(cmds.size(), static_cast<size_t>(1));
    CHECK_EQ(cmds[0].cmd_type, static_cast<uint16_t>(kFrameMarker));
    CHECK_EQ(cmds[0].data.size(), static_cast<size_t>(6));
    CHECK_EQ(cmds[0].data[0], static_cast<uint8_t>(0x00));
    CHECK_EQ(cmds[0].data[1], static_cast<uint8_t>(0x00));
    CHECK_EQ(cmds[0].data[2], static_cast<uint8_t>(0x78));
}

RTSC_TEST(surface_set_surface_bits_parses_extended_bitmap) {
    const auto bitmap =
        ExtendedBitmap(32, 0x00, 0x00, 1, 1, {0x11, 0x22, 0x33, 0xFF});
    const auto buf = SetSurfaceBits(0, 0, 1, 1, bitmap);
    // cmdType(2) + rectangle(8) + TS_BITMAP_DATA_EX.
    CHECK_EQ(buf.size(), static_cast<size_t>(2 + 8 + bitmap.size()));
    // The TS_BITMAP_DATA_EX fixed part is bpp(1)+flags(1)+reserved(1)+
    // codecID(1)+width(2)+height(2)+bitmapDataLength(4) = 12 bytes, not 11.
    CHECK_EQ(bitmap.size(), static_cast<size_t>(12 + 4));
    std::vector<SurfaceCommand> cmds;
    const Status st = ParseSurfaceCommands(buf.data(), buf.size(), cmds);
    CHECK(st == Status::Ok);
    if (st != Status::Ok) return;
    CHECK_EQ(cmds.size(), static_cast<size_t>(1));
    CHECK_EQ(cmds[0].cmd_type, static_cast<uint16_t>(kSetSurfaceBits));
    // The 8-byte destination rectangle is not part of cmdData; cmdData is the
    // whole TS_BITMAP_DATA_EX.
    CHECK_EQ(cmds[0].data.size(), bitmap.size());
    CHECK_EQ(cmds[0].data[0], static_cast<uint8_t>(32));  // bpp
    CHECK_EQ(cmds[0].data[4], static_cast<uint8_t>(1));   // width low
}

RTSC_TEST(surface_set_surface_bits_parses_extended_bitmap_header) {
    // EX_COMPRESSED_BITMAP_HEADER_PRESENT adds the 24-byte extended header.
    const auto bitmap = ExtendedBitmap(32, 0x01, 0x00, 2, 2, {0xAA, 0xBB});
    const auto buf = SetSurfaceBits(0, 0, 2, 2, bitmap);
    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(buf.data(), buf.size(), cmds) == Status::Ok);
    CHECK_EQ(cmds.size(), static_cast<size_t>(1));
    CHECK_EQ(cmds[0].cmd_type, static_cast<uint16_t>(kSetSurfaceBits));
    CHECK_EQ(cmds[0].data.size(), bitmap.size());
}

RTSC_TEST(surface_multiple_commands_parse_in_order) {
    std::vector<uint8_t> buf = FrameMarker(0x0000, 1);
    const auto bitmap = ExtendedBitmap(32, 0x00, 0x00, 1, 1, {0x00});
    const auto bits = SetSurfaceBits(0, 0, 1, 1, bitmap);
    buf.insert(buf.end(), bits.begin(), bits.end());

    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(buf.data(), buf.size(), cmds) == Status::Ok);
    CHECK_EQ(cmds.size(), static_cast<size_t>(2));
    CHECK_EQ(cmds[0].cmd_type, static_cast<uint16_t>(kFrameMarker));
    CHECK_EQ(cmds[1].cmd_type, static_cast<uint16_t>(kSetSurfaceBits));
}

RTSC_TEST(surface_rejects_truncated_frame_marker) {
    // cmdType 0x0004 but only 3 bytes of the 6-byte cmdData follow.
    const std::vector<uint8_t> buf = {0x04, 0x00, 0x00, 0x00, 0x00};
    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(buf.data(), buf.size(), cmds) ==
          Status::InvalidLength);
}

RTSC_TEST(surface_rejects_truncated_extended_bitmap_data) {
    // cmdType 0x0001 with the rectangle but a truncated TS_BITMAP_DATA_EX.
    ByteWriter d;
    d.u16le(0x0001);
    d.u16le(0);
    d.u16le(0);
    d.u16le(1);
    d.u16le(1);
    d.u8(32);
    d.u8(0);
    const auto data = d.take();
    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(data.data(), data.size(), cmds) ==
          Status::InvalidLength);
}

RTSC_TEST(surface_rejects_unknown_command_type) {
    const std::vector<uint8_t> buf = {0x09, 0x00, 0x00, 0x00};
    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(buf.data(), buf.size(), cmds) ==
          Status::InvalidLength);
}

RTSC_TEST(surface_rejects_set_surface_bits_ex) {
    // cmdType 0x0002 is unassigned by [MS-RDPBCGR] 2.2.9.2.1.
    const std::vector<uint8_t> buf = {0x02, 0x00, 0x00, 0x00};
    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(buf.data(), buf.size(), cmds) ==
          Status::InvalidLength);
}

RTSC_TEST(surface_rejects_unassigned_command_type_0x0003) {
    // [MS-RDPBCGR] 2.2.9.2.1 assigns 0x0001/0x0004/0x0006 only; 0x0003 is an
    // unassigned hole (0x0002 is likewise unassigned, see above).
    const std::vector<uint8_t> buf = {0x03, 0x00, 0x00, 0x00};
    std::vector<SurfaceCommand> cmds;
    CHECK(ParseSurfaceCommands(buf.data(), buf.size(), cmds) ==
          Status::InvalidLength);
}

RTSC_TEST(surface_stream_surface_bits_is_0x0006) {
    // [MS-RDPBCGR] 2.2.9.2.1: CMDTYPE_STREAM_SURFACE_BITS = 0x0006 (NOT 0x0003).
    // The body is the same destLeft/Top/Right/Bottom + TS_BITMAP_DATA_EX.
    ByteWriter w;
    w.u16le(kStreamSurfaceBits);
    w.u16le(0);
    w.u16le(0);
    w.u16le(1);
    w.u16le(1);
    const auto bitmap =
        ExtendedBitmap(32, 0x00, 0x00, 1, 1, {0x11, 0x22, 0x33, 0xFF});
    w.bytes(bitmap.data(), bitmap.size());
    const auto buf = w.take();

    std::vector<SurfaceCommand> cmds;
    const Status st = ParseSurfaceCommands(buf.data(), buf.size(), cmds);
    CHECK(st == Status::Ok);
    if (st != Status::Ok) return;
    CHECK_EQ(cmds.size(), static_cast<size_t>(1));
    CHECK_EQ(cmds[0].cmd_type, static_cast<uint16_t>(0x0006));
    CHECK_EQ(cmds[0].data.size(), bitmap.size());
}

// ---------------------------------------------------------------------------
// ui::Surface pixel API
// ---------------------------------------------------------------------------

RTSC_TEST(surface_set_pixel_round_trips) {
    Surface s(10, 10);
    s.SetPixel(3, 4, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(3, 4, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK_EQ(g, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x33));
    CHECK_EQ(a, static_cast<uint8_t>(0x44));
}

RTSC_TEST(surface_set_pixel_clips_all_four_boundaries) {
    Surface s(8, 8);
    s.Fill(0, 0, 0, 0);
    s.SetPixel(-1, 0, 1, 2, 3, 4);  // left
    s.SetPixel(0, -1, 1, 2, 3, 4);  // top
    s.SetPixel(8, 0, 1, 2, 3, 4);   // right
    s.SetPixel(0, 8, 1, 2, 3, 4);   // bottom
    uint8_t r = 0, g = 0, b = 0, a = 0;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            CHECK(s.GetPixel(x, y, r, g, b, a));
            CHECK_EQ(r, static_cast<uint8_t>(0));
            CHECK_EQ(g, static_cast<uint8_t>(0));
            CHECK_EQ(b, static_cast<uint8_t>(0));
            CHECK_EQ(a, static_cast<uint8_t>(0));
        }
    }
    CHECK(!s.GetPixel(-1, 0, r, g, b, a));
    CHECK(!s.GetPixel(0, -1, r, g, b, a));
    CHECK(!s.GetPixel(8, 0, r, g, b, a));
    CHECK(!s.GetPixel(0, 8, r, g, b, a));
}

RTSC_TEST(surface_line_horizontal_round_trips) {
    Surface s(10, 10);
    s.Fill(0, 0, 0, 0);
    s.Line(2, 5, 7, 5, 0xAA, 0xBB, 0xCC, 0xDD);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    for (int x = 2; x <= 7; ++x) {
        CHECK(s.GetPixel(x, 5, r, g, b, a));
        CHECK_EQ(r, static_cast<uint8_t>(0xAA));
        CHECK_EQ(g, static_cast<uint8_t>(0xBB));
        CHECK_EQ(b, static_cast<uint8_t>(0xCC));
        CHECK_EQ(a, static_cast<uint8_t>(0xDD));
    }
    CHECK(s.GetPixel(1, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(s.GetPixel(8, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(surface_line_diagonal_round_trips) {
    Surface s(10, 10);
    s.Fill(0, 0, 0, 0);
    s.Line(1, 1, 5, 5, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    for (int i = 1; i <= 5; ++i) {
        CHECK(s.GetPixel(i, i, r, g, b, a));
        CHECK_EQ(r, static_cast<uint8_t>(0x11));
    }
    CHECK(s.GetPixel(0, 0, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(s.GetPixel(6, 6, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(surface_line_clips_left) {
    Surface s(10, 10);
    s.Fill(0, 0, 0, 0);
    s.Line(-3, 5, 3, 5, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(0, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(3, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(4, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(s.GetPixel(9, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(surface_line_clips_top) {
    Surface s(10, 10);
    s.Fill(0, 0, 0, 0);
    s.Line(5, -3, 5, 3, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(5, 0, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(5, 3, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(5, 4, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(surface_line_clips_right) {
    Surface s(10, 10);
    s.Fill(0, 0, 0, 0);
    s.Line(7, 5, 13, 5, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(7, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(9, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(6, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(surface_line_clips_bottom) {
    Surface s(10, 10);
    s.Fill(0, 0, 0, 0);
    s.Line(5, 7, 5, 13, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(5, 7, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(5, 9, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(5, 6, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(surface_line_fully_out_of_bounds_writes_nothing) {
    Surface s(10, 10);
    s.Fill(0x7F, 0x7F, 0x7F, 0x7F);
    s.Line(-5, -5, -1, -1, 0x11, 0x22, 0x33, 0x44);
    s.Line(20, 20, 30, 30, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    for (int y = 0; y < 10; ++y) {
        for (int x = 0; x < 10; ++x) {
            CHECK(s.GetPixel(x, y, r, g, b, a));
            CHECK_EQ(r, static_cast<uint8_t>(0x7F));
            CHECK_EQ(g, static_cast<uint8_t>(0x7F));
            CHECK_EQ(b, static_cast<uint8_t>(0x7F));
            CHECK_EQ(a, static_cast<uint8_t>(0x7F));
        }
    }
}

RTSC_TEST(surface_line_zero_length_is_a_single_point) {
    Surface s(10, 10);
    s.Fill(0, 0, 0, 0);
    s.Line(4, 4, 4, 4, 0x11, 0x22, 0x33, 0x44);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(4, 4, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK(s.GetPixel(3, 4, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(s.GetPixel(5, 4, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(s.GetPixel(4, 3, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(s.GetPixel(4, 5, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

int main() { return ::rtsc::test::run_all("rtsc_surface_tests"); }
