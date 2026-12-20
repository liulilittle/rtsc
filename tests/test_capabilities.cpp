#include <cstdint>
#include <string>
#include <vector>

#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/capabilities.h"
#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

namespace {

std::vector<uint8_t> FromHex(const std::string& hex) {
    std::vector<uint8_t> out;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    int hi = -1;
    for (char c : hex) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        const int v = nib(c);
        if (v < 0) return {};
        if (hi < 0) {
            hi = v;
        } else {
            out.push_back(static_cast<uint8_t>((hi << 4) | v));
            hi = -1;
        }
    }
    return out;
}

// Wraps a payload in a capability set header.
std::vector<uint8_t> WrapSet(uint16_t type, const std::vector<uint8_t>& payload) {
    ByteWriter w;
    w.u16le(type);
    w.u16le(static_cast<uint16_t>(4 + payload.size()));
    w.bytes(payload.data(), payload.size());
    return w.take();
}

}  // namespace

// ---- Type table -----------------------------------------------------------

RTSC_TEST(capability_type_table_has_28_assigned_values) {
    int assigned = 0;
    for (uint16_t raw = 0x0000; raw <= 0x0020; ++raw) {
        if (IsAssignedCapabilityType(raw)) ++assigned;
    }
    CHECK_EQ(assigned, 28);
}

RTSC_TEST(capability_type_holes_are_rejected) {
    // 0x0006 and 0x000B are holes inside 0x0001..0x001E.
    CHECK(!IsAssignedCapabilityType(0x0000));
    CHECK(!IsAssignedCapabilityType(0x0006));
    CHECK(!IsAssignedCapabilityType(0x000B));
    CHECK(!IsAssignedCapabilityType(0x001F));
    CHECK(!IsAssignedCapabilityType(0xFFFF));
    CHECK(IsAssignedCapabilityType(0x0001));
    CHECK(IsAssignedCapabilityType(0x001E));
}

RTSC_TEST(capability_numbers_match_spec) {
    // The task brief had these wrong; these are the spec values.
    // volatile keeps these from constant-folding into C4127.
    const volatile uint16_t general = static_cast<uint16_t>(CapabilityType::kGeneral);
    const volatile uint16_t bitmap = static_cast<uint16_t>(CapabilityType::kBitmap);
    const volatile uint16_t order = static_cast<uint16_t>(CapabilityType::kOrder);
    const volatile uint16_t pointer = static_cast<uint16_t>(CapabilityType::kPointer);
    const volatile uint16_t share = static_cast<uint16_t>(CapabilityType::kShare);
    const volatile uint16_t input = static_cast<uint16_t>(CapabilityType::kInput);
    const volatile uint16_t font = static_cast<uint16_t>(CapabilityType::kFont);
    const volatile uint16_t rev2 = static_cast<uint16_t>(CapabilityType::kBitmapCacheRev2);
    const volatile uint16_t vc = static_cast<uint16_t>(CapabilityType::kVirtualChannel);
    CHECK(general == 0x0001);
    CHECK(bitmap == 0x0002);
    CHECK(order == 0x0003);
    CHECK(pointer == 0x0008);
    CHECK(share == 0x0009);
    CHECK(input == 0x000D);
    CHECK(font == 0x000E);
    CHECK(rev2 == 0x0013);
    // VirtualChannel is 0x0014 (decimal 20), NOT 14. 14 is Font.
    CHECK(vc == 0x0014);
}

RTSC_TEST(capability_names_cover_all_and_reject_unknown) {
    CHECK(std::string(to_string(CapabilityType::kGeneral)) == "general");
    CHECK(std::string(to_string(CapabilityType::kVirtualChannel)) == "virtual-channel");
    CHECK(std::string(to_string(CapabilityType::kFrameAcknowledge)) ==
          "frame-acknowledge");
    CHECK(std::string(to_string(static_cast<CapabilityType>(0x0006))) == "unknown");
}

// ---- Capability set list --------------------------------------------------

RTSC_TEST(capability_list_parses_two_sets) {
    ByteWriter w;
    const auto general = WrapSet(0x0001, std::vector<uint8_t>(20, 0xAA));
    const auto bitmap = WrapSet(0x0002, std::vector<uint8_t>(24, 0xBB));
    w.bytes(general.data(), general.size());
    w.bytes(bitmap.data(), bitmap.size());
    const uint16_t combined = static_cast<uint16_t>(4 + general.size() + bitmap.size());

    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), 2, combined, list) ==
          Status::Ok);
    CHECK_EQ(list.sets.size(), static_cast<size_t>(2));
    CHECK(list.sets[0].type == CapabilityType::kGeneral);
    CHECK(list.sets[1].type == CapabilityType::kBitmap);
    CHECK_EQ(list.sets[0].data.size(), static_cast<size_t>(20));
    CHECK(!list.trailing_slack);
    CHECK(!list.count_mismatch);
    CHECK(list.find(CapabilityType::kBitmap) != nullptr);
    CHECK(list.find(CapabilityType::kOrder) == nullptr);
}

RTSC_TEST(capability_list_rejects_short_length) {
    // lengthCapability = 2 cannot contain its own header, so the walk cannot
    // advance. Without this check the parser would loop forever.
    ByteWriter w;
    w.u16le(0x0001);
    w.u16le(2);
    w.u16le(0);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), 1, 8, list) ==
          Status::InvalidLength);
}

RTSC_TEST(capability_list_rejects_combined_below_four) {
    // lengthCombinedCapabilities < 4 would make (combined - 4) underflow.
    const auto data = FromHex("01 00 18 00 00 00 00 00");
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(data.data(), data.size(), 1, 2, list) ==
          Status::InvalidLength);
    CHECK(ParseCapabilitySets(data.data(), data.size(), 1, 0, list) ==
          Status::InvalidLength);
}

RTSC_TEST(capability_list_rejects_set_overrunning_window) {
    // One set claims 200 bytes but only 8 are present: the classic OOB read.
    ByteWriter w;
    w.u16le(0x0001);
    w.u16le(200);
    for (int i = 0; i < 4; ++i) w.u8(0);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), 1, 12, list) ==
          Status::InvalidLength);
}

RTSC_TEST(capability_list_rejects_count_exceeding_window) {
    // Declared count 3 but the window holds one 8-byte set.
    ByteWriter w;
    w.u16le(0x0001);
    w.u16le(8);
    for (int i = 0; i < 4; ++i) w.u8(0);
    CapabilitySetList list;
    const Status s = ParseCapabilitySets(w.data().data(), w.data().size(), 3, 12, list);
    CHECK(s == Status::InvalidLength);
    CHECK(list.count_mismatch);
}

RTSC_TEST(capability_list_rejects_truncated_buffer) {
    // combined says 12 bytes of sets, only 4 are present.
    ByteWriter w;
    w.u16le(0x0001);
    w.u16le(8);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), 1, 12, list) ==
          Status::InvalidLength);
}

RTSC_TEST(capability_list_flags_trailing_slack) {
    // Two sets present, but the window is larger than their sum.
    ByteWriter w;
    w.u16le(0x0001);
    w.u16le(8);
    for (int i = 0; i < 4; ++i) w.u8(0);
    w.u8(0);  // 1 extra byte of slack
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), 1, 13, list) ==
          Status::Ok);
    CHECK(list.trailing_slack);
}

RTSC_TEST(capability_list_allows_zero_count) {
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(nullptr, 0, 0, 4, list) == Status::Ok);
    CHECK_EQ(list.sets.size(), static_cast<size_t>(0));
    CHECK(!list.trailing_slack);
}

RTSC_TEST(capability_list_roundtrips) {
    std::vector<CapabilitySet> sets;
    CapabilitySet a;
    a.type = CapabilityType::kGeneral;
    a.data.assign(20, 0x11);
    sets.push_back(a);
    CapabilitySet b;
    b.type = CapabilityType::kPointer;
    b.data.assign(6, 0x22);
    sets.push_back(b);

    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CHECK_EQ(count, static_cast<uint16_t>(2));
    CHECK_EQ(combined, static_cast<uint16_t>(4 + 24 + 10));

    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);
    CHECK_EQ(list.sets.size(), static_cast<size_t>(2));
    CHECK(list.sets[0].data == a.data);
    CHECK(list.sets[1].data == b.data);
}

