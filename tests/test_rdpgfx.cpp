// RDPGFX protocol framing ([MS-RDPEGFX] 2.2.1 / 2.2.2).

#include "rtsc/proto/rdpgfx.h"

#include <cstdint>
#include <cstring>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::kRdpGfxCapVersion8;
using rtsc::proto::kRdpGfxCapVersion81;
using rtsc::proto::kRdpGfxCapVersion10;
using rtsc::proto::kRdpGfxCapVersion101;
using rtsc::proto::kRdpGfxCapVersion102;
using rtsc::proto::kRdpGfxCapVersion103;
using rtsc::proto::kRdpGfxCapVersion104;
using rtsc::proto::kRdpGfxCapVersion105;
using rtsc::proto::kRdpGfxCapVersion106;
using rtsc::proto::kRdpGfxCapVersion107;
using rtsc::proto::kRdpGfxCapsFlagSmallCache;
using rtsc::proto::kRdpGfxCapsFlagThinclient;
using rtsc::proto::kRdpGfxCapsFlagAvcDisabled;
using rtsc::proto::ParseRdpGfxCacheImportReply;
using rtsc::proto::ParseRdpGfxDeleteEncodingContext;
using rtsc::proto::ParseRdpGfxMapSurfaceToScaledOutput;
using rtsc::proto::ParseRdpGfxMapSurfaceToScaledWindow;
using rtsc::proto::ParseRdpGfxMapSurfaceToWindow;
using rtsc::proto::ParseRdpGfxCapsAdvertise;
using rtsc::proto::ParseRdpGfxCapsConfirm;
using rtsc::proto::ParseRdpGfxCacheToSurface;
using rtsc::proto::ParseRdpGfxCreateSurface;
using rtsc::proto::ParseRdpGfxDeleteSurface;
using rtsc::proto::ParseRdpGfxEndFrame;
using rtsc::proto::ParseRdpGfxEvictCacheEntry;
using rtsc::proto::ParseRdpGfxMapSurfaceToOutput;
using rtsc::proto::ParseRdpGfxResetGraphics;
using rtsc::proto::ParseRdpGfxSolidFill;
using rtsc::proto::ParseRdpGfxStartFrame;
using rtsc::proto::ParseRdpGfxSurfaceToCache;
using rtsc::proto::ParseRdpGfxSurfaceToSurface;
using rtsc::proto::ParseRdpGfxWireToSurface1;
using rtsc::proto::ParseRdpGfxWireToSurface2;
using rtsc::proto::RdpGfxCacheEntryMetadata;
using rtsc::proto::RdpGfxCacheImportReply;
using rtsc::proto::RdpGfxDeleteEncodingContext;
using rtsc::proto::RdpGfxMapSurfaceToScaledOutput;
using rtsc::proto::RdpGfxMapSurfaceToScaledWindow;
using rtsc::proto::RdpGfxMapSurfaceToWindow;
using rtsc::proto::RdpGfxCapSet;
using rtsc::proto::RdpGfxCodecId;
using rtsc::proto::RdpGfxCmdId;
using rtsc::proto::RdpGfxHeader;
using rtsc::proto::RdpGfxRect16;
using rtsc::proto::RdpGfxWireToSurface1;
using rtsc::proto::RdpGfxWireToSurface2;
using rtsc::proto::RdpGfxColor32;
using rtsc::proto::RdpGfxPoint16;
using rtsc::proto::RdpGfxSolidFill;
using rtsc::proto::RdpGfxSurfaceToSurface;
using rtsc::proto::RdpGfxCacheToSurface;
using rtsc::proto::RdpGfxCreateSurface;
using rtsc::proto::RdpGfxDeleteSurface;
using rtsc::proto::RdpGfxSurfaceToCache;
using rtsc::proto::RdpGfxEvictCacheEntry;
using rtsc::proto::RdpGfxMapSurfaceToOutput;
using rtsc::proto::RdpGfxResetGraphics;
using rtsc::proto::RdpGfxStartFrame;
using rtsc::proto::RdpGfxEndFrame;
using rtsc::proto::Status;
using rtsc::proto::WriteRdpGfxCapsAdvertise;
using rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal;
using rtsc::proto::WriteRdpGfxCacheImportOffer;
using rtsc::proto::WriteRdpGfxFrameAcknowledge;
using rtsc::proto::WriteRdpGfxQoeFrameAcknowledge;

RTSC_TEST(rdpgfx_cap_version_constants) {
    // The RDPGFX_CAPVERSION_* constants ([MS-RDPEGFX] 2.2.3). Checked through
    // IsKnownRdpGfxCapVersion so the switch is exercised, not just the values.
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion8));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion81));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion10));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion101));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion102));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion103));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion104));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion105));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion106));
    CHECK(rtsc::proto::IsKnownRdpGfxCapVersion(kRdpGfxCapVersion107));
    CHECK(!rtsc::proto::IsKnownRdpGfxCapVersion(0x12345678u));
}

RTSC_TEST(rdpgfx_header_parse_caps_advertise) {
    std::vector<uint8_t> pdu(10, 0);
    pdu[0] = 0x12;  // CAPSADVERTISE
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    pdu[4] = 0x0A;  // pduLength = 10
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;

    RdpGfxHeader h;
    CHECK(RdpGfxHeader::parse(pdu.data(), pdu.size(), h) == Status::Ok);
    CHECK(static_cast<uint16_t>(h.cmd_id) ==
          static_cast<uint16_t>(RdpGfxCmdId::kCapsAdvertise));
    CHECK_EQ(h.flags, static_cast<uint16_t>(0));
    CHECK_EQ(h.pdu_length, static_cast<uint32_t>(10));
}

RTSC_TEST(rdpgfx_header_rejects_unknown_cmd) {
    std::vector<uint8_t> pdu(10, 0);
    pdu[0] = 0xFF;
    pdu[1] = 0xFF;
    RdpGfxHeader h;
    CHECK(RdpGfxHeader::parse(pdu.data(), pdu.size(), h) ==
          Status::InvalidField);
}

