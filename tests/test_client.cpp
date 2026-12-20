// End-to-end client: construction and input encoding.
//
// The connection sequence itself is covered by the driver's full-flow test and
// the graphics compositing by the graphics test; this checks the glue: the
// client builds, owns a surface of the requested size, and turns window events
// into the right Fast-Path input PDUs.

#include "rtsc/client/client.h"

#include <chrono>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "rtsc/net/transport.h"
#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpei_client.h"
#include "rtsc/proto/finalization.h"
#include "rtsc/proto/input.h"
#include "rtsc/proto/multimon.h"
#include "rtsc/proto/rdp_neg.h"
#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/mcs.h"
#include "rtsc/proto/share.h"
#include "test_framework.h"
#include "test_main.h"

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

using namespace rtsc::client;
using namespace rtsc::security;
using namespace rtsc::ui;

namespace {

ConnectionDriver MakeDriver() {
    rtsc::proto::ConnectMachine::Config mcfg;
    mcfg.cookie = "Cookie: mstshash=tester";
    mcfg.requested_protocols = rtsc::proto::kProtocolSsl |
                               rtsc::proto::kProtocolHybrid |
                               rtsc::proto::kProtocolHybridEx;
    mcfg.client_name = "RTSC";
    mcfg.channel_names = {"rdpdr", "cliprdr", "rdpsnd"};
    mcfg.encryption_methods = 0;

    rtsc::proto::ConnectMachine::Credentials creds;
    creds.domain = "Domain";
    creds.user_name = "User";
    creds.password = "Password";

    rtsc::security::Config scfg;
    scfg.tls_config.peer_host = "127.0.0.1";
    scfg.tls_config.cert_policy = rtsc::tls::CertPolicy::kInsecure;
    scfg.credentials.domain = "Domain";
    scfg.credentials.user = "User";
    scfg.credentials.password = "Password";

    return ConnectionDriver(mcfg, creds, scfg);
}

// A transport whose Read() result is scripted, so Pump's handling of the three
// outcomes (data / bounded-wait timeout / disconnect) can be tested without a
// socket. `timeout_budget` makes the first N reads report kReadTimeout before
// falling back to `next`, which models a peer that is briefly silent and then
// closes. Every Write is also recorded (last_write) so the exact PDUs a Client
// method puts on the wire can be asserted.
class ScriptedTransport final : public rtsc::net::Transport {
 public:
    int next = 0;
    int reads = 0;
    int writes = 0;
    int timeout_budget = -1;  // -1 = never time out
    std::vector<uint8_t> last_write;

    int Read(uint8_t*, size_t) override {
        ++reads;
        if (timeout_budget > 0) {
            --timeout_budget;
            return rtsc::net::kReadTimeout;
        }
        return next;
    }
    bool Write(const uint8_t* data, size_t size) override {
        ++writes;
        last_write.assign(data, data + size);
        return true;
    }
    void Close() override {}
};

std::string Hex(const std::vector<uint8_t>& b) {
    static const char* k = "0123456789abcdef";
    std::string s;
    for (uint8_t c : b) {
        s.push_back(k[c >> 4]);
        s.push_back(k[c & 0xF]);
    }
    return s;
}

// The MOUSE events of a Fast-Path input PDU whose numEvents fits the 4-bit
// header field (the wheel paths produce at most 8). Each TS_FP_POINTER_EVENT is
// eventHeader(1) + pointerFlags(2) + xPos(2) + yPos(2) = 7 bytes, so event i's
// pointerFlags start at 2 + 7*i. A two-byte FastPathLength never occurs here.
struct DecodedWheelPdu {
    size_t events = 0;
    bool one_byte_length = false;
    std::vector<uint16_t> pointer_flags;
};

DecodedWheelPdu DecodeWheelPdu(const std::vector<uint8_t>& pdu) {
    DecodedWheelPdu out;
    if (pdu.size() < 2) return out;
    out.events = (pdu[0] >> 2) & 0x0F;
    out.one_byte_length = (pdu[1] & 0x80) == 0;
    for (size_t i = 0; i < out.events; ++i) {
        const size_t off = 2 + 7 * i;
        if (off + 3 > pdu.size()) break;
        out.pointer_flags.push_back(
            static_cast<uint16_t>(pdu[off + 1] | (pdu[off + 2] << 8)));
    }
    return out;
}

// Sign-extends the 9-bit WheelRotationMask field: 0x0100 is its sign bit
// ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.1), so 0x0300 is -256, not +256.
int WheelRotation(uint16_t pointer_flags) {
    const int raw = pointer_flags & 0x01FF;
    return (raw & 0x0100) != 0 ? raw - 0x0200 : raw;
}

}  // namespace

namespace {

// A slow-path Orders Update PDU drawing a 2x2 white DstBlt at (1,1).
std::vector<uint8_t> SlowPathOrdersPdu() {
    rtsc::proto::ByteWriter body;
    body.u16le(0x0000);  // pad2OctetsA
    body.u16le(0x0001);  // numberOrders
    body.u16le(0x0000);  // pad2OctetsB
    const std::vector<uint8_t> dstblt = {0x09, 0x00, 0x1F, 0x01, 0x00, 0x01, 0x00,
                                         0x02, 0x00, 0x02, 0x00, 0xFF};
    body.bytes(dstblt.data(), dstblt.size());
    const auto order_data = body.take();

    rtsc::proto::ByteWriter w;
    w.u16le(static_cast<uint16_t>(rtsc::proto::ShareDataHeader::kSize + 2 + order_data.size()));
    w.u16le(0x0017);      // pduType: type=7 (datapdu), version=1
    w.u16le(0x03EA);      // pduSource
    w.u32le(0x000103EA);  // shareID
    w.u8(0);
    w.u8(0x01);
    w.u16le(0);
    w.u8(0x02);  // pduType2 = PDUTYPE2_UPDATE
    w.u8(0);
    w.u16le(0);
    w.u16le(0x0000);  // UPDATETYPE_ORDERS
    w.bytes(order_data.data(), order_data.size());
    return w.take();
}

}  // namespace

// The post-session path is direction-bearing: only a server-sent Send Data
// Indication may drive the graphics pipeline; the client->server Request
// choice must be ignored.
RTSC_TEST(client_accepts_only_server_direction_slow_path) {
    Client c(MakeDriver(), 8, 8);
    const auto share = SlowPathOrdersPdu();

    const auto indication = rtsc::proto::McsSendData::build_indication(0x03EA, 0x03EF, share);
    c.ApplyInboundPduForTest(indication);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(c.surface().GetPixel(1, 1, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));

    c.surface().Fill(0x00, 0x00, 0x00, 0xFF);
    const auto request = rtsc::proto::McsSendData::build_request(0x03EA, 0x03EF, share);
    c.ApplyInboundPduForTest(request);
    CHECK(c.surface().GetPixel(1, 1, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));  // request direction ignored
}

// A fragmented fast-path update (FIRST/NEXT/LAST) must be reassembled by the
// client before the graphics pipeline sees it ([MS-RDPBCGR] 2.2.9.1.2.1 /
// 2.2.7.2.6). Splitting one bitmap update into fragments must produce the same
// pixel as sending it in a single PDU.
RTSC_TEST(client_reassembles_fragmented_fastpath_update) {
    Client c(MakeDriver(), 8, 8);
    // A 1x1 bitmap update at (2,3): TS_UPDATE_BITMAP_DATA =
    // updateType(2) + numberRectangles(2) + TS_BITMAP_DATA(18) + data(4).
    rtsc::proto::ByteWriter d;
    d.u16le(0x0001);  // UPDATETYPE_BITMAP
    d.u16le(1);       // numberRectangles
    d.u16le(2);       // destLeft
    d.u16le(3);       // destTop
    d.u16le(2);       // destRight
    d.u16le(3);       // destBottom
    d.u16le(1);       // width
    d.u16le(1);       // height
    d.u16le(32);      // bpp
    d.u16le(0);       // flags: uncompressed
    d.u16le(4);       // bitmapLength
    d.u8(0x11); d.u8(0x22); d.u8(0x33); d.u8(0xFF);
    const auto payload = d.take();

    // Split the payload into two halves carried by a FIRST and a LAST fragment.
    const size_t half = payload.size() / 2;
    const std::vector<uint8_t> part1(payload.begin(), payload.begin() + half);
    const std::vector<uint8_t> part2(payload.begin() + half, payload.end());

    auto make_pdu = [](uint8_t frag, const std::vector<uint8_t>& body) {
        rtsc::proto::ByteWriter w;
        w.u8(0x00);  // fpOutputHeader
        const size_t total = 1 + 1 + 1 + 2 + body.size();
        w.u8(static_cast<uint8_t>(total));
        w.u8(static_cast<uint8_t>(0x01 | frag));  // code 1, frag
        w.u16le(static_cast<uint16_t>(body.size()));
        w.bytes(body.data(), body.size());
        return w.take();
    };

    c.ApplyInboundPduForTest(make_pdu(0x20, part1));  // FIRST
    c.ApplyInboundPduForTest(make_pdu(0x10, part2));  // LAST

    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(c.surface().GetPixel(2, 3, r, g, b, a));
    // BGRA 11 22 33 FF -> RGBA 33 22 11 FF.
    CHECK_EQ(r, static_cast<uint8_t>(0x33));
    CHECK_EQ(g, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x11));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
}

RTSC_TEST(client_constructs_with_a_surface) {
    Client c(MakeDriver(), 800, 600);
    CHECK_EQ(c.surface().width(), static_cast<uint16_t>(800));
    CHECK_EQ(c.surface().height(), static_cast<uint16_t>(600));
    CHECK(!c.active());
}

RTSC_TEST(client_encodes_keyboard_input) {
    // EncodeInput keeps its documented FAST-PATH contract; the capability gate
    // that selects slow-path lives in SendInput.
    Client c(MakeDriver(), 16, 16);
    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x1E;
    const auto pdu = c.EncodeInput(k);
    CHECK_EQ(pdu.size(), static_cast<size_t>(4));  // header + length + 2-byte event
    CHECK_EQ(static_cast<uint8_t>(pdu[0] & 0x03), static_cast<uint8_t>(0));  // fast-path
    CHECK_EQ(static_cast<uint8_t>((pdu[0] >> 2) & 0x0F),
             static_cast<uint8_t>(1));  // one event
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x00));  // eventHeader: scancode, no flags
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x1E));  // keyCode
}

// The slow-path encoders are reachable through EncodeSlowPathInput and produce
// a complete TS_INPUT_PDU_DATA ([MS-RDPBCGR] 2.2.8.1.1): numEvents(2) +
// pad2Octets(2) + N x TS_INPUT_EVENT (batch453: the wheel path needs several
// events, so the function returns the whole PDU, not one bare event).
RTSC_TEST(client_slow_path_encoders_are_spec_conformant) {
    Client c(MakeDriver(), 16, 16);

    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x53;
    k.key_release = true;
    k.key_extended = true;
    const auto kb = c.EncodeSlowPathInput(k);
    CHECK_EQ(kb.size(), static_cast<size_t>(16));
    CHECK(static_cast<uint16_t>(kb[0] | (kb[1] << 8)) == 1);   // numEvents
    CHECK(static_cast<uint16_t>(kb[2] | (kb[3] << 8)) == 0);   // pad2Octets
    CHECK(static_cast<uint16_t>(kb[8] | (kb[9] << 8)) == 0x0004);  // kScancode
    CHECK(static_cast<uint16_t>(kb[10] | (kb[11] << 8)) ==
          static_cast<uint16_t>(0x8000 | 0x0100));  // RELEASE|EXTENDED

    InputEvent m;
    m.kind = InputEvent::Kind::kMouseMove;
    m.x = 683;
    m.y = 367;
    const auto mo = c.EncodeSlowPathInput(m);
    CHECK_EQ(mo.size(), static_cast<size_t>(16));
    CHECK(static_cast<uint16_t>(mo[0] | (mo[1] << 8)) == 1);
    CHECK(static_cast<uint16_t>(mo[8] | (mo[9] << 8)) == 0x8001);  // kMouse
    CHECK(static_cast<uint16_t>(mo[10] | (mo[11] << 8)) == 0x0800);
}

// A relative mouse event exists only in the pointer-X family: fast-path code
// kMouseRel (0x5) and slow-path messageType 0x8004. Both carry the same 6-byte
// body (pointerFlags + signed delta-x + signed delta-y). Wiring the encoder
// without the input path would leave it unreachable, so both sides are pinned.
RTSC_TEST(client_relative_mouse_encodes_both_paths) {
    Client c(MakeDriver(), 16, 16);
    // The encoder is gated on INPUT_FLAG_MOUSE_RELATIVE; the gate test below
    // pins the negative case, so here the flag is seeded directly and the
    // encoder output is what is under test.
    c.SetServerInputFlagsForTest(
        rtsc::proto::InputCapabilitySet::kInputFlagMouseRelative);

    InputEvent rel;
    rel.kind = InputEvent::Kind::kRelative;
    rel.dx = -3;  // signed delta
    rel.dy = 7;

    const auto fp = c.EncodeInput(rel);
    CHECK(!fp.empty());
    if (!fp.empty()) {
        // PDU header: action=FASTPATH(0), numEvents=1 -> 0x04; then length.
        CHECK_EQ(fp[0], static_cast<uint8_t>(0x04));
        // Event body (7 bytes, no pad): eventHeader(1) + pointerFlags(2)
        // + dx(2) + dy(2). The event code lives in the high 3 bits.
        CHECK_EQ(fp[2], static_cast<uint8_t>(0xA0));  // (kMouseRel << 5) | 0
        const uint16_t flags =
            static_cast<uint16_t>(fp[3] | (fp[4] << 8));
        CHECK_EQ(flags, static_cast<uint16_t>(0x0800));  // kPtrMove
        CHECK_EQ(fp[5], static_cast<uint8_t>(0xFD));  // dx = -3 two's complement
        CHECK_EQ(fp[6], static_cast<uint8_t>(0xFF));
        CHECK_EQ(fp[7], static_cast<uint8_t>(0x07));  // dy = 7
        CHECK_EQ(fp[8], static_cast<uint8_t>(0x00));
    }

    const auto sp = c.EncodeSlowPathInput(rel);
    CHECK_EQ(sp.size(), static_cast<size_t>(16));
    CHECK(static_cast<uint16_t>(sp[8] | (sp[9] << 8)) == 0x8004);  // kMouseRel
    const uint16_t sp_flags =
        static_cast<uint16_t>(sp[10] | (sp[11] << 8));
    CHECK_EQ(sp_flags, static_cast<uint16_t>(0x0800));  // kPtrMove
    CHECK_EQ(sp[12], static_cast<uint8_t>(0xFD));  // dx = -3
    CHECK_EQ(sp[13], static_cast<uint8_t>(0xFF));
    CHECK_EQ(sp[14], static_cast<uint8_t>(0x07));  // dy = 7
    CHECK_EQ(sp[15], static_cast<uint8_t>(0x00));
}