// ---- Typed sets: layout ---------------------------------------------------

RTSC_TEST(general_set_is_24_bytes) {
    GeneralCapabilitySet g;
    g.os_major_type = 0x0001;
    g.os_minor_type = 0x0003;
    g.extra_flags = GeneralCapabilitySet::kFastpathOutputSupported;
    const auto set = g.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(24));
    CHECK_EQ(ExpectedCapabilityLength(0x0001), static_cast<uint16_t>(24));

    GeneralCapabilitySet back;
    CHECK(GeneralCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.os_major_type, static_cast<uint16_t>(1));
    CHECK_EQ(back.os_minor_type, static_cast<uint16_t>(3));
    CHECK_EQ(back.protocol_version, static_cast<uint16_t>(0x0200));
    CHECK_EQ(back.extra_flags, static_cast<uint16_t>(0x0001));
}

// [MS-RDPBCGR] 2.2.7.1.1 TS_GENERAL_CAPABILITYSET extraFlags, from the
// specification table (also xrdp ms-rdpbcgr.h, rdesktop constants.h, ncrack):
//   FASTPATH_OUTPUT_SUPPORTED  0x0001
//   LONG_CREDENTIALS_SUPPORTED 0x0004
//   AUTORECONNECT_SUPPORTED    0x0008
//   ENC_SALTED_CHECKSUM        0x0010
//   NO_BITMAP_COMPRESSION_HDR  0x0400
// FASTPATH_OUTPUT_SUPPORTED is the flag that makes a server send fast-path
// output at all, and [MS-RDPBCGR] 2.2.7.2.10 makes it mandatory alongside the
// Surface Commands capability: without it a server never emits the Frame Marker
// that gives the client its picture boundary. Its literal is asserted here
// because a test that only compares the constant with itself passes whichever
// value the constant holds -- 0x0400 is NO_BITMAP_COMPRESSION_HDR, not
// FASTPATH_OUTPUT_SUPPORTED.
RTSC_TEST(general_extra_flags_use_the_specification_bits) {
    // Read through a volatile so the compiler cannot fold these into constant
    // conditions (C4127 is an error under /WX) and the assertion really runs.
    volatile uint32_t fastpath =
        GeneralCapabilitySet::kFastpathOutputSupported;
    volatile uint32_t long_creds =
        GeneralCapabilitySet::kLongCredentialsSupported;
    volatile uint32_t salted = GeneralCapabilitySet::kEncSaltedChecksum;
    CHECK_EQ(static_cast<unsigned long long>(fastpath), 0x1ull);
    CHECK_EQ(static_cast<unsigned long long>(long_creds), 0x4ull);
    CHECK_EQ(static_cast<unsigned long long>(salted), 0x10ull);
    // The value this constant used to hold belongs to a different flag.
    CHECK(static_cast<unsigned long long>(fastpath) != 0x400ull);
}

RTSC_TEST(general_set_field_offsets) {
    // 11 x u16 + 2 x u8 = 24 bytes. Verify the byte positions directly.
    GeneralCapabilitySet g;
    g.os_major_type = 0xAAAA;
    g.os_minor_type = 0xBBBB;
    g.protocol_version = 0xCCCC;
    g.compression_types = 0xDDDD;
    g.extra_flags = 0xEEEE;
    g.update_capability_flag = 0x0101;
    g.remote_unshare_flag = 0x0202;
    g.compression_level = 0x0303;
    g.refresh_rect_support = 0x44;
    g.suppress_output_support = 0x55;
    const auto set = g.encode();
    CHECK_EQ(set.data.size(), static_cast<size_t>(20));
    // payload offsets: osMajor@0 osMinor@2 protocol@4 pad@6 compressionTypes@8
    CHECK_EQ(set.data[0], static_cast<uint8_t>(0xAA));
    CHECK_EQ(set.data[2], static_cast<uint8_t>(0xBB));
    CHECK_EQ(set.data[4], static_cast<uint8_t>(0xCC));
    CHECK_EQ(set.data[8], static_cast<uint8_t>(0xDD));
    CHECK_EQ(set.data[10], static_cast<uint8_t>(0xEE));
    CHECK_EQ(set.data[18], static_cast<uint8_t>(0x44));
    CHECK_EQ(set.data[19], static_cast<uint8_t>(0x55));
}

RTSC_TEST(bitmap_set_is_28_bytes) {
    BitmapCapabilitySet b;
    b.preferred_bits_per_pixel = 24;
    b.desktop_width = 1280;
    b.desktop_height = 1024;
    const auto set = b.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(28));
    CHECK_EQ(ExpectedCapabilityLength(0x0002), static_cast<uint16_t>(28));

    BitmapCapabilitySet back;
    CHECK(BitmapCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.preferred_bits_per_pixel, static_cast<uint16_t>(24));
    CHECK_EQ(back.desktop_width, static_cast<uint16_t>(1280));
    CHECK_EQ(back.desktop_height, static_cast<uint16_t>(1024));
    // Both of these MUST be TRUE for the connection to proceed.
    CHECK_EQ(back.bitmap_compression_flag, static_cast<uint16_t>(1));
    CHECK_EQ(back.multiple_rectangle_support, static_cast<uint16_t>(1));
}

RTSC_TEST(order_set_is_88_bytes) {
    OrderCapabilitySet o;
    o.order_support[0x00] = 1;
    o.order_support[0x08] = 1;
    o.text_ansi_code_page = 0x04E4;
    const auto set = o.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(88));
    CHECK_EQ(ExpectedCapabilityLength(0x0003), static_cast<uint16_t>(88));

    OrderCapabilitySet back;
    CHECK(OrderCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.order_flags, static_cast<uint16_t>(0x000A));
    CHECK_EQ(back.order_support.size(), static_cast<size_t>(32));
    CHECK_EQ(back.order_support[0x00], static_cast<uint8_t>(1));
    CHECK_EQ(back.order_support[0x08], static_cast<uint8_t>(1));
    CHECK_EQ(back.order_support[0x05], static_cast<uint8_t>(0));
    CHECK_EQ(back.text_ansi_code_page, static_cast<uint16_t>(0x04E4));
    CHECK_EQ(back.order_support_ex_flags, static_cast<uint16_t>(0));
}

RTSC_TEST(order_flags_match_ms_rdpbcgr_2_2_7_1_3) {
    // [MS-RDPBCGR] 2.2.7.1.3 TS_ORDER_CAPABILITYSET::orderFlags:
    //   NEGOTIATEORDERSUPPORT   = 0x0002 (MUST be set)
    //   ZEROBOUNDSDELTASSUPPORT = 0x0008 (MUST be set)
    // Official dump (2.2.7.1.3 example): orderFlags = 0x002a
    //   = COLORINDEXSUPPORT(0x0020) | ZEROBOUNDSDELTASSUPPORT(0x0008)
    //     | NEGOTIATEORDERSUPPORT(0x0002).
    const volatile uint16_t negotiate = OrderCapabilitySet::kNegotiateOrderSupport;
    const volatile uint16_t zero_bounds = OrderCapabilitySet::kZeroBoundsDeltaSupport;
    CHECK(negotiate == 0x0002);
    CHECK(zero_bounds == 0x0008);

    OrderCapabilitySet o;
    const auto set = o.encode();
    CHECK_EQ(set.data.size(), static_cast<size_t>(84));
    // orderFlags sits at payload offset 30 (after terminalDescriptor(16),
    // pad4octetsA(4) and five 2-byte fields), little-endian.
    CHECK_EQ(set.data[30], static_cast<uint8_t>(0x0A));
    CHECK_EQ(set.data[31], static_cast<uint8_t>(0x00));
    CHECK(set.data[30] != 0x03);
}