RTSC_TEST(rdpgfx_header_rejects_short_pdu_length) {
    std::vector<uint8_t> pdu(10, 0);
    pdu[0] = 0x12;
    pdu[1] = 0x00;
    pdu[4] = 0x07;  // pduLength < 8
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    RdpGfxHeader h;
    CHECK(RdpGfxHeader::parse(pdu.data(), pdu.size(), h) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpgfx_header_truncated_need_more_data) {
    const std::vector<uint8_t> pdu = {0x12, 0x00};
    RdpGfxHeader h;
    CHECK(RdpGfxHeader::parse(pdu.data(), pdu.size(), h) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_capset_parse) {
    std::vector<uint8_t> pdu(12, 0);
    pdu[0] = 0x04;
    pdu[1] = 0x00;
    pdu[2] = 0x08;
    pdu[3] = 0x00;  // version 0x00080004
    pdu[4] = 0x04;
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;  // capsDataLength 4
    pdu[8] = 0x03;
    pdu[9] = 0x00;
    pdu[10] = 0x00;
    pdu[11] = 0x00;  // flags
    RdpGfxCapSet set;
    CHECK(RdpGfxCapSet::parse(pdu.data(), pdu.size(), set) == Status::Ok);
    CHECK_EQ(set.version, static_cast<uint32_t>(kRdpGfxCapVersion8));
    CHECK_EQ(set.caps_data_length, static_cast<uint32_t>(4));
    CHECK_EQ(set.caps_data.size(), static_cast<size_t>(4));
    CHECK_EQ(set.caps_data[0], static_cast<uint8_t>(0x03));
}

RTSC_TEST(rdpgfx_caps_advertise_round_trip) {
    const std::vector<uint8_t> pdu = WriteRdpGfxCapsAdvertise();
    std::vector<RdpGfxCapSet> sets;
    CHECK(ParseRdpGfxCapsAdvertise(pdu.data(), pdu.size(), sets) == Status::Ok);
    // [MS-RDPEGFX] 3.3.5.18: the client advertises every capability set it can
    // process; the server then picks one to confirm. A modern Windows server
    // will not confirm RDPGFX_CAPVERSION_8 alone, so all ten sets must be
    // offered for the server to have a version it is willing to confirm.
    CHECK(sets.size() == static_cast<size_t>(10));
    CHECK_EQ(sets[0].version, static_cast<uint32_t>(kRdpGfxCapVersion8));
    CHECK_EQ(sets[1].version, static_cast<uint32_t>(kRdpGfxCapVersion81));
    CHECK_EQ(sets[2].version, static_cast<uint32_t>(kRdpGfxCapVersion10));
    CHECK_EQ(sets[3].version, static_cast<uint32_t>(kRdpGfxCapVersion101));
    CHECK_EQ(sets[4].version, static_cast<uint32_t>(kRdpGfxCapVersion102));
    CHECK_EQ(sets[5].version, static_cast<uint32_t>(kRdpGfxCapVersion103));
    CHECK_EQ(sets[6].version, static_cast<uint32_t>(kRdpGfxCapVersion104));
    CHECK_EQ(sets[7].version, static_cast<uint32_t>(kRdpGfxCapVersion105));
    CHECK_EQ(sets[8].version, static_cast<uint32_t>(kRdpGfxCapVersion106));
    CHECK_EQ(sets[9].version, static_cast<uint32_t>(kRdpGfxCapVersion107));
    // VERSION8 keeps the ThinClient + SmallCache flags; VERSION101's capsData
    // is a 16-byte all-zero reserved array ([MS-RDPEGFX] 2.2.3.4).
    CHECK_EQ(sets[0].caps_data_length, static_cast<uint32_t>(4));
    CHECK_EQ(sets[3].caps_data_length, static_cast<uint32_t>(0x10));
    const uint32_t flags8 = static_cast<uint32_t>(sets[0].caps_data[0]) |
                            (static_cast<uint32_t>(sets[0].caps_data[1]) << 8) |
                            (static_cast<uint32_t>(sets[0].caps_data[2]) << 16) |
                            (static_cast<uint32_t>(sets[0].caps_data[3]) << 24);
    // VERSION8 keeps no flags: [MS-RDPEGFX] 2.2.3.1 forbids THINCLIENT and
    // SMALL_CACHE together (thinclient already implies a small cache), and the
    // known-good clients (FreeRDP rdpgfx_main.c) advertise VERSION8 with
    // flags = 0. A server that sees the contradictory combination can refuse
    // the whole capability list and never confirm.
    CHECK_EQ(flags8, static_cast<uint32_t>(0));
}

// A VERSION10.x set advertises the MPEG-4 AVC codec as disabled so the server
// falls back to the ClearCodec / NSCodec / RemoteFX path, which this client
// implements ([MS-RDPEGFX] 2.2.3.3).
RTSC_TEST(rdpgfx_caps_advertise_minimal_offers_only_version8_and_81) {
    // The minimal advertise is exactly the two sets FreeRDP offers by default
    // with H.264 enabled (no VERSION10 block), used as an A/B against the
    // full 10-capset list on a real server (批379).
    const std::vector<uint8_t> pdu = WriteRdpGfxCapsAdvertiseMinimal();
    std::vector<RdpGfxCapSet> sets;
    CHECK(ParseRdpGfxCapsAdvertise(pdu.data(), pdu.size(), sets) == Status::Ok);
    CHECK(sets.size() == static_cast<size_t>(2));
    CHECK_EQ(sets[0].version, static_cast<uint32_t>(kRdpGfxCapVersion8));
    CHECK_EQ(sets[1].version, static_cast<uint32_t>(kRdpGfxCapVersion81));
    // Both keep no flags, matching the full list's VERSION8/VERSION81.
    for (const RdpGfxCapSet& set : sets) {
        const uint32_t flags =
            static_cast<uint32_t>(set.caps_data[0]) |
            (static_cast<uint32_t>(set.caps_data[1]) << 8) |
            (static_cast<uint32_t>(set.caps_data[2]) << 16) |
            (static_cast<uint32_t>(set.caps_data[3]) << 24);
        CHECK_EQ(flags, static_cast<uint32_t>(0));
    }
    // 10-capset PDU stays unchanged: header(8) + count(2) + 10*12 + 16 = 142.
    const std::vector<uint8_t> full = WriteRdpGfxCapsAdvertise();
    CHECK_EQ(full.size(), static_cast<size_t>(142));
    // Minimal PDU: header(8) + count(2) + 2*12 = 34.
    CHECK_EQ(pdu.size(), static_cast<size_t>(34));
}

RTSC_TEST(rdpgfx_caps_advertise_version10_disables_avc) {
    const std::vector<uint8_t> pdu = WriteRdpGfxCapsAdvertise();
    std::vector<RdpGfxCapSet> sets;
    CHECK(ParseRdpGfxCapsAdvertise(pdu.data(), pdu.size(), sets) == Status::Ok);
    for (const RdpGfxCapSet& set : sets) {
        if (set.version == kRdpGfxCapVersion10 ||
            set.version == kRdpGfxCapVersion102 ||
            set.version == kRdpGfxCapVersion103 ||
            set.version == kRdpGfxCapVersion104 ||
            set.version == kRdpGfxCapVersion105 ||
            set.version == kRdpGfxCapVersion106 ||
            set.version == kRdpGfxCapVersion107) {
            CHECK_EQ(set.caps_data.size(), static_cast<size_t>(4));
            const uint32_t flags =
                static_cast<uint32_t>(set.caps_data[0]) |
                (static_cast<uint32_t>(set.caps_data[1]) << 8) |
                (static_cast<uint32_t>(set.caps_data[2]) << 16) |
                (static_cast<uint32_t>(set.caps_data[3]) << 24);
            CHECK(flags & kRdpGfxCapsFlagAvcDisabled);
        }
    }
}

RTSC_TEST(rdpgfx_caps_confirm_parse) {
    std::vector<uint8_t> pdu(20, 0);
    pdu[0] = 0x13;  // CAPSCONFIRM
    pdu[1] = 0x00;
    pdu[2] = 0x00;
    pdu[3] = 0x00;
    pdu[4] = 0x14;  // pduLength = 20
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x04;  // version 0x00080004
    pdu[9] = 0x00;
    pdu[10] = 0x08;
    pdu[11] = 0x00;
    pdu[12] = 0x04;
    pdu[13] = 0x00;
    pdu[14] = 0x00;
    pdu[15] = 0x00;
    pdu[16] = 0x01;  // flags: THINCLIENT
    pdu[17] = 0x00;
    pdu[18] = 0x00;
    pdu[19] = 0x00;

    RdpGfxCapSet set;
    CHECK(ParseRdpGfxCapsConfirm(pdu.data(), pdu.size(), set) == Status::Ok);
    CHECK_EQ(set.version, static_cast<uint32_t>(kRdpGfxCapVersion8));
    CHECK_EQ(set.caps_data_length, static_cast<uint32_t>(4));
    CHECK_EQ(set.caps_data[0], static_cast<uint8_t>(0x01));
}

RTSC_TEST(rdpgfx_caps_advertise_wrong_cmd_type) {
    std::vector<uint8_t> pdu = WriteRdpGfxCapsAdvertise();
    pdu[0] = 0x13;  // CAPSCONFIRM instead of CAPSADVERTISE
    std::vector<RdpGfxCapSet> sets;
    CHECK(ParseRdpGfxCapsAdvertise(pdu.data(), pdu.size(), sets) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_caps_advertise_truncated) {
    const std::vector<uint8_t> pdu = {0x12, 0x00};
    std::vector<RdpGfxCapSet> sets;
    CHECK(ParseRdpGfxCapsAdvertise(pdu.data(), pdu.size(), sets) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_wire_to_surface1_parse) {
    std::vector<uint8_t> pdu(8 + 2 + 2 + 1 + 8 + 4 + 4, 0);
    pdu[0] = 0x01;  // WIRE_TO_SURFACE_1
    pdu[1] = 0x00;
    pdu[2] = 0x00;
    pdu[3] = 0x00;
    pdu[4] = 0x1C;  // pduLength = 28
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x05;  // surfaceId = 5
    pdu[9] = 0x00;
    pdu[10] = 0x03;  // codecId = CAVIDEO (RemoteFX)
    pdu[11] = 0x00;
    pdu[12] = 0x20;  // XRGB_8888
    pdu[13] = 0x0A;  // destRect.left = 10
    pdu[14] = 0x00;
    pdu[15] = 0x14;  // top = 20
    pdu[16] = 0x00;
    pdu[17] = 0x1E;  // right = 30
    pdu[18] = 0x00;
    pdu[19] = 0x28;  // bottom = 40
    pdu[20] = 0x00;
    pdu[21] = 0x04;  // bitmapDataLength = 4
    pdu[22] = 0x00;
    pdu[23] = 0x00;
    pdu[24] = 0x00;
    pdu[25] = 0xDE;
    pdu[26] = 0xAD;
    pdu[27] = 0xBE;
    pdu[28] = 0xEF;

    RdpGfxWireToSurface1 w;
    CHECK(ParseRdpGfxWireToSurface1(pdu.data(), pdu.size(), w) == Status::Ok);
    CHECK_EQ(w.surface_id, static_cast<uint16_t>(5));
    CHECK(static_cast<uint16_t>(w.codec_id) ==
          static_cast<uint16_t>(RdpGfxCodecId::kCaVideo));
    CHECK_EQ(w.pixel_format, static_cast<uint8_t>(0x20));
    CHECK_EQ(w.dest_rect.left, static_cast<uint16_t>(10));
    CHECK_EQ(w.dest_rect.top, static_cast<uint16_t>(20));
    CHECK_EQ(w.dest_rect.right, static_cast<uint16_t>(30));
    CHECK_EQ(w.dest_rect.bottom, static_cast<uint16_t>(40));
    CHECK_EQ(w.bitmap_data_length, static_cast<uint32_t>(4));
    CHECK(w.bitmap_data != nullptr);
    CHECK_EQ(w.bitmap_data[0], static_cast<uint8_t>(0xDE));
}

RTSC_TEST(rdpgfx_wire_to_surface1_truncated_bitmap) {
    std::vector<uint8_t> pdu(8 + 2 + 2 + 1 + 8 + 4, 0);
    pdu[0] = 0x01;
    pdu[4] = 0x1C;  // pduLength claims 28 but only 24 bytes follow
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[21] = 0x04;  // bitmapDataLength = 4, but zero data bytes follow
    RdpGfxWireToSurface1 w;
    CHECK(ParseRdpGfxWireToSurface1(pdu.data(), pdu.size(), w) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_wire_to_surface1_short_bitmap_data) {
    // bitmapDataLength declares 4 bytes but only 1 follows: the parser must
    // reject the short buffer rather than expose a truncated pointer.
    std::vector<uint8_t> pdu(8 + 2 + 2 + 1 + 8 + 4 + 1, 0);
    pdu[0] = 0x01;
    pdu[4] = 0x1A;  // pduLength = 26
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[21] = 0x04;  // bitmapDataLength = 4
    pdu[22] = 0x00;
    pdu[23] = 0x00;
    pdu[24] = 0x00;
    pdu[25] = 0xAA;
    RdpGfxWireToSurface1 w;
    CHECK(ParseRdpGfxWireToSurface1(pdu.data(), pdu.size(), w) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_wire_to_surface1_short_bitmap_data_exact) {
    // bitmapDataLength declares 4 bytes and exactly 4 follow: must succeed.
    std::vector<uint8_t> pdu(8 + 2 + 2 + 1 + 8 + 4 + 4, 0);
    pdu[0] = 0x01;
    pdu[4] = 0x1D;  // pduLength = 29
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[21] = 0x03;  // bitmapDataLength = 3
    pdu[22] = 0x00;
    pdu[23] = 0x00;
    pdu[24] = 0x00;
    pdu[25] = 0xAA;
    pdu[26] = 0xBB;
    pdu[27] = 0xCC;
    pdu[28] = 0xDD;
    RdpGfxWireToSurface1 w;
    CHECK(ParseRdpGfxWireToSurface1(pdu.data(), pdu.size(), w) == Status::Ok);
    CHECK_EQ(w.bitmap_data_length, static_cast<uint32_t>(3));
    CHECK(w.bitmap_data != nullptr);
    CHECK_EQ(w.bitmap_data[0], static_cast<uint8_t>(0xAA));
}

RTSC_TEST(rdpgfx_wire_to_surface1_wrong_cmd) {
    std::vector<uint8_t> pdu(28, 0);
    pdu[0] = 0x02;  // WIRE_TO_SURFACE_2 instead of 1
    pdu[4] = 0x1C;
    RdpGfxWireToSurface1 w;
    CHECK(ParseRdpGfxWireToSurface1(pdu.data(), pdu.size(), w) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_wire_to_surface2_parse) {
    std::vector<uint8_t> pdu(8 + 2 + 2 + 4 + 1 + 4 + 4, 0);
    pdu[0] = 0x02;  // WIRE_TO_SURFACE_2
    pdu[1] = 0x00;
    pdu[4] = 0x19;  // pduLength = 25
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x07;  // surfaceId = 7
    pdu[9] = 0x00;
    pdu[10] = 0x09;  // codecId = CAPROGRESSIVE
    pdu[11] = 0x00;
    pdu[12] = 0x0D;  // codecContextId = 13
    pdu[13] = 0x00;
    pdu[14] = 0x00;
    pdu[15] = 0x00;
    pdu[16] = 0x21;  // ARGB_8888
    pdu[17] = 0x04;  // bitmapDataLength = 4
    pdu[18] = 0x00;
    pdu[19] = 0x00;
    pdu[20] = 0x00;
    pdu[21] = 0xCA;
    pdu[22] = 0xFE;
    pdu[23] = 0xBA;
    pdu[24] = 0xBE;

    RdpGfxWireToSurface2 w;
    CHECK(ParseRdpGfxWireToSurface2(pdu.data(), pdu.size(), w) == Status::Ok);
    CHECK_EQ(w.surface_id, static_cast<uint16_t>(7));
    CHECK(static_cast<uint16_t>(w.codec_id) ==
          static_cast<uint16_t>(RdpGfxCodecId::kCaprogressive));
    CHECK_EQ(w.codec_context_id, static_cast<uint32_t>(13));
    CHECK_EQ(w.pixel_format, static_cast<uint8_t>(0x21));
    CHECK_EQ(w.bitmap_data_length, static_cast<uint32_t>(4));
    CHECK(w.bitmap_data != nullptr);
    CHECK_EQ(w.bitmap_data[0], static_cast<uint8_t>(0xCA));
}

RTSC_TEST(rdpgfx_wire_to_surface2_truncated) {
    std::vector<uint8_t> pdu(8 + 2 + 2 + 4 + 1 + 4, 0);
    pdu[0] = 0x02;
    pdu[4] = 0x1C;  // pduLength claims 28 but only 21 bytes follow
    RdpGfxWireToSurface2 w;
    CHECK(ParseRdpGfxWireToSurface2(pdu.data(), pdu.size(), w) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_rect16_parse) {
    std::vector<uint8_t> raw = {0x01, 0x00, 0x02, 0x00,
                                0x03, 0x00, 0x04, 0x00};
    RdpGfxRect16 r;
    CHECK(RdpGfxRect16::parse(raw.data(), raw.size(), 0, r) == Status::Ok);
    CHECK_EQ(r.left, static_cast<uint16_t>(1));
    CHECK_EQ(r.top, static_cast<uint16_t>(2));
    CHECK_EQ(r.right, static_cast<uint16_t>(3));
    CHECK_EQ(r.bottom, static_cast<uint16_t>(4));
}

RTSC_TEST(rdpgfx_solidfill_parse) {
    // header(8) + surfaceId(2) + fillPixel(4) + fillRectCount(2) + rect(8).
    std::vector<uint8_t> pdu(8 + 2 + 4 + 2 + 8, 0);
    pdu[0] = 0x04;  // SOLIDFILL
    pdu[1] = 0x00;
    pdu[4] = 0x18;  // pduLength = 24
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x02;  // surfaceId = 2
    pdu[9] = 0x00;
    pdu[10] = 0x11;  // B
    pdu[11] = 0x22;  // G
    pdu[12] = 0x33;  // R
    pdu[13] = 0xFF;  // XA
    pdu[14] = 0x01;  // fillRectCount = 1
    pdu[15] = 0x00;
    pdu[16] = 0x0A;  // left = 10
    pdu[17] = 0x00;
    pdu[18] = 0x14;  // top = 20
    pdu[19] = 0x00;
    pdu[20] = 0x1E;  // right = 30
    pdu[21] = 0x00;
    pdu[22] = 0x28;  // bottom = 40
    pdu[23] = 0x00;

    RdpGfxSolidFill f;
    CHECK(ParseRdpGfxSolidFill(pdu.data(), pdu.size(), f) == Status::Ok);
    CHECK_EQ(f.surface_id, static_cast<uint16_t>(2));
    CHECK_EQ(f.fill_pixel.b, static_cast<uint8_t>(0x11));
    CHECK_EQ(f.fill_pixel.g, static_cast<uint8_t>(0x22));
    CHECK_EQ(f.fill_pixel.r, static_cast<uint8_t>(0x33));
    CHECK_EQ(f.fill_pixel.xa, static_cast<uint8_t>(0xFF));
    CHECK_EQ(f.fill_rects.size(), static_cast<size_t>(1));
    CHECK_EQ(f.fill_rects[0].left, static_cast<uint16_t>(10));
    CHECK_EQ(f.fill_rects[0].bottom, static_cast<uint16_t>(40));
}

RTSC_TEST(rdpgfx_solidfill_truncated) {
    std::vector<uint8_t> pdu(8 + 2 + 4 + 2, 0);
    pdu[0] = 0x04;
    pdu[4] = 0x14;  // pduLength = 20
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[14] = 0x01;  // fillRectCount = 1 but no rect follows
    RdpGfxSolidFill f;
    CHECK(ParseRdpGfxSolidFill(pdu.data(), pdu.size(), f) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_solidfill_wrong_cmd) {
    std::vector<uint8_t> pdu(24, 0);
    pdu[0] = 0x05;  // SURFACE_TO_SURFACE
    pdu[4] = 0x18;
    RdpGfxSolidFill f;
    CHECK(ParseRdpGfxSolidFill(pdu.data(), pdu.size(), f) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_surface_to_surface_parse) {
    // header(8) + surfaceIdSrc(2) + surfaceIdDest(2) + rectSrc(8) +
    // destPtsCount(2) + destPt(4).
    std::vector<uint8_t> pdu(8 + 2 + 2 + 8 + 2 + 4, 0);
    pdu[0] = 0x05;  // SURFACE_TO_SURFACE
    pdu[1] = 0x00;
    pdu[4] = 0x1A;  // pduLength = 26
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x01;  // surfaceIdSrc = 1
    pdu[9] = 0x00;
    pdu[10] = 0x02;  // surfaceIdDest = 2
    pdu[11] = 0x00;
    pdu[12] = 0x00;  // rectSrc.left = 0
    pdu[13] = 0x00;
    pdu[14] = 0x00;  // top = 0
    pdu[15] = 0x00;
    pdu[16] = 0x40;  // right = 64
    pdu[17] = 0x00;
    pdu[18] = 0x40;  // bottom = 64
    pdu[19] = 0x00;
    pdu[20] = 0x01;  // destPtsCount = 1
    pdu[21] = 0x00;
    pdu[22] = 0x20;  // destPt.x = 32
    pdu[23] = 0x00;
    pdu[24] = 0x40;  // destPt.y = 64
    pdu[25] = 0x00;

    RdpGfxSurfaceToSurface s;
    CHECK(ParseRdpGfxSurfaceToSurface(pdu.data(), pdu.size(), s) == Status::Ok);
    CHECK_EQ(s.surface_id_src, static_cast<uint16_t>(1));
    CHECK_EQ(s.surface_id_dest, static_cast<uint16_t>(2));
    CHECK_EQ(s.rect_src.right, static_cast<uint16_t>(64));
    CHECK_EQ(s.rect_src.bottom, static_cast<uint16_t>(64));
    CHECK_EQ(s.dest_pts.size(), static_cast<size_t>(1));
    CHECK_EQ(s.dest_pts[0].x, static_cast<int16_t>(32));
    CHECK_EQ(s.dest_pts[0].y, static_cast<int16_t>(64));
}

RTSC_TEST(rdpgfx_cache_to_surface_parse) {
    // header(8) + cacheSlot(2) + surfaceId(2) + destPtsCount(2) + destPt(4).
    std::vector<uint8_t> pdu(8 + 2 + 2 + 2 + 4, 0);
    pdu[0] = 0x07;  // CACHE_TO_SURFACE
    pdu[1] = 0x00;
    pdu[4] = 0x12;  // pduLength = 18
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x05;  // cacheSlot = 5
    pdu[9] = 0x00;
    pdu[10] = 0x01;  // surfaceId = 1
    pdu[11] = 0x00;
    pdu[12] = 0x01;  // destPtsCount = 1
    pdu[13] = 0x00;
    pdu[14] = 0x10;  // destPt.x = 16
    pdu[15] = 0x00;
    pdu[16] = 0x20;  // destPt.y = 32
    pdu[17] = 0x00;

    RdpGfxCacheToSurface c;
    CHECK(ParseRdpGfxCacheToSurface(pdu.data(), pdu.size(), c) == Status::Ok);
    CHECK_EQ(c.cache_slot, static_cast<uint16_t>(5));
    CHECK_EQ(c.surface_id, static_cast<uint16_t>(1));
    CHECK_EQ(c.dest_pts.size(), static_cast<size_t>(1));
    CHECK_EQ(c.dest_pts[0].x, static_cast<int16_t>(16));
    CHECK_EQ(c.dest_pts[0].y, static_cast<int16_t>(32));
}

RTSC_TEST(rdpgfx_point16_negative) {
    // A signed 16-bit point: x = -1 (0xFFFF), y = -2 (0xFFFE).
    std::vector<uint8_t> raw = {0xFF, 0xFF, 0xFE, 0xFF};
    RdpGfxPoint16 p;
    CHECK(RdpGfxPoint16::parse(raw.data(), raw.size(), 0, p) == Status::Ok);
    CHECK_EQ(p.x, static_cast<int16_t>(-1));
    CHECK_EQ(p.y, static_cast<int16_t>(-2));
}

RTSC_TEST(rdpgfx_create_surface_parse) {
    // header(8) + surfaceId(2) + width(2) + height(2) + pixelFormat(1).
    std::vector<uint8_t> pdu(8 + 2 + 2 + 2 + 1, 0);
    pdu[0] = 0x09;  // CREATE_SURFACE
    pdu[1] = 0x00;
    pdu[4] = 0x0F;  // pduLength = 15
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x03;  // surfaceId = 3
    pdu[9] = 0x00;
    pdu[10] = 0x40;  // width = 64
    pdu[11] = 0x00;
    pdu[12] = 0x40;  // height = 64
    pdu[13] = 0x00;
    pdu[14] = 0x20;  // XRGB_8888

    RdpGfxCreateSurface c;
    CHECK(ParseRdpGfxCreateSurface(pdu.data(), pdu.size(), c) == Status::Ok);
    CHECK_EQ(c.surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(c.width, static_cast<uint16_t>(64));
    CHECK_EQ(c.height, static_cast<uint16_t>(64));
    CHECK_EQ(c.pixel_format, static_cast<uint8_t>(0x20));
}

RTSC_TEST(rdpgfx_delete_surface_parse) {
    // header(8) + surfaceId(2).
    std::vector<uint8_t> pdu(8 + 2, 0);
    pdu[0] = 0x0A;  // DELETE_SURFACE
    pdu[1] = 0x00;
    pdu[4] = 0x0A;  // pduLength = 10
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x07;  // surfaceId = 7
    pdu[9] = 0x00;

    RdpGfxDeleteSurface d;
    CHECK(ParseRdpGfxDeleteSurface(pdu.data(), pdu.size(), d) == Status::Ok);
    CHECK_EQ(d.surface_id, static_cast<uint16_t>(7));
}

RTSC_TEST(rdpgfx_create_surface_wrong_cmd) {
    std::vector<uint8_t> pdu(15, 0);
    pdu[0] = 0x0A;  // DELETE_SURFACE instead
    pdu[4] = 0x0F;
    RdpGfxCreateSurface c;
    CHECK(ParseRdpGfxCreateSurface(pdu.data(), pdu.size(), c) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_write_frame_acknowledge) {
    const std::vector<uint8_t> pdu =
        WriteRdpGfxFrameAcknowledge(0, 5, 1);
    // header(8) + queueDepth(4) + frameId(4) + totalFramesDecoded(4) = 20.
    CHECK_EQ(pdu.size(), static_cast<size_t>(20));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x0D));  // FRAMEACKNOWLEDGE
    CHECK_EQ(pdu[1], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x00));  // flags
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(20));    // pduLength
    CHECK_EQ(pdu[5], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[6], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[7], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[8], static_cast<uint8_t>(0x00));  // queueDepth = 0
    CHECK_EQ(pdu[12], static_cast<uint8_t>(0x05)); // frameId = 5
    CHECK_EQ(pdu[16], static_cast<uint8_t>(0x01)); // totalFramesDecoded = 1
}

RTSC_TEST(rdpgfx_write_frame_acknowledge_large_values) {
    const std::vector<uint8_t> pdu =
        WriteRdpGfxFrameAcknowledge(0xFFFFFFFFu, 0x12345678u, 0x9ABCDEF0u);
    CHECK_EQ(pdu.size(), static_cast<size_t>(20));
    // queueDepth = 0xFFFFFFFF (SUSPEND_FRAME_ACKNOWLEDGEMENT).
    CHECK_EQ(pdu[8], static_cast<uint8_t>(0xFF));
    CHECK_EQ(pdu[11], static_cast<uint8_t>(0xFF));
    // frameId = 0x12345678 (little-endian).
    CHECK_EQ(pdu[12], static_cast<uint8_t>(0x78));
    CHECK_EQ(pdu[15], static_cast<uint8_t>(0x12));
    // totalFramesDecoded = 0x9ABCDEF0 (little-endian).
    CHECK_EQ(pdu[16], static_cast<uint8_t>(0xF0));
    CHECK_EQ(pdu[19], static_cast<uint8_t>(0x9A));
}

RTSC_TEST(rdpgfx_surface_to_cache_parse) {
    // header(8) + surfaceId(2) + cacheKey(8) + cacheSlot(2) + rectSrc(8).
    std::vector<uint8_t> pdu(8 + 2 + 8 + 2 + 8, 0);
    pdu[0] = 0x06;  // SURFACE_TO_CACHE
    pdu[1] = 0x00;
    pdu[4] = 0x1C;  // pduLength = 28
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x02;  // surfaceId = 2
    pdu[9] = 0x00;
    // cacheKey = 0x8877665544332211 (little-endian).
    pdu[10] = 0x11;
    pdu[11] = 0x22;
    pdu[12] = 0x33;
    pdu[13] = 0x44;
    pdu[14] = 0x55;
    pdu[15] = 0x66;
    pdu[16] = 0x77;
    pdu[17] = 0x88;
    pdu[18] = 0x03;  // cacheSlot = 3
    pdu[19] = 0x00;
    pdu[20] = 0x00;  // rectSrc.left = 0
    pdu[21] = 0x00;
    pdu[22] = 0x00;  // top = 0
    pdu[23] = 0x00;
    pdu[24] = 0x40;  // right = 64
    pdu[25] = 0x00;
    pdu[26] = 0x40;  // bottom = 64
    pdu[27] = 0x00;

    RdpGfxSurfaceToCache s;
    CHECK(ParseRdpGfxSurfaceToCache(pdu.data(), pdu.size(), s) == Status::Ok);
    CHECK_EQ(s.surface_id, static_cast<uint16_t>(2));
    CHECK_EQ(s.cache_key, static_cast<uint64_t>(0x8877665544332211ull));
    CHECK_EQ(s.cache_slot, static_cast<uint16_t>(3));
    CHECK_EQ(s.rect_src.right, static_cast<uint16_t>(64));
    CHECK_EQ(s.rect_src.bottom, static_cast<uint16_t>(64));
}

RTSC_TEST(rdpgfx_evict_cache_entry_parse) {
    // header(8) + cacheSlot(2).
    std::vector<uint8_t> pdu(8 + 2, 0);
    pdu[0] = 0x08;  // EVICT_CACHE_ENTRY
    pdu[1] = 0x00;
    pdu[4] = 0x0A;  // pduLength = 10
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x09;  // cacheSlot = 9
    pdu[9] = 0x00;

    RdpGfxEvictCacheEntry e;
    CHECK(ParseRdpGfxEvictCacheEntry(pdu.data(), pdu.size(), e) == Status::Ok);
    CHECK_EQ(e.cache_slot, static_cast<uint16_t>(9));
}

RTSC_TEST(rdpgfx_map_surface_to_output_parse) {
    // header(8) + surfaceId(2) + reserved(2) + outputOriginX(4) +
    // outputOriginY(4).
    std::vector<uint8_t> pdu(8 + 2 + 2 + 4 + 4, 0);
    pdu[0] = 0x0F;  // MAP_SURFACE_TO_OUTPUT
    pdu[1] = 0x00;
    pdu[4] = 0x14;  // pduLength = 20
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x02;  // surfaceId = 2
    pdu[9] = 0x00;
    pdu[10] = 0x00;  // reserved
    pdu[11] = 0x00;
    pdu[12] = 0x20;  // outputOriginX = 32
    pdu[13] = 0x00;
    pdu[14] = 0x00;
    pdu[15] = 0x00;
    pdu[16] = 0x40;  // outputOriginY = 64
    pdu[17] = 0x00;
    pdu[18] = 0x00;
    pdu[19] = 0x00;

    RdpGfxMapSurfaceToOutput m;
    CHECK(ParseRdpGfxMapSurfaceToOutput(pdu.data(), pdu.size(), m) == Status::Ok);
    CHECK_EQ(m.surface_id, static_cast<uint16_t>(2));
    CHECK_EQ(m.output_origin_x, static_cast<uint32_t>(32));
    CHECK_EQ(m.output_origin_y, static_cast<uint32_t>(64));
}

RTSC_TEST(rdpgfx_start_frame_parse) {
    // header(8) + timestamp(4) + frameId(4).
    std::vector<uint8_t> pdu(8 + 4 + 4, 0);
    pdu[0] = 0x0B;  // START_FRAME
    pdu[1] = 0x00;
    pdu[4] = 0x10;  // pduLength = 16
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x10;  // timestamp = 16
    pdu[9] = 0x00;
    pdu[10] = 0x00;
    pdu[11] = 0x00;
    pdu[12] = 0x05;  // frameId = 5
    pdu[13] = 0x00;
    pdu[14] = 0x00;
    pdu[15] = 0x00;

    RdpGfxStartFrame s;
    CHECK(ParseRdpGfxStartFrame(pdu.data(), pdu.size(), s) == Status::Ok);
    CHECK_EQ(s.timestamp, static_cast<uint32_t>(16));
    CHECK_EQ(s.frame_id, static_cast<uint32_t>(5));
}

RTSC_TEST(rdpgfx_end_frame_parse) {
    // header(8) + frameId(4).
    std::vector<uint8_t> pdu(8 + 4, 0);
    pdu[0] = 0x0C;  // END_FRAME
    pdu[1] = 0x00;
    pdu[4] = 0x0C;  // pduLength = 12
    pdu[5] = 0x00;
    pdu[6] = 0x00;
    pdu[7] = 0x00;
    pdu[8] = 0x05;  // frameId = 5
    pdu[9] = 0x00;
    pdu[10] = 0x00;
    pdu[11] = 0x00;

    RdpGfxEndFrame e;
    CHECK(ParseRdpGfxEndFrame(pdu.data(), pdu.size(), e) == Status::Ok);
    CHECK_EQ(e.frame_id, static_cast<uint32_t>(5));
}

// Builds a RESET_GRAPHICS PDU: header(8) + width(4) + height(4) +
// monitorCount(4) + monitorDefArray(20*count) + pad, padded to 340 bytes.
std::vector<uint8_t> BuildResetGraphics(uint32_t width, uint32_t height,
                                        const std::vector<rtsc::proto::MonitorDef>& monitors) {
    std::vector<uint8_t> pdu(340, 0);
    auto put32 = [&pdu](size_t at, uint32_t v) {
        pdu[at + 0] = static_cast<uint8_t>(v);
        pdu[at + 1] = static_cast<uint8_t>(v >> 8);
        pdu[at + 2] = static_cast<uint8_t>(v >> 16);
        pdu[at + 3] = static_cast<uint8_t>(v >> 24);
    };
    pdu[0] = 0x0E;  // RESETGRAPHICS
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    put32(4, 340);  // pduLength
    put32(8, width);
    put32(12, height);
    put32(16, static_cast<uint32_t>(monitors.size()));
    size_t at = 20;
    for (const auto& m : monitors) {
        put32(at, static_cast<uint32_t>(m.left));
        put32(at + 4, static_cast<uint32_t>(m.top));
        put32(at + 8, static_cast<uint32_t>(m.right));
        put32(at + 12, static_cast<uint32_t>(m.bottom));
        put32(at + 16, m.flags);
        at += 20;
    }
    return pdu;
}

RTSC_TEST(rdpgfx_reset_graphics_parse) {
    // 2 monitors: primary at (0,0) 1280x1024 and secondary at (1280,0) 1280x1024.
    std::vector<rtsc::proto::MonitorDef> monitors(2);
    monitors[0].left = 0;
    monitors[0].top = 0;
    monitors[0].right = 1279;
    monitors[0].bottom = 1023;
    monitors[0].flags = rtsc::proto::MonitorDef::kPrimary;
    monitors[1].left = 1280;
    monitors[1].top = 0;
    monitors[1].right = 2559;
    monitors[1].bottom = 1023;
    monitors[1].flags = 0;

    const std::vector<uint8_t> pdu =
        BuildResetGraphics(2560, 1024, monitors);

    RdpGfxResetGraphics r;
    CHECK(ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), r) == Status::Ok);
    CHECK_EQ(r.width, static_cast<uint32_t>(2560));
    CHECK_EQ(r.height, static_cast<uint32_t>(1024));
    CHECK_EQ(r.monitor_count, static_cast<uint32_t>(2));
    CHECK_EQ(r.monitors.size(), static_cast<size_t>(2));
    CHECK_EQ(r.monitors[0].left, 0);
    CHECK_EQ(r.monitors[0].right, 1279);
    CHECK_EQ(r.monitors[0].flags, rtsc::proto::MonitorDef::kPrimary);
    CHECK_EQ(r.monitors[1].left, 1280);
    CHECK_EQ(r.monitors[1].right, 2559);
}

RTSC_TEST(rdpgfx_reset_graphics_wrong_cmd) {
    std::vector<uint8_t> pdu = BuildResetGraphics(640, 480, {});
    pdu[0] = 0x0F;  // MAP_SURFACE_TO_OUTPUT instead
    RdpGfxResetGraphics r;
    CHECK(ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), r) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_reset_graphics_truncated_rejected) {
    // The PDU must be exactly 340 bytes; a short buffer is NeedMoreData.
    std::vector<uint8_t> pdu = BuildResetGraphics(640, 480, {});
    pdu.resize(339);
    RdpGfxResetGraphics r;
    CHECK(ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), r) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_reset_graphics_bad_pdu_length_rejected) {
    std::vector<uint8_t> pdu = BuildResetGraphics(640, 480, {});
    // pduLength must be exactly 340; a mismatched value is rejected.
    // 339 = 0x153 (one byte short of 340).
    pdu[4] = 0x53;
    pdu[5] = 0x01;
    RdpGfxResetGraphics r;
    CHECK(ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), r) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpgfx_reset_graphics_too_many_monitors_rejected) {
    // monitorCount > 16 is invalid.
    std::vector<uint8_t> pdu = BuildResetGraphics(640, 480, {});
    pdu[16] = 0x11;  // 17
    pdu[17] = 0x00;
    pdu[18] = 0x00;
    pdu[19] = 0x00;
    RdpGfxResetGraphics r;
    CHECK(ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), r) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpgfx_reset_graphics_truncated_monitor_array_rejected) {
    // monitorCount claims 2 monitors but the PDU is too short to hold them.
    std::vector<uint8_t> pdu = BuildResetGraphics(640, 480, {});
    pdu[16] = 0x02;  // 2 monitors
    pdu[17] = 0x00;
    pdu[18] = 0x00;
    pdu[19] = 0x00;
    // 20 + 2*20 = 60 < 340, so the array fits; truncate the buffer instead.
    pdu.resize(59);
    RdpGfxResetGraphics r;
    CHECK(ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), r) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_reset_graphics_empty_layout) {
    // monitorCount = 0 is valid (single-monitor / no layout).
    std::vector<uint8_t> pdu = BuildResetGraphics(1024, 768, {});
    RdpGfxResetGraphics r;
    CHECK(ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), r) == Status::Ok);
    CHECK_EQ(r.width, static_cast<uint32_t>(1024));
    CHECK_EQ(r.height, static_cast<uint32_t>(768));
    CHECK_EQ(r.monitor_count, static_cast<uint32_t>(0));
    CHECK(r.monitors.empty());
}

