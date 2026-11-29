// Fast-path input events ([MS-RDPBCGR] 2.2.8.1.2).
//
// The mouse event is checked against the official 4.7 dump
// (20 00 08 ab 02 6f 01).

#include "rtsc/proto/input.h"

#include <cstdint>
#include <string>
#include <vector>

#include "rtsc/proto/share.h"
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

}  // namespace

RTSC_TEST(keyboard_event_is_two_bytes) {
    const auto down = EncodeKeyboardEvent(0x1E, false, false);  // 'A' down
    CHECK_EQ(down.size(), static_cast<size_t>(2));
    CHECK_EQ(down[0], static_cast<uint8_t>(0x00));  // eventCode 0, flags 0
    CHECK_EQ(down[1], static_cast<uint8_t>(0x1E));

    const auto up = EncodeKeyboardEvent(0x1E, true, false);
    CHECK_EQ(up[0], static_cast<uint8_t>(0x01));  // FASTPATH_INPUT_KBDFLAGS_RELEASE

    const auto ext = EncodeKeyboardEvent(0x48, false, true);  // extended up-arrow
    CHECK_EQ(ext[0], static_cast<uint8_t>(0x02));  // EXTENDED
}

RTSC_TEST(unicode_event_is_three_bytes) {
    const auto e = EncodeUnicodeEvent(0x0041, false);
    CHECK_EQ(e.size(), static_cast<size_t>(3));
    CHECK_EQ(e[0], static_cast<uint8_t>(0x80));  // eventCode 4 << 5
    CHECK_EQ(e[1], static_cast<uint8_t>(0x41));
    CHECK_EQ(e[2], static_cast<uint8_t>(0x00));
}

RTSC_TEST(mouse_event_matches_official_dump) {
    const auto e = EncodeMouseEvent(kPtrMove, 683, 367);
    CHECK_EQ(e.size(), static_cast<size_t>(7));
    CHECK(Hex(e) == "200008ab026f01");
}

RTSC_TEST(extended_mouse_event_uses_code_two) {
    const auto e = EncodeMouseEvent(kPtrDown | kPtrButton1, 10, 20, true);
    CHECK_EQ(e.size(), static_cast<size_t>(7));
    CHECK_EQ(static_cast<uint8_t>(e[0] >> 5), static_cast<uint8_t>(2));  // MOUSEX
}

RTSC_TEST(relative_mouse_event_keeps_sign) {
    const auto e = EncodeRelativeMouseEvent(kPtrMove, -3, 5);
    CHECK_EQ(e.size(), static_cast<size_t>(7));
    CHECK_EQ(static_cast<uint8_t>(e[0] >> 5), static_cast<uint8_t>(5));  // RELPOINTER
    CHECK_EQ(e[3], static_cast<uint8_t>(0xFD));  // -3 as u16
    CHECK_EQ(e[4], static_cast<uint8_t>(0xFF));
    CHECK_EQ(e[5], static_cast<uint8_t>(0x05));  // +5
    CHECK_EQ(e[6], static_cast<uint8_t>(0x00));
}

RTSC_TEST(sync_event_is_one_byte) {
    const auto e = EncodeSyncEvent(kSyncNumLock | kSyncCapsLock);
    CHECK_EQ(e.size(), static_cast<size_t>(1));
    CHECK_EQ(static_cast<uint8_t>(e[0] >> 5), static_cast<uint8_t>(3));  // SYNC
    CHECK_EQ(static_cast<uint8_t>(e[0] & 0x1F), static_cast<uint8_t>(0x06));
}

RTSC_TEST(qoe_timestamp_event_is_five_bytes) {
    const auto e = EncodeQoeTimestampEvent(0x11223344);
    CHECK_EQ(e.size(), static_cast<size_t>(5));
    CHECK_EQ(static_cast<uint8_t>(e[0] >> 5), static_cast<uint8_t>(6));  // QOE
    CHECK_EQ(e[1], static_cast<uint8_t>(0x44));
    CHECK_EQ(e[4], static_cast<uint8_t>(0x11));
}

RTSC_TEST(ctrl_alt_del_pdu_matches_the_expected_sequence) {
    // The six scancode events, framed as one Fast-Path input PDU:
    // header 18 (6 events), length 0e, then Ctrl/Alt/Del down, Del/Alt/Ctrl up.
    const auto events = EncodeCtrlAltDel();
    CHECK_EQ(events.size(), static_cast<size_t>(6));
    const auto pdu = EncodeFastPathInputPdu(events);
    CHECK(Hex(pdu) == "180e001d0038025303530138011d");
}