RTSC_TEST(input_set_is_88_bytes_and_requires_scancodes) {
    InputCapabilitySet i;
    const auto set = i.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(88));
    CHECK_EQ(ExpectedCapabilityLength(0x000D), static_cast<uint16_t>(88));

    InputCapabilitySet back;
    CHECK(InputCapabilitySet::parse(set, back) == Status::Ok);
    // At a minimum INPUT_FLAG_SCANCODES MUST be set.
    CHECK((back.input_flags & InputCapabilitySet::kInputFlagScancodes) != 0);
    CHECK_EQ(back.keyboard_layout, static_cast<uint32_t>(0x00000409));
    CHECK_EQ(back.keyboard_type, static_cast<uint32_t>(4));
    CHECK_EQ(back.keyboard_function_key, static_cast<uint32_t>(12));
    CHECK_EQ(back.ime_file_name.size(), static_cast<size_t>(64));
}

RTSC_TEST(input_set_flags_use_the_specification_bits) {
    // [MS-RDPBCGR] 2.2.7.1.6 inputFlags. Two neighbouring flags in this field
    // have already been confused once each elsewhere in this header (the Surface
    // Commands ids vs flags, and 0x0400 vs 0x0001 in extraFlags), so the input
    // literals are pinned here as well. Read through volatile so /WX does not
    // fold the comparison into a C4127 constant condition.
    volatile uint32_t scancodes = InputCapabilitySet::kInputFlagScancodes;
    volatile uint32_t mousex = InputCapabilitySet::kInputFlagMouseX;
    volatile uint32_t fastpath = InputCapabilitySet::kInputFlagFastPathInput;
    volatile uint32_t unicode = InputCapabilitySet::kInputFlagUnicode;
    volatile uint32_t fastpath2 = InputCapabilitySet::kInputFlagFastPathInput2;
    volatile uint32_t relative = InputCapabilitySet::kInputFlagMouseRelative;
    volatile uint32_t hwheel = InputCapabilitySet::kInputFlagMouseHWheel;
    volatile uint32_t qoe = InputCapabilitySet::kInputFlagQoeTimestamps;
    CHECK_EQ(static_cast<unsigned long long>(scancodes), 0x1ull);
    CHECK_EQ(static_cast<unsigned long long>(mousex), 0x4ull);
    CHECK_EQ(static_cast<unsigned long long>(fastpath), 0x8ull);
    CHECK_EQ(static_cast<unsigned long long>(unicode), 0x10ull);
    CHECK_EQ(static_cast<unsigned long long>(fastpath2), 0x20ull);
    CHECK_EQ(static_cast<unsigned long long>(relative), 0x80ull);
    CHECK_EQ(static_cast<unsigned long long>(hwheel), 0x100ull);
    CHECK_EQ(static_cast<unsigned long long>(qoe), 0x200ull);
}

RTSC_TEST(input_set_advertises_and_roundtrips_hwheel_flag) {
    // The client can emit PTRFLAGS_HWHEEL, so its own Input capability set must
    // claim INPUT_FLAG_MOUSE_HWHEEL (0x0100) and the parse must preserve it.
    InputCapabilitySet i;
    CHECK((i.input_flags & InputCapabilitySet::kInputFlagMouseHWheel) != 0);
    InputCapabilitySet back;
    CHECK(InputCapabilitySet::parse(i.encode(), back) == Status::Ok);
    CHECK_EQ(back.input_flags, i.input_flags);

    // A flag combination without 0x0100 parses with the bit clear.
    InputCapabilitySet bare;
    bare.input_flags = InputCapabilitySet::kInputFlagScancodes |
                       InputCapabilitySet::kInputFlagMouse;
    InputCapabilitySet back_bare;
    CHECK(InputCapabilitySet::parse(bare.encode(), back_bare) == Status::Ok);
    CHECK((back_bare.input_flags & InputCapabilitySet::kInputFlagMouseHWheel) == 0);
}

RTSC_TEST(pointer_set_is_10_bytes) {
    PointerCapabilitySet p;
    p.color_pointer_cache_size = 32;
    p.pointer_cache_size = 32;
    const auto set = p.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(10));
    CHECK_EQ(ExpectedCapabilityLength(0x0008), static_cast<uint16_t>(10));

    PointerCapabilitySet back;
    CHECK(PointerCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.color_pointer_cache_size, static_cast<uint16_t>(32));
    CHECK_EQ(back.pointer_cache_size, static_cast<uint16_t>(32));
}

RTSC_TEST(share_set_is_8_bytes) {
    ShareCapabilitySet s;
    s.node_id = 0;
    const auto set = s.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(8));
    CHECK_EQ(ExpectedCapabilityLength(0x0009), static_cast<uint16_t>(8));
    ShareCapabilitySet back;
    CHECK(ShareCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.node_id, static_cast<uint16_t>(0));
}

RTSC_TEST(font_set_tolerates_four_byte_server_form) {
    // The reference server sends lengthCapability = 4 (no payload at all); the
    // spec annotates this as a server bug. Parsing must not reject it.
    const auto set_bytes = FromHex("0e 00 04 00");
    ByteReader r(set_bytes.data(), set_bytes.size());
    uint16_t type = 0, len = 0;
    CHECK(r.u16le(type));
    CHECK(r.u16le(len));
    CapabilitySet set;
    set.type = static_cast<CapabilityType>(type);
    CHECK_EQ(len, static_cast<uint16_t>(4));

    FontCapabilitySet f;
    CHECK(FontCapabilitySet::parse(set, f) == Status::Ok);
    CHECK(!f.has_support_flags);  // the fields are simply absent
    CHECK_EQ(f.font_support_flags, static_cast<uint16_t>(0));

    // The full 8-byte form still parses.
    FontCapabilitySet full;
    full.has_support_flags = true;
    full.font_support_flags = FontCapabilitySet::kFontSupportFontList;
    const auto encoded = full.encode();
    CHECK_EQ(encoded.wire_size(), static_cast<size_t>(8));
    FontCapabilitySet back;
    CHECK(FontCapabilitySet::parse(encoded, back) == Status::Ok);
    CHECK(back.has_support_flags);
    CHECK_EQ(back.font_support_flags, static_cast<uint16_t>(0x0001));
}

RTSC_TEST(virtual_channel_accepts_both_lengths) {
    // 8-byte form: no VCChunkSize.
    VirtualChannelCapabilitySet v;
    v.flags = VirtualChannelCapabilitySet::kComprSc;
    auto set = v.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(8));
    VirtualChannelCapabilitySet back;
    CHECK(VirtualChannelCapabilitySet::parse(set, back) == Status::Ok);
    CHECK(!back.has_chunk_size);
    CHECK_EQ(back.flags, static_cast<uint32_t>(1));

    // 12-byte form: VCChunkSize present. There is no "fixed 12" rule.
    v.has_chunk_size = true;
    v.chunk_size = 1600;
    set = v.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(12));
    CHECK(VirtualChannelCapabilitySet::parse(set, back) == Status::Ok);
    CHECK(back.has_chunk_size);
    CHECK_EQ(back.chunk_size, static_cast<uint32_t>(1600));
}

RTSC_TEST(glyph_cache_set_is_52_bytes) {
    GlyphCacheCapabilitySet g;
    for (size_t i = 0; i < GlyphCacheCapabilitySet::kGlyphCaches; ++i) {
        CacheDefinition def;
        def.cache_entries = static_cast<uint16_t>(i + 1);
        def.maximum_cell_size = static_cast<uint16_t>(16 * (i + 1));
        g.glyph_cache.push_back(def);
    }
    g.frag_cache.cache_entries = 256;
    g.frag_cache.maximum_cell_size = 256;
    g.glyph_support_level = 3;
    const auto set = g.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(52));
    CHECK_EQ(ExpectedCapabilityLength(0x0010), static_cast<uint16_t>(52));

    GlyphCacheCapabilitySet back;
    CHECK(GlyphCacheCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.glyph_cache.size(), static_cast<size_t>(10));
    CHECK_EQ(back.glyph_cache[0].cache_entries, static_cast<uint16_t>(1));
    CHECK_EQ(back.glyph_cache[9].maximum_cell_size, static_cast<uint16_t>(160));
    CHECK_EQ(back.frag_cache.cache_entries, static_cast<uint16_t>(256));
    CHECK_EQ(back.glyph_support_level, static_cast<uint16_t>(3));
}