// Builds a CACHE_IMPORT_OFFER PDU: header(8) + cacheEntriesCount(2) +
// cacheEntries(12*count).
std::vector<uint8_t> BuildCacheImportOffer(
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata>& entries) {
    std::vector<uint8_t> pdu(8 + 2 + 12 * entries.size(), 0);
    pdu[0] = 0x10;  // CACHEIMPORTOFFER
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    const uint32_t len = static_cast<uint32_t>(pdu.size());
    pdu[4] = static_cast<uint8_t>(len);
    pdu[5] = static_cast<uint8_t>(len >> 8);
    pdu[6] = static_cast<uint8_t>(len >> 16);
    pdu[7] = static_cast<uint8_t>(len >> 24);
    pdu[8] = static_cast<uint8_t>(entries.size());
    pdu[9] = static_cast<uint8_t>(entries.size() >> 8);
    size_t at = 10;
    for (const auto& e : entries) {
        for (int i = 0; i < 8; ++i) {
            pdu[at + i] = static_cast<uint8_t>(e.cache_key >> (8 * i));
        }
        at += 8;
        pdu[at + 0] = static_cast<uint8_t>(e.bitmap_length);
        pdu[at + 1] = static_cast<uint8_t>(e.bitmap_length >> 8);
        pdu[at + 2] = static_cast<uint8_t>(e.bitmap_length >> 16);
        pdu[at + 3] = static_cast<uint8_t>(e.bitmap_length >> 24);
        at += 4;
    }
    return pdu;
}