RTSC_TEST(client_encodes_mouse_move) {
    Client c(MakeDriver(), 16, 16);
    InputEvent m;
    m.kind = InputEvent::Kind::kMouseMove;
    m.x = 683;
    m.y = 367;
    const auto pdu = c.EncodeInput(m);
    // header + length + 7-byte mouse event.
    CHECK_EQ(pdu.size(), static_cast<size_t>(9));
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x20));  // eventCode 1 (MOUSE)
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x00));  // PTRFLAGS_MOVE low byte
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x08));  // PTRFLAGS_MOVE high byte
}

// [MS-RDPBCGR] 2.2.7.1.6: INPUT_FLAG_UNICODE advertises the server's support
// for Unicode Keyboard Event notifications; a server that did not set it decodes
// only scancodes, so the event would arrive as an unknown event code. Both the
// fast-path and slow-path encoders must drop it, and the drop must be visible.
RTSC_TEST(client_drops_unicode_without_input_flag) {
    Client c(MakeDriver(), 16, 16);
    // No SetServerInputFlagsForTest -> the override is absent, which models a
    // server whose Input Capability Set lacked the flag.
    InputEvent u;
    u.kind = InputEvent::Kind::kUnicode;
    u.unicode_code = 0x0041;

    CHECK(c.EncodeInput(u).empty());
    CHECK_EQ(c.dropped_unicode_event_count(), static_cast<size_t>(1));

    CHECK(c.EncodeSlowPathInput(u).empty());
    CHECK_EQ(c.dropped_unicode_event_count(), static_cast<size_t>(2));
}

RTSC_TEST(client_encodes_unicode_keyboard_input) {
    // TS_FP_UNICODE_KEYBOARD_EVENT ([MS-RDPBCGR] 2.2.8.1.2.2.2): eventHeader(1)
    // with eventCode 4 (UNICODE), then unicodeCode(2) little-endian. U+4E2D is
    // 0x4E2D -> wire bytes 2D 4E.
    Client c(MakeDriver(), 16, 16);
    // [MS-RDPBCGR] 2.2.7.1.6 ties this event to INPUT_FLAG_UNICODE; the negative
    // case is pinned by client_drops_unicode_without_input_flag below.
    c.SetServerInputFlagsForTest(
        rtsc::proto::InputCapabilitySet::kInputFlagUnicode);
    InputEvent u;
    u.kind = InputEvent::Kind::kUnicode;
    u.unicode_code = 0x4E2D;
    const auto pdu = c.EncodeInput(u);
    CHECK_EQ(pdu.size(), static_cast<size_t>(5));  // header + length + 3-byte event
    CHECK_EQ(static_cast<uint8_t>(pdu[0] & 0x03), static_cast<uint8_t>(0));
    CHECK_EQ(static_cast<uint8_t>((pdu[0] >> 2) & 0x0F),
             static_cast<uint8_t>(1));       // one event
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x80));  // eventHeader: code 4 << 5
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x2D));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x4E));
}

RTSC_TEST(client_encodes_unicode_release_flag) {
    Client c(MakeDriver(), 16, 16);
    c.SetServerInputFlagsForTest(
        rtsc::proto::InputCapabilitySet::kInputFlagUnicode);
    InputEvent u;
    u.kind = InputEvent::Kind::kUnicode;
    u.unicode_code = 0x0041;
    u.key_release = true;
    const auto pdu = c.EncodeInput(u);
    CHECK_EQ(pdu.size(), static_cast<size_t>(5));
    // eventHeader = (4 << 5) | FASTPATH_INPUT_KBDFLAGS_RELEASE(0x01) = 0x81.
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x81));
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x41));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x00));
}

RTSC_TEST(client_send_input_reports_encoded_flag) {
    Client c(MakeDriver(), 16, 16);
    // SendInput reports encoded=true only when the driver accepted the PDU;
    // a driver without post-attach channel ids refuses it (writes==0).
    c.driver().SetChannelIdsForTest(0x03EA, 1003);
    ScriptedTransport t;
    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x1E;
    std::string error;
    bool encoded = false;
    CHECK(c.SendInput(t, k, error, &encoded));
    CHECK(encoded);
    CHECK_EQ(t.writes, 1);
    CHECK(!t.last_write.empty());
}

RTSC_TEST(client_send_input_reports_dropped_horizontal_wheel) {
    // The test client never negotiated Input Capability Set support for
    // PTRFLAGS_HWHEEL, so EncodeInput drops a horizontal wheel. SendInput
    // returns true (nothing failed) but must report encoded=false: a caller
    // that counted this as an injection would claim a scroll that never went
    // on the wire.
    Client c(MakeDriver(), 16, 16);
    ScriptedTransport t;
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.horizontal = true;
    w.wheel_delta = 1;
    std::string error;
    bool encoded = true;
    CHECK(c.SendInput(t, w, error, &encoded));
    CHECK(!encoded);
    CHECK_EQ(t.writes, 0);
}

RTSC_TEST(client_send_input_without_flag_keeps_old_contract) {
    Client c(MakeDriver(), 16, 16);
    c.driver().SetChannelIdsForTest(0x03EA, 1003);
    ScriptedTransport t;
    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x1E;
    std::string error;
    CHECK(c.SendInput(t, k, error));
    CHECK_EQ(t.writes, 1);
}

// batch1048 defect2: SendApplicationPdu returns empty when the reconnection
// has not yet reattached the MCS user/I/O channel ids (user_channel==0 or
// io_channel_id_==0). In that window SendPdu returned true on the empty wire,
// so the GUI's CDP/window input paths did ++input_sends/++input_forwarded and
// reported "sent" while zero bytes reached the server. Mirroring the batch377
// SendChannelPdu triage, a dropped-before-wire input must be counted and must
// NOT be reported as encoded (the flag the GUI uses to gate its counters).
RTSC_TEST(client_send_input_wire_empty_is_counted_and_not_reported_encoded) {
    Client c(MakeDriver(), 16, 16);
    // Deliberately do NOT SetChannelIdsForTest: both channel ids stay 0, the
    // exact guard that makes ConnectionDriver::SendApplicationPdu return {}.
    ScriptedTransport t;
    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x1E;
    std::string error;
    bool encoded = true;
    CHECK(c.SendInput(t, k, error, &encoded));  // drop is not a transport failure
    // No bytes reached the transport.
    CHECK_EQ(t.writes, 0);
    // But it must be observable as a drop, and must not be presented to the
    // caller as a successful injection (encoded==true would inflate counters).
    CHECK(!encoded);
    CHECK(c.input_wire_empty_count() > 0);
}

RTSC_TEST(client_encodes_mouse_button) {
    Client c(MakeDriver(), 16, 16);
    InputEvent b;
    b.kind = InputEvent::Kind::kMouseButton;
    b.button = 1;  // left
    b.button_down = true;
    b.x = 1;
    b.y = 2;
    const auto pdu = c.EncodeInput(b);
    CHECK_EQ(pdu.size(), static_cast<size_t>(9));
    // PTRFLAGS_DOWN (0x8000) | PTRFLAGS_BUTTON1 (0x1000) = 0x9000.
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x90));
}

RTSC_TEST(client_encodes_mouse_wheel) {
    // The wire rotation unit is one notch = WHEEL_DELTA (120) units
    // ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.1). FreeRDP PR #6806 fixed exactly this:
    // "xfreerdp currently uses the positive wheel value in addition to the
    // negative flag, which results in a wrong wheel value on the server side
    // (136 instead of 120)." The UI layer reports notches, so one notch down is
    // -120, which fits entirely inside the 9-bit two's-complement
    // WheelRotationMask: 0x0200 | (0xFF88 & 0x01FF) = 0x0388.
    Client c(MakeDriver(), 16, 16);
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = -1;  // one notch down
    const auto pdu = c.EncodeInput(w);
    CHECK_EQ(pdu.size(), static_cast<size_t>(9));
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x88));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x03));
}

RTSC_TEST(client_encodes_one_notch_up_wheel) {
    Client c(MakeDriver(), 16, 16);
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = 1;  // one notch up
    const auto pdu = c.EncodeInput(w);
    CHECK_EQ(pdu.size(), static_cast<size_t>(9));
    // PTRFLAGS_WHEEL (0x0200) | 120 (0x78) = 0x0278.
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x78));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x02));
}

RTSC_TEST(client_encodes_multi_notch_wheel) {
    Client c(MakeDriver(), 16, 16);
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = 2;  // two notches up
    const auto pdu = c.EncodeInput(w);
    CHECK_EQ(pdu.size(), static_cast<size_t>(9));
    // PTRFLAGS_WHEEL (0x0200) | 240 (0xF0) = 0x02F0.
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0xF0));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x02));
}

// batch455: inbound PDU rejection must be observable. A session that receives no
// PDUs at all is a capability gap, but PDUs that arrive and are REJECTED mean a
// malformed or desynchronised stream -- previously indistinguishable from "no
// data". The three counters separate fast-path parse / reassembly / slow-path
// parse failures.
RTSC_TEST(client_rejected_pdus_are_counted) {
    Client c(MakeDriver(), 16, 16);

    // Fast-path action byte (low two bits 0) with a body that cannot parse:
    // the length field claims more bytes than the PDU carries.
    const std::vector<uint8_t> bad_fastpath = {0x00, 0x7F};
    c.ApplyInboundPduForTest(bad_fastpath);
    CHECK_EQ(c.fastpath_parse_fail_count(), static_cast<size_t>(1));
    CHECK_EQ(c.fastpath_pdu_count(), static_cast<size_t>(0));

    // A fragmented sequence that fails reassembly: a bare LAST without an open
    // FIRST.
    const std::vector<uint8_t> orphan_last = {0x00, 0x06, 0x11, 0x01, 0x00, 0xAA};
    c.ApplyInboundPduForTest(orphan_last);
    CHECK_EQ(c.fastpath_reassembly_fail_count(), static_cast<size_t>(1));
    CHECK_EQ(c.fastpath_update_count(), static_cast<size_t>(0));

    // Slow-path: a well-formed TPKT/X.224/MCS header whose share-data body is
    // truncated (totalLength disagrees with the supplied size).
    rtsc::proto::ByteWriter w;
    w.u8(0x03);          // TPKT version
    w.u8(0x00);          // reserved
    w.u16be(0);          // placeholder for totalLength, filled below
    // X.224 Data + MCS Send Data Indication + ShareDataHeader come next; the
    // exact layout only has to reach the point where the graphics parser sees a
    // body whose declared length mismatches. A minimal valid prefix suffices:
    const std::vector<uint8_t> prefix = {
        0x03, 0x00, 0x00, 0x2B,                    // TPKT header
        0x02, 0xF0, 0x80,                          // X.224 Data
        0x04, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00,  // MCS SendDataIndication
        0x00,                                      // channelId (partial)
    };
    const std::vector<uint8_t> bad_slowpath = prefix;
    c.ApplyInboundPduForTest(bad_slowpath);
    // The truncated TPKT header fails the MCS parse, which is the first of the
    // two slow-path rejection counters: the session must be able to tell
    // "transport framing broken" apart from "no data at all".
    CHECK_EQ(c.slowpath_parse_fail_count(), static_cast<size_t>(1));
    CHECK_EQ(c.slowpath_pdu_count(), static_cast<size_t>(0));

    // batch456: a well-formed share-control PDU whose type is NOT kData (Server
    // Redirection, 0x0A) must be counted as "nongraphics", not as malformed.
    {
        rtsc::proto::ByteWriter redir;
        redir.u8(0x03); redir.u8(0x00); redir.u16be(0);  // TPKT placeholder
        const size_t tpkt_len_at = 2;
        redir.u8(0x02); redir.u8(0xF0); redir.u8(0x80);  // X.224 Data
        // MCS SendDataIndication: choice 0x70>>2? kSendDataIndication
        const uint8_t choice =
            static_cast<uint8_t>(rtsc::proto::mcs::kSendDataIndication << 2);
        redir.u8(choice);                            // choice + zero alignment
        redir.u16be(0);                              // userId (raw, +1001)
        redir.u16be(311);                            // channelId
        redir.u8(0x70);                                // priority + segmentation
        const uint8_t user[] = {
            0x06, 0x00,   // totalLength = 6
            0x0A, 0x00,   // pduType: raw type 0xA (kServerRedirection), ver 0
            0x00, 0x00    // pduSource
        };
        redir.u8(static_cast<uint8_t>(sizeof(user)));  // user data length
        redir.bytes(user, sizeof(user));
        auto bytes = redir.take();
        bytes[tpkt_len_at] = static_cast<uint8_t>((bytes.size() >> 8) & 0xFF);
        bytes[tpkt_len_at + 1] = static_cast<uint8_t>(bytes.size() & 0xFF);
        c.ApplyInboundPduForTest(bytes);
    }
    CHECK_EQ(c.slowpath_nongraphics_count(), static_cast<size_t>(1));
    CHECK_EQ(c.slowpath_parse_fail_count(), static_cast<size_t>(1));  // unchanged

    // batch557: the real-machine sample was a kSetErrorInfo share DATA PDU
    // (pdu_type2=0x2F) -- its share-control type IS kData, so the batch456
    // ctrl.type-only check missed it. A well-formed ShareDataHeader with any
    // pdu_type2 other than kUpdate must now be counted as nongraphics.
    {
        rtsc::proto::ByteWriter err;
        err.u8(0x03); err.u8(0x00); err.u16be(0);  // TPKT placeholder
        const size_t tpkt_len_at = 2;
        err.u8(0x02); err.u8(0xF0); err.u8(0x80);  // X.224 Data
        const uint8_t choice =
            static_cast<uint8_t>(rtsc::proto::mcs::kSendDataIndication << 2);
        err.u8(choice);                              // choice + alignment
        err.u16be(0);                                // userId (+1001)
        err.u16be(311);                              // channelId
        err.u8(0x70);                                // priority + segmentation
        // ShareControlHeader: totalLength=16, pduType raw 7 (kData), version 1,
        // pduSource 0. Then ShareDataHeader: share_id, pad1, stream_id,
        // uncompressed_length, pdu_type2=kSetErrorInfo(0x2F),
        // compressed_type, compressed_length.
        const uint8_t user[] = {
            0x10, 0x00, 0x17, 0x00, 0x00, 0x00,  // control header (6)
            0xea, 0x03, 0x01, 0x00,              // share_id
            0x00,                                // pad1
            0x01,                                // stream_id
            0x16, 0x00,                          // uncompressed_length
            0x2f,                                // pdu_type2 = kSetErrorInfo
            0x00, 0x00, 0x00                     // compressed_type/length
        };
        err.u8(static_cast<uint8_t>(sizeof(user)));
        err.bytes(user, sizeof(user));
        auto bytes = err.take();
        bytes[tpkt_len_at] = static_cast<uint8_t>((bytes.size() >> 8) & 0xFF);
        bytes[tpkt_len_at + 1] = static_cast<uint8_t>(bytes.size() & 0xFF);
        c.ApplyInboundPduForTest(bytes);
    }
    CHECK_EQ(c.slowpath_nongraphics_count(), static_cast<size_t>(2));
    CHECK_EQ(c.slowpath_parse_fail_count(), static_cast<size_t>(1));  // unchanged
}