RTSC_TEST(bitmap_cache_rev2_is_fixed_40_bytes) {
    BitmapCacheRev2CapabilitySet r;
    r.cache_flags = BitmapCacheRev2CapabilitySet::kPersistentKeysExpected;
    r.cell_info = {0x00000064, 0x00000064, 0x00000064};
    const auto set = r.encode();
    // [MS-RDPBCGR] 2.2.7.1.4.2: 4 (header) + 2 (CacheFlags) + 1 (Pad2)
    // + 1 (NumCellCaches) + 5*4 (BitmapCache0..4CellInfo) + 12 (Pad3) = 40.
    CHECK_EQ(set.wire_size(), static_cast<size_t>(40));
    CHECK_EQ(ExpectedCapabilityLength(0x0013), static_cast<uint16_t>(40));

    // Byte layout: CacheFlags | Pad2 | NumCellCaches | BitmapCache0CellInfo ...
    const auto& d = set.data;
    CHECK_EQ(d.size(), static_cast<size_t>(36));
    CHECK_EQ(d[0], static_cast<uint8_t>(0x01));  // CacheFlags low (PERSISTENT_KEYS_EXPECTED)
    CHECK_EQ(d[1], static_cast<uint8_t>(0x00));  // CacheFlags high
    CHECK_EQ(d[2], static_cast<uint8_t>(0x00));  // Pad2
    CHECK_EQ(d[3], static_cast<uint8_t>(0x03));  // NumCellCaches
    CHECK_EQ(d[4], static_cast<uint8_t>(0x64));  // BitmapCache0CellInfo = 0x64
    CHECK_EQ(d[5], static_cast<uint8_t>(0x00));
    CHECK_EQ(d[6], static_cast<uint8_t>(0x00));
    CHECK_EQ(d[7], static_cast<uint8_t>(0x00));
    // Slots beyond NumCellCaches and all of Pad3 are zero.
    for (size_t i = 16; i < d.size(); ++i) {
        CHECK_EQ(d[i], static_cast<uint8_t>(0x00));
    }

    BitmapCacheRev2CapabilitySet back;
    const Status st = BitmapCacheRev2CapabilitySet::parse(set, back);
    CHECK(st == Status::Ok);
    if (st == Status::Ok) {
        CHECK_EQ(back.cache_flags, static_cast<uint16_t>(0x0001));  // PERSISTENT_KEYS_EXPECTED_FLAG
        CHECK_EQ(back.num_cell_caches, static_cast<uint8_t>(3));
        CHECK_EQ(back.cell_info.size(), static_cast<size_t>(3));
        CHECK_EQ(back.cell_info[0], static_cast<uint32_t>(0x64));
    }
}

RTSC_TEST(bitmap_cache_rev2_zero_fills_truncated_cells) {
    // A payload truncated before all five cell infos still parses; the missing
    // fixed slots read as zero.
    ByteWriter b;
    b.u16le(0x0001);  // CacheFlags
    b.u8(0);          // Pad2
    b.u8(5);          // NumCellCaches
    b.u32le(0x64);    // only one CellInfo entry present
    CapabilitySet set;
    set.type = CapabilityType::kBitmapCacheRev2;
    set.data = b.take();
    BitmapCacheRev2CapabilitySet back;
    const Status st = BitmapCacheRev2CapabilitySet::parse(set, back);
    CHECK(st == Status::Ok);
    if (st == Status::Ok) {
        CHECK_EQ(back.num_cell_caches, static_cast<uint8_t>(5));
        CHECK_EQ(back.cell_info.size(), static_cast<size_t>(5));
        CHECK_EQ(back.cell_info[0], static_cast<uint32_t>(0x64));
        CHECK_EQ(back.cell_info[4], static_cast<uint32_t>(0));
    }
}

RTSC_TEST(bitmap_cache_rev2_rejects_count_above_spec_max) {
    // NumCellCaches is bounded by 5 ([MS-RDPBCGR] 2.2.7.1.4.2).
    ByteWriter b;
    b.u16le(0);  // CacheFlags
    b.u8(0);     // Pad2
    b.u8(6);     // NumCellCaches = 6 > 5
    for (int i = 0; i < 6; ++i) b.u32le(0x64);
    CapabilitySet set;
    set.type = CapabilityType::kBitmapCacheRev2;
    set.data = b.take();
    BitmapCacheRev2CapabilitySet back;
    CHECK(BitmapCacheRev2CapabilitySet::parse(set, back) ==
          Status::InvalidLength);
}

RTSC_TEST(bitmap_cache_rev2_rejects_missing_header) {
    CapabilitySet set;
    set.type = CapabilityType::kBitmapCacheRev2;
    set.data = {0x00, 0x00, 0x03};  // CacheFlags + Pad2, no NumCellCaches
    BitmapCacheRev2CapabilitySet back;
    CHECK(BitmapCacheRev2CapabilitySet::parse(set, back) ==
          Status::InvalidLength);
}

RTSC_TEST(typed_parsers_reject_wrong_type) {
    GeneralCapabilitySet g;
    const auto general = g.encode();
    BitmapCapabilitySet b;
    CHECK(BitmapCapabilitySet::parse(general, b) == Status::InvalidType);
    OrderCapabilitySet o;
    CHECK(OrderCapabilitySet::parse(general, o) == Status::InvalidType);
    InputCapabilitySet i;
    CHECK(InputCapabilitySet::parse(general, i) == Status::InvalidType);
}

// ---- Demand Active --------------------------------------------------------

namespace {

// Builds a Demand Active PDU with the given capability sets.
std::vector<uint8_t> BuildDemandActive(uint32_t share_id,
                                       const std::vector<CapabilitySet>& sets) {
    ByteWriter caps;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(caps, sets, count, combined);

    const std::string descriptor = "RDP";
    const size_t src_len = descriptor.size() + 1;  // includes NUL
    // totalLength = 14 (header..lengthCombinedCapabilities) + src_len
    //             + combined (already includes numberCapabilities+pad2Octets)
    //             + 4 (sessionId)
    const size_t total = 14 + src_len + combined + 4;

    ByteWriter w;
    w.u16le(static_cast<uint16_t>(total));
    w.u16le(0x0011);  // PDUTYPE_DEMANDACTIVEPDU | version 1
    w.u16le(0x03EA);  // pduSource = server channel
    w.u32le(share_id);
    w.u16le(static_cast<uint16_t>(src_len));
    w.u16le(combined);
    w.bytes(reinterpret_cast<const uint8_t*>(descriptor.data()), descriptor.size());
    w.u8(0);
    w.u16le(count);
    w.u16le(0);  // pad2Octets
    w.bytes(caps.data().data(), caps.size());
    w.u32le(0x00000001);  // sessionId
    return w.take();
}

}  // namespace

RTSC_TEST(demand_active_parses_full_pdu) {
    std::vector<CapabilitySet> sets;
    GeneralCapabilitySet g;
    g.os_major_type = 1;
    g.os_minor_type = 3;
    sets.push_back(g.encode());
    BitmapCapabilitySet b;
    b.desktop_width = 1280;
    b.desktop_height = 1024;
    sets.push_back(b.encode());

    const auto bytes = BuildDemandActive(0x000103EA, sets);
    DemandActivePdu pdu;
    CHECK(DemandActivePdu::parse(bytes.data(), bytes.size(), pdu) == Status::Ok);
    CHECK_EQ(pdu.total_length, static_cast<uint16_t>(bytes.size()));
    CHECK_EQ(pdu.pdu_source, static_cast<uint16_t>(0x03EA));
    CHECK_EQ(pdu.share_id, static_cast<uint32_t>(0x000103EA));
    CHECK_EQ(pdu.source_descriptor.size(), static_cast<size_t>(4));
    CHECK(pdu.source_descriptor[0] == 'R');
    CHECK_EQ(pdu.capabilities.sets.size(), static_cast<size_t>(2));
    CHECK(pdu.capabilities.find(CapabilityType::kGeneral) != nullptr);
    CHECK_EQ(pdu.session_id, static_cast<uint32_t>(1));

    const CapabilitySet* bmp = pdu.capabilities.find(CapabilityType::kBitmap);
    CHECK(bmp != nullptr);
    if (bmp != nullptr) {
        BitmapCapabilitySet parsed;
        CHECK(BitmapCapabilitySet::parse(*bmp, parsed) == Status::Ok);
        CHECK_EQ(parsed.desktop_width, static_cast<uint16_t>(1280));
    }
}