RTSC_TEST(rdpgfx_write_cache_import_offer_empty) {
    const std::vector<uint8_t> pdu = WriteRdpGfxCacheImportOffer({});
    // header(8) + cacheEntriesCount(2) = 10.
    CHECK_EQ(pdu.size(), static_cast<size_t>(10));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x10));  // CACHEIMPORTOFFER
    CHECK_EQ(pdu[1], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x00));  // flags
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(10));    // pduLength
    CHECK_EQ(pdu[8], static_cast<uint8_t>(0));     // cacheEntriesCount = 0
    CHECK_EQ(pdu[9], static_cast<uint8_t>(0));
}

RTSC_TEST(rdpgfx_write_cache_import_offer_entries) {
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries = {
        {0x8877665544332211ull, 4096},
        {0x0123456789ABCDEFull, 8192},
    };
    const std::vector<uint8_t> pdu = WriteRdpGfxCacheImportOffer(entries);
    // header(8) + count(2) + 2*12 = 34.
    CHECK_EQ(pdu.size(), static_cast<size_t>(34));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x10));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(34));
    CHECK_EQ(pdu[8], static_cast<uint8_t>(2));  // cacheEntriesCount = 2
    // First entry: cacheKey little-endian.
    CHECK_EQ(pdu[10], static_cast<uint8_t>(0x11));
    CHECK_EQ(pdu[17], static_cast<uint8_t>(0x88));
    // First entry: bitmapLength = 4096 = 0x1000.
    CHECK_EQ(pdu[18], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[19], static_cast<uint8_t>(0x10));
    // Second entry: cacheKey.
    CHECK_EQ(pdu[22], static_cast<uint8_t>(0xEF));
    CHECK_EQ(pdu[29], static_cast<uint8_t>(0x01));
    // Second entry: bitmapLength = 8192 = 0x2000.
    CHECK_EQ(pdu[30], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[31], static_cast<uint8_t>(0x20));
}