// batch453: the slow-path wheel path must split a multi-notch delta into the
// same chunks as the fast path. It used to emit a single event carrying
// `units & mask` -- 3 notches (360 units) became 104, a silent truncation to
// ~0.87 notch with no counter.
RTSC_TEST(client_slow_path_wheel_splits_multi_notch_like_the_fast_path) {
    Client c(MakeDriver(), 16, 16);
    InputEvent up;
    up.kind = InputEvent::Kind::kMouseWheel;
    up.wheel_delta = 3;  // 360 wire units -> two events: 255 + 105
    const auto pdu = c.EncodeSlowPathInput(up);
    CHECK_EQ(pdu.size(), static_cast<size_t>(4 + 2 * 12));
    CHECK(static_cast<uint16_t>(pdu[0] | (pdu[1] << 8)) == 2);  // numEvents
    // Chunk 1 at offset 4: type kMouse(0x8001), flags 0x02FF.
    CHECK(static_cast<uint16_t>(pdu[4 + 4] | (pdu[4 + 5] << 8)) == 0x8001);
    CHECK(static_cast<uint16_t>(pdu[4 + 6] | (pdu[4 + 7] << 8)) == 0x02FF);
    // Chunk 2 at offset 16: flags 0x0269 (105 units).
    CHECK(static_cast<uint16_t>(pdu[16 + 4] | (pdu[16 + 5] << 8)) ==
          0x8001);
    CHECK(static_cast<uint16_t>(pdu[16 + 6] | (pdu[16 + 7] << 8)) ==
          0x0269);
    CHECK_EQ(WheelRotation(static_cast<uint16_t>(pdu[4 + 6] |
                                                 (pdu[4 + 7] << 8))) +
                 WheelRotation(static_cast<uint16_t>(pdu[16 + 6] |
                                                    (pdu[16 + 7] << 8))),
             360);
}

// N1: one UI wheel event may exceed the 9-bit field (3 notches = 360 units,
// while the two's-complement field carries -256..+255). Clamping to 255 used to
// lose 105 units (0.875 notch) silently. The event is split into chunks of at
// most 255 units in the SAME Fast-Path PDU, largest magnitude first, all with
// the sign of the original delta, so the wire sum is exactly 360 (or -360).
RTSC_TEST(client_splits_three_notch_wheel_without_losing_rotation) {
    Client c(MakeDriver(), 16, 16);
    InputEvent up;
    up.kind = InputEvent::Kind::kMouseWheel;
    up.wheel_delta = 3;  // 3 * WHEEL_DELTA(120) = 360 wire units
    const DecodedWheelPdu up_pdu = DecodeWheelPdu(c.EncodeInput(up));
    CHECK_EQ(up_pdu.events, static_cast<size_t>(2));
    CHECK(up_pdu.one_byte_length);
    CHECK_EQ(up_pdu.pointer_flags.size(), static_cast<size_t>(2));
    if (up_pdu.pointer_flags.size() == 2) {
        // 0x0200 | 255 = 0x02FF, then 0x0200 | 105 (0x69) = 0x0269.
        CHECK_EQ(up_pdu.pointer_flags[0], static_cast<uint16_t>(0x02FF));
        CHECK_EQ(up_pdu.pointer_flags[1], static_cast<uint16_t>(0x0269));
        CHECK_EQ(WheelRotation(up_pdu.pointer_flags[0]) +
                     WheelRotation(up_pdu.pointer_flags[1]),
                 360);
    }

    InputEvent down;
    down.kind = InputEvent::Kind::kMouseWheel;
    down.wheel_delta = -3;  // -360 wire units
    const DecodedWheelPdu down_pdu = DecodeWheelPdu(c.EncodeInput(down));
    CHECK_EQ(down_pdu.events, static_cast<size_t>(2));
    CHECK_EQ(down_pdu.pointer_flags.size(), static_cast<size_t>(2));
    if (down_pdu.pointer_flags.size() == 2) {
        // 0x0200 | (-255 & 0x01FF = 0x101) = 0x0301, then
        // 0x0200 | (-105 & 0x01FF = 0x197) = 0x0397.
        CHECK_EQ(down_pdu.pointer_flags[0], static_cast<uint16_t>(0x0301));
        CHECK_EQ(down_pdu.pointer_flags[1], static_cast<uint16_t>(0x0397));
        CHECK_EQ(WheelRotation(down_pdu.pointer_flags[0]) +
                     WheelRotation(down_pdu.pointer_flags[1]),
                 -360);
    }
}

// A single UI event is expanded to at most kMaxWheelChunksPerEvent = 8 wire
// events (8 * 255 units = 17 notches); this bounds the damage a garbage or
// hostile wheel_delta can do instead of building a huge PDU. 120 notches is
// 14,400 units = 57 chunks nominally, so only the first 8 full steps are sent.
RTSC_TEST(client_caps_wheel_chunks_for_large_delta) {
    Client c(MakeDriver(), 16, 16);
    InputEvent up;
    up.kind = InputEvent::Kind::kMouseWheel;
    up.wheel_delta = 120;
    const DecodedWheelPdu up_pdu = DecodeWheelPdu(c.EncodeInput(up));
    CHECK_EQ(up_pdu.events, static_cast<size_t>(8));
    CHECK_EQ(up_pdu.pointer_flags.size(), static_cast<size_t>(8));
    for (uint16_t flags : up_pdu.pointer_flags) {
        CHECK_EQ(flags, static_cast<uint16_t>(0x02FF));  // +255 each
    }

    InputEvent down;
    down.kind = InputEvent::Kind::kMouseWheel;
    down.wheel_delta = -120;
    const DecodedWheelPdu down_pdu = DecodeWheelPdu(c.EncodeInput(down));
    CHECK_EQ(down_pdu.events, static_cast<size_t>(8));
    CHECK_EQ(down_pdu.pointer_flags.size(), static_cast<size_t>(8));
    for (uint16_t flags : down_pdu.pointer_flags) {
        CHECK_EQ(flags, static_cast<uint16_t>(0x0301));  // -255 each
    }
}

// GAP-1: the 8-chunk cap drops rotation instead of emitting it, so the loss
// must be observable. Below the cap nothing is dropped (3 notches = 360 units
// fit in 2 chunks). Expected values are derived from "total units - units
// actually on the wire", never from the implementation's own counter.
RTSC_TEST(client_counts_no_dropped_wheel_units_below_cap) {
    Client c(MakeDriver(), 16, 16);
    CHECK_EQ(c.dropped_wheel_units_count(), static_cast<size_t>(0));

    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = 3;  // 3 * 120 = 360 units = 2 chunks (255 + 105)
    const DecodedWheelPdu pdu = DecodeWheelPdu(c.EncodeInput(w));
    CHECK_EQ(pdu.events, static_cast<size_t>(2));
    CHECK_EQ(c.dropped_wheel_units_count(), static_cast<size_t>(0));
}

// Boundary: the cap is 8 chunks * 255 units = 2,040 units = exactly 17
// notches, so 17 notches must still fit with nothing dropped.
RTSC_TEST(client_counts_no_dropped_wheel_units_at_cap) {
    Client c(MakeDriver(), 16, 16);
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = 17;  // total = 17 * 120 = 2,040 units, every unit sent
    const DecodedWheelPdu pdu = DecodeWheelPdu(c.EncodeInput(w));
    CHECK_EQ(pdu.events, static_cast<size_t>(8));
    CHECK_EQ(c.dropped_wheel_units_count(), static_cast<size_t>(0));
}

// One notch past the boundary: total = 18 * 120 = 2,160 units, the wire keeps
// the 8-chunk cap (2,040 units), so 2,160 - 2,040 = 120 units are dropped.
RTSC_TEST(client_counts_one_dropped_wheel_units_above_cap) {
    Client c(MakeDriver(), 16, 16);
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = 18;
    const DecodedWheelPdu pdu = DecodeWheelPdu(c.EncodeInput(w));
    CHECK_EQ(pdu.events, static_cast<size_t>(8));
    const int64_t total_units = 18 * 120;   // 2,160
    const int64_t sent_units = 8 * 255;     // 2,040 (8 chunks, each 255)
    CHECK_EQ(c.dropped_wheel_units_count(),
             static_cast<size_t>(total_units - sent_units));  // 120
}

// Large delta: total = 120 * 120 = 14,400 units, the wire carries the cap of
// 8 * 255 = 2,040 units, so 14,400 - 2,040 = 12,360 units are dropped. The
// count is monotonic and accumulates across events.
RTSC_TEST(client_counts_dropped_wheel_units_for_large_delta) {
    Client c(MakeDriver(), 16, 16);
    CHECK_EQ(c.dropped_wheel_units_count(), static_cast<size_t>(0));

    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = 120;
    const DecodedWheelPdu pdu = DecodeWheelPdu(c.EncodeInput(w));
    CHECK_EQ(pdu.events, static_cast<size_t>(8));
    const int64_t total_units = 120 * 120;  // 14,400
    const int64_t sent_units = 8 * 255;     // 2,040
    CHECK_EQ(c.dropped_wheel_units_count(),
             static_cast<size_t>(total_units - sent_units));  // 12,360

    // A second event with no overflow must not perturb the counter.
    InputEvent tiny;
    tiny.kind = InputEvent::Kind::kMouseWheel;
    tiny.wheel_delta = 1;
    CHECK_EQ(DecodeWheelPdu(c.EncodeInput(tiny)).events,
             static_cast<size_t>(1));
    CHECK_EQ(c.dropped_wheel_units_count(),
             static_cast<size_t>(total_units - sent_units));
}

// N6: INT16_MIN notches = -32768 * 120 = -3,932,160 units. The product must be
// computed without signed overflow (notch count widened to 64 bits), and the
// chunk cap keeps the PDU at 8 events instead of 15,420.
RTSC_TEST(client_handles_int16_min_wheel_delta_without_overflow) {
    Client c(MakeDriver(), 16, 16);
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = (std::numeric_limits<int16_t>::min)();
    const DecodedWheelPdu pdu = DecodeWheelPdu(c.EncodeInput(w));
    CHECK_EQ(pdu.events, static_cast<size_t>(8));
    CHECK_EQ(pdu.pointer_flags.size(), static_cast<size_t>(8));
    for (uint16_t flags : pdu.pointer_flags) {
        CHECK_EQ(flags, static_cast<uint16_t>(0x0301));  // -255 each, sign kept
    }
}

// N6: -256 notches = -30,720 wire units. One field value of -256 (0x0300 in
// WheelRotationMask) is representable, but the splitter walks symmetric 255
// steps (so the extra -256 code point is intentionally unused, N2); the sum is
// still -30,720 by construction: 120 chunks x -255 would be needed, and the
// 8-chunk cap keeps the first 8 full -255 steps. Expected values come from the
// 9-bit two's-complement field, not from the implementation.
RTSC_TEST(client_chunks_negative_256_notches_within_cap) {
    Client c(MakeDriver(), 16, 16);
    InputEvent w;
    w.kind = InputEvent::Kind::kMouseWheel;
    w.wheel_delta = -256;
    const DecodedWheelPdu pdu = DecodeWheelPdu(c.EncodeInput(w));
    CHECK_EQ(pdu.events, static_cast<size_t>(8));
    CHECK_EQ(pdu.pointer_flags.size(), static_cast<size_t>(8));
    for (uint16_t flags : pdu.pointer_flags) {
        CHECK_EQ(WheelRotation(flags), -255);
    }
}