RTSC_TEST(demand_active_rejects_wrong_pdu_type) {
    auto bytes = BuildDemandActive(1, {});
    bytes[2] = 0x13;  // Confirm Active instead of Demand Active
    DemandActivePdu pdu;
    CHECK(DemandActivePdu::parse(bytes.data(), bytes.size(), pdu) ==
          Status::InvalidType);
}

RTSC_TEST(demand_active_rejects_total_length_mismatch) {
    auto bytes = BuildDemandActive(1, {});
    bytes[0] = static_cast<uint8_t>(bytes[0] + 4);
    DemandActivePdu pdu;
    CHECK(DemandActivePdu::parse(bytes.data(), bytes.size(), pdu) ==
          Status::InvalidLength);
}

// ---- Confirm Active -------------------------------------------------------

RTSC_TEST(confirm_active_roundtrips) {
    std::vector<CapabilitySet> sets;
    GeneralCapabilitySet g;
    g.extra_flags = GeneralCapabilitySet::kFastpathOutputSupported;
    sets.push_back(g.encode());
    PointerCapabilitySet p;
    p.color_pointer_cache_size = 32;
    p.pointer_cache_size = 32;
    sets.push_back(p.encode());

    const auto bytes = ConfirmActivePdu::encode(1007, 0x000103EA, 0x03EA, "MSTSC", sets);
    ConfirmActivePdu pdu;
    CHECK(ConfirmActivePdu::parse(bytes.data(), bytes.size(), pdu) == Status::Ok);
    CHECK_EQ(pdu.total_length, static_cast<uint16_t>(bytes.size()));
    CHECK_EQ(pdu.pdu_source, static_cast<uint16_t>(1007));
    CHECK_EQ(pdu.share_id, static_cast<uint32_t>(0x000103EA));
    CHECK_EQ(pdu.originator_id, static_cast<uint16_t>(0x03EA));
    CHECK_EQ(pdu.source_descriptor.size(), static_cast<size_t>(5));
    CHECK_EQ(pdu.capabilities.sets.size(), static_cast<size_t>(2));
    CHECK_EQ(pdu.capabilities.combined_length,
             static_cast<uint16_t>(4 + 24 + 10));
}

RTSC_TEST(confirm_active_offsets) {
    // totalLength(2) pduType(2) pduSource(2) shareID(4) originatorID(2)
    // lengthSourceDescriptor(2) lengthCombinedCapabilities(2) src(N)
    // numberCapabilities(2) pad2Octets(2) caps
    std::vector<CapabilitySet> sets;
    GeneralCapabilitySet g;
    sets.push_back(g.encode());
    const auto bytes = ConfirmActivePdu::encode(0x03EF, 0x11223344, 0x03EA, "AB", sets);
    CHECK_EQ(bytes[2], static_cast<uint8_t>(0x13));  // type 3 | version 1
    CHECK_EQ(bytes[3], static_cast<uint8_t>(0x00));
    CHECK_EQ(bytes[4], static_cast<uint8_t>(0xEF));  // pduSource = 0x03EF
    CHECK_EQ(bytes[5], static_cast<uint8_t>(0x03));
    CHECK_EQ(bytes[6], static_cast<uint8_t>(0x44));  // shareID LE
    CHECK_EQ(bytes[7], static_cast<uint8_t>(0x33));
    CHECK_EQ(bytes[8], static_cast<uint8_t>(0x22));
    CHECK_EQ(bytes[9], static_cast<uint8_t>(0x11));
    CHECK_EQ(bytes[10], static_cast<uint8_t>(0xEA));  // originatorID = 0x03EA
    CHECK_EQ(bytes[11], static_cast<uint8_t>(0x03));
    CHECK_EQ(bytes[12], static_cast<uint8_t>(0x02));  // lengthSourceDescriptor
    CHECK_EQ(bytes[13], static_cast<uint8_t>(0x00));
    // sourceDescriptor starts at 16 (12..13 = lengthSourceDescriptor,
    // 14..15 = lengthCombinedCapabilities).
    CHECK_EQ(bytes[14], static_cast<uint8_t>(0x1C));  // lengthCombinedCapabilities
    CHECK_EQ(bytes[15], static_cast<uint8_t>(0x00));
    CHECK_EQ(bytes[16], static_cast<uint8_t>('A'));
    CHECK_EQ(bytes[17], static_cast<uint8_t>('B'));
    CHECK_EQ(bytes[18], static_cast<uint8_t>(0x01));  // numberCapabilities
}

RTSC_TEST(confirm_active_rejects_wrong_type) {
    auto bytes = ConfirmActivePdu::encode(1, 2, 3, "", {});
    bytes[2] = 0x11;  // Demand Active
    ConfirmActivePdu pdu;
    CHECK(ConfirmActivePdu::parse(bytes.data(), bytes.size(), pdu) ==
          Status::InvalidType);
}

// ---- Default client set ---------------------------------------------------

// [MS-RDPEGDI] 2.2.1.2 / 2.2.1.3: the DrawNineGrid and DrawGDI+ cache
// capability sets have fixed sizes of 12 and 40 bytes respectively. A wrong
// expected length would mask a real encoding/parse bug in either set.
RTSC_TEST(expected_lengths_cover_cache_capability_sets) {
    // TS_DRAW_NINEGRIDCACHE_CAPABILITYSET: header(4) + supportLevel(4) +
    // cacheSize(2) + cacheEntries(2) = 12 ([MS-RDPEGDI] 2.2.1.2).
    CHECK_EQ(ExpectedCapabilityLength(0x0015), static_cast<uint16_t>(12));
    // TS_DRAW_GDIPLUS_CAPABILITYSET: header(4) + 3 x u32(12) +
    // GdipCacheEntries(10) + GdipCacheChunkSize(8) +
    // GdipImageCacheProperties(6) = 40 ([MS-RDPEGDI] 2.2.1.3).
    CHECK_EQ(ExpectedCapabilityLength(0x0016), static_cast<uint16_t>(40));
}

// [MS-RDPERP] 3.2.5.1.3: a RAIL client MUST populate the Confirm Active PDU
// with BOTH the Remote Programs Capability Set and the Window List Capability
// Set. Without TS_WINDOW_CAPABILITYSET the Windows server never creates the
// RemoteApp window (observed: exec sent, exec_results=0, no WindowMove).
RTSC_TEST(rail_client_advertises_window_list_capability_set) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24,
                                                    /*rail_mode=*/true);
    bool saw_rail = false;
    bool saw_window = false;
    for (const auto& set : sets) {
        if (set.type == CapabilityType::kRail) {
            saw_rail = true;
            RailCapabilitySet rail;
            CHECK(RailCapabilitySet::parse(set, rail) == Status::Ok);
        }
        if (set.type == CapabilityType::kWindow) {
            saw_window = true;
            WindowListCapabilitySet w;
            CHECK(WindowListCapabilitySet::parse(set, w) == Status::Ok);
            CHECK_EQ(w.wnd_support_level,
                     WindowListCapabilitySet::kLevelSupported);
            // The declared length MUST match [MS-RDPERP] 2.2.1.1.2 (11 bytes).
            CHECK_EQ(set.wire_size(), static_cast<size_t>(11));
        }
    }
    CHECK(saw_rail);
    CHECK(saw_window);

    // A desktop session must NOT claim it.
    const auto desktop =
        BuildDefaultClientCapabilities(1280, 1024, 24, /*rail_mode=*/false);
    for (const auto& set : desktop) {
        CHECK(set.type != CapabilityType::kWindow);
    }
}

RTSC_TEST(window_list_capability_set_round_trips) {
    WindowListCapabilitySet w;
    w.wnd_support_level = WindowListCapabilitySet::kLevelSupported;
    w.num_icon_caches = 3;
    w.num_icon_cache_entries = 64;
    const CapabilitySet set = w.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(11));
    WindowListCapabilitySet back;
    CHECK(WindowListCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.wnd_support_level, w.wnd_support_level);
    CHECK_EQ(back.num_icon_caches, w.num_icon_caches);
    CHECK_EQ(back.num_icon_cache_entries, w.num_icon_cache_entries);
}