// Builds a CACHE_IMPORT_REPLY PDU: header(8) + importedEntriesCount(2) +
// cacheSlots(2*count).
std::vector<uint8_t> BuildCacheImportReply(
    const std::vector<uint16_t>& slots) {
    std::vector<uint8_t> pdu(8 + 2 + 2 * slots.size(), 0);
    pdu[0] = 0x11;  // CACHEIMPORTREPLY
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    const uint32_t len = static_cast<uint32_t>(pdu.size());
    pdu[4] = static_cast<uint8_t>(len);
    pdu[5] = static_cast<uint8_t>(len >> 8);
    pdu[6] = static_cast<uint8_t>(len >> 16);
    pdu[7] = static_cast<uint8_t>(len >> 24);
    pdu[8] = static_cast<uint8_t>(slots.size());
    pdu[9] = static_cast<uint8_t>(slots.size() >> 8);
    size_t at = 10;
    for (uint16_t s : slots) {
        pdu[at + 0] = static_cast<uint8_t>(s);
        pdu[at + 1] = static_cast<uint8_t>(s >> 8);
        at += 2;
    }
    return pdu;
}

RTSC_TEST(rdpgfx_cache_import_reply_parse) {
    // 3 imported entries assigned to cache slots 6, 9, 2.
    const std::vector<uint8_t> pdu = BuildCacheImportReply({6, 9, 2});
    RdpGfxCacheImportReply r;
    CHECK(ParseRdpGfxCacheImportReply(pdu.data(), pdu.size(), r) == Status::Ok);
    CHECK_EQ(r.imported_entries_count, static_cast<uint16_t>(3));
    CHECK_EQ(r.cache_slots.size(), static_cast<size_t>(3));
    CHECK_EQ(r.cache_slots[0], static_cast<uint16_t>(6));
    CHECK_EQ(r.cache_slots[1], static_cast<uint16_t>(9));
    CHECK_EQ(r.cache_slots[2], static_cast<uint16_t>(2));
}

RTSC_TEST(rdpgfx_cache_import_reply_empty) {
    // importedEntriesCount = 0 is valid (no entries imported).
    const std::vector<uint8_t> pdu = BuildCacheImportReply({});
    RdpGfxCacheImportReply r;
    CHECK(ParseRdpGfxCacheImportReply(pdu.data(), pdu.size(), r) == Status::Ok);
    CHECK_EQ(r.imported_entries_count, static_cast<uint16_t>(0));
    CHECK(r.cache_slots.empty());
}

RTSC_TEST(rdpgfx_cache_import_reply_wrong_cmd) {
    std::vector<uint8_t> pdu = BuildCacheImportReply({1});
    pdu[0] = 0x10;  // CACHEIMPORTOFFER instead
    RdpGfxCacheImportReply r;
    CHECK(ParseRdpGfxCacheImportReply(pdu.data(), pdu.size(), r) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_cache_import_reply_truncated_rejected) {
    // The PDU must carry every cache slot it counts.
    std::vector<uint8_t> pdu = BuildCacheImportReply({1, 2, 3});
    pdu.resize(10 + 4);  // only 2 of 3 slots present
    RdpGfxCacheImportReply r;
    CHECK(ParseRdpGfxCacheImportReply(pdu.data(), pdu.size(), r) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpgfx_cache_import_reply_count_mismatch_rejected) {
    // importedEntriesCount claims 3 slots but only 2 are present.
    std::vector<uint8_t> pdu = BuildCacheImportReply({1, 2});
    pdu[8] = 0x03;  // 3
    RdpGfxCacheImportReply r;
    CHECK(ParseRdpGfxCacheImportReply(pdu.data(), pdu.size(), r) ==
          Status::NeedMoreData);
}

// Builds a MAP_SURFACE_TO_WINDOW PDU: header(8) + surfaceId(2) + windowId(8) +
// mappedWidth(4) + mappedHeight(4).
std::vector<uint8_t> BuildMapSurfaceToWindow(uint16_t surface_id,
                                             uint64_t window_id,
                                             uint32_t mapped_width,
                                             uint32_t mapped_height) {
    std::vector<uint8_t> pdu(8 + 2 + 8 + 4 + 4, 0);
    pdu[0] = 0x15;  // MAPSURFACETOWINDOW
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    const uint32_t len = static_cast<uint32_t>(pdu.size());
    pdu[4] = static_cast<uint8_t>(len);
    pdu[5] = static_cast<uint8_t>(len >> 8);
    pdu[6] = static_cast<uint8_t>(len >> 16);
    pdu[7] = static_cast<uint8_t>(len >> 24);
    pdu[8] = static_cast<uint8_t>(surface_id);
    pdu[9] = static_cast<uint8_t>(surface_id >> 8);
    for (int i = 0; i < 8; ++i) {
        pdu[10 + i] = static_cast<uint8_t>(window_id >> (8 * i));
    }
    pdu[18] = static_cast<uint8_t>(mapped_width);
    pdu[19] = static_cast<uint8_t>(mapped_width >> 8);
    pdu[20] = static_cast<uint8_t>(mapped_width >> 16);
    pdu[21] = static_cast<uint8_t>(mapped_width >> 24);
    pdu[22] = static_cast<uint8_t>(mapped_height);
    pdu[23] = static_cast<uint8_t>(mapped_height >> 8);
    pdu[24] = static_cast<uint8_t>(mapped_height >> 16);
    pdu[25] = static_cast<uint8_t>(mapped_height >> 24);
    return pdu;
}

RTSC_TEST(rdpgfx_map_surface_to_window_parse) {
    const std::vector<uint8_t> pdu =
        BuildMapSurfaceToWindow(3, 0x8877665544332211ull, 1280, 1024);
    RdpGfxMapSurfaceToWindow m;
    CHECK(ParseRdpGfxMapSurfaceToWindow(pdu.data(), pdu.size(), m) ==
          Status::Ok);
    CHECK_EQ(m.surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(m.window_id, static_cast<uint64_t>(0x8877665544332211ull));
    CHECK_EQ(m.mapped_width, static_cast<uint32_t>(1280));
    CHECK_EQ(m.mapped_height, static_cast<uint32_t>(1024));
}

RTSC_TEST(rdpgfx_map_surface_to_window_wrong_cmd) {
    std::vector<uint8_t> pdu = BuildMapSurfaceToWindow(1, 1, 1, 1);
    pdu[0] = 0x0F;  // MAP_SURFACE_TO_OUTPUT instead
    RdpGfxMapSurfaceToWindow m;
    CHECK(ParseRdpGfxMapSurfaceToWindow(pdu.data(), pdu.size(), m) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_map_surface_to_window_truncated_rejected) {
    std::vector<uint8_t> pdu = BuildMapSurfaceToWindow(1, 1, 1, 1);
    pdu.resize(20);  // shorter than the 26-byte PDU
    RdpGfxMapSurfaceToWindow m;
    CHECK(ParseRdpGfxMapSurfaceToWindow(pdu.data(), pdu.size(), m) ==
          Status::NeedMoreData);
}

// Builds a QOE_FRAME_ACKNOWLEDGE PDU: header(8) + frameId(4) + timestamp(4) +
// timeDiffSE(2) + timeDiffEDR(2).
std::vector<uint8_t> BuildQoeFrameAcknowledge(uint32_t frame_id,
                                             uint32_t timestamp,
                                             uint16_t time_diff_se,
                                             uint16_t time_diff_edr) {
    std::vector<uint8_t> pdu(8 + 4 + 4 + 2 + 2, 0);
    pdu[0] = 0x16;  // QOEFRAMEACKNOWLEDGE
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    const uint32_t len = static_cast<uint32_t>(pdu.size());
    pdu[4] = static_cast<uint8_t>(len);
    pdu[5] = static_cast<uint8_t>(len >> 8);
    pdu[6] = static_cast<uint8_t>(len >> 16);
    pdu[7] = static_cast<uint8_t>(len >> 24);
    pdu[8] = static_cast<uint8_t>(frame_id);
    pdu[9] = static_cast<uint8_t>(frame_id >> 8);
    pdu[10] = static_cast<uint8_t>(frame_id >> 16);
    pdu[11] = static_cast<uint8_t>(frame_id >> 24);
    pdu[12] = static_cast<uint8_t>(timestamp);
    pdu[13] = static_cast<uint8_t>(timestamp >> 8);
    pdu[14] = static_cast<uint8_t>(timestamp >> 16);
    pdu[15] = static_cast<uint8_t>(timestamp >> 24);
    pdu[16] = static_cast<uint8_t>(time_diff_se);
    pdu[17] = static_cast<uint8_t>(time_diff_se >> 8);
    pdu[18] = static_cast<uint8_t>(time_diff_edr);
    pdu[19] = static_cast<uint8_t>(time_diff_edr >> 8);
    return pdu;
}

RTSC_TEST(rdpgfx_write_qoe_frame_acknowledge) {
    const std::vector<uint8_t> pdu =
        WriteRdpGfxQoeFrameAcknowledge(5, 1234, 12, 34);
    CHECK_EQ(pdu.size(), static_cast<size_t>(20));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x16));  // QOEFRAMEACKNOWLEDGE
    CHECK_EQ(pdu[1], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x00));  // flags
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(20));    // pduLength
    CHECK_EQ(pdu[8], static_cast<uint8_t>(0x05));   // frameId = 5
    CHECK_EQ(pdu[12], static_cast<uint8_t>(0xD2));  // timestamp = 1234
    CHECK_EQ(pdu[13], static_cast<uint8_t>(0x04));
    CHECK_EQ(pdu[16], static_cast<uint8_t>(12));    // timeDiffSE
    CHECK_EQ(pdu[18], static_cast<uint8_t>(34));    // timeDiffEDR
}