// N3: a gated PTRFLAGS_HWHEEL drop is normal capability negotiation (the server
// did not advertise INPUT_FLAG_MOUSE_HWHEEL), so the session must not be torn
// down -- but it used to be invisible. The counter is monotonic and only counts
// horizontal drops; a vertical wheel is never gated.
RTSC_TEST(client_counts_dropped_hwheel_events) {
    Client c(MakeDriver(), 16, 16);
    CHECK_EQ(c.dropped_hwheel_count(), static_cast<size_t>(0));

    InputEvent h;
    h.kind = InputEvent::Kind::kMouseWheel;
    h.horizontal = true;
    h.wheel_delta = -1;
    CHECK(c.EncodeInput(h).empty());
    CHECK_EQ(c.dropped_hwheel_count(), static_cast<size_t>(1));
    CHECK(c.EncodeInput(h).empty());
    CHECK_EQ(c.dropped_hwheel_count(), static_cast<size_t>(2));

    InputEvent v;
    v.kind = InputEvent::Kind::kMouseWheel;
    v.wheel_delta = 1;
    CHECK(!c.EncodeInput(v).empty());
    CHECK_EQ(c.dropped_hwheel_count(), static_cast<size_t>(2));
}

RTSC_TEST(client_hwheel_is_gated_on_server_support) {
    // [MS-RDPBCGR] 2.2.8.1.1.3.1.1.1: PTRFLAGS_HWHEEL MUST NOT be sent to a
    // server that did not advertise INPUT_FLAG_MOUSE_HWHEEL in its Input
    // Capability Set. Before the Demand Active PDU is processed the client has
    // no server capability, so a horizontal wheel must not produce a PDU --
    // while a vertical wheel (an ordinary MOUSE event) still does. The positive
    // direction is covered end to end in test_gui_send (the in-tree server
    // advertises 0x0100).
    Client c(MakeDriver(), 16, 16);
    InputEvent h;
    h.kind = InputEvent::Kind::kMouseWheel;
    h.horizontal = true;
    h.wheel_delta = 1;
    CHECK(c.EncodeInput(h).empty());

    InputEvent v;
    v.kind = InputEvent::Kind::kMouseWheel;
    v.wheel_delta = 1;
    CHECK(!c.EncodeInput(v).empty());
}

// [MS-RDPEBCGR] 2.2.7.1.6 / 2.2.8.1.1.3.1.1.4: a relative pointer event
// (TS_FP_RELPOINTER_EVENT / TS_POINTERX_EVENT with deltas) is only legal when
// the server advertised INPUT_FLAG_MOUSE_RELATIVE (0x0080). Without it the
// server treats the body as an absolute pointer position, so the movement
// would land at the wrong place. The drop must be observable.
RTSC_TEST(client_relative_mouse_is_gated_on_server_support) {
    Client c(MakeDriver(), 16, 16);
    CHECK_EQ(c.dropped_relative_mouse_count(), static_cast<size_t>(0));

    InputEvent rel;
    rel.kind = InputEvent::Kind::kRelative;
    rel.dx = -3;
    rel.dy = 7;
    // No session yet -> no server capability -> dropped.
    CHECK(c.EncodeInput(rel).empty());
    CHECK_EQ(c.dropped_relative_mouse_count(), static_cast<size_t>(1));

    // An absolute move is never gated by this flag.
    InputEvent abs;
    abs.kind = InputEvent::Kind::kMouseMove;
    abs.x = 5;
    abs.y = 6;
    CHECK(!c.EncodeInput(abs).empty());
    CHECK_EQ(c.dropped_relative_mouse_count(), static_cast<size_t>(1));

    // The slow path has its own switch: it must apply the same gate, otherwise
    // a caller that falls back to slow-path would reach the server with an
    // absolute-position body.
    CHECK(c.EncodeSlowPathInput(rel).empty());
    CHECK_EQ(c.dropped_relative_mouse_count(), static_cast<size_t>(2));
}

RTSC_TEST(client_counts_dropped_extended_button_events) {
    Client c(MakeDriver(), 16, 16);
    CHECK_EQ(c.dropped_extended_button_count(), static_cast<size_t>(0));

    InputEvent x1;
    x1.kind = InputEvent::Kind::kMouseButton;
    x1.button = 4;  // X1 -> MOUSEX event
    x1.x = 5;
    x1.y = 6;
    x1.button_down = true;
    CHECK(c.EncodeInput(x1).empty());
    CHECK_EQ(c.dropped_extended_button_count(), static_cast<size_t>(1));
    CHECK(c.EncodeSlowPathInput(x1).empty());
    CHECK_EQ(c.dropped_extended_button_count(), static_cast<size_t>(2));

    // An ordinary button (left/right/middle) is a plain POINTER event and is
    // never gated by this flag.
    InputEvent l;
    l.kind = InputEvent::Kind::kMouseButton;
    l.button = 1;
    l.x = 5;
    l.y = 6;
    l.button_down = true;
    CHECK(!c.EncodeInput(l).empty());
    CHECK_EQ(c.dropped_extended_button_count(), static_cast<size_t>(2));

    // Once the server advertises INPUT_FLAG_MOUSEX the same event must encode.
    c.SetServerInputFlagsForTest(
        rtsc::proto::InputCapabilitySet::kInputFlagMouseX);
    CHECK(!c.EncodeInput(x1).empty());
    CHECK(!c.EncodeSlowPathInput(x1).empty());
    CHECK_EQ(c.dropped_extended_button_count(), static_cast<size_t>(2));
}

RTSC_TEST(client_encodes_xbuttons_as_extended_mouse_events) {
    Client c(MakeDriver(), 16, 16);
    // The encoder is gated on INPUT_FLAG_MOUSEX (Extended Mouse Event); seed the
    // capability so this test verifies the byte layout rather than the gate.
    c.SetServerInputFlagsForTest(
        rtsc::proto::InputCapabilitySet::kInputFlagMouseX);
    // MOUSEX events carry PTRXFLAGS, not PTRFLAGS ([MS-RDPBCGR]
    // 2.2.8.1.1.3.1.1.4): PTRXFLAGS_BUTTON1 = 0x0001, PTRXFLAGS_BUTTON2 =
    // 0x0002. The 0x1000/0x2000 pointer-button bits are for the plain POINTER
    // event and would alias the left/right buttons on the server.
    InputEvent x1;
    x1.kind = InputEvent::Kind::kMouseButton;
    x1.button = 4;  // X1
    x1.button_down = true;
    const auto pdu = c.EncodeInput(x1);
    CHECK_EQ(pdu.size(), static_cast<size_t>(9));
    // eventCode 2 = MOUSEX (0x40 in the header byte).
    CHECK_EQ(pdu[2], static_cast<uint8_t>(0x40));
    // PTRXFLAGS_DOWN (0x8000) | PTRXFLAGS_BUTTON1 (0x0001) = 0x8001.
    CHECK_EQ(pdu[3], static_cast<uint8_t>(0x01));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(0x80));

    InputEvent x2;
    x2.kind = InputEvent::Kind::kMouseButton;
    x2.button = 5;  // X2
    x2.button_down = true;
    const auto pdu2 = c.EncodeInput(x2);
    CHECK_EQ(pdu2.size(), static_cast<size_t>(9));
    CHECK_EQ(pdu2[2], static_cast<uint8_t>(0x40));
    // PTRXFLAGS_DOWN | PTRXFLAGS_BUTTON2 (0x0002) = 0x8002.
    CHECK_EQ(pdu2[3], static_cast<uint8_t>(0x02));
    CHECK_EQ(pdu2[4], static_cast<uint8_t>(0x80));

    // Release events carry the button bit alone (no PTRXFLAGS_DOWN).
    InputEvent x1_up = x1;
    x1_up.button_down = false;
    const auto pdu1u = c.EncodeInput(x1_up);
    CHECK_EQ(pdu1u.size(), static_cast<size_t>(9));
    CHECK_EQ(pdu1u[2], static_cast<uint8_t>(0x40));
    CHECK_EQ(pdu1u[3], static_cast<uint8_t>(0x01));  // X1 up: 0x0001
    CHECK_EQ(pdu1u[4], static_cast<uint8_t>(0x00));

    InputEvent x2_up = x2;
    x2_up.button_down = false;
    const auto pdu2u = c.EncodeInput(x2_up);
    CHECK_EQ(pdu2u.size(), static_cast<size_t>(9));
    CHECK_EQ(pdu2u[2], static_cast<uint8_t>(0x40));
    CHECK_EQ(pdu2u[3], static_cast<uint8_t>(0x02));  // X2 up: 0x0002
    CHECK_EQ(pdu2u[4], static_cast<uint8_t>(0x00));
}

RTSC_TEST(client_send_sas_and_pause_write_the_expected_pdus) {
    // The test client has no session, so INPUT_FLAG_FASTPATH_INPUT2 is unknown
    // and [MS-RDPBCGR] 2.2.7.1.4 requires the slow-path TS_INPUT_PDU_DATA.
    Client c(MakeDriver(), 16, 16);
    c.driver().SetChannelIdsForTest(0x03EA, 1003);
    ScriptedTransport t;
    std::string error;
    // Mirrors the GUI command dispatch (tools/rtsc_gui/main.cpp): a kUiCommand
    // carrying kCmdSendCtrlAltDel / kCmdSendPause is routed to the matching
    // Client method instead of the ordinary input path.
    const auto dispatch = [&](const InputEvent& ev, std::string& err) {
        if (ev.command == kCmdSendCtrlAltDel) return c.SendCtrlAltDel(t, err);
        if (ev.command == kCmdSendPause) return c.SendPauseKey(t, err);
        return false;
    };

    InputEvent sas;
    sas.kind = InputEvent::Kind::kUiCommand;
    sas.command = kCmdSendCtrlAltDel;
    CHECK(dispatch(sas, error));
    // The slow-path TS_INPUT_PDU_DATA travels as the user_data of an MCS Send
    // Data Request on the I/O channel; the peer parses that frame first.
    rtsc::proto::McsSendData sd;
    CHECK(rtsc::proto::McsSendData::parse(t.last_write.data(),
                                          t.last_write.size(), sd) ==
          rtsc::proto::Status::Ok);
    CHECK_EQ(sd.channel_id, static_cast<uint16_t>(1003));
    const auto& p = sd.user_data;
    // numEvents(2)=6 + pad(2) + 6 x 12-byte TS_KEYBOARD_EVENT.
    CHECK_EQ(p.size(), static_cast<size_t>(4 + 6 * 12));
    CHECK(static_cast<uint16_t>(p[0] | (p[1] << 8)) == 6);
    // Ctrl down: messageType 0x0004 at offset 8, keyCode 0x1D at offset 12.
    CHECK(static_cast<uint16_t>(p[8] | (p[9] << 8)) == 0x0004);
    CHECK_EQ(p[12], static_cast<uint8_t>(0x1D));
    // Delete down carries KBDFLAGS_EXTENDED (0x0100): event 2 starts at 4+24,
    // so its flags are at offset 34..35 and keyCode at 36.
    CHECK(static_cast<uint16_t>(p[34] | (p[35] << 8)) ==
          static_cast<uint16_t>(0x0100));
    CHECK_EQ(p[36], static_cast<uint8_t>(0x53));

    InputEvent pause;
    pause.kind = InputEvent::Kind::kUiCommand;
    pause.command = kCmdSendPause;
    CHECK(dispatch(pause, error));
    rtsc::proto::McsSendData pd;
    CHECK(rtsc::proto::McsSendData::parse(t.last_write.data(),
                                          t.last_write.size(), pd) ==
          rtsc::proto::Status::Ok);
    CHECK_EQ(pd.channel_id, static_cast<uint16_t>(1003));
    const auto& q = pd.user_data;
    // numEvents(2)=4 + pad(2) + 4 x 12-byte TS_KEYBOARD_EVENT.
    CHECK_EQ(q.size(), static_cast<size_t>(4 + 4 * 12));
    CHECK(static_cast<uint16_t>(q[0] | (q[1] << 8)) == 4);
    // CTRL down carries KBDFLAGS_EXTENDED1 (0x0200): event 0 starts at 4,
    // so its flags are at offset 10..11 and keyCode at 12.
    CHECK(static_cast<uint16_t>(q[8] | (q[9] << 8)) == 0x0004);
    CHECK(static_cast<uint16_t>(q[10] | (q[11] << 8)) ==
          static_cast<uint16_t>(0x0200));
    CHECK_EQ(q[12], static_cast<uint8_t>(0x1D));
    // NUMLOCK down: event 1 starts at 4+12=16, so its keyCode is at 24.
    CHECK_EQ(q[24], static_cast<uint8_t>(0x45));
}

// The fast-path framing of the same sequences is a distinct contract: when the
// server DID advertise INPUT_FLAG_FASTPATH_INPUT2 the six/four scancodes go out
// as one Fast-Path input PDU each. These encoders are exercised directly
// because driving a full Demand Active exchange in this suite is not needed
// here (the driver's full-flow test covers it).
RTSC_TEST(client_fast_path_sas_and_pause_encoders_are_unchanged) {
    Client c(MakeDriver(), 16, 16);
    CHECK(Hex(c.EncodeCtrlAltDel()) == "180e001d0038025303530138011d");
    CHECK(Hex(rtsc::proto::EncodeFastPathInputPdu(
              rtsc::proto::EncodePauseKey())) == "100a041d0045051d0145");
}