RTSC_TEST(pause_key_uses_the_extended1_ctrl_numlock_sequence) {
    // Pause = CTRL(EXTENDED1) down, NUMLOCK down, CTRL(EXTENDED1) up,
    // NUMLOCK up. A single 00 45 / 01 45 pair is the defect this locks out.
    const auto events = EncodePauseKey();
    CHECK_EQ(events.size(), static_cast<size_t>(4));
    if (events.size() == 4) {
        CHECK(Hex(events[0]) == "041d");
        CHECK(Hex(events[1]) == "0045");
        CHECK(Hex(events[2]) == "051d");
        CHECK(Hex(events[3]) == "0145");
    }
}

RTSC_TEST(pause_key_pdu_matches_the_expected_sequence) {
    // The whole Pause two-key sequence framed as one Fast-Path input PDU:
    // header 10 (4 events), length 0a, then 04 1d / 00 45 / 05 1d / 01 45.
    const auto pdu = EncodeFastPathInputPdu(EncodePauseKey());
    CHECK(Hex(pdu) == "100a041d0045051d0145");
}

RTSC_TEST(fastpath_input_pdu_frames_one_event) {
    const auto pdu = EncodeFastPathInputPdu({EncodeMouseEvent(kPtrMove, 683, 367)});
    // header(1) + length(1) + event(7) = 9.
    CHECK_EQ(pdu.size(), static_cast<size_t>(9));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x04));  // action 0, numEvents 1, flags 0
    CHECK_EQ(pdu[1], static_cast<uint8_t>(0x09));  // total length
    CHECK(Hex(std::vector<uint8_t>(pdu.begin() + 2, pdu.end())) ==
          "200008ab026f01");
}

RTSC_TEST(fastpath_input_pdu_uses_extended_count_above_15) {
    std::vector<std::vector<uint8_t>> events;
    for (int i = 0; i < 16; ++i) events.push_back(EncodeSyncEvent(0));
    const auto pdu = EncodeFastPathInputPdu(events);
    // header(1) + length(1) + numEvents(1) + 16 events(1) = 19.
    CHECK_EQ(pdu.size(), static_cast<size_t>(19));
    CHECK_EQ(static_cast<uint8_t>((pdu[0] >> 2) & 0x0F), static_cast<uint8_t>(0));
    CHECK_EQ(pdu[2], static_cast<uint8_t>(16));  // extended numEvents
}

RTSC_TEST(fastpath_input_pdu_rejects_empty_and_oversize) {
    CHECK(EncodeFastPathInputPdu({}).empty());
    std::vector<std::vector<uint8_t>> too_many(256, EncodeSyncEvent(0));
    CHECK(EncodeFastPathInputPdu(too_many).empty());
}

RTSC_TEST(slow_path_keyboard_event_is_12_bytes) {
    // [MS-RDPBCGR] 2.2.8.1.1.3.1.1.1: eventTime(4) + messageType(0x0004)(2) +
    // keyboardFlags(2) + keyCode(2) + pad2Octets(2) = 12 bytes.
    const auto down = EncodeSlowPathKeyboardEvent(0x1E, false, false, false);
    CHECK_EQ(down.size(), static_cast<size_t>(12));
    CHECK(Hex(down) == "00000000040000001e000000");

    const auto up = EncodeSlowPathKeyboardEvent(0x53, true, true, false);
    CHECK_EQ(up.size(), static_cast<size_t>(12));
    // KBDFLAGS_RELEASE 0x8000 | EXTENDED 0x0100 = 0x8100, keyCode 0x53.
    CHECK(Hex(std::vector<uint8_t>(down.begin() + 6, down.end())) ==
          "00001e000000");
    CHECK(Hex(std::vector<uint8_t>(up.begin() + 6, up.end())) ==
          "008153000000");
}