RTSC_TEST(default_client_capabilities_are_well_formed) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    CHECK(sets.size() >= 9);

    // Every set's declared length must equal its actual size.
    for (const auto& set : sets) {
        const uint16_t expected = ExpectedCapabilityLength(static_cast<uint16_t>(set.type));
        if (expected != 0) {
            CHECK_EQ(set.wire_size(), static_cast<size_t>(expected));
        }
    }

    // Serialise and re-parse to prove the whole list is self-consistent.
    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);
    CHECK_EQ(list.sets.size(), static_cast<size_t>(sets.size()));
    CHECK(!list.trailing_slack);
}

RTSC_TEST(default_client_capabilities_have_mandatory_bits) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);

    // Bitmap: both flags MUST be TRUE or the connection cannot proceed.
    const CapabilitySet* bmp = list.find(CapabilityType::kBitmap);
    CHECK(bmp != nullptr);
    if (bmp != nullptr) {
        BitmapCapabilitySet b;
        CHECK(BitmapCapabilitySet::parse(*bmp, b) == Status::Ok);
        CHECK_EQ(b.bitmap_compression_flag, static_cast<uint16_t>(1));
        CHECK_EQ(b.multiple_rectangle_support, static_cast<uint16_t>(1));
        CHECK_EQ(b.desktop_width, static_cast<uint16_t>(1280));
        CHECK_EQ(b.desktop_height, static_cast<uint16_t>(1024));
    }

    // Input: at minimum SCANCODES.
    const CapabilitySet* input = list.find(CapabilityType::kInput);
    CHECK(input != nullptr);
    if (input != nullptr) {
        InputCapabilitySet i;
        CHECK(InputCapabilitySet::parse(*input, i) == Status::Ok);
        CHECK((i.input_flags & InputCapabilitySet::kInputFlagScancodes) != 0);
    }

    // Pointer: both cache sizes zero would earn ERRINFO_NOCURSORCACHE.
    const CapabilitySet* pointer = list.find(CapabilityType::kPointer);
    CHECK(pointer != nullptr);
    if (pointer != nullptr) {
        PointerCapabilitySet p;
        CHECK(PointerCapabilitySet::parse(*pointer, p) == Status::Ok);
        CHECK(p.color_pointer_cache_size != 0 || p.pointer_cache_size != 0);
    }

    // Share: the client SHOULD send nodeID 0.
    const CapabilitySet* share = list.find(CapabilityType::kShare);
    CHECK(share != nullptr);
    if (share != nullptr) {
        ShareCapabilitySet s;
        CHECK(ShareCapabilitySet::parse(*share, s) == Status::Ok);
        CHECK_EQ(s.node_id, static_cast<uint16_t>(0));
    }
}

RTSC_TEST(default_client_capabilities_omit_server_only_sets) {
    const auto sets = BuildDefaultClientCapabilities(1024, 768, 16);
    for (const auto& set : sets) {
        // BmpCacheHostSupport is server-to-client only.
        CHECK(set.type != CapabilityType::kBitmapCacheHostSupport);
    }
    // [MS-RDPBCGR] 2.2.7.2.10 makes FASTPATH_OUTPUT_SUPPORTED mandatory when the
    // client advertises Surface Commands, and this client claims them (it parses
    // the SURFCMDS fast-path update and needs the Frame Marker boundary). A
    // server that does not see the flag falls back to slow-path output, where
    // there is no boundary at all.
    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);
    const CapabilitySet* gen = list.find(CapabilityType::kGeneral);
    CHECK(gen != nullptr);
    if (gen != nullptr) {
        GeneralCapabilitySet g;
        CHECK(GeneralCapabilitySet::parse(*gen, g) == Status::Ok);
        CHECK((g.extra_flags & GeneralCapabilitySet::kFastpathOutputSupported) != 0);
    }
}

// The default order capability set must claim exactly the orders the client
// implements, by NEGOTIATION index ([MS-RDPBCGR] 2.2.7.1.3): 0x00 DstBlt,
// 0x01 PatBlt + OpaqueRect, 0x02 ScrBlt, 0x03 MemBlt, 0x04 Mem3Blt -- and
// nothing else.
RTSC_TEST(order_support_bits_exact) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);
    const CapabilitySet* ord = list.find(CapabilityType::kOrder);
    CHECK(ord != nullptr);
    if (ord == nullptr) return;
    OrderCapabilitySet o;
    CHECK(OrderCapabilitySet::parse(*ord, o) == Status::Ok);
    CHECK_EQ(o.order_support.size(), static_cast<size_t>(32));
    CHECK_EQ(o.order_support[0x00], static_cast<uint8_t>(1));  // TS_NEG_DSTBLT
    CHECK_EQ(o.order_support[0x01], static_cast<uint8_t>(1));  // TS_NEG_PATBLT
    CHECK_EQ(o.order_support[0x02], static_cast<uint8_t>(1));  // TS_NEG_SCRBLT
    CHECK_EQ(o.order_support[0x03], static_cast<uint8_t>(1));  // TS_NEG_MEMBLT
    CHECK_EQ(o.order_support[0x04], static_cast<uint8_t>(1));  // TS_NEG_MEM3BLT
    for (size_t i = 0; i < o.order_support.size(); ++i) {
        if (i == 0x00 || i == 0x01 || i == 0x02 || i == 0x03 || i == 0x04) {
            continue;
        }
        CHECK_EQ(o.order_support[i], static_cast<uint8_t>(0));
    }
}

RTSC_TEST(order_flags_ex_advertises_cache_bitmap_rev3) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);
    const CapabilitySet* ord = list.find(CapabilityType::kOrder);
    CHECK(ord != nullptr);
    if (ord == nullptr) return;
    OrderCapabilitySet o;
    CHECK(OrderCapabilitySet::parse(*ord, o) == Status::Ok);
    CHECK((o.order_support_ex_flags &
          OrderCapabilitySet::kOrderFlagsExCacheBitmapRev3) != 0);
}

RTSC_TEST(order_support_does_not_claim_unimplemented) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);
    const CapabilitySet* ord = list.find(CapabilityType::kOrder);
    CHECK(ord != nullptr);
    if (ord == nullptr) return;
    OrderCapabilitySet o;
    CHECK(OrderCapabilitySet::parse(*ord, o) == Status::Ok);
    // The unused indices (0x05..0x06, 0x0A, 0x0C..0x0E) and the unimplemented
    // orders (SaveBitmap 0x0B, GlyphIndex 0x1B) MUST stay clear: claiming any of
    // them would be a false declaration.
    CHECK_EQ(o.order_support[0x05], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x06], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x0A], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x0B], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x0C], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x0D], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x0E], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x1B], static_cast<uint8_t>(0));
    CHECK_EQ(o.order_support[0x1C], static_cast<uint8_t>(0));
}

RTSC_TEST(order_flags_does_not_set_solidpatternbrushonly) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    ByteWriter w;
    uint16_t count = 0;
    uint16_t combined = 0;
    WriteCapabilitySets(w, sets, count, combined);
    CapabilitySetList list;
    CHECK(ParseCapabilitySets(w.data().data(), w.data().size(), count, combined,
                              list) == Status::Ok);
    const CapabilitySet* ord = list.find(CapabilityType::kOrder);
    CHECK(ord != nullptr);
    if (ord == nullptr) return;
    OrderCapabilitySet o;
    CHECK(OrderCapabilitySet::parse(*ord, o) == Status::Ok);
    CHECK((o.order_flags & OrderCapabilitySet::kNegotiateOrderSupport) != 0);
    CHECK((o.order_flags & OrderCapabilitySet::kZeroBoundsDeltaSupport) != 0);
    // SOLIDPATTERNBRUSHONLY must stay clear: hatched brushes are implemented and
    // an unsupported cached brush does not abort the order stream (see OrderEngine),
    // so setting it would only disable working functionality.
    CHECK((o.order_flags & OrderCapabilitySet::kSolidPatternBrushOnly) == 0);
}