RTSC_TEST(client_ignores_close_event) {
    Client c(MakeDriver(), 16, 16);
    InputEvent e;
    e.kind = InputEvent::Kind::kClose;
    CHECK(c.EncodeInput(e).empty());
}

// RDPEAI (microphone redirection) wiring seam. The handler built in batch799 is
// unit-tested but no session layer ever creates it, so the operator turns the
// feature on and nothing happens. This pins the assembly contract: install the
// device/sink, start audio input, and a static virtual channel PDU carrying a
// drdynvc message reaches the handler.
// ---- RDPEAI plumbing helpers (shared by the audio-input tests) -------------

bool FindCreate(const std::vector<std::vector<uint8_t>>& sent,
                uint32_t& channel_id) {
    for (auto it = sent.rbegin(); it != sent.rend(); ++it) {
        if (it->size() <= 8) continue;
        const uint8_t* p = it->data() + 8;  // CHANNEL_PDU_HEADER
        rtsc::proto::DynvcHeader h;
        if (rtsc::proto::DynvcHeader::parse(p, 4, h) !=
            rtsc::proto::Status::Ok) {
            continue;
        }
        // ChannelId width follows DynvcHeader.cb_id ([MS-RDPEDYC] 2.2.3), so a
        // fixed 3-byte read mis-parses the CREATE_REQ and yields a bogus id.
        const size_t id_size = h.channel_id_size();
        if (it->size() < 8 + 1 + id_size) continue;
        const bool is_create =
            h.cmd == rtsc::proto::DynvcCmd::kCreate && (p[0] & 0x03) == 0;
        if (!is_create) continue;
        uint32_t id = 0;
        for (size_t k = 0; k < id_size; ++k) {
            id |= static_cast<uint32_t>(p[1 + k]) << (8 * k);
        }
        channel_id = id;
        return true;
    }
    return false;
}

void SendAudioMessage(rtsc::client::Client& c, uint16_t static_channel_id,
                      uint32_t dvc_channel_id, rtsc::proto::SndinMsg msg,
                      const std::vector<uint8_t>& body) {
    std::vector<uint8_t> payload;
    payload.push_back(static_cast<uint8_t>(msg));
    payload.insert(payload.end(), body.begin(), body.end());
    // DATA_FIRST with an explicit Length, framed as a static-channel chunk: the
    // peer's OnChannelData parses CHANNEL_PDU_HEADER first and then hands the
    // bare DVC PDU to the bundle consumer.
    const std::vector<uint8_t> pdu = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kDataFirst, 0, dvc_channel_id, payload);
    rtsc::proto::ByteWriter chunk;
    chunk.u32le(static_cast<uint32_t>(pdu.size()));
    chunk.u32le(rtsc::proto::kChannelFirst | rtsc::proto::kChannelLast);
    chunk.bytes(pdu.data(), pdu.size());
    c.DeliverChannelPduForTest(static_channel_id, chunk.take());
}

std::vector<uint8_t> AudioVersionBody(uint32_t version) {
    std::vector<uint8_t> b(4);
    b[0] = static_cast<uint8_t>(version & 0xFF);
    b[1] = static_cast<uint8_t>((version >> 8) & 0xFF);
    b[2] = static_cast<uint8_t>((version >> 16) & 0xFF);
    b[3] = static_cast<uint8_t>((version >> 24) & 0xFF);
    return b;
}