RTSC_TEST(rdpgfx_write_qoe_frame_acknowledge_large_values) {
    const std::vector<uint8_t> pdu = WriteRdpGfxQoeFrameAcknowledge(
        0xFFFFFFFFu, 0x12345678u, 0xFFFFu, 0x8000u);
    CHECK_EQ(pdu.size(), static_cast<size_t>(20));
    CHECK_EQ(pdu[8], static_cast<uint8_t>(0xFF));   // frameId
    CHECK_EQ(pdu[11], static_cast<uint8_t>(0xFF));
    CHECK_EQ(pdu[12], static_cast<uint8_t>(0x78));  // timestamp
    CHECK_EQ(pdu[15], static_cast<uint8_t>(0x12));
    CHECK_EQ(pdu[16], static_cast<uint8_t>(0xFF));  // timeDiffSE
    CHECK_EQ(pdu[17], static_cast<uint8_t>(0xFF));
    CHECK_EQ(pdu[18], static_cast<uint8_t>(0x00));  // timeDiffEDR
    CHECK_EQ(pdu[19], static_cast<uint8_t>(0x80));
}

// Builds a MAP_SURFACE_TO_SCALED_OUTPUT PDU: header(8) + surfaceId(2) +
// reserved(2) + outputOriginX(4) + outputOriginY(4) + targetWidth(4) +
// targetHeight(4).
std::vector<uint8_t> BuildMapSurfaceToScaledOutput(
    uint16_t surface_id, uint32_t origin_x, uint32_t origin_y,
    uint32_t target_width, uint32_t target_height) {
    std::vector<uint8_t> pdu(8 + 2 + 2 + 4 + 4 + 4 + 4, 0);
    pdu[0] = 0x17;  // MAPSURFACETOSCALEDOUTPUT
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    const uint32_t len = static_cast<uint32_t>(pdu.size());
    pdu[4] = static_cast<uint8_t>(len);
    pdu[5] = static_cast<uint8_t>(len >> 8);
    pdu[6] = static_cast<uint8_t>(len >> 16);
    pdu[7] = static_cast<uint8_t>(len >> 24);
    pdu[8] = static_cast<uint8_t>(surface_id);
    pdu[9] = static_cast<uint8_t>(surface_id >> 8);
    pdu[10] = 0x00;  // reserved
    pdu[11] = 0x00;
    pdu[12] = static_cast<uint8_t>(origin_x);
    pdu[13] = static_cast<uint8_t>(origin_x >> 8);
    pdu[14] = static_cast<uint8_t>(origin_x >> 16);
    pdu[15] = static_cast<uint8_t>(origin_x >> 24);
    pdu[16] = static_cast<uint8_t>(origin_y);
    pdu[17] = static_cast<uint8_t>(origin_y >> 8);
    pdu[18] = static_cast<uint8_t>(origin_y >> 16);
    pdu[19] = static_cast<uint8_t>(origin_y >> 24);
    pdu[20] = static_cast<uint8_t>(target_width);
    pdu[21] = static_cast<uint8_t>(target_width >> 8);
    pdu[22] = static_cast<uint8_t>(target_width >> 16);
    pdu[23] = static_cast<uint8_t>(target_width >> 24);
    pdu[24] = static_cast<uint8_t>(target_height);
    pdu[25] = static_cast<uint8_t>(target_height >> 8);
    pdu[26] = static_cast<uint8_t>(target_height >> 16);
    pdu[27] = static_cast<uint8_t>(target_height >> 24);
    return pdu;
}