// ---- Multifragment Update -------------------------------------------------

RTSC_TEST(multifragment_update_set_is_8_bytes) {
    MultifragmentUpdateCapabilitySet m;
    m.max_request_size = 65535;
    const auto set = m.encode();
    CHECK_EQ(set.wire_size(), static_cast<size_t>(8));
    CHECK_EQ(ExpectedCapabilityLength(0x001A), static_cast<uint16_t>(8));

    MultifragmentUpdateCapabilitySet back;
    CHECK(MultifragmentUpdateCapabilitySet::parse(set, back) == Status::Ok);
    CHECK_EQ(back.max_request_size, static_cast<uint32_t>(65535));
}

RTSC_TEST(multifragment_update_set_rejects_short) {
    CapabilitySet set;
    set.type = CapabilityType::kMultifragmentUpdate;
    set.data = {0x01, 0x02, 0x03};  // 3 bytes, one short
    MultifragmentUpdateCapabilitySet out;
    CHECK(MultifragmentUpdateCapabilitySet::parse(set, out) ==
          Status::InvalidLength);
}

RTSC_TEST(default_client_capabilities_advertise_multifragment) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    bool found = false;
    for (const auto& set : sets) {
        if (set.type != CapabilityType::kMultifragmentUpdate) continue;
        MultifragmentUpdateCapabilitySet m;
        CHECK(MultifragmentUpdateCapabilitySet::parse(set, m) == Status::Ok);
        CHECK(m.max_request_size >= 4096);
        found = true;
    }
    CHECK(found);
}

RTSC_TEST(bitmap_codecs_roundtrip_nscodec) {
    const auto set = MakeNscodecCapabilitySet();
    CHECK(set.type == CapabilityType::kBitmapCodecs);
    // bitmapCodecCount(1) + codecGUID(16) + codecID(1) + propLen(2) + props(3).
    CHECK_EQ(set.data.size(), static_cast<size_t>(1 + 16 + 1 + 2 + 3));

    BitmapCodecs codecs;
    CHECK(ParseBitmapCodecs(set.data.data(), set.data.size(), codecs) ==
          Status::Ok);
    CHECK_EQ(codecs.codecs.size(), static_cast<size_t>(1));
    CHECK(codecs.codecs[0].is_nscodec());
    // [MS-RDPBCGR] 2.2.7.2.10.1.1: NSCodec MUST use codecID 0x01.
    CHECK_EQ(codecs.codecs[0].codec_id, static_cast<uint8_t>(0x01));
    CHECK(codecs.codecs[0].properties ==
          std::vector<uint8_t>({0x00, 0x01, 0x07}));
    // [MS-RDPNSC] 2.2.1 named bit semantics: fAllowDynamicFidelity=FALSE (0),
    // fAllowSubsampling=TRUE (1) and colorLossLevel=7 are retained.
    CHECK_EQ(codecs.codecs[0].properties.size(), static_cast<size_t>(3));
    CHECK_EQ(codecs.codecs[0].properties[0], static_cast<uint8_t>(0x00));
    CHECK_EQ(codecs.codecs[0].properties[1], static_cast<uint8_t>(0x01));
    CHECK_EQ(codecs.codecs[0].properties[2], static_cast<uint8_t>(0x07));
}

RTSC_TEST(bitmap_codecs_rejects_truncated) {
    const auto set = MakeNscodecCapabilitySet();
    BitmapCodecs codecs;
    // Truncating inside the 16-byte GUID: NeedMoreData.
    CHECK(ParseBitmapCodecs(set.data.data(), 1 + 15, codecs) ==
          Status::NeedMoreData);
    // A codecPropertiesLength that exceeds the buffer is InvalidLength, not a
    // silent truncation.
    std::vector<uint8_t> bad = set.data;
    bad[1 + 16 + 1] = 0xFF;  // codecPropertiesLength high byte
    bad[1 + 16 + 2] = 0xFF;
    CHECK(ParseBitmapCodecs(bad.data(), bad.size(), codecs) ==
          Status::InvalidLength);
}

RTSC_TEST(default_client_capabilities_advertise_nscodec) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
bool found = false;
    for (const auto& set : sets) {
        if (set.type != CapabilityType::kBitmapCodecs) continue;
        BitmapCodecs codecs;
        CHECK(ParseBitmapCodecs(set.data.data(), set.data.size(), codecs) ==
              Status::Ok);
        CHECK_EQ(codecs.codecs.size(), static_cast<size_t>(1));
        CHECK(codecs.codecs[0].is_nscodec());
        CHECK_EQ(codecs.codecs[0].codec_id, static_cast<uint8_t>(0x01));
        // [MS-RDPNSC] 2.2.1: fAllowDynamicFidelity=0, fAllowSubsampling=1,
        // colorLossLevel=7 in the default advertised capability set.
        CHECK_EQ(codecs.codecs[0].properties.size(), static_cast<size_t>(3));
        CHECK_EQ(codecs.codecs[0].properties[0], static_cast<uint8_t>(0x00));
        CHECK_EQ(codecs.codecs[0].properties[1], static_cast<uint8_t>(0x01));
        CHECK_EQ(codecs.codecs[0].properties[2], static_cast<uint8_t>(0x07));
        found = true;
    }
    CHECK(found);
}

// [MS-RDPBCGR] 2.2.9.2: the client parses the SURFCMDS fast-path update, so it
// must claim Set Surface Bits + Frame Marker. Without the capability set the
// server never sends them.
RTSC_TEST(default_client_set_advertises_surface_commands) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 32, false);
    bool found = false;
    for (const auto& set : sets) {
        if (set.type != CapabilityType::kSurfaceCommands) continue;
        SurfaceCommandsCapabilitySet sc;
        CHECK(SurfaceCommandsCapabilitySet::parse(set, sc) == Status::Ok);
        CHECK((sc.cmd_flags & SurfaceCommandsCapabilitySet::kCmdFlagSetSurfaceBits) != 0);
        CHECK((sc.cmd_flags & SurfaceCommandsCapabilitySet::kCmdFlagFrameMarker) != 0);
        found = true;
    }
    CHECK(found);
}

// [MS-RDPRFX] 2.2.1.3 + 2.2.3.1: the client acknowledges every Surface Commands
// frame it presents, so it must advertise TS_FRAME_ACKNOWLEDGE_CAPABILITYSET.
// Sending acknowledgements without advertising them, or advertising with a zero
// hint, leaves the server nothing to pace frames with.
RTSC_TEST(default_client_set_advertises_frame_acknowledge) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 32, false);
    bool found = false;
    for (const auto& set : sets) {
        if (set.type != CapabilityType::kFrameAcknowledge) continue;
        CHECK_EQ(set.wire_size(), static_cast<size_t>(8));
        FrameAcknowledgeCapabilitySet ack;
        CHECK(FrameAcknowledgeCapabilitySet::parse(set, ack) == Status::Ok);
        // 0 is legal but useless: it only says "the client acknowledges frames".
        CHECK(ack.max_unacknowledged_frame_count != 0);
        found = true;
    }
    CHECK(found);
    // And it must be advertised alongside the Surface Commands set that makes
    // frame markers exist in the first place.
    bool surface = false;
    for (const auto& set : sets) {
        if (set.type == CapabilityType::kSurfaceCommands) surface = true;
    }
    CHECK(surface);
}

// The encoded set is a fixed 12 bytes (4 header + cmdFlags + reserved).
RTSC_TEST(surface_commands_encode_is_12_bytes) {
    SurfaceCommandsCapabilitySet sc;
    const CapabilitySet set = sc.encode();
    CHECK_EQ(set.data.size(), static_cast<size_t>(8));
    ByteReader r(set.data.data(), set.data.size());
    uint32_t flags = 0;
    CHECK(r.u32le(flags));
    CHECK((flags & SurfaceCommandsCapabilitySet::kCmdFlagSetSurfaceBits) != 0);
    CHECK(r.skip(4));  // reserved
    CHECK(r.empty());
}