std::vector<uint8_t> AudioFormatsBody() {
    // NumFormats=1, cbSize arbitrary (server->client: ignored), one PCM stereo
    // 44100 Hz/16-bit format ([MS-RDPEAI] 2.2.2.2 / [MS-RDPEA] 2.2.2.1.1).
    std::vector<uint8_t> b;
    const auto u16 = [&b](uint16_t v) {
        b.push_back(static_cast<uint8_t>(v & 0xFF));
        b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    const auto u32 = [&b](uint32_t v) {
        b.push_back(static_cast<uint8_t>(v & 0xFF));
        b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    };
    u32(1);     // NumFormats
    u32(8 + 18);  // cbSizeFormatsPacket (ignored server->client)
    u16(1);     // formatTag = PCM
    u16(2);     // channels
    u32(44100);  // samplesPerSec
    u32(44100 * 2 * 2);  // avgBytesPerSec
    u16(4);     // blockAlign
    u16(16);    // bitsPerSample
    u16(0);     // cbSize
    return b;
}

std::vector<uint8_t> AudioOpenBody() {
    // FramesPerPacket=2, initialFormat=0, then the WAVEFORMATEX above.
    std::vector<uint8_t> f = AudioFormatsBody();
    std::vector<uint8_t> b(8);
    b[0] = 2;
    b[1] = 0;
    b[2] = 0;
    b[3] = 0;  // FramesPerPacket = 2 -> 8 bytes at 4 bytes/frame
    b[4] = 0;
    b[5] = 0;
    b[6] = 0;
    b[7] = 0;  // initialFormat = 0
    // The format follows; reuse only its fixed 18-byte tail (drop NumFormats +
    // cbSize from the formats body).
    b.insert(b.end(), f.begin() + 8, f.end());
    return b;
}

RTSC_TEST(client_installs_audio_input_handler_and_routes_drdynvc) {
    Client c(std::move(MakeDriver()), 16, 16);
    // Model the Server Network Data: the advertised channels in order are
    // rdpdr, cliprdr, rdpsnd (MakeDriver) and rail is not among them, so use a
    // name that IS advertised to prove routing resolves a real channel id.
    c.SeedStaticChannelsForTest({0x0A01, 0x0A02, 0x0A03});
    std::vector<std::vector<uint8_t>> sent;
    c.SetChannelSender([&](uint16_t, const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    struct Device final : public rtsc::channel::IAudioCaptureDevice {
        bool Supports(const rtsc::proto::SndinAudioFormat&) const override {
            return true;
        }
        bool Open(const rtsc::proto::SndinAudioFormat&) override { return true; }
        void Close() override {}
        bool Read(std::vector<uint8_t>&) override { return false; }
        bool ok() const override { return true; }
    } device;
    struct Sink final : public rtsc::channel::IRdpeiDataSink {
        void OnAudio(const std::vector<uint8_t>&,
                     const rtsc::channel::RdpeiPcmInfo&) override {}
    } sink;

    rtsc::channel::RdpeiClient& rdpei = c.InstallAudioInput(&device, &sink, "rdpdr");
    CHECK(c.StartAudioInput(3, 0));
    CHECK(c.audio_input_attached());
    CHECK_EQ(rdpei.data_count(), static_cast<unsigned>(0));

    // One inbound drdynvc PDU from the server: a CAPS request for the AUDIO_INPUT
    // dynamic channel ([MS-RDPEDYC] 2.2.1.1). It must reach the handler and be
    // answered with a CAPS response.
    rtsc::proto::ByteWriter req;
    req.u32le(4);  // ChannelPduHeader.Length
    req.u32le(rtsc::proto::kChannelFirst | rtsc::proto::kChannelLast);
    rtsc::proto::ByteWriter caps;
    caps.u8(static_cast<uint8_t>(
        (static_cast<uint8_t>(rtsc::proto::DynvcCmd::kCapability) << 4) | 0));
    caps.u8(0);
    caps.u16le(1);
    req.bytes(caps.data().data(), caps.data().size());
    c.DeliverChannelPduForTest(0x0A01, req.take());

    // The handler must have answered the caps request with a CAPS response
    // ([MS-RDPEDYC] 2.2.3.1): first byte carries Cmd=Capability (0x5) in the
    // high nibble, then Pad(0), then the negotiated version (1).
    // DrdynvcClient answers the server's caps request ([MS-RDPEDYC] 2.2.1) with a
    // DYNVC_CAPS_RSP (Cmd=Capability, Pad=0, Version=1), then opens the channel.
    bool saw_caps_response = false;
    for (const auto& chunk : sent) {
        if (chunk.size() < 8 + 4) continue;  // channel header + caps PDU
        const uint8_t* payload = chunk.data() + 8;
        if (((payload[0] >> 4) & 0x0F) !=
            static_cast<uint8_t>(rtsc::proto::DynvcCmd::kCapability)) {
            continue;
        }
        CHECK_EQ(payload[1], 0);  // Pad MUST be zero
        CHECK_EQ(static_cast<uint16_t>(payload[2]) |
                     (static_cast<uint16_t>(payload[3]) << 8),
                 static_cast<uint16_t>(1));
        saw_caps_response = true;
        break;
    }
    CHECK(saw_caps_response);
}

// The capture pump: once audio input is attached and the server has opened a
// stream, the session loop must pull one block per iteration. Nothing else can
// do it -- without this hook the channel negotiates, then streams silence.
RTSC_TEST(client_pumps_audio_input_when_attached) {
    // Static-channel id (MCS) and the DVC channel id are different namespaces:
    // the former selects the registered handler, the latter addresses the
    // AUDIO_INPUT dynamic channel inside drdynvc.
    const uint16_t kStaticChannel = 0x0A01;
    Client c(std::move(MakeDriver()), 16, 16);
    std::vector<std::vector<uint8_t>> sent;
    c.SetChannelSender([&](uint16_t, const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    struct Device final : public rtsc::channel::IAudioCaptureDevice {
        bool Supports(const rtsc::proto::SndinAudioFormat&) const override {
            return true;
        }
        bool Open(const rtsc::proto::SndinAudioFormat&) override { return true; }
        void Close() override {}
        bool Read(std::vector<uint8_t>& pcm) override {
            pcm.assign(8, 0x11);
            return true;
        }
        bool ok() const override { return true; }
    } device;
    struct Sink final : public rtsc::channel::IRdpeiDataSink {
        unsigned blocks = 0;
        void OnAudio(const std::vector<uint8_t>&,
                     const rtsc::channel::RdpeiPcmInfo&) override {
            ++blocks;
        }
    } sink;
    c.SeedStaticChannelsForTest({kStaticChannel});
    rtsc::channel::RdpeiClient& rdpei =
        c.InstallAudioInput(&device, &sink, "rdpdr");
    CHECK(c.StartAudioInput(3, 0));
    // No pump yet: the handler is attached but nothing pulls from the device.
    c.PumpAudioInput();
    CHECK_EQ(rdpei.data_count(), static_cast<unsigned>(0));

    // Complete the RDPEAI sequence: caps, create, Version, Formats, Open.
    rtsc::proto::ByteWriter req;
    req.u32le(4);
    req.u32le(rtsc::proto::kChannelFirst | rtsc::proto::kChannelLast);
    rtsc::proto::ByteWriter caps;
    caps.u8(static_cast<uint8_t>(
        (static_cast<uint8_t>(rtsc::proto::DynvcCmd::kCapability) << 4) | 0));
    caps.u8(0);
    caps.u16le(1);
    req.bytes(caps.data().data(), caps.data().size());
    c.DeliverChannelPduForTest(kStaticChannel, req.take());

    uint32_t create_id = 0;
    CHECK(FindCreate(sent, create_id));
    // The CREATE_RSP must be framed as a static-channel chunk: OnChannelData
    // parses the CHANNEL_PDU_HEADER first and ignores anything without it.
    const std::vector<uint8_t> create_rsp =
        rtsc::proto::BuildDynvcPdu(rtsc::proto::DynvcCmd::kCreate, 0, create_id,
                                   {0, 0, 0, 0});
    rtsc::proto::ByteWriter create_chunk;
    create_chunk.u32le(static_cast<uint32_t>(create_rsp.size()));
    create_chunk.u32le(rtsc::proto::kChannelFirst |
                       rtsc::proto::kChannelLast);
    create_chunk.bytes(create_rsp.data(), create_rsp.size());
    c.DeliverChannelPduForTest(kStaticChannel, create_chunk.take());
    // The SNDIN messages address the DVC channel id the CREATE_RSP confirmed,
    // while the static MCS channel selects the registered handler.
    SendAudioMessage(c, kStaticChannel, create_id,
                     rtsc::proto::SndinMsg::kVersion, AudioVersionBody(1));
    SendAudioMessage(c, kStaticChannel, create_id,
                     rtsc::proto::SndinMsg::kFormats, AudioFormatsBody());
    SendAudioMessage(c, kStaticChannel, create_id,
                     rtsc::proto::SndinMsg::kOpen, AudioOpenBody());
    CHECK(rdpei.phase() == rtsc::channel::RdpeiClient::Phase::kStreaming);

    c.PumpAudioInput();
    CHECK_EQ(rdpei.data_incoming_count(), static_cast<unsigned>(1));
    CHECK_EQ(rdpei.data_count(), static_cast<unsigned>(1));
}

// The pump must be gated on attachment, not merely on the handler existing:
// an installed-but-unattached feature has no static channel, so a poll would
// either drop the block or (with a non-null device) count as captured audio
// that never reaches the server.
RTSC_TEST(client_pump_does_nothing_while_unattached) {
    Client c(std::move(MakeDriver()), 16, 16);
    std::vector<std::vector<uint8_t>> sent;
    c.SetChannelSender([&](uint16_t, const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    struct Device final : public rtsc::channel::IAudioCaptureDevice {
        bool Supports(const rtsc::proto::SndinAudioFormat&) const override {
            return true;
        }
        bool Open(const rtsc::proto::SndinAudioFormat&) override { return true; }
        void Close() override {}
        bool Read(std::vector<uint8_t>& pcm) override {
            pcm.assign(8, 0x11);
            return true;
        }
        bool ok() const override { return true; }
    } device;
    struct Sink final : public rtsc::channel::IRdpeiDataSink {
        void OnAudio(const std::vector<uint8_t>&,
                     const rtsc::channel::RdpeiPcmInfo&) override {}
    } sink;
    // Install but never Start: StartAudioInput fails closed because the server
    // did not advertise the channel.
    c.SeedStaticChannelsForTest({0x0A01});
    rtsc::channel::RdpeiClient& rdpei =
        c.InstallAudioInput(&device, &sink, "cliprdr");
    CHECK(!c.StartAudioInput(3, 0));
    CHECK(!c.audio_input_attached());
    for (int i = 0; i < 4; ++i) c.PumpAudioInput();
    CHECK_EQ(rdpei.data_count(), static_cast<unsigned>(0));
    CHECK_EQ(rdpei.bytes_captured(), static_cast<size_t>(0));
}

RTSC_TEST(client_audio_input_reliable_sender_failure_is_propagated) {
    Client c(std::move(MakeDriver()), 16, 16);
    c.SeedStaticChannelsForTest({0x0A01, 0x0A02, 0x0A03});
    unsigned calls = 0;
    c.SetChannelSender([](uint16_t, const std::vector<uint8_t>&) {});
    c.SetReliableChannelSender(
        [&](uint16_t, const std::vector<uint8_t>&) {
            ++calls;
            return false;
        });
    struct Device final : public rtsc::channel::IAudioCaptureDevice {
        bool Supports(const rtsc::proto::SndinAudioFormat&) const override {
            return true;
        }
        bool Open(const rtsc::proto::SndinAudioFormat&) override { return true; }
        void Close() override {}
        bool Read(std::vector<uint8_t>&) override { return false; }
        bool ok() const override { return true; }
    } device;
    struct Sink final : public rtsc::channel::IRdpeiDataSink {
        void OnAudio(const std::vector<uint8_t>&,
                     const rtsc::channel::RdpeiPcmInfo&) override {}
    } sink;
    c.InstallAudioInput(&device, &sink, "rdpdr");
    CHECK(c.StartAudioInput(3, 0));
    c.DeliverChannelPduForTest(0x0A01, {});
    CHECK_EQ(calls, static_cast<unsigned>(0));
}

RTSC_TEST(client_reconnect_rebinds_audio_static_channel) {
    Client c(std::move(MakeDriver()), 16, 16);
    c.SeedStaticChannelsForTest({0x0A01, 0x0A02, 0x0A03});
    struct Device final : public rtsc::channel::IAudioCaptureDevice {
        bool Supports(const rtsc::proto::SndinAudioFormat&) const override {
            return true;
        }
        bool Open(const rtsc::proto::SndinAudioFormat&) override { return true; }
        void Close() override {}
        bool Read(std::vector<uint8_t>&) override { return false; }
        bool ok() const override { return true; }
    } device;
    struct Sink final : public rtsc::channel::IRdpeiDataSink {
        void OnAudio(const std::vector<uint8_t>&,
                     const rtsc::channel::RdpeiPcmInfo&) override {}
    } sink;
    c.SetChannelSender([](uint16_t, const std::vector<uint8_t>&) {});
    c.InstallAudioInput(&device, &sink, "rdpdr");
    CHECK(c.StartAudioInput(3, 0));
    c.SeedStaticChannelsForTest({0x0B01, 0x0B02, 0x0B03});
    CHECK(c.RebindAudioInputForReconnectForTest());
    CHECK(c.audio_input_attached());
}

// Fail-closed assembly. An unattached feature must report failure, never a
// silent no-op that looks like a muted microphone: without the static channel
// the server never assigned one, and without a sender nothing can reach the
// transport. Both guards must make StartAudioInput return false.
RTSC_TEST(client_audio_input_start_fails_closed_when_unattached) {
    struct Device final : public rtsc::channel::IAudioCaptureDevice {
        bool Supports(const rtsc::proto::SndinAudioFormat&) const override {
            return true;
        }
        bool Open(const rtsc::proto::SndinAudioFormat&) override { return true; }
        void Close() override {}
        bool Read(std::vector<uint8_t>&) override { return false; }
        bool ok() const override { return true; }
    } device;
    struct Sink final : public rtsc::channel::IRdpeiDataSink {
        void OnAudio(const std::vector<uint8_t>&,
                     const rtsc::channel::RdpeiPcmInfo&) override {}
    } sink;

    // Case 1: no sender installed -- nothing could ever be written.
    Client no_sender(std::move(MakeDriver()), 16, 16);
    no_sender.SeedStaticChannelsForTest({0x0A01});
    no_sender.InstallAudioInput(&device, &sink, "rdpdr");
    CHECK(!no_sender.StartAudioInput(3, 0));
    CHECK(!no_sender.audio_input_attached());

    // Case 2: a sender exists but the server did not advertise the channel, so
    // no MCS channel id exists to carry it.
    Client no_channel(std::move(MakeDriver()), 16, 16);
    no_channel.SeedStaticChannelsForTest({0x0A01});
    no_channel.SetChannelSender([](uint16_t, const std::vector<uint8_t>&) {});
    no_channel.InstallAudioInput(&device, &sink, "cliprdr");
    CHECK(!no_channel.StartAudioInput(3, 0));
    CHECK(!no_channel.audio_input_attached());
}

// A silent peer is the normal idle case, not a disconnect: Pump must keep the
// session alive (and must not set an error) so the UI loop can carry on pumping
// window messages. This is the regression guard for the "window not responding
// while the server is quiet" bug.
RTSC_TEST(client_pump_returns_true_on_read_timeout) {
    Client c(MakeDriver(), 16, 16);
    ScriptedTransport t;
    t.next = rtsc::net::kReadTimeout;
    std::string error = "sentinel";
    CHECK(c.Pump(t, error));
    CHECK(error == "sentinel");  // a bounded-wait timeout is not an error
    CHECK_EQ(t.reads, 1);
    CHECK_EQ(t.writes, 0);  // nothing to send back
}

// An orderly EOF is a real disconnect and must end the session.
RTSC_TEST(client_pump_returns_false_on_peer_close) {
    Client c(MakeDriver(), 16, 16);
    ScriptedTransport t;
    t.next = 0;  // orderly EOF
    std::string error;
    CHECK(!c.Pump(t, error));
    CHECK(!error.empty());
}

// A socket error is a real failure and must end the session with a reason.
RTSC_TEST(client_pump_returns_false_on_read_error) {
    Client c(MakeDriver(), 16, 16);
    ScriptedTransport t;
    t.next = -1;  // socket error
    std::string error;
    CHECK(!c.Pump(t, error));
    CHECK(!error.empty());
}

// Connect must ride through a bounded-wait timeout (the server has not answered
// yet) and only fail when the peer actually closes.
RTSC_TEST(client_connect_retries_past_read_timeouts) {
    Client c(MakeDriver(), 16, 16);
    ScriptedTransport t;
    t.timeout_budget = 3;  // three silent reads...
    t.next = 0;            // ...then the peer closes
    std::string error;
    CHECK(!c.Connect(t, error));
    CHECK(!error.empty());
    CHECK_EQ(t.reads, 4);  // the timeouts were retried, not fatal
}

#if defined(_WIN32)
// End-to-end proof that a connected-but-silent peer cannot stall Read(): before
// the fix the socket blocked for the 30 s SO_RCVTIMEO (freezing the UI); now it
// returns kReadTimeout within the bounded wait, and an orderly close surfaces as
// EOF (0). The 2 s bound is far below the old 30 s stall.
RTSC_TEST(client_read_is_bounded_on_a_silent_peer) {
    WSADATA wsa;
    CHECK(::WSAStartup(MAKEWORD(2, 2), &wsa) == 0);

    SOCKET listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(listener != INVALID_SOCKET);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    int addr_len = sizeof(addr);
    CHECK(::getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &addr_len) ==
          0);
    CHECK(::listen(listener, 1) == 0);

    std::string error;
    auto transport =
        rtsc::net::ConnectTcp("127.0.0.1", ntohs(addr.sin_port), error);
    CHECK(transport != nullptr);
    if (transport == nullptr) {
        ::closesocket(listener);
        ::WSACleanup();
        return;
    }

    SOCKET server = ::accept(listener, nullptr, nullptr);
    CHECK(server != INVALID_SOCKET);

    const auto t0 = std::chrono::steady_clock::now();
    uint8_t buf[64];
    const int n = transport->Read(buf, sizeof(buf));
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0)
            .count();
    CHECK_EQ(n, rtsc::net::kReadTimeout);
    CHECK(elapsed_ms < 2000);

    ::closesocket(server);
    const auto t1 = std::chrono::steady_clock::now();
    const int m = transport->Read(buf, sizeof(buf));
    const auto eof_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t1)
            .count();
    CHECK_EQ(m, 0);
    CHECK(eof_ms < 2000);

    ::closesocket(listener);
    ::WSACleanup();
}
#endif

// Without INPUT_FLAG_FASTPATH_INPUT2 the client must put the slow-path
// TS_INPUT_PDU_DATA framing on the wire ([MS-RDPBCGR] 2.2.7.1.4); a server that
// did not advertise the flag would not decode the fast-path PDU.
//
// batch452: the PDU is numEvents(2) + pad2Octets(2) + one TS_INPUT_EVENT. The
// pre-batch452 code sent the bare 12-byte event, so the server read numEvents
// from the eventHeader/type pair (0x0000 for kScancode) and silently dropped
// every slow-path key press.
RTSC_TEST(client_send_input_uses_slow_path_without_fastpath_capability) {
    Client c(MakeDriver(), 16, 16);
    c.driver().SetChannelIdsForTest(0x03EA, 1003);
    ScriptedTransport t;
    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x1E;
    std::string error;
    bool encoded = false;
    CHECK(c.SendInput(t, k, error, &encoded));
    CHECK(encoded);
    // The slow-path TS_INPUT_PDU_DATA (4 bytes of numEvents/pad followed by a
    // 12-byte TS_INPUT_EVENT whose messageType is 0x0004 and keyCode is 0x1E)
    // travels as the user_data of an MCS Send Data Request on the I/O channel.
    rtsc::proto::McsSendData sd;
    CHECK(rtsc::proto::McsSendData::parse(t.last_write.data(),
                                          t.last_write.size(), sd) ==
          rtsc::proto::Status::Ok);
    CHECK_EQ(sd.channel_id, static_cast<uint16_t>(1003));
    const auto& p = sd.user_data;
    CHECK_EQ(p.size(), static_cast<size_t>(16));
    CHECK(static_cast<uint16_t>(p[0] | (p[1] << 8)) == 1);
    CHECK(static_cast<uint16_t>(p[2] | (p[3] << 8)) == 0);
    CHECK(static_cast<uint16_t>(p[8] | (p[9] << 8)) ==
          0x0004);  // TS_KEYBOARD_EVENT
    CHECK_EQ(p[12], static_cast<uint8_t>(0x1E));  // keyCode
}

// The outbound-byte counter must reflect every PDU Client::SendPdu writes to
// the transport. It previously accumulated only in Client::Pump (the receive
// path's resposes), so an operator reading outbound_bytes_total saw 0 after
// sending input even though the wire carried it -- "input_events_sent=1,
// outbound=0" looked like the input was dropped when it was only miscounted.
RTSC_TEST(client_send_pdu_counts_outbound_bytes) {
    Client c(MakeDriver(), 16, 16);
    c.driver().SetChannelIdsForTest(0x03EA, 1003);
    ScriptedTransport t;
    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x1E;
    std::string error;
    CHECK_EQ(c.outbound_bytes_total(), static_cast<size_t>(0));
    CHECK(c.SendInput(t, k, error));
    CHECK_EQ(c.outbound_bytes_total(), t.last_write.size());
}

// batch473: the input round-trip closes on the first inbound byte after a send.
// The flags must not survive a reconnect -- an outstanding write belongs to the
// dropped session, and counting the new session's first byte as its answer would
// produce a bogus RTT that spans the disconnect. (Reconnect itself needs a full
// handshake peer, so this asserts the RTT semantics the reset protects.)
RTSC_TEST(client_rtt_closes_on_first_inbound_and_does_not_repeat) {
    Client c(MakeDriver(), 8, 8);
    CHECK(!c.has_rtt());

    c.NoteInputSent();
    // Before any inbound data the round-trip is still open.
    CHECK(!c.has_rtt());
    CHECK(c.rtt_ms() == 0.0);

    c.NoteInboundData(64);
    CHECK(c.has_rtt());
    const double first = c.rtt_ms();
    CHECK(first >= 0.0);

    // A second inbound chunk must not overwrite the closed measurement: the
    // round-trip is single-shot per send.
    c.NoteInboundData(64);
    CHECK(c.has_rtt());
    CHECK(c.rtt_ms() == first);

    // A fresh send re-arms the measurement: the latch stays set but no new inbound
    // has arrived, so the recorded value must still be the first round-trip's.
    c.NoteInputSent();
    CHECK(c.rtt_ms() == first);

    // batch473: Reconnect drops the outstanding write. Without the reset the
    // next session's first byte would be scored as this session's answer.
    c.NoteInputSent();
    c.ResetForReconnectForTest();
    CHECK(!c.has_rtt());
    CHECK(c.rtt_ms() == 0.0);
    // The new session's inbound data must not resurrect a stale measurement:
    // with has_input_pending_ cleared, no RTT is recorded.
    c.NoteInboundData(64);
    CHECK(!c.has_rtt());
}

// The rejected-PDU dump keeps the FIRST sample so a malformed slow-path PDU can
// be inspected verbatim. Across a reconnect that "first" must become the new
// session's first: otherwise the old session's bytes hide every later failure
// (the empty-check at capture time never fires again).
RTSC_TEST(client_reconnect_clears_rejected_pdu_dump) {
    Client c(MakeDriver(), 16, 16);

    // A ShareDataHeader whose pdu_type2 IS kUpdate but whose totalLength
    // disagrees with the payload size: the MCS framing parses, the graphics
    // parser rejects it as InvalidLength, and the triage does not classify it
    // as a known non-graphics PDU -- exactly the branch that captures the dump.
    auto malformed = [] {
        rtsc::proto::ByteWriter w;
        const uint16_t declared = 999;  // deliberately != actual size
        w.u16le(declared);              // totalLength (mismatched)
        w.u16le(0x0017);                // pduType: type=7 (kData), version=1
        w.u16le(0x03EA);                // pduSource
        w.u32le(0x000103EA);            // shareID
        w.u8(0);
        w.u8(0x01);
        w.u16le(0);
        w.u8(0x02);                     // pduType2 = PDUTYPE2_UPDATE
        w.u8(0);
        w.u16le(0);
        w.u16le(0x0000);                // UPDATETYPE_ORDERS
        w.u16le(0x0000);                // pad2OctetsA
        return w.take();
    }();
    const auto indication =
        rtsc::proto::McsSendData::build_indication(0x03EA, 0x03EF, malformed);
    c.ApplyInboundPduForTest(indication);
    CHECK_EQ(c.slowpath_parse_fail_count(), static_cast<size_t>(1));
    CHECK(!c.slowpath_rejected_pdu_dump().empty());

    c.ResetForReconnectForTest();
    CHECK(c.slowpath_rejected_pdu_dump().empty());
}

// The rejected-PDU sink is the per-rejection evidence channel the GUI uses to
// record raw bytes without embedding diagnostics in the library. Unlike the
// dump (first sample only) it must fire on EVERY malformed PDU, and the bytes
// it receives are the MCS user_data, not the whole TPKT frame.
RTSC_TEST(client_rejected_pdu_sink_fires_per_rejection) {
    Client c(MakeDriver(), 16, 16);
    unsigned calls = 0;
    std::vector<uint8_t> first_bytes;
    c.SetRejectedPduSink([&](const std::vector<uint8_t>& bytes) {
        ++calls;
        if (first_bytes.empty()) first_bytes = bytes;
    });

    auto malformed = [] {
        rtsc::proto::ByteWriter w;
        w.u16le(999);       // totalLength (mismatched)
        w.u16le(0x0017);    // pduType: kData, version 1
        w.u16le(0x03EA);    // pduSource
        w.u32le(0x000103EA);
        w.u8(0);
        w.u8(0x01);
        w.u16le(0);
        w.u8(0x02);         // pduType2 = kUpdate
        w.u8(0);
        w.u16le(0);
        w.u16le(0x0000);    // UPDATETYPE_ORDERS
        w.u16le(0x0000);    // pad2OctetsA
        return w.take();
    }();

    const auto indication =
        rtsc::proto::McsSendData::build_indication(0x03EA, 0x03EF, malformed);
    c.ApplyInboundPduForTest(indication);
    CHECK_EQ(calls, static_cast<unsigned>(1));

    // A second malformed PDU must also reach the sink (unlike the dump).
    c.ApplyInboundPduForTest(indication);
    CHECK_EQ(calls, static_cast<unsigned>(2));

    // The sink payload is the share data (no TPKT/X.224/MCS framing).
    CHECK_EQ(first_bytes.size(), malformed.size());
    CHECK_EQ(first_bytes[0], malformed[0]);
    CHECK_EQ(first_bytes[1], malformed[1]);
}

// batch655: a reconnect reuses the pipeline, so the primary-order parser
// state is session-scoped. [MS-RDPEGDI] 2.2.2.2.1.1.2 starts every session at
// TS_ENC_PATBLT_ORDER (0x01); a first order without TS_TYPE_CHANGE would
// otherwise be parsed as the previous session's last order type.
RTSC_TEST(client_reconnect_resets_the_order_parser_state) {
    Client c(MakeDriver(), 16, 16);
    // The old session ended on an ScrBlt: the parser keeps orderType across
    // orders within a session ([MS-RDPEGDI] 2.2.2.2.1.1.2).
    c.graphics().set_order_type_for_test(
        static_cast<uint8_t>(rtsc::proto::TS_ENC_SCRBLT_ORDER));
    CHECK_EQ(c.graphics().order_type_for_test(),
             static_cast<uint8_t>(rtsc::proto::TS_ENC_SCRBLT_ORDER));

    c.ResetForReconnectForTest();
    CHECK_EQ(c.graphics().order_type_for_test(),
             static_cast<uint8_t>(rtsc::proto::TS_ENC_PATBLT_ORDER));
}
// A reconnect replaces the whole session, so every piece of session-scoped
// graphics state must be dropped. The multi-monitor layout is one of them:
// without a reset the pipeline keeps the previous session's virtual desktop
// and per-monitor surfaces, and a new session that never sends its own Monitor
// Layout PDU would be painted onto the stale geometry.
RTSC_TEST(client_reconnect_drops_the_monitor_layout) {
    Client c(MakeDriver(), 16, 16);
    rtsc::proto::MonitorLayoutPdu layout;
    layout.monitors.resize(2);
    layout.monitors[0] = {0, 0, 15, 15, rtsc::proto::MonitorDef::kPrimary};
    layout.monitors[1] = {16, 0, 31, 15, 0};
    c.graphics().set_monitor_layout(layout.monitors);
    CHECK_EQ(c.graphics().monitor_count(), static_cast<size_t>(2));
    CHECK_EQ(c.graphics().virtual_width(), 32);

    c.ResetForReconnectForTest();
    // An empty layout is the documented single-surface path: origin (0,0) and
    // no monitor surfaces. The virtual desktop is still `surface_`, whose size
    // is owned by Demand Active / Resize -- set_monitor_layout deliberately does
    // not recreate it (see graphics.h:82-86).
    CHECK_EQ(c.graphics().monitor_count(), static_cast<size_t>(0));
    CHECK_EQ(c.graphics().origin_x(), 0);
    CHECK_EQ(c.graphics().origin_y(), 0);
    CHECK_EQ(c.graphics().virtual_width(), 32);
    CHECK_EQ(c.graphics().virtual_height(), 16);
}

// batch670: [MS-RDPBCGR] 2.2.8.1.1.1.1 -- a slow-path PDU whose totalLength is
// 0x8000 is a T.128 FlowPDU and MUST be ignored. Client::OnSessionPdu parses
// SlowPathGraphicsUpdate directly (it does not go through SessionSetupMachine), so
// without the guard here the message was counted as a malformed graphics PDU.
RTSC_TEST(client_ignores_flow_pdu_in_graphics_path) {
    Client c(MakeDriver(), 16, 16);
    // A well-formed MCS Send Data Indication wrapping a Share Data Header whose
    // totalLength is the FlowPDU marker. The body type is kUpdate, so only the
    // length check can reject it.
    rtsc::proto::ByteWriter inner;
    inner.u16le(rtsc::proto::ShareControlHeader::kFlowPduMarker);
    inner.u16le(0x0017);   // pduType: Data, version 1
    inner.u16le(0x03EA);   // pduSource
    inner.u32le(0x000103EA);  // shareID
    inner.u8(0);
    inner.u8(0x01);
    inner.u16le(0);        // uncompressedLength
    inner.u8(static_cast<uint8_t>(rtsc::proto::ShareDataPduType::kUpdate));
    inner.u8(0);
    inner.u16le(0);
    const std::vector<uint8_t> indication =
        rtsc::proto::McsSendData::build_indication(0x03EA, 0x03EF, inner.take());
    c.ApplyInboundPduForTest(indication);
    CHECK_EQ(c.slowpath_parse_fail_count(), static_cast<size_t>(0));
    CHECK_EQ(c.slowpath_nongraphics_count(), static_cast<size_t>(0));
    CHECK_EQ(c.slowpath_update_count(), static_cast<size_t>(0));
}

// [MS-RDPBCGR] 2.2.12.1 / 3.2.5.12.1: the server's optional Monitor Layout PDU
// carries the session monitor layout, and the client builds its multi-surface
// pipeline from it. The Client recorded the layout in the session machine but
// never handed it to GraphicsPipeline -- the only call site was the GUI's
// start-up path, so the pipeline stayed single-surface for the whole session and
// a Deactivation-Reactivation that changed the layout left stale monitor
// surfaces (monitor_surfaces_ keeps the previous session's sizes).
RTSC_TEST(client_applies_the_monitor_layout_to_the_graphics_pipeline) {
    Client c(MakeDriver(), 8, 8);
    CHECK_EQ(c.graphics().monitor_count(), static_cast<size_t>(0));

    // A two-monitor layout: a 4x4 primary at the origin and a 4x4 to its right,
    // so the virtual desktop is 8x4.
    rtsc::proto::MonitorLayoutPdu layout;
    layout.monitors.resize(2);
    layout.monitors[0] = {0, 0, 3, 3, rtsc::proto::MonitorDef::kPrimary};
    layout.monitors[1] = {4, 0, 7, 3, 0};

    // The complete slow-path data PDU the Pump path delivers.
    const auto share = rtsc::proto::BuildSlowPathDataPdu(
        0x03EA, 0x000103EAu, 0x01,
        rtsc::proto::ShareDataPduType::kMonitorLayout, layout.encode_body());
    const auto indication = rtsc::proto::McsSendData::build_indication(
        0x03EA, static_cast<uint16_t>(0x03EA), share);
    c.ApplyInboundPduForTest(indication);

    // The layout reached the pipeline rather than being counted as a
    // non-graphics PDU.
    CHECK_EQ(c.slowpath_nongraphics_count(), static_cast<size_t>(0));
    CHECK_EQ(c.graphics().monitor_count(), static_cast<size_t>(2));
    CHECK_EQ(c.graphics().virtual_width(), 8);
    CHECK_EQ(c.graphics().virtual_height(), 4);
}

// [MS-RDPBCGR] 2.2.8.1.1.1.2 / 2.2.12.1: totalLength is the authoritative size
// of a share data PDU. The Monitor Layout branch must enforce it, exactly as
// SlowPathGraphicsUpdate::parse (output.cpp:269) and MonitorLayoutPdu::parse
// (multimon.cpp:151) do for their own payloads -- otherwise the layout comes from
// bytes outside the declared PDU and the MCS payload is left desynchronised.
RTSC_TEST(client_ignores_monitor_layout_with_a_mismatched_total_length) {
    Client c(MakeDriver(), 8, 8);

    // A two-monitor body: 4x4 primary at the origin + 4x4 to its right.
    rtsc::proto::MonitorLayoutPdu layout;
    layout.monitors.resize(2);
    layout.monitors[0] = {0, 0, 3, 3, rtsc::proto::MonitorDef::kPrimary};
    layout.monitors[1] = {4, 0, 7, 3, 0};

    const auto share = rtsc::proto::BuildSlowPathDataPdu(
        0x03EA, 0x000103EAu, 0x01,
        rtsc::proto::ShareDataPduType::kMonitorLayout, layout.encode_body());
    // Rewrite totalLength to a value that disagrees with the delivered bytes.
    // [0..1] of the share data PDU are the ShareControlHeader's totalLength.
    const_cast<uint8_t&>(share[0]) =
        static_cast<uint8_t>((share.size() - 1) & 0xFF);
    const_cast<uint8_t&>(share[1]) =
        static_cast<uint8_t>(((share.size() - 1) >> 8) & 0xFF);
    CHECK(static_cast<size_t>(share[0] | (share[1] << 8)) != share.size());

    const auto indication = rtsc::proto::McsSendData::build_indication(
        0x03EA, static_cast<uint16_t>(0x03EA), share);
    c.ApplyInboundPduForTest(indication);

    // Ignored entirely: not applied to the pipeline and not counted as
    // malformed bytes. It is still a well-formed known-type share PDU, so it
    // lands in the non-graphics bucket exactly like any other decoration
    // (same policy as SessionSetupMachine::HandleSharePdu, session_setup.cpp:553).
    CHECK_EQ(c.graphics().monitor_count(), static_cast<size_t>(0));
    CHECK_EQ(c.slowpath_nongraphics_count(), static_cast<size_t>(1));
    CHECK_EQ(c.slowpath_parse_fail_count(), static_cast<size_t>(0));
}

// [MS-RDPBCGR] 3.2.5.2: the receiver MUST examine the shareDataHeader for the
// compression usage information, and if the data following the header is
// compressed it MUST be decompressed before being processed. A Monitor Layout
// PDU that declares a compressed payload but is parsed as raw bytes would
// install a layout built from the compressed stream.
RTSC_TEST(client_ignores_monitor_layout_declaring_a_compressed_payload) {
    Client c(MakeDriver(), 8, 8);

    rtsc::proto::MonitorLayoutPdu layout;
    layout.monitors.resize(2);
    layout.monitors[0] = {0, 0, 3, 3, rtsc::proto::MonitorDef::kPrimary};
    layout.monitors[1] = {4, 0, 7, 3, 0};

    const auto share = rtsc::proto::BuildSlowPathDataPdu(
        0x03EA, 0x000103EAu, 0x01,
        rtsc::proto::ShareDataPduType::kMonitorLayout, layout.encode_body());
    // compressedType sits at offset 15 of the share data PDU (after the 6-byte
    // share control header, 4-byte shareID, pad1, streamID and 2-byte
    // uncompressedLength).
    CHECK_EQ(static_cast<size_t>(share[15]), static_cast<size_t>(0));
    const_cast<uint8_t&>(share[15]) = 0x22;
    CHECK_EQ(static_cast<size_t>(share[15]), static_cast<size_t>(0x22));

    const auto indication = rtsc::proto::McsSendData::build_indication(
        0x03EA, static_cast<uint16_t>(0x03EA), share);
    c.ApplyInboundPduForTest(indication);

    // Not applied: the body cannot be trusted while the payload is declared
    // compressed. It stays a known-type share PDU, so the non-graphics bucket
    // (not malformed, not silently dropped).
    CHECK_EQ(c.graphics().monitor_count(), static_cast<size_t>(0));
    CHECK_EQ(c.slowpath_nongraphics_count(), static_cast<size_t>(1));
    CHECK_EQ(c.slowpath_parse_fail_count(), static_cast<size_t>(0));
}

// A reconnect replaces the whole session, and the ClearCodec sequence counter is
// session-scoped too ([MS-RDPEGFX] 2.2.4.1: each ClearCodec message carries the
// previous seqNumber + 1). The RDPGFX channel is reset by the front-end, but this
// pipeline belongs to the Client and a front-end that does not re-arm it would
// otherwise reject the new session's first stream (its seqNumber follows the
// server's fresh stream, not the old pipeline value) and the picture stays empty.
RTSC_TEST(client_reconnect_restarts_the_clearcodec_sequence) {
    Client c(MakeDriver(), 8, 8);
    const uint8_t seq0[18] = {0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
                              0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                              0x00, 0x00, 0x00, 0x00, 0xFF, 0x02};
    auto send = [&c](const uint8_t* data, size_t size) {
        rtsc::proto::RdpGfxWireToSurface1 p;
        p.surface_id = 0;  // primary surface
        p.codec_id = rtsc::proto::RdpGfxCodecId::kClearCodec;
        p.pixel_format = 0x20;
        p.dest_rect = {0, 0, 2, 1};
        p.bitmap_data_length = static_cast<uint32_t>(size);
        p.bitmap_data = data;
        return c.graphics().ApplyRdpGfxWireToSurface(p);
    };
    CHECK_EQ(send(seq0, sizeof(seq0)), 1);  // the old session consumed seqNumber 0

    c.ResetForReconnectForTest();

    // A fresh sequence does not have to start at 0 ([MS-RDPEGFX] 2.2.4.1 gives
    // the "first message is 0" contract only for the initial state), so 0x40 must
    // be accepted as the new session's first stream. It can only be accepted when
    // the counter was dropped rather than kept.
    uint8_t arbitrary[18];
    std::memcpy(arbitrary, seq0, sizeof(seq0));
    arbitrary[1] = 0x40;
    CHECK_EQ(send(arbitrary, sizeof(arbitrary)), 1);
}

// The same reset must drop the RDPGFX session ADM elements, not just the
// ClearCodec counter: an offscreen surface / output mapping / window mapping /
// deleted encoding context that survived would let a later PDU of the new
// session address state the new server never created.
RTSC_TEST(client_reconnect_drops_the_rdpgfx_session_adm_elements) {
    Client c(MakeDriver(), 8, 8);
    rtsc::proto::RdpGfxCreateSurface create;
    create.surface_id = 7;
    create.width = 4;
    create.height = 4;
    create.pixel_format = 0x20;
    c.graphics().ApplyRdpGfxCreateSurface(create);
    rtsc::proto::RdpGfxMapSurfaceToOutput map_out;
    map_out.surface_id = 7;
    map_out.output_origin_x = 0;
    map_out.output_origin_y = 0;
    CHECK(c.graphics().ApplyRdpGfxMapSurfaceToOutput(map_out));
    CHECK_EQ(c.graphics().output_surface_id(), static_cast<uint16_t>(7));
    rtsc::proto::RdpGfxMapSurfaceToWindow map_win;
    map_win.surface_id = 7;
    map_win.window_id = 0xAA55ull;
    map_win.mapped_width = 4;
    map_win.mapped_height = 4;
    CHECK(c.graphics().ApplyRdpGfxMapSurfaceToWindow(map_win));
    CHECK_EQ(c.graphics().window_mapping_count(), static_cast<size_t>(1));

    c.ResetForReconnectForTest();

    // The Graphics Output Buffer mapping and the Surface to Window Mapping are
    // empty again ([MS-RDPEGFX] 3.3.5.14 initial state).
    CHECK_EQ(c.graphics().output_surface_id(), static_cast<uint16_t>(0));
    CHECK_EQ(c.graphics().window_mapping_count(), static_cast<size_t>(0));
}

// The ClearCodec storages are channel-session state too: a VBAR_CACHE_HIT /
// GLYPH_HIT implies the entry was stored in THIS session ([MS-RDPEGFX]
// 2.2.4.1). A reconnect rebuilds the RDPGFX channel, so an entry left "used"
// would let the new session replay the old one's pixels.
RTSC_TEST(client_reconnect_drops_the_clearcodec_storages) {
    Client c(MakeDriver(), 8, 8);
    // Store a glyph with GLYPH_INDEX only, so the hit below is replayable.
    const uint8_t store[20] = {
        0x01, 0x00,                          // flags, seq
        0x05, 0x00,                          // glyphIndex = 5
        0x04, 0x00, 0x00, 0x00,              // residualByteCount = 4
        0x00, 0x00, 0x00, 0x00,              // bandsByteCount = 0
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00, 0xFF, 0x01               // B,G,R,run = red x1
    };
    auto send = [&c](const uint8_t* data, size_t size) {
        rtsc::proto::RdpGfxWireToSurface1 p;
        p.surface_id = 0;
        p.codec_id = rtsc::proto::RdpGfxCodecId::kClearCodec;
        p.pixel_format = 0x20;
        p.dest_rect = {0, 0, 1, 1};
        p.bitmap_data_length = static_cast<uint32_t>(size);
        p.bitmap_data = data;
        return c.graphics().ApplyRdpGfxWireToSurface(p);
    };
    CHECK_EQ(send(store, sizeof(store)), 1);

    c.ResetForReconnectForTest();

    // A V-Bar cache hit must also be refused: the entry it names was stored by
    // the previous session, and the cursor reset of CLEARCODEC_FLAG_CACHE_RESET
    // is not enough (an entry left "used" answers a hit this session never made).
    const uint8_t vbar_hit[27] = {
        0x00, 0x00,                          // flags, seq
        0x00, 0x00, 0x00, 0x00,              // residualByteCount = 0
        0x0D, 0x00, 0x00, 0x00,              // bandsByteCount = 13
        0x00, 0x00, 0x00, 0x00,              // subcodecByteCount = 0
        0x00, 0x00,                          // xStart = 0
        0x00, 0x00,                          // xEnd = 0
        0x00, 0x00,                          // yStart = 0
        0x01, 0x00,                          // yEnd = 1
        0x00, 0x00, 0x00,                    // bkg B,G,R = 0,0,0
        0x00, 0x80                           // vBar header = VBAR_CACHE_HIT idx 0
    };
    rtsc::proto::RdpGfxWireToSurface1 vh;
    vh.surface_id = 0;
    vh.codec_id = rtsc::proto::RdpGfxCodecId::kClearCodec;
    vh.pixel_format = 0x20;
    vh.dest_rect = {0, 0, 1, 2};
    vh.bitmap_data_length = sizeof(vbar_hit);
    vh.bitmap_data = vbar_hit;
    CHECK_EQ(c.graphics().ApplyRdpGfxWireToSurface(vh), 0);

    const uint8_t hit[4] = {
        0x03, 0x00,  // flags = GLYPH_INDEX | GLYPH_HIT
        0x05, 0x00   // glyphIndex = 5
    };
    CHECK_EQ(send(hit, sizeof(hit)), 0);
}

// batch991: a frame arrives as several PDUs. The server tiles a 1280x1024 frame
// into <=16 KB bands (server.cpp SendFrame), one TS_GRAPHICS_UPDATE each, and
// the render loop used to pump exactly ONE read per iteration -- so one frame
// took dozens of iterations and every iteration with data rendered and
// presented, showing the bands in sequence (the horizontal tear of a game
// without vertical sync, worst while dragging a window inside the session).
//
// PumpDrain reads until the transport is momentarily empty, so a frame that is
// already in the socket is fully decoded before the loop renders it.
RTSC_TEST(client_pump_drain_reads_until_the_socket_is_empty) {
    // The drain is a loop over Pump: it keeps reading while each read carries
    // data and stops on the first bounded-wait timeout. These cases pin that
    // shape without a full handshake, because Pump's read direction is what the
    // boundary is about (OnData parses nothing here: the peer is silent).
    class CountingTransport final : public rtsc::net::Transport {
     public:
        int reads = 0;
        int Read(uint8_t*, size_t) override {
            ++reads;
            return rtsc::net::kReadTimeout;
        }
        bool Write(const uint8_t*, size_t) override { return true; }
        void Close() override {}
    };

    Client c(MakeDriver(), 8, 8);
    std::string error;

    // Empty socket: exactly one read, nothing applied.
    CountingTransport empty;
    CHECK_EQ(c.PumpDrain(empty, error, nullptr, 64), 0);
    CHECK(error.empty());
    CHECK_EQ(empty.reads, 1);

    // max_reads <= 0 performs no I/O.
    CountingTransport none;
    CHECK_EQ(c.PumpDrain(none, error, nullptr, 0), 0);
    CHECK_EQ(none.reads, 0);

    // A disconnect is reported as -1 with a reason, not as "nothing queued".
    class DeadTransport final : public rtsc::net::Transport {
     public:
        int Read(uint8_t*, size_t) override { return -1; }
        bool Write(const uint8_t*, size_t) override { return true; }
        void Close() override {}
    };
    DeadTransport dead;
    std::string dead_error;
    CHECK_EQ(c.PumpDrain(dead, dead_error, nullptr, 64), -1);
    CHECK(!dead_error.empty());
}

// A drain that stops on the read budget -- not on a quiet socket -- has NOT
// seen the whole picture. The caller must be told, because presenting then
// shows a half-updated desktop: the same horizontal tear, just with a bigger
// budget. `reached_idle` is that signal.
RTSC_TEST(client_pump_drain_reports_whether_it_reached_idle) {
    // A peer that always has data: every Read returns one byte, so the loop can
    // only end on the budget.
    class AlwaysDataTransport final : public rtsc::net::Transport {
     public:
        int reads = 0;
        int Read(uint8_t* buf, size_t size) override {
            ++reads;
            if (size == 0) return 0;
            buf[0] = 0;
            return 1;
        }
        bool Write(const uint8_t*, size_t) override { return true; }
        void Close() override {}
    };
    // A peer that has data for the first N reads and then goes quiet.
    class BurstThenIdleTransport final : public rtsc::net::Transport {
     public:
        explicit BurstThenIdleTransport(int burst) : remaining(burst) {}
        int remaining = 0;
        int reads = 0;
        int Read(uint8_t* buf, size_t size) override {
            ++reads;
            if (remaining <= 0) return rtsc::net::kReadTimeout;
            --remaining;
            if (size == 0) return 0;
            buf[0] = 0;
            return 1;
        }
        bool Write(const uint8_t*, size_t) override { return true; }
        void Close() override {}
    };

    Client c(MakeDriver(), 8, 8);
    // Emit the X.224 Connection Request so the driver is in the plaintext
    // buffering phase. Without it, any inbound byte is treated as post-handshake
    // data with no security layer and fails, which would make these cases test
    // the handshake instead of the drain boundary.
    c.driver().Start();
    std::string error;
    AlwaysDataTransport busy;
    bool busy_idle = true;
    CHECK_EQ(c.PumpDrain(busy, error, &busy_idle, 4), 4);
    CHECK_EQ(busy.reads, 4);
    CHECK(!busy_idle);

    // A quiet socket: idle, and the report must say so.
    BurstThenIdleTransport quiet(0);
    bool quiet_idle = false;
    CHECK_EQ(c.PumpDrain(quiet, error, &quiet_idle), 0);
    CHECK(quiet_idle);

    // A burst that fits inside the budget: the loop stops on the timeout, so the
    // picture is whole and the report must say so.
    BurstThenIdleTransport burst(3);
    bool burst_idle = false;
    CHECK_EQ(c.PumpDrain(burst, error, &burst_idle), 3);
    CHECK(burst_idle);

    // A burst larger than the budget: still data queued, so NOT idle even
    // though the loop read a full window of it.
    BurstThenIdleTransport overlong(9);
    bool overlong_idle = true;
    CHECK_EQ(c.PumpDrain(overlong, error, &overlong_idle, 4), 4);
    CHECK(!overlong_idle);

    // The out-parameter is optional: existing callers that only want the count
    // keep working unchanged.
    BurstThenIdleTransport optional(3);
    CHECK_EQ(c.PumpDrain(optional, error), 3);
}

// A server that streams graphics continuously keeps every Read carrying data,
// so the drain only ever ends on its read budget -- and a large budget (the
// full-surface frame allowance, up to 8192 reads) can take hundreds of
// milliseconds of decoding before the render loop's message pump runs again.
// During that time the Win32 window dispatches nothing: menus, clicks and
// keystrokes queue up behind the decode and the window looks frozen. The
// time budget bounds one drain's wall clock; the caller passes one so the UI
// thread regains control at a fixed cadence regardless of how fast the peer
// streams.
RTSC_TEST(client_pump_drain_stops_on_time_budget) {
    class SlowAlwaysDataTransport final : public rtsc::net::Transport {
     public:
        int reads = 0;
        int Read(uint8_t* buf, size_t size) override {
            ++reads;
            Sleep(5);
            if (size == 0) return 0;
            buf[0] = 0;
            return 1;
        }
        bool Write(const uint8_t*, size_t) override { return true; }
        void Close() override {}
    };

    Client c(MakeDriver(), 8, 8);
    c.driver().Start();
    std::string error;
    SlowAlwaysDataTransport slow;
    bool idle = true;
    // 6 reads at 5 ms each = ~30 ms of drain; the 12 ms budget must cut in
    // well before the read budget (1024) is exhausted. The exact count varies
    // under scheduler load (Sleep(5) overshoots), so we only pin it: nonzero,
    // far below the read budget, and not idle (the peer is still busy).
    const int pumped = c.PumpDrain(slow, error, &idle, 1024, 12);
    CHECK(pumped >= 1);
    CHECK(pumped <= 4);
    CHECK(slow.reads >= 1);
    CHECK(slow.reads <= 6);
    CHECK(!idle);
}

int main() { return ::rtsc::test::run_all("rtsc_client_tests"); }