RTSC_TEST(slow_path_unicode_and_sync_events_are_12_bytes) {
    // TS_UNICODE_KEYBOARD_EVENT: messageType 0x0005 + flags(2) + code(2) + pad.
    const auto u = EncodeSlowPathUnicodeEvent(0x4E2D, false);
    CHECK_EQ(u.size(), static_cast<size_t>(12));
    CHECK(Hex(std::vector<uint8_t>(u.begin() + 4, u.end())) ==
          "050000002d4e0000");

    // TS_SYNC_EVENT: messageType 0x0000 + pad(2) + toggleFlags(4).
    const auto s = EncodeSlowPathSyncEvent(0x05);  // NumLock | CapsLock
    CHECK_EQ(s.size(), static_cast<size_t>(12));
    CHECK(Hex(std::vector<uint8_t>(s.begin() + 4, s.end())) ==
          "0000000005000000");
}

RTSC_TEST(slow_path_pointer_event_is_12_bytes) {
    // TS_POINTER_EVENT (0x8001): pointerFlags(2) + xPos(2) + yPos(2).
    const auto p = EncodeSlowPathPointerEvent(kPtrMove, 0x1234, 0x5678,
                                              false);
    CHECK_EQ(p.size(), static_cast<size_t>(12));
    CHECK(Hex(std::vector<uint8_t>(p.begin() + 4, p.end())) ==
          "0180000834127856");

    // TS_POINTERX_EVENT uses messageType 0x8002.
    const auto px =
        EncodeSlowPathPointerEvent(kPtrXButton1, 0, 0, true);
    CHECK_EQ(px.size(), static_cast<size_t>(12));
    CHECK(static_cast<uint16_t>(px[4] | (px[5] << 8)) == 0x8002);
}

// The SAS and Pause sequences must also be representable in slow-path framing:
// a server without INPUT_FLAG_FASTPATH_INPUT2 would not decode the fast-path
// PDU, so these multi-event sequences need their own TS_INPUT_PDU_DATA form.
RTSC_TEST(slow_path_sas_and_pause_sequences_are_spec_conformant) {
    const auto sas = EncodeSlowPathCtrlAltDel();
    CHECK_EQ(sas.size(), static_cast<size_t>(6));
    for (const auto& e : sas) CHECK_EQ(e.size(), static_cast<size_t>(12));

    // Ctrl down: flags 0x0000, keyCode 0x1D.
    CHECK(Hex(std::vector<uint8_t>(sas[0].begin() + 4, sas[0].end())) ==
          "040000001d000000");
    // Delete down: KBDFLAGS_EXTENDED (0x0100), keyCode 0x53.
    CHECK(Hex(std::vector<uint8_t>(sas[2].begin() + 4, sas[2].end())) ==
          "0400000153000000");
    // Delete up: RELEASE | EXTENDED (0x8100).
    CHECK(Hex(std::vector<uint8_t>(sas[3].begin() + 4, sas[3].end())) ==
          "0400008153000000");

    const auto pause = EncodeSlowPathPauseKey();
    CHECK_EQ(pause.size(), static_cast<size_t>(4));
    // CTRL down: KBDFLAGS_EXTENDED1 (0x0200), keyCode 0x1D.
    CHECK(Hex(std::vector<uint8_t>(pause[0].begin() + 4, pause[0].end())) ==
          "040000021d000000");
    // NUMLOCK down: no flags, keyCode 0x45.
    CHECK(Hex(std::vector<uint8_t>(pause[1].begin() + 4, pause[1].end())) ==
          "0400000045000000");
    // CTRL up: RELEASE | EXTENDED1 (0x8200).
    CHECK(Hex(std::vector<uint8_t>(pause[2].begin() + 4, pause[2].end())) ==
          "040000821d000000");
}

RTSC_TEST(slow_path_pdu_framing_matches_the_expected_layout) {
    // numEvents(2) + pad2Octets(2) followed by the events.
    const auto pdu = EncodeSlowPathInputPdu(EncodeSlowPathCtrlAltDel());
    CHECK_EQ(pdu.size(), static_cast<size_t>(4 + 6 * 12));
    CHECK(static_cast<uint16_t>(pdu[0] | (pdu[1] << 8)) == 6);
    CHECK(static_cast<uint16_t>(pdu[2] | (pdu[3] << 8)) == 0);

    CHECK(EncodeSlowPathInputPdu({}).empty());
    std::vector<std::vector<uint8_t>> too_many(
        0x10000, EncodeSlowPathSyncEvent(0));
    CHECK(EncodeSlowPathInputPdu(too_many).empty());
}

int main() { return ::rtsc::test::run_all("rtsc_input_tests"); }