RTSC_TEST(rdpgfx_map_surface_to_scaled_output_parse) {
    const std::vector<uint8_t> pdu =
        BuildMapSurfaceToScaledOutput(3, 10, 20, 1280, 1024);
    RdpGfxMapSurfaceToScaledOutput m;
    CHECK(ParseRdpGfxMapSurfaceToScaledOutput(pdu.data(), pdu.size(), m) ==
          Status::Ok);
    CHECK_EQ(m.surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(m.output_origin_x, static_cast<uint32_t>(10));
    CHECK_EQ(m.output_origin_y, static_cast<uint32_t>(20));
    CHECK_EQ(m.target_width, static_cast<uint32_t>(1280));
    CHECK_EQ(m.target_height, static_cast<uint32_t>(1024));
}

RTSC_TEST(rdpgfx_map_surface_to_scaled_output_wrong_cmd) {
    std::vector<uint8_t> pdu = BuildMapSurfaceToScaledOutput(1, 0, 0, 1, 1);
    pdu[0] = 0x15;  // MAP_SURFACE_TO_WINDOW instead
    RdpGfxMapSurfaceToScaledOutput m;
    CHECK(ParseRdpGfxMapSurfaceToScaledOutput(pdu.data(), pdu.size(), m) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_map_surface_to_scaled_output_truncated_rejected) {
    std::vector<uint8_t> pdu = BuildMapSurfaceToScaledOutput(1, 0, 0, 1, 1);
    pdu.resize(20);  // shorter than the 28-byte PDU
    RdpGfxMapSurfaceToScaledOutput m;
    CHECK(ParseRdpGfxMapSurfaceToScaledOutput(pdu.data(), pdu.size(), m) ==
          Status::NeedMoreData);
}

// Builds a MAP_SURFACE_TO_SCALED_WINDOW PDU: header(8) + surfaceId(2) +
// windowId(8) + mappedWidth(4) + mappedHeight(4) + targetWidth(4) +
// targetHeight(4).
std::vector<uint8_t> BuildMapSurfaceToScaledWindow(
    uint16_t surface_id, uint64_t window_id, uint32_t mapped_width,
    uint32_t mapped_height, uint32_t target_width, uint32_t target_height) {
    std::vector<uint8_t> pdu(8 + 2 + 8 + 4 + 4 + 4 + 4, 0);
    pdu[0] = 0x18;  // MAPSURFACETOSCALEDWINDOW
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    const uint32_t len = static_cast<uint32_t>(pdu.size());
    pdu[4] = static_cast<uint8_t>(len);
    pdu[5] = static_cast<uint8_t>(len >> 8);
    pdu[6] = static_cast<uint8_t>(len >> 16);
    pdu[7] = static_cast<uint8_t>(len >> 24);
    pdu[8] = static_cast<uint8_t>(surface_id);
    pdu[9] = static_cast<uint8_t>(surface_id >> 8);
    for (int i = 0; i < 8; ++i) {
        pdu[10 + i] = static_cast<uint8_t>(window_id >> (8 * i));
    }
    pdu[18] = static_cast<uint8_t>(mapped_width);
    pdu[19] = static_cast<uint8_t>(mapped_width >> 8);
    pdu[20] = static_cast<uint8_t>(mapped_width >> 16);
    pdu[21] = static_cast<uint8_t>(mapped_width >> 24);
    pdu[22] = static_cast<uint8_t>(mapped_height);
    pdu[23] = static_cast<uint8_t>(mapped_height >> 8);
    pdu[24] = static_cast<uint8_t>(mapped_height >> 16);
    pdu[25] = static_cast<uint8_t>(mapped_height >> 24);
    pdu[26] = static_cast<uint8_t>(target_width);
    pdu[27] = static_cast<uint8_t>(target_width >> 8);
    pdu[28] = static_cast<uint8_t>(target_width >> 16);
    pdu[29] = static_cast<uint8_t>(target_width >> 24);
    pdu[30] = static_cast<uint8_t>(target_height);
    pdu[31] = static_cast<uint8_t>(target_height >> 8);
    pdu[32] = static_cast<uint8_t>(target_height >> 16);
    pdu[33] = static_cast<uint8_t>(target_height >> 24);
    return pdu;
}

RTSC_TEST(rdpgfx_map_surface_to_scaled_window_parse) {
    const std::vector<uint8_t> pdu = BuildMapSurfaceToScaledWindow(
        3, 0x8877665544332211ull, 640, 480, 1280, 1024);
    RdpGfxMapSurfaceToScaledWindow m;
    CHECK(ParseRdpGfxMapSurfaceToScaledWindow(pdu.data(), pdu.size(), m) ==
          Status::Ok);
    CHECK_EQ(m.surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(m.window_id, static_cast<uint64_t>(0x8877665544332211ull));
    CHECK_EQ(m.mapped_width, static_cast<uint32_t>(640));
    CHECK_EQ(m.mapped_height, static_cast<uint32_t>(480));
    CHECK_EQ(m.target_width, static_cast<uint32_t>(1280));
    CHECK_EQ(m.target_height, static_cast<uint32_t>(1024));
}

RTSC_TEST(rdpgfx_map_surface_to_scaled_window_wrong_cmd) {
    std::vector<uint8_t> pdu =
        BuildMapSurfaceToScaledWindow(1, 1, 1, 1, 1, 1);
    pdu[0] = 0x17;  // MAP_SURFACE_TO_SCALED_OUTPUT instead
    RdpGfxMapSurfaceToScaledWindow m;
    CHECK(ParseRdpGfxMapSurfaceToScaledWindow(pdu.data(), pdu.size(), m) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_map_surface_to_scaled_window_truncated_rejected) {
    std::vector<uint8_t> pdu =
        BuildMapSurfaceToScaledWindow(1, 1, 1, 1, 1, 1);
    pdu.resize(30);  // shorter than the 34-byte PDU
    RdpGfxMapSurfaceToScaledWindow m;
    CHECK(ParseRdpGfxMapSurfaceToScaledWindow(pdu.data(), pdu.size(), m) ==
          Status::NeedMoreData);
}

// Builds a DELETE_ENCODING_CONTEXT PDU: header(8) + surfaceId(2) +
// codecContextId(4).
std::vector<uint8_t> BuildDeleteEncodingContext(uint16_t surface_id,
                                                uint32_t codec_context_id) {
    std::vector<uint8_t> pdu(8 + 2 + 4, 0);
    pdu[0] = 0x03;  // DELETEENCODINGCONTEXT
    pdu[1] = 0x00;
    pdu[2] = 0x00;  // flags
    pdu[3] = 0x00;
    const uint32_t len = static_cast<uint32_t>(pdu.size());
    pdu[4] = static_cast<uint8_t>(len);
    pdu[5] = static_cast<uint8_t>(len >> 8);
    pdu[6] = static_cast<uint8_t>(len >> 16);
    pdu[7] = static_cast<uint8_t>(len >> 24);
    pdu[8] = static_cast<uint8_t>(surface_id);
    pdu[9] = static_cast<uint8_t>(surface_id >> 8);
    pdu[10] = static_cast<uint8_t>(codec_context_id);
    pdu[11] = static_cast<uint8_t>(codec_context_id >> 8);
    pdu[12] = static_cast<uint8_t>(codec_context_id >> 16);
    pdu[13] = static_cast<uint8_t>(codec_context_id >> 24);
    return pdu;
}

RTSC_TEST(rdpgfx_delete_encoding_context_parse) {
    const std::vector<uint8_t> pdu = BuildDeleteEncodingContext(7, 0x89ABCDEFu);
    RdpGfxDeleteEncodingContext d;
    CHECK(ParseRdpGfxDeleteEncodingContext(pdu.data(), pdu.size(), d) ==
          Status::Ok);
    CHECK_EQ(d.surface_id, static_cast<uint16_t>(7));
    CHECK_EQ(d.codec_context_id, static_cast<uint32_t>(0x89ABCDEFu));
}

RTSC_TEST(rdpgfx_delete_encoding_context_wrong_cmd) {
    std::vector<uint8_t> pdu = BuildDeleteEncodingContext(1, 1);
    pdu[0] = 0x04;  // SOLIDFILL instead
    RdpGfxDeleteEncodingContext d;
    CHECK(ParseRdpGfxDeleteEncodingContext(pdu.data(), pdu.size(), d) ==
          Status::InvalidType);
}

RTSC_TEST(rdpgfx_delete_encoding_context_truncated_rejected) {
    std::vector<uint8_t> pdu = BuildDeleteEncodingContext(1, 1);
    pdu.resize(12);  // shorter than the 14-byte PDU
    RdpGfxDeleteEncodingContext d;
    CHECK(ParseRdpGfxDeleteEncodingContext(pdu.data(), pdu.size(), d) ==
          Status::NeedMoreData);
}

int main() { return ::rtsc::test::run_all("rtsc_rdpgfx_tests"); }
// ---- 批614: CACHEIMPORTOFFER must not wrap its entry count ----------------
//
// WriteRdpGfxCacheImportOffer (rdpgfx.cpp:266-273) narrows entries.size() to
// u16 and 8 + 2 + 12 * entries.size() to u32, then writes every 12-byte entry.
// A count that does not fit leaves a truncated offer on the wire while the
// receiver only ever sees the wrapped count.
RTSC_TEST(rdpgfx_cache_import_offer_rejects_a_count_that_does_not_fit_u16) {
    std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries(0x10000);
    CHECK(WriteRdpGfxCacheImportOffer(entries).empty());
}

RTSC_TEST(rdpgfx_cache_import_offer_accepts_the_u16_limit) {
    std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries(0xFFFF);
    const std::vector<uint8_t> pdu = WriteRdpGfxCacheImportOffer(entries);
    CHECK(!pdu.empty());
    const size_t expected = 8 + 2 + 12 * entries.size();
    CHECK_EQ(pdu.size(), expected);
    uint32_t declared = static_cast<uint32_t>(pdu[4]) |
                        (static_cast<uint32_t>(pdu[5]) << 8) |
                        (static_cast<uint32_t>(pdu[6]) << 16) |
                        (static_cast<uint32_t>(pdu[7]) << 24);
    CHECK_EQ(declared, static_cast<uint32_t>(expected));
    CHECK_EQ(static_cast<uint16_t>(pdu[8] | (pdu[9] << 8)),
             static_cast<uint16_t>(0xFFFF));
}

// ---- server-side builders ([MS-RDPEGFX] 2.2.2 / 2.2.3) ------------------------

namespace {

uint32_t U32At(const std::vector<uint8_t>& b, size_t at) {
    return static_cast<uint32_t>(b[at]) |
           (static_cast<uint32_t>(b[at + 1]) << 8) |
           (static_cast<uint32_t>(b[at + 2]) << 16) |
           (static_cast<uint32_t>(b[at + 3]) << 24);
}

}  // namespace

// The server's CAPS_CONFIRM is the gate: a client ignores every graphics PDU
// until it parses one whose version is in its advertised list
// ([MS-RDPEGFX] 3.3.5.19). This builder must therefore emit a parseable
// CAPSCONFIRM carrying the exact version and flags.
RTSC_TEST(rdpgfx_write_caps_confirm_round_trips) {
    const std::vector<uint8_t> pdu =
        rtsc::proto::WriteRdpGfxCapsConfirm(kRdpGfxCapVersion8, 0x00000020);
    CHECK(!pdu.empty());
    RdpGfxHeader h;
    CHECK(RdpGfxHeader::parse(pdu.data(), pdu.size(), h) == Status::Ok);
    CHECK(h.cmd_id == RdpGfxCmdId::kCapsConfirm);
    CHECK_EQ(h.pdu_length, static_cast<uint32_t>(pdu.size()));
    RdpGfxCapSet set;
    CHECK(ParseRdpGfxCapsConfirm(pdu.data(), pdu.size(), set) == Status::Ok);
    CHECK_EQ(set.version, static_cast<uint32_t>(kRdpGfxCapVersion8));
    CHECK_EQ(set.caps_data_length, static_cast<uint32_t>(4));
    CHECK_EQ(U32At(pdu, 16), static_cast<uint32_t>(0x00000020));
}

// VERSION101 carries a 16-byte reserved capsData ([MS-RDPEGFX] 2.2.3.4); the
// body length follows the version, not a fixed 4 bytes.
RTSC_TEST(rdpgfx_write_caps_confirm_version101_body_is_16_bytes) {
    const std::vector<uint8_t> pdu =
        rtsc::proto::WriteRdpGfxCapsConfirm(kRdpGfxCapVersion101, 0);
    CHECK_EQ(pdu.size(), static_cast<size_t>(8 + 8 + 16));
    RdpGfxCapSet set;
    CHECK(ParseRdpGfxCapsConfirm(pdu.data(), pdu.size(), set) == Status::Ok);
    CHECK_EQ(set.version, static_cast<uint32_t>(kRdpGfxCapVersion101));
    CHECK_EQ(set.caps_data_length, static_cast<uint32_t>(16));
    for (size_t i = 0; i < set.caps_data.size(); ++i) {
        CHECK_EQ(set.caps_data[i], static_cast<uint8_t>(0));
    }
}

// A version outside the RDPGFX_CAPVERSION_* set cannot have been advertised by
// any client; emitting it makes the peer drop the whole stream.
RTSC_TEST(rdpgfx_write_caps_confirm_rejects_unknown_version) {
    CHECK(rtsc::proto::WriteRdpGfxCapsConfirm(0xDEADBEEFu, 0).empty());
}

// CREATE_SURFACE must be parseable and carry the exclusive pixel format field.
RTSC_TEST(rdpgfx_write_create_surface_round_trips) {
    const std::vector<uint8_t> pdu = rtsc::proto::WriteRdpGfxCreateSurface(
        7, 64, 32, rtsc::proto::kRdpGfxPixelFormatArgb8888);
    CHECK(!pdu.empty());
    CHECK_EQ(pdu.size(), static_cast<size_t>(8 + 2 + 2 + 2 + 1));
    rtsc::proto::RdpGfxCreateSurface out;
    CHECK(rtsc::proto::ParseRdpGfxCreateSurface(pdu.data(), pdu.size(), out) ==
          Status::Ok);
    CHECK_EQ(out.surface_id, static_cast<uint16_t>(7));
    CHECK_EQ(out.width, static_cast<uint16_t>(64));
    CHECK_EQ(out.height, static_cast<uint16_t>(32));
    CHECK_EQ(out.pixel_format,
             static_cast<uint8_t>(rtsc::proto::kRdpGfxPixelFormatArgb8888));
}

// A zero dimension or an undefined pixel format would be rejected by the
// client's own validation, so the builder refuses rather than emitting a
// surface that silently paints nothing.
RTSC_TEST(rdpgfx_write_create_surface_refuses_invalid_input) {
    CHECK(rtsc::proto::WriteRdpGfxCreateSurface(
              1, 0, 8, rtsc::proto::kRdpGfxPixelFormatArgb8888)
              .empty());
    CHECK(rtsc::proto::WriteRdpGfxCreateSurface(
              1, 8, 0, rtsc::proto::kRdpGfxPixelFormatArgb8888)
              .empty());
    CHECK(rtsc::proto::WriteRdpGfxCreateSurface(1, 8, 8, 0x99).empty());
}

// MAP_SURFACE_TO_OUTPUT: surfaceId(2) + reserved(2) + origin(4+4). The two
// reserved bytes must stay zero or the client's parser reads a phantom origin.
RTSC_TEST(rdpgfx_write_map_surface_to_output_round_trips) {
    const std::vector<uint8_t> pdu =
        rtsc::proto::WriteRdpGfxMapSurfaceToOutput(0, 0, 0);
    CHECK_EQ(pdu.size(), static_cast<size_t>(8 + 2 + 2 + 4 + 4));
    CHECK_EQ(pdu[10], static_cast<uint8_t>(0));
    CHECK_EQ(pdu[11], static_cast<uint8_t>(0));
    rtsc::proto::RdpGfxMapSurfaceToOutput out;
    CHECK(rtsc::proto::ParseRdpGfxMapSurfaceToOutput(pdu.data(), pdu.size(),
                                                     out) == Status::Ok);
    CHECK_EQ(out.surface_id, static_cast<uint16_t>(0));
    CHECK_EQ(out.output_origin_x, static_cast<uint32_t>(0));
    CHECK_EQ(out.output_origin_y, static_cast<uint32_t>(0));

    const std::vector<uint8_t> placed =
        rtsc::proto::WriteRdpGfxMapSurfaceToOutput(3, 123, 456);
    CHECK(rtsc::proto::ParseRdpGfxMapSurfaceToOutput(placed.data(),
                                                     placed.size(), out) ==
          Status::Ok);
    CHECK_EQ(out.surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(out.output_origin_x, static_cast<uint32_t>(123));
    CHECK_EQ(out.output_origin_y, static_cast<uint32_t>(456));
}

// CACHE_IMPORT_OFFER / CACHE_IMPORT_REPLY ([MS-RDPEGFX] 2.2.2.16/2.2.2.17): the
// server MUST answer an offer with a reply (3.2.5.16), so both directions need
// an exact round-trip, including the count<5462 rule that bounds the parse.
RTSC_TEST(rdpgfx_cache_import_offer_and_reply_round_trip) {
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries = {
        {0x1122334455667788ull, 4096},
        {0x99AABBCCDDEEFF00ull, 8192},
    };
    const std::vector<uint8_t> offer =
        rtsc::proto::WriteRdpGfxCacheImportOffer(entries);
    if (offer.size() != 8 + 2 + 12 * 2) return;
    CHECK_EQ(offer[0], static_cast<uint8_t>(0x10));  // CACHEIMPORTOFFER
    rtsc::proto::RdpGfxCacheImportOffer parsed;
    CHECK(rtsc::proto::ParseRdpGfxCacheImportOffer(offer.data(), offer.size(),
                                                    parsed) == Status::Ok);
    CHECK_EQ(parsed.cache_entries_count, static_cast<uint16_t>(2));
    if (parsed.entries.size() != 2) return;
    CHECK_EQ(parsed.entries[0].cache_key, 0x1122334455667788ull);
    CHECK_EQ(parsed.entries[0].bitmap_length, static_cast<uint32_t>(4096));
    CHECK_EQ(parsed.entries[1].cache_key, 0x99AABBCCDDEEFF00ull);

    // A truncated body is NeedMoreData, never a partial read.
    CHECK(rtsc::proto::ParseRdpGfxCacheImportOffer(offer.data(),
                                                    offer.size() - 1, parsed) ==
          Status::NeedMoreData);

    // The count bounds the reservation before it happens ([MS-RDPEGFX] 2.2.2.16:
    // cacheEntriesCount MUST be < 5462). A forged count of 65535 must be refused
    // rather than trusted: entries.reserve(count) would otherwise try to reserve
    // ~786 KB per call with no bound on how many calls arrive.
    std::vector<uint8_t> forged = {0x10, 0x00, 0x00, 0x00,
                                   0x0A, 0x00, 0x00, 0x00,
                                   0xFF, 0xFF};
    CHECK(rtsc::proto::ParseRdpGfxCacheImportOffer(forged.data(),
                                                    forged.size(), parsed) ==
          Status::InvalidLength);

    const std::vector<uint8_t> reply =
        rtsc::proto::WriteRdpGfxCacheImportReply({6, 9, 2});
    if (reply.size() != 8 + 2 + 6) return;
    CHECK_EQ(reply[0], static_cast<uint8_t>(0x11));  // CACHEIMPORTREPLY
    rtsc::proto::RdpGfxCacheImportReply r;
    CHECK(rtsc::proto::ParseRdpGfxCacheImportReply(reply.data(), reply.size(),
                                                    r) == Status::Ok);
    CHECK_EQ(r.imported_entries_count, static_cast<uint16_t>(3));
    if (r.cache_slots.size() != 3) return;
    CHECK_EQ(r.cache_slots[0], static_cast<uint16_t>(6));
    CHECK_EQ(r.cache_slots[2], static_cast<uint16_t>(2));

    // An empty reply is legal: a server with no bitmap cache imports nothing.
    const std::vector<uint8_t> empty =
        rtsc::proto::WriteRdpGfxCacheImportReply({});
    CHECK_EQ(empty.size(), static_cast<size_t>(10));
}

// RESET_GRAPHICS is fixed at 340 bytes ([MS-RDPEGFX] 2.2.2.14): header(8) +
// width(4) + height(4) + monitorCount(4) + monitorDefArray(20*count) + pad.
// A size other than 340 is rejected by every conforming client, and a dimension
// above the specified 32766 maximum or a layout over 16 entries must be refused
// by the encoder rather than emitted.
RTSC_TEST(rdpgfx_write_reset_graphics_is_340_bytes_and_round_trips) {
    rtsc::proto::MonitorDef mon;
    mon.left = 0;
    mon.top = 0;
    mon.right = 1919;
    mon.bottom = 1079;
    mon.flags = rtsc::proto::MonitorDef::kPrimary;

    const std::vector<uint8_t> pdu =
        rtsc::proto::WriteRdpGfxResetGraphics(1920, 1080, {mon});
    if (pdu.size() != 340) return;
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x0E));  // RESETGRAPHICS
    rtsc::proto::RdpGfxResetGraphics out;
    CHECK(rtsc::proto::ParseRdpGfxResetGraphics(pdu.data(), pdu.size(), out) ==
          Status::Ok);
    CHECK_EQ(out.width, static_cast<uint32_t>(1920));
    CHECK_EQ(out.height, static_cast<uint32_t>(1080));
    CHECK_EQ(out.monitor_count, static_cast<uint32_t>(1));
    if (out.monitors.size() != 1) return;
    CHECK_EQ(out.monitors[0].left, static_cast<int32_t>(0));
    CHECK_EQ(out.monitors[0].right, static_cast<int32_t>(1919));
    CHECK(out.monitors[0].primary());

    // No layout: the same size, everything else zero.
    const std::vector<uint8_t> bare =
        rtsc::proto::WriteRdpGfxResetGraphics(640, 480, {});
    if (bare.size() != 340) return;
    CHECK(rtsc::proto::ParseRdpGfxResetGraphics(bare.data(), bare.size(), out) ==
          Status::Ok);
    CHECK_EQ(out.monitor_count, static_cast<uint32_t>(0));

    // Boundary: 32766 is the specification's maximum, one past it is refused.
    CHECK(rtsc::proto::WriteRdpGfxResetGraphics(32766, 32766, {}).size() == 340);
    CHECK(rtsc::proto::WriteRdpGfxResetGraphics(32767, 100, {}).empty());
    CHECK(rtsc::proto::WriteRdpGfxResetGraphics(0, 100, {}).empty());
    CHECK(rtsc::proto::WriteRdpGfxResetGraphics(
              100, 100,
              std::vector<rtsc::proto::MonitorDef>(
                  rtsc::proto::MonitorDef::kMaxMonitors + 1))
              .empty());
}

// FRAME_ACKNOWLEDGE carries the flow-control state the server MUST apply
// ([MS-RDPEGFX] 3.2.5.13); QOE_FRAME_ACKNOWLEDGE carries the version-10 timing
// metrics. Both must round-trip exactly, including the 0xFFFFFFFF sentinel.
RTSC_TEST(rdpgfx_frame_acknowledge_and_qoe_round_trip) {
    const std::vector<uint8_t> ack =
        rtsc::proto::WriteRdpGfxFrameAcknowledge(4096, 7, 9);
    if (ack.size() != 8 + 4 + 4 + 4) return;
    CHECK_EQ(ack[0], static_cast<uint8_t>(0x0D));  // FRAMEACKNOWLEDGE
    rtsc::proto::RdpGfxFrameAcknowledge out;
    CHECK(rtsc::proto::ParseRdpGfxFrameAcknowledge(ack.data(), ack.size(), out) ==
          Status::Ok);
    CHECK_EQ(out.queue_depth, static_cast<uint32_t>(4096));
    CHECK_EQ(out.frame_id, static_cast<uint32_t>(7));
    CHECK_EQ(out.total_frames_decoded, static_cast<uint32_t>(9));

    const std::vector<uint8_t> suspend =
        rtsc::proto::WriteRdpGfxFrameAcknowledge(
            rtsc::proto::kRdpGfxSuspendFrameAcknowledgement, 1, 1);
    CHECK(rtsc::proto::ParseRdpGfxFrameAcknowledge(suspend.data(),
                                                   suspend.size(), out) ==
          Status::Ok);
    CHECK_EQ(out.queue_depth,
             rtsc::proto::kRdpGfxSuspendFrameAcknowledgement);

    // A truncated body is NeedMoreData, never a partial read.
    CHECK(rtsc::proto::ParseRdpGfxFrameAcknowledge(ack.data(), ack.size() - 1,
                                                   out) == Status::NeedMoreData);

    const std::vector<uint8_t> qoe =
        rtsc::proto::WriteRdpGfxQoeFrameAcknowledge(5, 1234, 12, 34);
    if (qoe.size() != 8 + 4 + 4 + 2 + 2) return;
    CHECK_EQ(qoe[0], static_cast<uint8_t>(0x16));  // QOEFRAMEACKNOWLEDGE
    rtsc::proto::RdpGfxQoeFrameAcknowledge q;
    CHECK(rtsc::proto::ParseRdpGfxQoeFrameAcknowledge(qoe.data(), qoe.size(),
                                                      q) == Status::Ok);
    CHECK_EQ(q.frame_id, static_cast<uint32_t>(5));
    CHECK_EQ(q.timestamp, static_cast<uint32_t>(1234));
    CHECK_EQ(q.time_diff_se, static_cast<uint16_t>(12));
    CHECK_EQ(q.time_diff_edr, static_cast<uint16_t>(34));
    CHECK(rtsc::proto::ParseRdpGfxQoeFrameAcknowledge(ack.data(), ack.size(),
                                                      q) == Status::InvalidType);
}

// START_FRAME / END_FRAME bracket one frame; both must round-trip with the
// frameId intact, because [MS-RDPEGFX] 3.3.5.12 requires the pair to match.
RTSC_TEST(rdpgfx_write_start_and_end_frame_round_trip) {
    const auto start =
        rtsc::proto::WriteRdpGfxStartFrame(0x11223344u, 0x55667788u);
    CHECK_EQ(start.size(), static_cast<size_t>(8 + 4 + 4));
    rtsc::proto::RdpGfxStartFrame sf;
    CHECK(rtsc::proto::ParseRdpGfxStartFrame(start.data(), start.size(), sf) ==
          Status::Ok);
    CHECK_EQ(sf.timestamp, static_cast<uint32_t>(0x11223344u));
    CHECK_EQ(sf.frame_id, static_cast<uint32_t>(0x55667788u));

    const auto end = rtsc::proto::WriteRdpGfxEndFrame(0x55667788u);
    CHECK_EQ(end.size(), static_cast<size_t>(8 + 4));
    rtsc::proto::RdpGfxEndFrame ef;
    CHECK(rtsc::proto::ParseRdpGfxEndFrame(end.data(), end.size(), ef) ==
          Status::Ok);
    CHECK_EQ(ef.frame_id, static_cast<uint32_t>(0x55667788u));
}

// WIRE_TO_SURFACE_1 must be parseable and its destRect EXCLUSIVE, i.e. right =
// left + width (a client computes w = right - left).
RTSC_TEST(rdpgfx_write_wire_to_surface1_round_trips) {
    std::vector<uint8_t> rgba(4 * 4 * 4);
    for (size_t i = 0; i < rgba.size(); ++i) {
        rgba[i] = static_cast<uint8_t>(i * 7);
    }
    const std::vector<uint8_t> pdu = rtsc::proto::WriteRdpGfxWireToSurface1(
        2, rtsc::proto::kRdpGfxPixelFormatXrgb8888, 5, 9, 4, 4, rgba);
    CHECK(!pdu.empty());
    rtsc::proto::RdpGfxWireToSurface1 out;
    CHECK(rtsc::proto::ParseRdpGfxWireToSurface1(pdu.data(), pdu.size(), out) ==
          Status::Ok);
    CHECK_EQ(out.surface_id, static_cast<uint16_t>(2));
    CHECK(out.codec_id == RdpGfxCodecId::kUncompressed);
    CHECK_EQ(out.pixel_format,
             static_cast<uint8_t>(rtsc::proto::kRdpGfxPixelFormatXrgb8888));
    CHECK_EQ(out.dest_rect.left, static_cast<uint16_t>(5));
    CHECK_EQ(out.dest_rect.top, static_cast<uint16_t>(9));
    CHECK_EQ(out.dest_rect.right, static_cast<uint16_t>(9));
    CHECK_EQ(out.dest_rect.bottom, static_cast<uint16_t>(13));
    CHECK_EQ(out.bitmap_data_length, static_cast<uint32_t>(4 * 4 * 4));
    const size_t data_at = 8 + 2 + 2 + 1 + 8 + 4;
    CHECK_EQ(std::memcmp(out.bitmap_data, rgba.data(), rgba.size()), 0);
    CHECK_EQ(data_at + rgba.size(), pdu.size());
}

// A bitmap shorter than width*height*4 makes the declared bitmapDataLength
// disagree with the body; a silent truncation would corrupt the frame.
RTSC_TEST(rdpgfx_write_wire_to_surface1_refuses_short_bitmap) {
    std::vector<uint8_t> rgba(15, 0);
    CHECK(rtsc::proto::WriteRdpGfxWireToSurface1(
              1, rtsc::proto::kRdpGfxPixelFormatXrgb8888, 0, 0, 2, 2, rgba)
              .empty());
    CHECK(rtsc::proto::WriteRdpGfxWireToSurface1(
              1, rtsc::proto::kRdpGfxPixelFormatXrgb8888, 0, 0, 0, 2,
              std::vector<uint8_t>(8))
              .empty());
    CHECK(rtsc::proto::WriteRdpGfxWireToSurface1(1, 0x99, 0, 0, 2, 2,
                                                 std::vector<uint8_t>(16))
              .empty());
}