// [MS-RDPBCGR] 2.2.7.2.10 TS_SURFCMDS_CAPABILITYSET: cmdFlags uses its own bit
// assignments, NOT the Surface Command type ids of 2.2.9.2. They are easy to
// confuse because both describe the same three commands:
//   SETSURFACEBITS 0x00000002 | FRAMEMARKER 0x00000010 | STREAMSURFACEBITS 0x40
// while the command ids are 0x0001 / 0x0004 / 0x0006. Advertising the ids
// instead of the flags produces a set a Windows server does not understand, and
// the server then never sends a Frame Marker -- so the client has no picture
// boundary and presents half-updated frames (the drag tear). The values below
// are the specification's, hard-coded on purpose: a test that only checks the
// named constants against themselves passes with the wrong wire values.
RTSC_TEST(surface_commands_flags_use_the_specification_bits) {
    SurfaceCommandsCapabilitySet sc;
    const CapabilitySet set = sc.encode();
    ByteReader r(set.data.data(), set.data.size());
    uint32_t flags = 0;
    CHECK(r.u32le(flags));
    CHECK_EQ(flags & 0x00000002u, 0x00000002u);  // SURFCMDS_SETSURFACEBITS
    CHECK_EQ(flags & 0x00000010u, 0x00000010u);  // SURFCMDS_FRAMEMARKER
    // The command ids must NOT appear as flags: 0x0001 (SET_SURFACE_BITS id) is
    // a reserved bit in the capability set, and 0x0004 (FRAME_MARKER id) is not
    // FRAMEMARKER either.
    CHECK_EQ(flags & 0x00000001u, 0u);
    CHECK_EQ(flags & 0x00000004u, 0u);
    // Stream Surface Bits is implemented (surface.cpp parses 0x0006) but its
    // payload is not rendered, so it stays unclaimed.
    CHECK_EQ(flags & 0x00000040u, 0u);
    // No other bit: a set with stray bits is not the set this client means.
    CHECK_EQ(static_cast<unsigned long long>(flags), 0x12ull);
}

// The Sound capability set must be claimed exactly when audio redirection is on:
// the Windows server streams no rdpsnd PDUs to a client that omits it, and a
// client that claims it without the channel would advertise an unusable sink.
RTSC_TEST(sound_capability_set_follows_audio_redirect) {
    // Audio off: no Sound set.
    const auto no_audio =
        BuildDefaultClientCapabilities(1280, 1024, 24, false, false);
    bool found_off = false;
    for (const auto& set : no_audio) {
        if (set.type == CapabilityType::kSound) found_off = true;
    }
    CHECK(!found_off);

    // Audio on: Sound set with SOUND_BEEPS_FLAG, fixed 8-byte total length.
    const auto with_audio =
        BuildDefaultClientCapabilities(1280, 1024, 24, false, true);
    const CapabilitySet* sound = nullptr;
    for (const auto& set : with_audio) {
        if (set.type == CapabilityType::kSound) sound = &set;
    }
    CHECK(sound != nullptr);
    if (sound != nullptr) {
        CHECK_EQ(sound->wire_size(), static_cast<size_t>(8));
        SoundCapabilitySet s;
        CHECK(SoundCapabilitySet::parse(*sound, s) == Status::Ok);
        CHECK((s.sound_flags & SoundCapabilitySet::kSoundBeepsFlag) != 0);
    }

    // The rest of the list must not change between the two builds.
    CHECK_EQ(with_audio.size(), no_audio.size() + 1);
}

// [MS-RDPBCGR] 2.2.7.2.9: a client that implements the Large Pointer update
// must claim the Large Pointer capability set, or the server never sends a
// pointer larger than 32x32 (the color pointer cache only carries small ones).
RTSC_TEST(large_pointer_capability_set_claimed) {
    const auto sets = BuildDefaultClientCapabilities(1280, 1024, 24);
    const CapabilitySet* large = nullptr;
    for (const auto& set : sets) {
        if (set.type == CapabilityType::kLargePointer) large = &set;
    }
    CHECK(large != nullptr);
    if (large != nullptr) {
        CHECK_EQ(large->wire_size(), static_cast<size_t>(8));
        LargePointerCapabilitySet lp;
        CHECK(LargePointerCapabilitySet::parse(*large, lp) == Status::Ok);
        CHECK((lp.support_flags &
               LargePointerCapabilitySet::kFlagLargePointer) != 0);
    }
}

// A CONFIRM_ACTIVE PDU describes its own size three times: totalLength (u16),
// lengthSourceDescriptor (u16) and lengthCombinedCapabilities (u16). Narrowing
// any of them without a bound makes the receiver read a short PDU and treat
// the remainder as new input.
RTSC_TEST(confirm_active_encode_rejects_an_oversized_capability_set) {
    std::vector<CapabilitySet> sets;
    CapabilitySet big;
    big.type = CapabilityType::kBitmap;
    big.data.assign(0x10000, 0xAB);  // wire_size = 65540 > 0xFFFF
    sets.push_back(big);
    CHECK(ConfirmActivePdu::encode(1007, 1, 0x03EA, "MSTSC", sets).empty());
}

RTSC_TEST(confirm_active_encode_rejects_an_oversized_descriptor) {
    std::vector<CapabilitySet> sets;
    CapabilitySet small;
    small.type = CapabilityType::kGeneral;
    small.data.assign(4, 0);
    sets.push_back(small);
    const std::string huge(0x10000, 'D');
    CHECK(ConfirmActivePdu::encode(1007, 1, 0x03EA, huge, sets).empty());
}

RTSC_TEST(confirm_active_encode_accepts_the_largest_fitting_payload) {
    std::vector<CapabilitySet> sets;
    CapabilitySet small;
    small.type = CapabilityType::kGeneral;
    small.data.assign(4, 0);
    sets.push_back(small);
    // 6+4+2+2+2+4+8(small set)+2+2 = 32; keep the descriptor at 4 to stay tiny.
    const auto bytes = ConfirmActivePdu::encode(1, 2, 3, "ABCD", sets);
    CHECK(!bytes.empty());
    CHECK_EQ(bytes[0] | (bytes[1] << 8), static_cast<uint16_t>(bytes.size()));
}

int main() { return rtsc::test::run_all("rtsc_capabilities_tests"); }

// the number of codecs in TS_BITMAP_CODECS is a u8 ([MS-RDPBCGR]
// 2.2.7.2.10.1.1), and ParseBitmapCodecs reads exactly that many entries
// (capabilities.cpp:728-730). WriteBitmapCodecs narrows codecs.codecs.size()
// to uint8 without a bound, so a set of 256 codecs is written with count 0:
// the peer parses an empty list and every codec silently disappears.
RTSC_TEST(capabilities_bitmap_codecs_rejects_a_count_that_does_not_fit_u8) {
    BitmapCodecs codecs;
    for (int i = 0; i < 256; ++i) {
        BitmapCodec c;
        c.guid = kCodecGuidNscodec;
        c.codec_id = static_cast<uint8_t>(i);
        codecs.codecs.push_back(c);
    }
    const std::vector<uint8_t> wire = WriteBitmapCodecs(codecs);
    uint8_t count = 0xFF;
    if (!wire.empty()) count = wire[0];
    if (!wire.empty() && count != 256) {
        std::printf("  encoded %zu codecs with a count byte of %u\n",
                    codecs.codecs.size(), static_cast<unsigned>(count));
    }
    CHECK(wire.empty());
}

// 255 codecs still fit the u8 count and must round-trip.
RTSC_TEST(capabilities_bitmap_codecs_accepts_the_u8_limit) {
    BitmapCodecs codecs;
    for (int i = 0; i < 255; ++i) {
        BitmapCodec c;
        c.guid = kCodecGuidNscodec;
        c.codec_id = static_cast<uint8_t>(i);
        codecs.codecs.push_back(c);
    }
    const std::vector<uint8_t> wire = WriteBitmapCodecs(codecs);
    CHECK(!wire.empty());
    BitmapCodecs parsed;
    CHECK(ParseBitmapCodecs(wire.data(), wire.size(), parsed) == Status::Ok);
    CHECK_EQ(parsed.codecs.size(), codecs.codecs.size());
}
