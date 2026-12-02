// Tests for the RDPGFX dynamic virtual channel client, driven through a real
// DrdynvcClient with an in-memory transport.

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpgfx_client.h"
#include "rtsc/proto/drdynvc.h"
#include "rtsc/proto/rdpgfx.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

using rtsc::channel::DrdynvcClient;
using rtsc::channel::RdpGfxClient;
using rtsc::proto::RdpGfxCodecId;
using rtsc::proto::Status;

struct CapturedSend {
    std::vector<std::vector<uint8_t>> chunks;
    void Add(const std::vector<uint8_t>& c) { chunks.push_back(c); }
};

// Records every WIRE_TO_SURFACE PDU delivered by the client.
struct CapturedWire {
    std::vector<rtsc::proto::RdpGfxWireToSurface1> v1;
    std::vector<rtsc::proto::RdpGfxWireToSurface2> v2;
    void OnWireToSurface(const rtsc::proto::RdpGfxWireToSurface1& w) {
        first_bytes.push_back(w.bitmap_data != nullptr && w.bitmap_data_length > 0
                                  ? w.bitmap_data[0]
                                  : 0);
        v1.push_back(w);
    }
    void OnWireToSurface(const rtsc::proto::RdpGfxWireToSurface2& w) {
        first_bytes2.push_back(w.bitmap_data != nullptr && w.bitmap_data_length > 0
                                   ? w.bitmap_data[0]
                                   : 0);
        v2.push_back(w);
    }
    std::vector<uint8_t> first_bytes;
    std::vector<uint8_t> first_bytes2;
};

void FeedDvc(DrdynvcClient& t, const std::vector<uint8_t>& dvc_pdu) {
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(dvc_pdu)) {
        t.OnChannelData(chunk.data(), chunk.size());
    }
}

// Extracts the RDPGFX payload from a sent DYNVC_DATA chunk.
std::vector<uint8_t> DvcPayload(const std::vector<uint8_t>& chunk) {
    rtsc::proto::DynvcPdu pdu;
    const Status s = rtsc::proto::DynvcPdu::parse(
        chunk.data() + rtsc::proto::ChannelPduHeader::kSize,
        chunk.size() - rtsc::proto::ChannelPduHeader::kSize, pdu);
    CHECK(s == Status::Ok);
    return pdu.data;
}

// A CAPS_CONFIRM PDU advertising one VERSION8 set with the THINCLIENT flag.
std::vector<uint8_t> CapsConfirmPdu(uint32_t version, uint32_t flags) {
    std::vector<uint8_t> pdu = {0x13, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00};
    auto push32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v & 0xFF));
        pdu.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        pdu.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        pdu.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    };
    push32(version);
    push32(4);
    push32(flags);
    return pdu;
}

// Completes the DVC caps exchange on the wire (DYNVC_CAPS VERSION1): the
// transport answers with DYNVC_CAPS_RSP and RdpGfxClient fires its deferred
// channel creation ([MS-RDPEDYC] 2.2.1 / 2.2.2).
void FeedDvcCaps(DrdynvcClient& transport) {
    FeedDvc(transport, {0x50, 0x00, 0x01, 0x00});
}

// 批378: the client no longer issues a DVC CREATE_REQ. The Graphics channel
// is opened BY THE SERVER ([MS-RDPEDYC] 2.2.2.1) only after the DVC caps
// exchange, so the client's CREATE_REQ deferral is gone: Start() adopts no
// channel and no PDU of its own goes out beyond the caps response.
//
// The DYNVC_CREATE_REQ the Windows server sends to open the Graphics channel
// ([MS-RDPEDYC] 2.2.2.1): Cmd=1, cbId=0, ChannelId, null-terminated name.
std::vector<uint8_t> ServerGraphicsCreateReq(uint32_t channel_id) {
    std::vector<uint8_t> req = {0x10, static_cast<uint8_t>(channel_id)};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    return req;
}

void MakeReady(DrdynvcClient& transport, RdpGfxClient& client) {
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1)));
    CHECK(client.ready());
}

}  // namespace

// The client no longer opens its own channel (批378): it defers to the
// server-initiated flow. After the caps exchange completes the client has
// adopted nothing yet, so no PDU has gone out but the caps response.
RTSC_TEST(rdpgfx_client_opens_channel_on_start) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK(!client.ready());
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(0));

    FeedDvcCaps(transport);
    // Only the DYNVC_CAPS_RSP went out; the channel is adopted by the server's
    // CREATE_REQ, not by a client CREATE_REQ.
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(1));
}

// A server-initiated Graphics channel makes the client adopt the server-chosen
// id and send CAPS_ADVERTISE. The advertise PDU carries the full ten-capset
// list ([MS-RDPEGFX] 3.3.5.18): 8 header + 2 count + 9*12 + 1*24 (V101) = 142.
RTSC_TEST(rdpgfx_client_advertises_after_create) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    std::vector<uint8_t> req = {0x10, 7};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    FeedDvc(transport, req);
    CHECK(client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(7));
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));
    // Caps response, the create response to the server's CREATE_REQ, and the
    // CAPS_ADVERTISE itself.
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(3));
    const std::vector<uint8_t> pdu = DvcPayload(cap.chunks.back());
    CHECK_EQ(pdu.size(), static_cast<size_t>(142));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x12));
    CHECK_EQ(pdu[1], static_cast<uint8_t>(0x00));
}

RTSC_TEST(rdpgfx_client_reports_caps_advertise_send_failure_after_server_create) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    unsigned sends = 0;
    transport.SetReliableSendFn([&](const std::vector<uint8_t>&) {
        return ++sends == 1;  // accept CREATE_RSP, reject CAPS_ADVERTISE
    });

    FeedDvc(transport, ServerGraphicsCreateReq(7));

    CHECK(client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(7));
    CHECK(client.transport_send_failed());
    CHECK_EQ(client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(0));
    CHECK(!client.ready());
}

RTSC_TEST(rdpgfx_client_confirm_enables_ready) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK(client.ready());
    CHECK(client.channel_opened());
    CHECK_EQ(client.caps().version, static_cast<uint32_t>(0x00080004));
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(1));
}

RTSC_TEST(rdpgfx_client_rejects_malformed_confirm) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kCreate, 0,
                           client.channel_id(), {0, 0, 0, 0}));
    // CAPS_ADVERTISE cmdId instead of CAPS_CONFIRM: must not turn ready.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(),
                           rtsc::proto::WriteRdpGfxCapsAdvertise()));
    CHECK(!client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(0));
}

RTSC_TEST(rdpgfx_client_close_resets_ready) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kClose, 0,
                           client.channel_id(), {}));
    CHECK(!client.ready());
    CHECK(!client.channel_opened());
    CHECK_EQ(client.caps().version, static_cast<uint32_t>(0));
}

// A server-initiated channel close must drop the per-session frame state too.
// Otherwise a stale `frame_open_` / `current_frame_id_` from the dead session
// survives into the next one: an END_FRAME arriving on the new channel before
// any START_FRAME would be matched against the old id and wrongly counted.
RTSC_TEST(rdpgfx_client_close_resets_frame_state) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    // Open a frame (START_FRAME), so frame state is non-default.
    const std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                        0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), start));
    CHECK(client.frame_open());
    CHECK_EQ(client.current_frame_id(), static_cast<uint32_t>(5));

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kClose, 0,
                           client.channel_id(), {}));
    CHECK(!client.frame_open());
    CHECK_EQ(client.current_frame_id(), static_cast<uint32_t>(0));
}

// The frame counters are per-session too. OnChannelClosed already drops
// frame_open_/current_frame_id_ for exactly that reason, but it left
// last_frame_id_/total_frames_decoded_ behind, so the next session started
// from the previous one's totals (Reset() and ResendCapsAdvertise() both
// restart them).
RTSC_TEST(rdpgfx_client_close_restarts_frame_counters) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    const std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                        0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), start));
    const std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                    0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(5));

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kClose, 0,
                           client.channel_id(), {}));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(0));
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(0));
}

// A reconciled graphics payload may carry several PDUs back to back: the
// transport hands over one reassembled buffer, and each RDPGFX_HEADER carries
// its own pduLength. Dispatching only the first PDU silently drops every frame
// after it, so a START/END pair sent in one buffer never completes.
RTSC_TEST(rdpgfx_client_dispatches_every_pdu_in_one_buffer) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    std::vector<uint8_t> both = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    const std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                      0x05, 0x00, 0x00, 0x00};
    both.insert(both.end(), end.begin(), end.end());

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), both));
    CHECK(!client.frame_open());
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(5));
}

// After a reconnect the dynamic channel is gone. Reset() must drop the old
// caps and channel id; the server re-initiates the Graphics channel on the
// new DVC session (批378: no client CREATE_REQ).
RTSC_TEST(rdpgfx_client_reset_allows_a_second_channel) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK(client.ready());
    const uint32_t first_id = client.channel_id();
    CHECK(first_id != 0);

    client.Reset();
    CHECK(!client.ready());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));

    transport.Reset();
    cap.chunks.clear();
    CHECK(client.Start());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(0));
    FeedDvcCaps(transport);
    // The server opens the Graphics channel on the new DVC session.
    std::vector<uint8_t> req = {0x10, 7};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    FeedDvc(transport, req);
    CHECK(client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(7));
}

// Reset() is the per-session boundary for every counter this class exposes.
// advertise_count_ is one of them: it must restart with the new session like
// confirm_count_/frame_acknowledge_count_ already do, otherwise the post-
// reconnect total mixes two sessions.
RTSC_TEST(rdpgfx_client_reset_clears_advertise_count) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));

    client.Reset();
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 2.2.1.5: pduLength MUST agree with the amount of data read from
// the channel. A PDU that claims more bytes than the buffer holds must be
// rejected whole: dispatching it would hand the parser a truncated body, and
// walking past the end would read into whatever follows.
RTSC_TEST(rdpgfx_client_rejects_pdu_length_beyond_the_buffer) {
    struct Counter final {
        unsigned starts = 0;
    } counter;
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_start_frame_callback(
        [&](const rtsc::proto::RdpGfxStartFrame&) { ++counter.starts; });
    MakeReady(transport, client);

    // START_FRAME that declares 0x40 bytes but carries only 16.
    const std::vector<uint8_t> pdu = {0x0B, 0x00, 0x00, 0x00,
                                      0x40, 0x00, 0x00, 0x00,
                                      0x00, 0x00, 0x00, 0x00,
                                      0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(counter.starts, static_cast<unsigned>(0));
    CHECK(!client.frame_open());
}

RTSC_TEST(rdpgfx_client_ignores_other_channels) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    // Data on a different channel id must be ignored.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 999,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1)));
    CHECK(!client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(0));
}

// A WIRE_TO_SURFACE_1 PDU must reach the callback after caps are confirmed.
RTSC_TEST(rdpgfx_client_delivers_wire_to_surface1) {
    CapturedSend cap;
    CapturedWire wire;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);

    // header(8) + surfaceId(2) + codecId(2) + pixelFormat(1) + destRect(8) +
    // bitmapDataLength(4) + bitmapData(4) = 29.
    std::vector<uint8_t> pdu = {0x01, 0x00, 0x00, 0x00, 0x1D, 0x00, 0x00, 0x00,
                                0x05, 0x00, 0x03, 0x00, 0x20, 0x0A, 0x00, 0x14,
                                0x00, 0x1E, 0x00, 0x28, 0x00, 0x04, 0x00, 0x00,
                                0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(1));
    CHECK_EQ(wire.v1[0].surface_id, static_cast<uint16_t>(5));
    CHECK(static_cast<uint16_t>(wire.v1[0].codec_id) ==
          static_cast<uint16_t>(RdpGfxCodecId::kCaVideo));
    CHECK_EQ(wire.v1[0].dest_rect.left, static_cast<uint16_t>(10));
    CHECK_EQ(wire.v1[0].dest_rect.bottom, static_cast<uint16_t>(40));
    CHECK_EQ(wire.v1[0].bitmap_data_length, static_cast<uint32_t>(4));
    CHECK_EQ(wire.first_bytes.size(), static_cast<size_t>(1));
    CHECK_EQ(wire.first_bytes[0], static_cast<uint8_t>(0xDE));
}

// A WIRE_TO_SURFACE_2 PDU must reach the callback.
RTSC_TEST(rdpgfx_client_delivers_wire_to_surface2) {
    CapturedSend cap;
    CapturedWire wire;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_wire2_callback([&](const rtsc::proto::RdpGfxWireToSurface2& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);

    // header(8) + surfaceId(2) + codecId(2) + codecContextId(4) + pixelFormat(1)
    // + bitmapDataLength(4) + bitmapData(4) = 25.
    std::vector<uint8_t> pdu = {0x02, 0x00, 0x00, 0x00, 0x19, 0x00, 0x00, 0x00,
                                0x07, 0x00, 0x09, 0x00, 0x0D, 0x00, 0x00, 0x00,
                                0x21, 0x04, 0x00, 0x00, 0x00, 0xCA, 0xFE, 0xBA,
                                0xBE};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(wire.v2.size(), static_cast<size_t>(1));
    CHECK_EQ(wire.v2[0].surface_id, static_cast<uint16_t>(7));
    CHECK(static_cast<uint16_t>(wire.v2[0].codec_id) ==
          static_cast<uint16_t>(RdpGfxCodecId::kCaprogressive));
    CHECK_EQ(wire.v2[0].codec_context_id, static_cast<uint32_t>(13));
    CHECK_EQ(wire.v2[0].bitmap_data_length, static_cast<uint32_t>(4));
    CHECK_EQ(wire.first_bytes2.size(), static_cast<size_t>(1));
    CHECK_EQ(wire.first_bytes2[0], static_cast<uint8_t>(0xCA));
}

// A malformed WIRE_TO_SURFACE PDU must be dropped without reaching the callback.
RTSC_TEST(rdpgfx_client_drops_malformed_wire) {
    CapturedSend cap;
    CapturedWire wire;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);
    // Truncated WIRE_TO_SURFACE_1: only 10 bytes.
    const std::vector<uint8_t> pdu = {0x01, 0x00, 0x00, 0x00, 0x1D, 0x00,
                                      0x00, 0x00, 0x05, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(0));
}

// A FRAME_ACKNOWLEDGE PDU must be sent on the channel after caps are confirmed.
RTSC_TEST(rdpgfx_client_sends_frame_acknowledge) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK(client.SendFrameAcknowledge(0, 5, 1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));
    // The last sent chunk is the FRAME_ACKNOWLEDGE PDU.
    CHECK(cap.chunks.size() >= static_cast<size_t>(1));
    const std::vector<uint8_t> pdu = DvcPayload(cap.chunks.back());
    CHECK_EQ(pdu.size(), static_cast<size_t>(20));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x0D));  // FRAMEACKNOWLEDGE
    CHECK_EQ(pdu[1], static_cast<uint8_t>(0x00));
    CHECK_EQ(pdu[4], static_cast<uint8_t>(20));    // pduLength = 20
}

RTSC_TEST(rdpgfx_client_reports_end_frame_acknowledge_send_failure) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    transport.SetReliableSendFn(
        [](const std::vector<uint8_t>&) { return false; });
    const std::vector<uint8_t> end = {
        0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
        0x05, 0x00, 0x00, 0x00};

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));

    CHECK(client.transport_send_failed());
    CHECK_EQ(client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(5));
}

RTSC_TEST(rdpgfx_client_frame_acknowledge_before_open_fails) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    // Channel not open yet: the send must fail without handing to the transport.
    CHECK(!client.SendFrameAcknowledge(0, 5, 1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));
}

// A CACHE_IMPORT_OFFER PDU must be sent on the channel after caps are confirmed.
RTSC_TEST(rdpgfx_client_sends_cache_import_offer) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries = {
        {0x8877665544332211ull, 4096},
    };
    CHECK(client.SendCacheImportOffer(entries));
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(1));
    CHECK(cap.chunks.size() >= static_cast<size_t>(1));
    const std::vector<uint8_t> pdu = DvcPayload(cap.chunks.back());
    CHECK_EQ(pdu.size(), static_cast<size_t>(22));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x10));  // CACHEIMPORTOFFER
    CHECK_EQ(pdu[4], static_cast<uint8_t>(22));    // pduLength = 22
    CHECK_EQ(pdu[8], static_cast<uint8_t>(1));     // cacheEntriesCount = 1
}

// cacheEntriesCount is a u16, so an entry list past 65535 cannot be encoded. The
// encoder returns an empty vector; sending that as a DYNVC_DATA payload would put
// a zero-length graphics PDU on the wire while reporting success.
RTSC_TEST(rdpgfx_client_cache_import_offer_too_large_for_the_wire_fails) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    const size_t before = cap.chunks.size();
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> too_many(
        0x10000, rtsc::proto::RdpGfxCacheEntryMetadata{1, 1});
    CHECK(!client.SendCacheImportOffer(too_many));
    CHECK_EQ(cap.chunks.size(), before);
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(0));
}

RTSC_TEST(rdpgfx_client_cache_import_offer_before_open_fails) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(!client.SendCacheImportOffer({}));
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(0));
}

// A QOE_FRAME_ACKNOWLEDGE PDU must be sent on the channel after caps are
// confirmed.
RTSC_TEST(rdpgfx_client_sends_qoe_frame_acknowledge) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK(client.SendQoeFrameAcknowledge(5, 1234, 12, 34));
    CHECK_EQ(client.qoe_frame_acknowledge_count(), static_cast<unsigned>(1));
    CHECK(cap.chunks.size() >= static_cast<size_t>(1));
    const std::vector<uint8_t> pdu = DvcPayload(cap.chunks.back());
    CHECK_EQ(pdu.size(), static_cast<size_t>(20));
    CHECK_EQ(pdu[0], static_cast<uint8_t>(0x16));  // QOEFRAMEACKNOWLEDGE
    CHECK_EQ(pdu[4], static_cast<uint8_t>(20));    // pduLength = 20
    CHECK_EQ(pdu[8], static_cast<uint8_t>(0x05));   // frameId = 5
}

RTSC_TEST(rdpgfx_client_qoe_frame_acknowledge_before_open_fails) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(!client.SendQoeFrameAcknowledge(5, 1234, 12, 34));
    CHECK_EQ(client.qoe_frame_acknowledge_count(), static_cast<unsigned>(0));
}

// Records every parsed server PDU delivered through the generic callback.
struct CapturedPdu {
    void OnSolidFill(const rtsc::proto::RdpGfxSolidFill& p) { fills.push_back(p); }
    void OnDeleteSurface(const rtsc::proto::RdpGfxDeleteSurface& p) {
        deletes.push_back(p);
    }
    void OnResetGraphics(const rtsc::proto::RdpGfxResetGraphics& p) {
        resets.push_back(p);
    }
    void OnEndFrame(const rtsc::proto::RdpGfxEndFrame& p) { ends.push_back(p); }
    std::vector<rtsc::proto::RdpGfxSolidFill> fills;
    std::vector<rtsc::proto::RdpGfxDeleteSurface> deletes;
    std::vector<rtsc::proto::RdpGfxResetGraphics> resets;
    std::vector<rtsc::proto::RdpGfxEndFrame> ends;
};

// A SOLIDFILL PDU must reach the generic callback after caps are confirmed.
RTSC_TEST(rdpgfx_client_delivers_solidfill) {
    CapturedSend cap;
    CapturedPdu got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_pdu_callback(
        [&](const rtsc::proto::RdpGfxSolidFill& p) { got.OnSolidFill(p); },
        [&](const rtsc::proto::RdpGfxDeleteSurface& p) {
            got.OnDeleteSurface(p);
        },
        [&](const rtsc::proto::RdpGfxResetGraphics& p) { got.OnResetGraphics(p); },
        [&](const rtsc::proto::RdpGfxEndFrame& p) { got.OnEndFrame(p); });
    MakeReady(transport, client);

    // header(8) + surfaceId(2) + fillPixel(4) + fillRectCount(2) + rect(8) = 24.
    std::vector<uint8_t> pdu = {0x04, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00,
                                0x03, 0x00, 0x78, 0x56, 0x34, 0x12, 0x01, 0x00,
                                0x0A, 0x00, 0x14, 0x00, 0x1E, 0x00, 0x28, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.fills.size(), static_cast<size_t>(1));
    CHECK_EQ(got.fills[0].surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(got.fills[0].fill_pixel.r, static_cast<uint8_t>(0x34));
    CHECK_EQ(got.fills[0].fill_rects.size(), static_cast<size_t>(1));
    CHECK_EQ(got.fills[0].fill_rects[0].left, static_cast<uint16_t>(10));
}

// A DELETE_SURFACE PDU must reach the generic callback.
RTSC_TEST(rdpgfx_client_delivers_delete_surface) {
    CapturedSend cap;
    CapturedPdu got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_pdu_callback(
        [&](const rtsc::proto::RdpGfxSolidFill& p) { got.OnSolidFill(p); },
        [&](const rtsc::proto::RdpGfxDeleteSurface& p) {
            got.OnDeleteSurface(p);
        },
        [&](const rtsc::proto::RdpGfxResetGraphics& p) { got.OnResetGraphics(p); },
        [&](const rtsc::proto::RdpGfxEndFrame& p) { got.OnEndFrame(p); });
    MakeReady(transport, client);

    // header(8) + surfaceId(2) = 10.
    std::vector<uint8_t> pdu = {0x0A, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00,
                                0x07, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.deletes.size(), static_cast<size_t>(1));
    CHECK_EQ(got.deletes[0].surface_id, static_cast<uint16_t>(7));
}

// An END_FRAME PDU must reach the generic callback.
RTSC_TEST(rdpgfx_client_delivers_end_frame) {
    CapturedSend cap;
    CapturedPdu got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_pdu_callback(
        [&](const rtsc::proto::RdpGfxSolidFill& p) { got.OnSolidFill(p); },
        [&](const rtsc::proto::RdpGfxDeleteSurface& p) {
            got.OnDeleteSurface(p);
        },
        [&](const rtsc::proto::RdpGfxResetGraphics& p) { got.OnResetGraphics(p); },
        [&](const rtsc::proto::RdpGfxEndFrame& p) { got.OnEndFrame(p); });
    MakeReady(transport, client);

    // header(8) + frameId(4) = 12.
    std::vector<uint8_t> pdu = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.ends.size(), static_cast<size_t>(1));
    CHECK_EQ(got.ends[0].frame_id, static_cast<uint32_t>(5));
}

// A malformed generic PDU must be dropped without reaching any callback.
RTSC_TEST(rdpgfx_client_drops_malformed_generic_pdu) {
    CapturedSend cap;
    CapturedPdu got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_pdu_callback(
        [&](const rtsc::proto::RdpGfxSolidFill& p) { got.OnSolidFill(p); },
        [&](const rtsc::proto::RdpGfxDeleteSurface& p) {
            got.OnDeleteSurface(p);
        },
        [&](const rtsc::proto::RdpGfxResetGraphics& p) { got.OnResetGraphics(p); },
        [&](const rtsc::proto::RdpGfxEndFrame& p) { got.OnEndFrame(p); });
    MakeReady(transport, client);

    // END_FRAME with only 10 bytes (truncated).
    std::vector<uint8_t> pdu = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00,
                                0x00, 0x00, 0x05, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.ends.size(), static_cast<size_t>(0));
}

// 批378: the client no longer issues a DVC CREATE_REQ. The Graphics channel
// is opened BY THE SERVER ([MS-RDPEDYC] 2.2.2.1) only after the DVC caps
// exchange, so the client's CREATE_REQ deferral is gone: Start() adopts no
// channel and no PDU of its own goes out beyond the caps response.
RTSC_TEST(rdpgfx_client_no_create_req_until_server_initiates) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(0));

    // The DVC caps exchange completes: only the CAPS_RSP went out, still no
    // channel.
    FeedDvc(transport, {0x50, 0x00, 0x01, 0x00});
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(1));

    // The server opens the Graphics channel: the CAPS_ADVERTISE goes out.
    std::vector<uint8_t> req = {0x10, 7};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    FeedDvc(transport, req);
    CHECK(client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(7));
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));
}

// A second Start() is a no-op (already started): the client adopts nothing and
// only the caps response is on the wire.
RTSC_TEST(rdpgfx_client_second_start_is_noop) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(1));
    // Idempotent: no channel adopted, no new PDU.
    CHECK(client.Start());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK_EQ(cap.chunks.size(), static_cast<size_t>(1));
}

// The full server-initiated flow must deliver wire PDUs after the caps
// confirm (批378: replaces the old deferred-creation path).
RTSC_TEST(rdpgfx_client_server_initiated_channel_delivers_wire) {
    CapturedSend cap;
    CapturedWire wire;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    CHECK(client.Start());
    FeedDvc(transport, {0x50, 0x00, 0x01, 0x00});
    std::vector<uint8_t> req = {0x10, 7};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    FeedDvc(transport, req);
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1)));
    CHECK(client.ready());

    std::vector<uint8_t> pdu = {0x01, 0x00, 0x00, 0x00, 0x1D, 0x00, 0x00, 0x00,
                                0x05, 0x00, 0x03, 0x00, 0x20, 0x0A, 0x00, 0x14,
                                0x00, 0x1E, 0x00, 0x28, 0x00, 0x04, 0x00, 0x00,
                                0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, pdu));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(1));
    CHECK_EQ(wire.v1[0].surface_id, static_cast<uint16_t>(5));
}

// The Windows server initiates the Graphics DVC ([MS-RDPEGFX] 2.1,
// [MS-RDPEDYC] 2.2.2.1): it sends a DYNVC_CREATE_REQ naming
// "Microsoft::Windows::RDS::Graphics" and the client must answer CREATE_RSP
// S_OK and adopt the server-chosen channel id. A locally-created pending id is
// not enough: the server answers only its own request flow, so without this
// the channel never opens and the surface stays black.
RTSC_TEST(rdpgfx_client_accepts_server_initiated_gfx_channel) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);

    // DYNVC_CREATE_REQ: Cmd=1, cbId=0, ChannelId=42, "Microsoft::Windows::
    // RDS::Graphics\0".
    std::vector<uint8_t> req = {0x10, 42};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    FeedDvc(transport, req);
    CHECK(client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(42));
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));

    // The caps confirm on the adopted channel arms the client.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 42,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1)));
    CHECK(client.ready());
}

// The minimal advertise switch (批379): when set before the channel is
// adopted, the CAPS_ADVERTISE PDU carries only VERSION8 + VERSION81 (34 bytes)
// instead of the full 10-capset list (142 bytes).
RTSC_TEST(rdpgfx_client_advertise_minimal_switch) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_advertise_minimal(true);
    CHECK(client.advertise_minimal());
    CHECK(client.Start());
    FeedDvcCaps(transport);

    std::vector<uint8_t> req = {0x10, 42};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    FeedDvc(transport, req);
    CHECK(client.channel_opened());
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));

    // The sent PDU is the minimal one: 34 bytes, two capsets.
    const std::vector<uint8_t> payload = DvcPayload(cap.chunks.back());
    CHECK_EQ(payload.size(), static_cast<size_t>(34));
    std::vector<rtsc::proto::RdpGfxCapSet> sets;
    CHECK(rtsc::proto::ParseRdpGfxCapsAdvertise(payload.data(), payload.size(),
                                                 sets) == Status::Ok);
    CHECK_EQ(sets.size(), static_cast<size_t>(2));
    CHECK_EQ(sets[0].version, static_cast<uint32_t>(rtsc::proto::kRdpGfxCapVersion8));
    CHECK_EQ(sets[1].version, static_cast<uint32_t>(rtsc::proto::kRdpGfxCapVersion81));
}

// A server-initiated channel name other than Graphics (e.g. Video-Optimized
// Remoting) must be rejected with the DVC creation-failure status so the
// server keeps delivering graphics over RDPGFX instead of switching to VOR,
// which this client cannot decode (a frozen screen).
RTSC_TEST(rdpgfx_client_rejects_server_initiated_vor_channel) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    std::vector<uint8_t> req = {0x10, 9};
    for (char c :
         std::string("Microsoft::Windows::RDS::Video::Control::v08.01")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    FeedDvc(transport, req);
    CHECK(!client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(0));
}

// A CAPS_CONFIRM carrying an unknown capability version must be ignored: the
// channel stays not-ready and the version is not stored ([MS-RDPEGFX] 3.3.5.19).
RTSC_TEST(rdpgfx_client_ignores_unknown_caps_version) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kCreate, 0,
                           client.channel_id(), {0, 0, 0, 0}));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(),
                           CapsConfirmPdu(0x12345678u, 1)));
    CHECK(!client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.caps().version, static_cast<uint32_t>(0));
}

// A CAPS_CONFIRM carrying a known version must be stored and arm the channel.
RTSC_TEST(rdpgfx_client_accepts_known_caps_version) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion107, 1)));
    CHECK(client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.caps().version, rtsc::proto::kRdpGfxCapVersion107);
}

// Records the remaining server PDUs delivered through per-PDU callbacks.
struct CapturedMore {
    void OnSurfaceToSurface(const rtsc::proto::RdpGfxSurfaceToSurface& p) {
        s2s.push_back(p);
    }
    void OnCacheToSurface(const rtsc::proto::RdpGfxCacheToSurface& p) {
        c2s.push_back(p);
    }
    void OnSurfaceToCache(const rtsc::proto::RdpGfxSurfaceToCache& p) {
        s2c.push_back(p);
    }
    void OnEvictCacheEntry(const rtsc::proto::RdpGfxEvictCacheEntry& p) {
        evicts.push_back(p);
    }
    void OnCreateSurface(const rtsc::proto::RdpGfxCreateSurface& p) {
        creates.push_back(p);
    }
    void OnMapSurfaceToOutput(const rtsc::proto::RdpGfxMapSurfaceToOutput& p) {
        maps.push_back(p);
    }
    void OnStartFrame(const rtsc::proto::RdpGfxStartFrame& p) {
        starts.push_back(p);
    }
    void OnCacheImportReply(const rtsc::proto::RdpGfxCacheImportReply& p) {
        replies.push_back(p);
    }
    void OnMapSurfaceToWindow(const rtsc::proto::RdpGfxMapSurfaceToWindow& p) {
        mapwins.push_back(p);
    }
    void OnDeleteEncodingContext(
        const rtsc::proto::RdpGfxDeleteEncodingContext& p) {
        delctx.push_back(p);
    }
    void OnMapSurfaceToScaledOutput(
        const rtsc::proto::RdpGfxMapSurfaceToScaledOutput& p) {
        scaled_out.push_back(p);
    }
    void OnMapSurfaceToScaledWindow(
        const rtsc::proto::RdpGfxMapSurfaceToScaledWindow& p) {
        scaled_win.push_back(p);
    }
    std::vector<rtsc::proto::RdpGfxSurfaceToSurface> s2s;
    std::vector<rtsc::proto::RdpGfxCacheToSurface> c2s;
    std::vector<rtsc::proto::RdpGfxSurfaceToCache> s2c;
    std::vector<rtsc::proto::RdpGfxEvictCacheEntry> evicts;
    std::vector<rtsc::proto::RdpGfxCreateSurface> creates;
    std::vector<rtsc::proto::RdpGfxMapSurfaceToOutput> maps;
    std::vector<rtsc::proto::RdpGfxStartFrame> starts;
    std::vector<rtsc::proto::RdpGfxCacheImportReply> replies;
    std::vector<rtsc::proto::RdpGfxMapSurfaceToWindow> mapwins;
    std::vector<rtsc::proto::RdpGfxDeleteEncodingContext> delctx;
    std::vector<rtsc::proto::RdpGfxMapSurfaceToScaledOutput> scaled_out;
    std::vector<rtsc::proto::RdpGfxMapSurfaceToScaledWindow> scaled_win;
};

// A SURFACE_TO_SURFACE PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_surface_to_surface) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_surface_to_surface_callback(
        [&](const rtsc::proto::RdpGfxSurfaceToSurface& p) {
            got.OnSurfaceToSurface(p);
        });
    MakeReady(transport, client);

    // header(8) + srcId(2) + dstId(2) + rectSrc(8) + destPtsCount(2) + pt(4).
    std::vector<uint8_t> pdu = {
        0x05, 0x00, 0x00, 0x00, 0x1A, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02,
        0x00, 0x0A, 0x00, 0x14, 0x00, 0x1E, 0x00, 0x28, 0x00, 0x01, 0x00,
        0x30, 0x00, 0x31, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.s2s.size(), static_cast<size_t>(1));
    CHECK_EQ(got.s2s[0].surface_id_src, static_cast<uint16_t>(1));
    CHECK_EQ(got.s2s[0].surface_id_dest, static_cast<uint16_t>(2));
    CHECK_EQ(got.s2s[0].dest_pts.size(), static_cast<size_t>(1));
}

// A CACHE_TO_SURFACE PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_cache_to_surface) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_cache_to_surface_callback(
        [&](const rtsc::proto::RdpGfxCacheToSurface& p) {
            got.OnCacheToSurface(p);
        });
    MakeReady(transport, client);

    // header(8) + cacheSlot(2) + surfaceId(2) + destPtsCount(2) + pt(4) = 18.
    std::vector<uint8_t> pdu = {0x07, 0x00, 0x00, 0x00, 0x12, 0x00, 0x00, 0x00,
                                0x03, 0x00, 0x04, 0x00, 0x01, 0x00, 0x10, 0x00,
                                0x11, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.c2s.size(), static_cast<size_t>(1));
    CHECK_EQ(got.c2s[0].cache_slot, static_cast<uint16_t>(3));
    CHECK_EQ(got.c2s[0].surface_id, static_cast<uint16_t>(4));
}

// A SURFACE_TO_CACHE PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_surface_to_cache) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_surface_to_cache_callback(
        [&](const rtsc::proto::RdpGfxSurfaceToCache& p) {
            got.OnSurfaceToCache(p);
        });
    MakeReady(transport, client);

    // header(8) + surfaceId(2) + cacheKey(8) + cacheSlot(2) + rectSrc(8) = 28.
    std::vector<uint8_t> pdu = {
        0x06, 0x00, 0x00, 0x00, 0x1C, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x05, 0x00,
        0x0A, 0x00, 0x14, 0x00, 0x1E, 0x00, 0x28, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.s2c.size(), static_cast<size_t>(1));
    CHECK_EQ(got.s2c[0].surface_id, static_cast<uint16_t>(2));
    CHECK_EQ(got.s2c[0].cache_key, static_cast<uint64_t>(0x8877665544332211ull));
    CHECK_EQ(got.s2c[0].cache_slot, static_cast<uint16_t>(5));
}

// An EVICT_CACHE_ENTRY PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_evict_cache_entry) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_evict_cache_entry_callback(
        [&](const rtsc::proto::RdpGfxEvictCacheEntry& p) {
            got.OnEvictCacheEntry(p);
        });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {0x08, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00,
                                0x09, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.evicts.size(), static_cast<size_t>(1));
    CHECK_EQ(got.evicts[0].cache_slot, static_cast<uint16_t>(9));
}

// A CREATE_SURFACE PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_create_surface) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_create_surface_callback(
        [&](const rtsc::proto::RdpGfxCreateSurface& p) {
            got.OnCreateSurface(p);
        });
    MakeReady(transport, client);

    // header(8) + surfaceId(2) + width(2) + height(2) + pixelFormat(1) = 15.
    std::vector<uint8_t> pdu = {0x09, 0x00, 0x00, 0x00, 0x0F, 0x00, 0x00, 0x00,
                                0x03, 0x00, 0x80, 0x00, 0x60, 0x00, 0x20};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.creates.size(), static_cast<size_t>(1));
    CHECK_EQ(got.creates[0].surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(got.creates[0].width, static_cast<uint16_t>(128));
    CHECK_EQ(got.creates[0].height, static_cast<uint16_t>(96));
}

// A MAP_SURFACE_TO_OUTPUT PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_map_surface_to_output) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_map_surface_to_output_callback(
        [&](const rtsc::proto::RdpGfxMapSurfaceToOutput& p) {
            got.OnMapSurfaceToOutput(p);
        });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {0x0F, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00,
                                0x02, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00,
                                0x40, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.maps.size(), static_cast<size_t>(1));
    CHECK_EQ(got.maps[0].surface_id, static_cast<uint16_t>(2));
    CHECK_EQ(got.maps[0].output_origin_x, static_cast<uint32_t>(32));
}

// A START_FRAME PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_start_frame) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_start_frame_callback(
        [&](const rtsc::proto::RdpGfxStartFrame& p) { got.OnStartFrame(p); });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                0x10, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.starts.size(), static_cast<size_t>(1));
    CHECK_EQ(got.starts[0].frame_id, static_cast<uint32_t>(5));
}

// A CACHE_IMPORT_REPLY PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_cache_import_reply) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_cache_import_reply_callback(
        [&](const rtsc::proto::RdpGfxCacheImportReply& p) {
            got.OnCacheImportReply(p);
        });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {0x11, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                0x03, 0x00, 0x06, 0x00, 0x09, 0x00, 0x02, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.replies.size(), static_cast<size_t>(1));
    CHECK_EQ(got.replies[0].imported_entries_count, static_cast<uint16_t>(3));
}

// A MAP_SURFACE_TO_WINDOW PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_map_surface_to_window) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_map_surface_to_window_callback(
        [&](const rtsc::proto::RdpGfxMapSurfaceToWindow& p) {
            got.OnMapSurfaceToWindow(p);
        });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {
        0x15, 0x00, 0x00, 0x00, 0x1A, 0x00, 0x00, 0x00, 0x03, 0x00,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x80, 0x00,
        0x00, 0x00, 0x60, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.mapwins.size(), static_cast<size_t>(1));
    CHECK_EQ(got.mapwins[0].surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(got.mapwins[0].window_id, static_cast<uint64_t>(0x8877665544332211ull));
}

// A DELETE_ENCODING_CONTEXT PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_delete_encoding_context) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_delete_encoding_context_callback(
        [&](const rtsc::proto::RdpGfxDeleteEncodingContext& p) {
            got.OnDeleteEncodingContext(p);
        });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {0x03, 0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00,
                                0x07, 0x00, 0xEF, 0xCD, 0xAB, 0x89};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.delctx.size(), static_cast<size_t>(1));
    CHECK_EQ(got.delctx[0].surface_id, static_cast<uint16_t>(7));
    CHECK_EQ(got.delctx[0].codec_context_id,
             static_cast<uint32_t>(0x89ABCDEFu));
}

// A MAP_SURFACE_TO_SCALED_OUTPUT PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_map_surface_to_scaled_output) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_map_surface_to_scaled_output_callback(
        [&](const rtsc::proto::RdpGfxMapSurfaceToScaledOutput& p) {
            got.OnMapSurfaceToScaledOutput(p);
        });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {0x17, 0x00, 0x00, 0x00, 0x1C, 0x00, 0x00, 0x00,
                                0x03, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00,
                                0x14, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00,
                                0x00, 0x04, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.scaled_out.size(), static_cast<size_t>(1));
    CHECK_EQ(got.scaled_out[0].surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(got.scaled_out[0].target_width, static_cast<uint32_t>(1280));
    CHECK_EQ(got.scaled_out[0].target_height, static_cast<uint32_t>(1024));
}

// A MAP_SURFACE_TO_SCALED_WINDOW PDU must reach its callback.
RTSC_TEST(rdpgfx_client_delivers_map_surface_to_scaled_window) {
    CapturedSend cap;
    CapturedMore got;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_map_surface_to_scaled_window_callback(
        [&](const rtsc::proto::RdpGfxMapSurfaceToScaledWindow& p) {
            got.OnMapSurfaceToScaledWindow(p);
        });
    MakeReady(transport, client);

    std::vector<uint8_t> pdu = {
        0x18, 0x00, 0x00, 0x00, 0x22, 0x00, 0x00, 0x00, 0x03, 0x00,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x80, 0x00,
        0x00, 0x00, 0x60, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00,
        0x00, 0x04, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(got.scaled_win.size(), static_cast<size_t>(1));
    CHECK_EQ(got.scaled_win[0].surface_id, static_cast<uint16_t>(3));
    CHECK_EQ(got.scaled_win[0].window_id,
             static_cast<uint64_t>(0x8877665544332211ull));
    CHECK_EQ(got.scaled_win[0].target_width, static_cast<uint32_t>(1280));
}

// [MS-RDPEGFX] 3.3.5.19: when the confirmed capability set is VERSION103 or
// later, the client can resend CAPS_ADVERTISE to reset the protocol. The client
// MUST reset the channel state and MUST ignore any messages sent by the server
// until a new CAPS_CONFIRM is received.
RTSC_TEST(rdpgfx_client_resends_caps_advertise_to_reset) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion107, 1)));
    CHECK(client.ready());
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));

    CHECK(client.ResendCapsAdvertise());
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(2));
    // The channel state is reset: not ready, caps cleared, confirm count kept.
    CHECK(!client.ready());
    CHECK_EQ(client.caps().version, static_cast<uint32_t>(0));
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(1));

    // A server graphics PDU sent before the new confirm must be ignored.
    CapturedWire wire;
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    const std::vector<uint8_t> pdu = {
        0x01, 0x00, 0x00, 0x00, 0x1D, 0x00, 0x00, 0x00, 0x05, 0x00,
        0x03, 0x00, 0x20, 0x0A, 0x00, 0x14, 0x00, 0x1E, 0x00, 0x28,
        0x00, 0x04, 0x00, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, pdu));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(0));

    // The new confirm re-arms the channel.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion107, 1)));
    CHECK(client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(2));
    CHECK_EQ(client.caps().version, rtsc::proto::kRdpGfxCapVersion107);
}

// A resend on a channel whose confirmed version is VERSION8 or VERSION81 must
// fail: the reset is only available for VERSION103 and later.
RTSC_TEST(rdpgfx_client_resend_rejected_before_v103) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK(client.ready());
    CHECK(!client.ResendCapsAdvertise());
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));
    CHECK(client.ready());
}

// A resend before the channel is open must fail.
RTSC_TEST(rdpgfx_client_resend_before_open_fails) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(!client.ResendCapsAdvertise());
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 2.2.2.13 / 3.3.5.13: the client MUST answer every END_FRAME
// with a FRAME_ACKNOWLEDGE whose frameId is the most recently processed frame.
RTSC_TEST(rdpgfx_client_answers_end_frame_with_acknowledge) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    // START_FRAME: header(8) + timestamp(4) + frameId(4).
    std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), start));
    // END_FRAME: header(8) + frameId(4).
    std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(5));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));

    // The last sent chunk is the FRAME_ACKNOWLEDGE PDU.
    const std::vector<uint8_t> ack = DvcPayload(cap.chunks.back());
    CHECK_EQ(ack.size(), static_cast<size_t>(20));
    CHECK_EQ(ack[0], static_cast<uint8_t>(0x0D));  // FRAMEACKNOWLEDGE
    CHECK_EQ(ack[12], static_cast<uint8_t>(5));    // frameId = 5
    CHECK_EQ(ack[16], static_cast<uint8_t>(1));    // totalFramesDecoded = 1
}

// The auto-acknowledge response can be suppressed (the "opt out" path of
// [MS-RDPEGFX] 2.2.2.13).
RTSC_TEST(rdpgfx_client_opt_out_of_frame_acknowledge) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_auto_frame_acknowledge(false);
    MakeReady(transport, client);

    std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), start));
    std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(5));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));
}

// A second START_FRAME/END_FRAME pair increments totalFramesDecoded.
RTSC_TEST(rdpgfx_client_second_end_frame_increments_total) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    for (uint32_t frame : {7u, 9u}) {
        std::vector<uint8_t> start = {
            0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, static_cast<uint8_t>(frame), 0x00,
            0x00, 0x00};
        FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                               rtsc::proto::DynvcCmd::kDataFirst, 0,
                               client.channel_id(), start));
        std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00,
                                    0x00, static_cast<uint8_t>(frame), 0x00,
                                    0x00, 0x00};
        FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                               rtsc::proto::DynvcCmd::kDataFirst, 0,
                               client.channel_id(), end));
    }
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(9));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(2));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(2));
}

// [MS-RDPEGFX] 1.7: capability exchange takes place before any graphics
// messages flow. A client->server PDU sent while the channel is open but not
// yet confirmed must be refused, and the first confirm arms the channel.
RTSC_TEST(rdpgfx_client_client_pdus_require_confirm) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    CHECK(!client.ready());

    // Before the confirm: every client->server PDU must fail.
    CHECK(!client.SendFrameAcknowledge(0, 1, 0));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));
    CHECK(!client.SendCacheImportOffer({}));
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(0));
    CHECK(!client.SendQoeFrameAcknowledge(1, 0, 0, 0));
    CHECK_EQ(client.qoe_frame_acknowledge_count(), static_cast<unsigned>(0));

    // The confirm arms the channel; the sends now succeed.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1)));
    CHECK(client.ready());
    CHECK(client.SendFrameAcknowledge(0, 1, 0));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));
    CHECK(client.SendCacheImportOffer({}));
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(1));
    CHECK(client.SendQoeFrameAcknowledge(1, 0, 0, 0));
    CHECK_EQ(client.qoe_frame_acknowledge_count(), static_cast<unsigned>(1));
}

// [MS-RDPEGFX] 2.2.2.11/2.2.2.12: the frameId of END_FRAME must match the
// one assigned in START_FRAME. A START_FRAME opens the frame; a matching
// END_FRAME closes it and triggers the acknowledge.
RTSC_TEST(rdpgfx_client_start_frame_opens_and_end_frame_closes) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    // START_FRAME: header(8) + timestamp(4) + frameId(4).
    std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), start));
    CHECK(client.frame_open());
    CHECK_EQ(client.current_frame_id(), static_cast<uint32_t>(7));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(0));

    // END_FRAME with a different frameId: ignored.
    std::vector<uint8_t> mismatch = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00,
                                     0x00, 0x08, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), mismatch));
    CHECK(client.frame_open());
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(0));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));

    // END_FRAME with the matching frameId: closes and acknowledges.
    std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                0x07, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    CHECK(!client.frame_open());
    CHECK_EQ(client.last_frame_id(), static_cast<uint32_t>(7));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));
}

// batch666: [MS-RDPEGFX] 3.3.5.12 requires every successfully decoded
// END_FRAME to be acknowledged, so an END_FRAME that arrives with no open frame
// is counted and acknowledged (see the test below). What must still be rejected
// is an END_FRAME whose frameId disagrees with the open START_FRAME: that is a
// server-side framing error, and acknowledging it would attribute the frame to
// the wrong id.
RTSC_TEST(rdpgfx_client_ignores_end_frame_with_mismatched_id) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    // Open frame 5, then close with a different id: a framing error.
    const std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                        0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), start));
    CHECK(client.frame_open());
    // END_FRAME for id 9 while frame 5 is open.
    const std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                    0x09, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    // The mismatched END_FRAME is dropped, so frame 5 stays open.
    CHECK(client.frame_open());
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(0));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 3.3.5.19: the client MUST reset the channel state after sending
// CAPS_ADVERTISE. That includes the frame tracking state: an open frame from
// before the reset must not survive, and the decoded-frame counter restarts.
RTSC_TEST(rdpgfx_client_resend_resets_frame_state) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion107, 1)));
    CHECK(client.ready());

    // Open a frame and complete one, so the counters are non-zero.
    std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                   0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, start));
    CHECK(client.frame_open());
    CHECK_EQ(client.current_frame_id(), static_cast<uint32_t>(3));

    // Reset the protocol. The open frame must be dropped.
    CHECK(client.ResendCapsAdvertise());
    CHECK(!client.ready());
    CHECK(!client.frame_open());
    CHECK_EQ(client.current_frame_id(), static_cast<uint32_t>(0));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(0));

    // The new confirm re-arms the channel; a fresh frame starts from zero.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion107, 1)));
    CHECK(client.ready());
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, start));
    CHECK(client.frame_open());
    std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                 0x03, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, end));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
}

// batch461: a static-channel framing error (a LAST whose payload sum does not
// match the declared total) must be counted on the drdynvc transport, not
// silently dropped -- otherwise a desynchronised peer can suppress every DVC
// message with no diagnostic trace.
RTSC_TEST(rdpgfx_transport_counts_reassembly_failure) {
    CapturedSend sent;
    DrdynvcClient transport(
        nullptr, [&](const std::vector<uint8_t>& c) { sent.Add(c); });
    rtsc::proto::ChannelPduHeader header;
    header.length = 4;
    header.flags = rtsc::proto::kChannelFirst | rtsc::proto::kChannelLast;
    const uint8_t payload[2] = {0xAA, 0xBB};
    const size_t size = rtsc::proto::ChannelPduHeader::kSize + sizeof(payload);
    std::vector<uint8_t> chunk(size);
    std::memcpy(chunk.data(), &header.length, sizeof(header.length));
    std::memcpy(chunk.data() + 4, &header.flags, sizeof(header.flags));
    std::memcpy(chunk.data() + rtsc::proto::ChannelPduHeader::kSize, payload,
                sizeof(payload));
    transport.OnChannelData(chunk.data(), chunk.size());
    CHECK_EQ(transport.reassembly_fail_count(), static_cast<unsigned>(1));
}

// batch471: the per-session counters must restart on a reconnect. Reset()
// cleared channel_data_count_/confirm_parse_fail_count_ but left the frame
// acknowledge / cache import offer / QoE counters carrying the old session's
// totals, so the GUI diagnostics for the new session were inflated.
RTSC_TEST(rdpgfx_client_reset_clears_frame_counters) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK(client.SendFrameAcknowledge(0, 5, 1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries = {
        {0x8877665544332211ull, 4096},
    };
    CHECK(client.SendCacheImportOffer(entries));
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(1));
    CHECK(client.SendQoeFrameAcknowledge(7, 1000, 0, 0));
    CHECK_EQ(client.qoe_frame_acknowledge_count(), static_cast<unsigned>(1));

    client.Reset();
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.qoe_frame_acknowledge_count(), static_cast<unsigned>(0));
    // batch472: the caps-confirm counter restarts with the new session too.
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 2.1: the server MAY wrap graphics messages in an
// RDP_SEGMENTED_DATA structure, and a real Windows server does exactly that.
// The client fed every inbound buffer
// straight to RdpGfxHeader::parse, so a 0xE0-wrapped CAPS_CONFIRM was read as a
// header whose cmdId is 0xE0 -- an unknown command -- and the channel never
// became ready. Every RDPGFX session against such a server was dead on the
// wire. This is the wrapping the transport actually sends.
// [MS-RDPEGFX] 2.1: descriptor(0xE0) + RDP8_BULK_ENCODED_DATA, whose header
// byte is (flags | compressionType). Type 0x06 is RDP 8.0 Lite; without the
// 0x20 compressed flag the body that follows is stored verbatim.
std::vector<uint8_t> SegmentedSingle(const std::vector<uint8_t>& message) {
    std::vector<uint8_t> out = {0xE0, 0x06};
    out.insert(out.end(), message.begin(), message.end());
    return out;
}

RTSC_TEST(rdpgfx_client_accepts_a_single_segment_confirm) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    CHECK(!client.ready());
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           SegmentedSingle(CapsConfirmPdu(
                               rtsc::proto::kRdpGfxCapVersion8, 1))));
    CHECK(client.ready());
    CHECK_EQ(client.caps().version, static_cast<uint32_t>(0x00080004));
    CHECK_EQ(client.confirm_parse_fail_count(), static_cast<unsigned>(0));
}

// The same wrapping must work for a real graphics message, and the payload it
// carries must reach the callback unchanged: a desegmentation that mangles the
// body would leave a ready channel that still paints nothing.
RTSC_TEST(rdpgfx_client_accepts_a_single_segment_wire_to_surface) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CapturedWire wire;
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);

    // WIRE_TO_SURFACE_1 with an empty bitmapData: header(8) + surfaceId(2) +
    // codecId(2) + pixelFormat(1) + destRect(8) + bitmapDataLength(4).
    std::vector<uint8_t> msg = {0x01, 0x00, 0x00, 0x00, 0x19, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0x20,
                                0x00, 0x00, 0x00, 0x00,
                                0x01, 0x00, 0x01, 0x00,
                                0x00, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), SegmentedSingle(msg)));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(1));
    CHECK_EQ(wire.v1[0].surface_id, static_cast<uint16_t>(0));
    CHECK(wire.v1[0].codec_id == RdpGfxCodecId::kUncompressed);
}

// The channel-data diagnostic counts inbound channel messages, not parsed PDUs.
// A segmented PDU is one message: moving the counter inside the dispatcher
// would make wrapped traffic invisible in the diagnostic while unwrapped
// traffic still counted, which is the worst of both.
RTSC_TEST(rdpgfx_client_counts_a_segmented_pdu_as_one_channel_message) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    const unsigned before = client.channel_data_count();
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           SegmentedSingle(CapsConfirmPdu(
                               rtsc::proto::kRdpGfxCapVersion8, 1))));
    // The create, the caps confirm and the segmented confirm each count once.
    CHECK(client.channel_data_count() > before);
    CHECK(client.ready());
}

// batch665: the reply counter must move even with no consumer wired. The
// diagnostic pairs with cache_import_offer_count: an offer with zero replies
// means the server ignored the request, and that signal disappears if the
// counter only advances behind the callback gate.
RTSC_TEST(rdpgfx_client_counts_cache_import_reply_without_a_consumer) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    const unsigned before = client.cache_import_reply_count();
    std::vector<uint8_t> pdu = {0x11, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                            0x03, 0x00, 0x06, 0x00, 0x09, 0x00, 0x02, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(client.cache_import_reply_count(), before + 1);
}

// batch666: [MS-RDPEGFX] 3.3.5.12 requires the client to acknowledge every
// successfully decoded END_FRAME, and 2.2.2.13 says the frameId comes from the
// START_FRAME *and* END_FRAME messages. Conditioning the acknowledgement on a
// preceding START_FRAME therefore drops a conformant server's frame: the
// Unacknowledged Frames ADM element grows without bound and the server starts
// throttling. The frame_open_ gate must guard the in-frame mismatch check only.
RTSC_TEST(rdpgfx_client_acknowledges_end_frame_without_start) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    // No START_FRAME: the server groups this frame by END_FRAME alone.
    const std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                      0x07, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));
    const std::vector<uint8_t> ack = DvcPayload(cap.chunks.back());
    CHECK_EQ(ack[0], static_cast<uint8_t>(0x0D));  // FRAMEACKNOWLEDGE
    CHECK_EQ(ack[12], static_cast<uint8_t>(7));    // frameId from END_FRAME
    CHECK_EQ(ack[16], static_cast<uint8_t>(1));    // totalFramesDecoded
}

// batch667: the matching half of the batch666 gate. START_FRAME(5) followed by
// END_FRAME(5) is the normal case; the frame closes, is counted once, and the
// acknowledgement carries that id. Without this the gate could be satisfied by
// rejecting everything, and only the mismatch test would notice.
RTSC_TEST(rdpgfx_client_acknowledges_matching_end_frame) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    const std::vector<uint8_t> start = {0x0B, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                                        0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), start));
    CHECK(client.frame_open());

    const std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x00,
                                    0x05, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    CHECK(!client.frame_open());
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(1));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));
    const std::vector<uint8_t> ack = DvcPayload(cap.chunks.back());
    CHECK_EQ(ack[0], static_cast<uint8_t>(0x0D));  // FRAMEACKNOWLEDGE
    CHECK_EQ(ack[12], static_cast<uint8_t>(5));    // frameId echoed
    CHECK_EQ(ack[16], static_cast<uint8_t>(1));    // totalFramesDecoded
}

// The per-session diagnostics of a channel that the server closed must restart,
// exactly as Reset() restarts them. OnChannelClosed already drops ready_/caps_
// and the frame state, but it left every counter behind, so an operator reading
// FormatRdpgfxDiagLine after a reconnect saw the previous session's totals
// attributed to the new one (the GUI reads these counters directly).
RTSC_TEST(rdpgfx_client_close_restarts_session_counters) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(1));
    const std::vector<uint8_t> end = {0x0C, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x00,
                                      0x00, 0x07, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), end));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(1));
    CHECK(client.channel_data_count() > 0);

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kClose, 0,
                           client.channel_id(), {}));
    CHECK_EQ(client.advertise_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.frame_acknowledge_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.cache_import_offer_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.cache_import_reply_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.qoe_frame_acknowledge_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.channel_data_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.confirm_parse_fail_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));
    // Start() must re-arm on the next session; a stale flag would make it a no-op.
    CHECK(client.Start());
}

// The same client object is reused across a reconnect, so a server-initiated
// close must leave it able to adopt the next channel. Reset() already restores
// this (rdpgfx_client_reset_allows_a_second_channel); OnChannelClosed must too,
// or a peer that drops the Graphics channel leaves the client unable to open a
// new one until an explicit Reset().
RTSC_TEST(rdpgfx_client_close_allows_a_second_channel) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    CHECK(client.ready());
    const uint32_t first_id = client.channel_id();
    CHECK(first_id != 0);

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kClose, 0, first_id, {}));
    CHECK(!client.ready());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(0));

    // The next DVC session re-runs the caps exchange and the server opens the
    // channel again; the same client must adopt it.
    transport.Reset();
    cap.chunks.clear();
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(7));
}

// [MS-RDPEGFX] 3.2.5.1: one channel message may carry several graphics PDUs,
// and each RDPGFX_HEADER's pduLength must be checked against the data actually
// read. The pre-confirm branch used to hand the WHOLE buffer to the confirm
// parser and return, so every PDU that followed a CAPS_CONFIRM in the same
// channel message was dropped -- including the RESET_GRAPHICS that must follow
// it ([MS-RDPEGFX] 2.2.2.14) and the CREATE/MAP/START/WIRE/END of the first
// frame. A server that packs them (FreeRDP's rdpgfx_send_surface_frame_command
// writes START+WIRE+END into one write) leaves the client with no surface and
// no frame, i.e. a permanently black session.
RTSC_TEST(rdpgfx_client_dispatches_pdus_after_the_confirm_in_one_message) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    int resets = 0;
    uint32_t reset_width = 0;
    int creates = 0;
    int starts = 0;
    int wires = 0;
    int ends = 0;
    client.set_pdu_callback(
        nullptr, nullptr,
        [&](const rtsc::proto::RdpGfxResetGraphics& p) {
            ++resets;
            reset_width = p.width;
        },
        [&](const rtsc::proto::RdpGfxEndFrame&) { ++ends; });
    client.set_create_surface_callback(
        [&](const rtsc::proto::RdpGfxCreateSurface&) { ++creates; });
    client.set_start_frame_callback(
        [&](const rtsc::proto::RdpGfxStartFrame&) { ++starts; });
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1&) {
        ++wires;
    });

    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    CHECK(!client.ready());

    // One channel message: CAPS_CONFIRM + RESET_GRAPHICS + CREATE_SURFACE +
    // MAP_SURFACE_TO_OUTPUT + START_FRAME + WIRE_TO_SURFACE_1 + END_FRAME.
    const auto confirm =
        CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1);
    std::vector<uint8_t> message = confirm;
    // RESET_GRAPHICS: 340 bytes, width 32 height 16, one primary monitor.
    rtsc::proto::MonitorDef mon;
    mon.left = 0;
    mon.top = 0;
    mon.right = 31;
    mon.bottom = 15;
    mon.flags = rtsc::proto::MonitorDef::kPrimary;
    const auto reset =
        rtsc::proto::WriteRdpGfxResetGraphics(32, 16, {mon});
    CHECK(!reset.empty());
    message.insert(message.end(), reset.begin(), reset.end());
    const auto create = rtsc::proto::WriteRdpGfxCreateSurface(
        0, 32, 16, rtsc::proto::kRdpGfxPixelFormatXrgb8888);
    CHECK(!create.empty());
    message.insert(message.end(), create.begin(), create.end());
    const auto start = rtsc::proto::WriteRdpGfxStartFrame(0, 1);
    CHECK(!start.empty());
    message.insert(message.end(), start.begin(), start.end());
    const auto end = rtsc::proto::WriteRdpGfxEndFrame(1);
    CHECK(!end.empty());
    message.insert(message.end(), end.begin(), end.end());

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, message));

    // The confirm arms the channel; nothing after it in the same message may be
    // lost.
    CHECK(client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(1));
    CHECK_EQ(resets, 1);
    CHECK_EQ(reset_width, static_cast<uint32_t>(32));
    CHECK_EQ(creates, 1);
    CHECK_EQ(starts, 1);
    CHECK_EQ(ends, 1);
}

// [MS-RDPEGFX] 3.2.5.1 / 3.3.5.19: before the confirm the channel is not armed,
// and a first PDU that is not the CAPS_CONFIRM must leave it unarmed -- the
// client has no capability set to decode against. The pre-confirm branch used to
// hand every message to the confirm parser, so a stray first PDU was silently
// dropped while the rest of the same message was never reached; with the loop in
// place the negative case is what needs pinning.
RTSC_TEST(rdpgfx_client_stays_unarmed_when_the_first_pdu_is_not_a_confirm) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    CHECK(!client.ready());

    // END_FRAME first: a graphics PDU cannot be decoded before the capability
    // exchange, so the channel must stay unarmed and nothing may be dispatched.
    const auto end = rtsc::proto::WriteRdpGfxEndFrame(1);
    CHECK(!end.empty());
    const auto confirm = CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1);
    std::vector<uint8_t> message = end;
    message.insert(message.end(), confirm.begin(), confirm.end());
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, message));

    CHECK(!client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.caps().version, static_cast<uint32_t>(0));
    CHECK_EQ(client.total_frames_decoded(), static_cast<uint32_t>(0));
    CHECK(client.confirm_parse_fail_count() >= 1);

    // A confirm on its own message still arms the channel afterwards.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, confirm));
    CHECK(client.ready());
    CHECK_EQ(client.confirm_count(), static_cast<unsigned>(1));
}

// The segmented-decode failure is a per-session diagnostic like every other
// counter this class exposes: a reconnect must restart it, otherwise the post-
// reconnect line mixes the dead session's corrupt-segment total with the new
// one's and an operator cannot tell which session was at fault.
RTSC_TEST(rdpgfx_client_reset_and_close_clear_segmented_decode_failures) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);
    const uint32_t first_id = client.channel_id();
    CHECK(first_id != 0);

    const std::vector<uint8_t> bad = {0xE0, 0x09, 0x00};
    for (int i = 0; i < 2; ++i) {
        FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                               rtsc::proto::DynvcCmd::kDataFirst, 0,
                               first_id, bad));
    }
    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(2));

    // A server-initiated close ends the session: the count restarts.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kClose, 0, first_id, {}));
    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(0));

    // And so does an explicit Reset().
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, bad));
    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(1));
    client.Reset();
    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 3.3.5.19: a client that resends CAPS_ADVERTISE "MUST reset the
// channel state". The RDP_SEGMENTED_DATA context is part of that state -- its
// comment says one context lives for the channel session -- so a reset has to
// drop the bytes earlier segments produced. Keeping them would let a segment of
// the new period resolve a back-reference against the old period's pixels: the
// decompressor accepts the match (the distance is within the window) and emits
// silently wrong bitmap data instead of failing.
RTSC_TEST(rdpgfx_client_resend_resets_the_segment_history) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    // VERSION107 makes the reset legal ([MS-RDPEGFX] 3.3.5.19).
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion107, 1)));
    CHECK(client.ready());

    // A first segment produces bytes and fills the shared history.
    const std::vector<uint8_t> first = {0xE0, 0x26, 0x38, 0xC4,
                                        0x3F, 0xF4, 0x74, 0x01};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, first));
    CHECK(client.segmented_bytes_decoded() > 0);

    // Resetting the protocol returns the segment context to its initial state:
    // the next segment must not be able to reference the pre-reset bytes.
    CHECK(client.ResendCapsAdvertise());
    CHECK_EQ(client.segmented_bytes_decoded(), static_cast<size_t>(0));

    // Re-arm and decode again: the counter starts from zero for the new period.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion107, 1)));
    CHECK(client.ready());
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, first));
    CHECK_EQ(client.segmented_bytes_decoded(), static_cast<size_t>(1595));
}

// The segmented-decode failure is a per-session diagnostic like every other
// A segment the bulk decompressor rejects is a transport-level defect, not a
// capability-negotiation failure. Counting it under confirm_parse_fail_count_
// made the operator diagnostics report "the server's CAPS_CONFIRM was bad" for a
// corrupted/misaligned segment history -- two different faults with opposite
// remedies -- so the segmented decode failure gets its own counter.
RTSC_TEST(rdpgfx_client_counts_a_rejected_segment_separately) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());

    const unsigned before = client.confirm_parse_fail_count();
    // Descriptor 0xE0 (SINGLE) whose compression type is neither RDP 8.0
    // (0x04) nor Lite (0x06): the decompressor must reject the whole structure.
    const std::vector<uint8_t> bad = {0xE0, 0x09, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, bad));

    CHECK_EQ(client.confirm_parse_fail_count(), before);
    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(1));
    // The rejected segment leaves no usable payload, and the channel stays
    // unarmed: nothing that followed on the wire may be attributed to it.
    CHECK(!client.ready());

    // A second rejection is still counted, so a persistently corrupt segment
    // history shows up as a growing count rather than a single dropped PDU.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7, bad));
    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(2));
    CHECK_EQ(client.confirm_parse_fail_count(), before);

    // A well-formed segment after the failures still arms the channel.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                           SegmentedSingle(CapsConfirmPdu(
                               rtsc::proto::kRdpGfxCapVersion8, 1))));
    CHECK(client.ready());
}

// [MS-RDPEGFX] 2.1 allows either RDP_SEGMENTED_DATA descriptor: 0xE0 SINGLE and
// 0xE1 MULTIPART. The client unwrap branch accepts both, but only the SINGLE
// form had a client-side test; a regression that dropped the MULTIPART case
// would leave the payload undispatched with no failing assertion anywhere.
RTSC_TEST(rdpgfx_client_accepts_a_multipart_segment) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CapturedWire wire;
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);

    // One unencoded segment carrying a WIRE_TO_SURFACE_1 PDU: descriptor(0xE1),
    // segmentCount=1, uncompressedSize, then size + body. The body starts with
    // (flags | compressionType); type 0x06 without the 0x20 compressed flag is
    // stored verbatim ([MS-RDPEGFX] 3.1.9.1).
    const std::vector<uint8_t> pdu = {
        0x01, 0x00, 0x00, 0x00, 0x19, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x20,
        0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00};
    std::vector<uint8_t> multipart = {0xE1, 0x01, 0x00};
    // uncompressedSize counts the bytes the segments produce (the PDU); the
    // segment entry's own size field counts its body, which carries one header
    // byte before those payload bytes.
    const uint32_t uncompressed = static_cast<uint32_t>(pdu.size());
    multipart.push_back(static_cast<uint8_t>(uncompressed));
    multipart.push_back(static_cast<uint8_t>(uncompressed >> 8));
    multipart.push_back(static_cast<uint8_t>(uncompressed >> 16));
    multipart.push_back(static_cast<uint8_t>(uncompressed >> 24));
    const uint32_t segment_size = uncompressed + 1;
    multipart.push_back(static_cast<uint8_t>(segment_size));
    multipart.push_back(static_cast<uint8_t>(segment_size >> 8));
    multipart.push_back(static_cast<uint8_t>(segment_size >> 16));
    multipart.push_back(static_cast<uint8_t>(segment_size >> 24));
    multipart.push_back(0x06);  // header: no compressed flag, type Lite
    multipart.insert(multipart.end(), pdu.begin(), pdu.end());

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), multipart));

    CHECK_EQ(transport.reassembly_fail_count(), static_cast<unsigned>(0));
    // MakeReady delivered exactly one data message (the caps confirm); the
    // multipart message is the second.
    CHECK_EQ(client.channel_data_count(), static_cast<unsigned>(2));
    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.segmented_bytes_decoded(),
             static_cast<size_t>(uncompressed));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(1));
    if (!wire.v1.empty()) {
        CHECK_EQ(wire.v1[0].surface_id, static_cast<uint16_t>(0));
    }
}

// A MULTIPART the decompressor rejects must be counted as a segmented failure,
// not silently dropped: the client's only signal for a corrupt wrapped payload
// would otherwise disappear exactly when the wrapping is the more complex one.
RTSC_TEST(rdpgfx_client_counts_a_rejected_multipart_separately) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    // uncompressedSize claims more than the single segment produces.
    const std::vector<uint8_t> bad = {0xE1, 0x01, 0x00, 0x05, 0x00, 0x00,
                                      0x00, 0x03, 0x00, 0x00, 0x00, 0x06,
                                      'a',  'b',  'c'};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), bad));

    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.confirm_parse_fail_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 4.2.1.1.4 Example 4 is a MULTIPART whose third segment is
// compressed and matches text produced by the first two segments. Feeding it
// through the client exercises the whole wrapped path -- descriptor dispatch,
// per-segment decompression, the intra-structure back-reference -- which no
// client-side test covered (the SINGLE tests use an uncompressed body).
RTSC_TEST(rdpgfx_client_decodes_a_multipart_with_a_compressed_segment) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    MakeReady(transport, client);

    const std::vector<uint8_t> input = {
        0xE1, 0x03, 0x00, 0x2B, 0x00, 0x00, 0x00, 0x11, 0x00, 0x00,
        0x00, 0x04, 0x54, 0x68, 0x65, 0x20, 0x71, 0x75, 0x69, 0x63,
        0x6B, 0x20, 0x62, 0x72, 0x6F, 0x77, 0x6E, 0x20, 0x0E, 0x00,
        0x00, 0x00, 0x04, 0x66, 0x6F, 0x78, 0x20, 0x6A, 0x75, 0x6D,
        0x70, 0x73, 0x20, 0x6F, 0x76, 0x65, 0x10, 0x00, 0x00, 0x00,
        0x24, 0x39, 0x08, 0x0E, 0x91, 0xF8, 0xD8, 0x61, 0x3D, 0x1E,
        0x44, 0x06, 0x43, 0x79, 0x9C, 0x02};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), input));

    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(0));
    // "The quick brown fox jumps over the lazy dog" -- 43 uncompressed bytes.
    CHECK_EQ(client.segmented_bytes_decoded(), static_cast<size_t>(43));
}

// A wrapped graphics message may itself span DYNVC fragments: the server writes
// DATA_FIRST declaring the total length and then DATA fragments. Every other
// segmented test feeds one whole channel message, so a regression in the
// reassembly hand-off (delivering early, or splitting the RDP_SEGMENTED_DATA
// descriptor from its body) would silently drop exactly this traffic.
RTSC_TEST(rdpgfx_client_decodes_a_segment_spanning_two_dvc_fragments) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    CapturedWire wire;
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);

    const std::vector<uint8_t> message = {
        0xE0, 0x06,
        0x01, 0x00, 0x00, 0x00, 0x19, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x20,
        0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00};
    CHECK_EQ(message.size(), static_cast<size_t>(27));
    // Split so the SINGLE descriptor and its header byte land in different
    // fragments: part1 ends right after the compression-type byte.
    const size_t split = 2;
    const std::vector<uint8_t> part1(message.begin(), message.begin() + split);
    const std::vector<uint8_t> part2(message.begin() + split, message.end());

    const auto first = rtsc::proto::BuildDynvcDataFirstPdu(
        0, client.channel_id(), static_cast<uint32_t>(message.size()), part1);
    CHECK(!first.empty());
    FeedDvc(transport, first);
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(0));  // not yet delivered

    const auto rest = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kData, 0, client.channel_id(), part2);
    CHECK(!rest.empty());
    FeedDvc(transport, rest);

    CHECK_EQ(client.segmented_decode_fail_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.segmented_bytes_decoded(), static_cast<size_t>(25));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(1));
    if (!wire.v1.empty()) {
        CHECK_EQ(wire.v1[0].surface_id, static_cast<uint16_t>(0));
    }
}

// A WIRE_TO_SURFACE_1 whose declared length is longer than the payload cannot
// be decoded. The client subscribed to it, so this is a rejected PDU rather than
// an unsubscribed one; the rejection must be observable (batch742 left the
// server side split into layers, and the client had no field for it).
RTSC_TEST(rdpgfx_client_counts_a_rejected_wire_payload) {
    CapturedSend cap;
    CapturedWire wire;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);
    CHECK_EQ(client.pdu_parse_fail_count(), static_cast<unsigned>(0));

    // The header stays well-formed (pduLength fits the message) but the body lies:
    // bitmapDataLength claims 4096 bytes while none follow, so the payload parse
    // fails after the client has already subscribed to this PDU.
    const std::vector<uint8_t> pdu = {
        0x01, 0x00, 0x00, 0x00, 0x19, 0x00, 0x00, 0x00,  // header, len 25
        0x05, 0x00, 0x03, 0x00, 0x20,                    // surface/codec/format
        0x0A, 0x00, 0x14, 0x00, 0x1E, 0x00, 0x28, 0x00,  // dest rect
        0x00, 0x10, 0x00, 0x00};                         // bitmapDataLength=4096
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(0));
    CHECK_EQ(client.pdu_parse_fail_count(), static_cast<unsigned>(1));

    // A second rejected payload accumulates.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(client.pdu_parse_fail_count(), static_cast<unsigned>(2));

    // An unsubscribed PDU is not a reject: nothing counts and nothing breaks.
    const std::vector<uint8_t> other = {0x03, 0x00, 0x00, 0x00, 0x0C, 0x00,
                                        0x00, 0x00, 0x01, 0x00, 0x02, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), other));
    CHECK_EQ(client.pdu_parse_fail_count(), static_cast<unsigned>(2));

    // The counter restarts with the channel, like every per-session counter.
    client.Reset();
    CHECK_EQ(client.pdu_parse_fail_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 2.1: one channel message decodes to a run of graphics PDUs and
// the buffer is not consumed by the first one, so a bad header must end the walk
// instead of leaving the remaining PDUs undispatched. Both conditions below are
// rejected by the header layer (IsKnownCmdId / pduLength) and counted: an RDPGFX
// PDU cannot be identified without it, which is the same fact DispatchWire's own
// rejection path records.
RTSC_TEST(rdpgfx_client_counts_a_rejected_header) {
    CapturedSend cap;
    CapturedWire wire;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& w) {
        wire.OnWireToSurface(w);
    });
    MakeReady(transport, client);
    CHECK_EQ(client.header_parse_fail_count(), static_cast<unsigned>(0));

    // An unknown command id stops the walk: the PDU cannot be dispatched, and a
    // well-formed WIRE_TO_SURFACE_1 packed behind it must not be delivered.
    const std::vector<uint8_t> unknown = {0x99, 0x00, 0x00, 0x00,
                                          0x0C, 0x00, 0x00, 0x00,
                                          0x01, 0x00, 0x02, 0x00};
    const std::vector<uint8_t> good = {
        0x01, 0x00, 0x00, 0x00, 0x1D, 0x00, 0x00, 0x00,
        0x05, 0x00, 0x03, 0x00, 0x20, 0x0A, 0x00, 0x14,
        0x00, 0x1E, 0x00, 0x28, 0x00, 0x04, 0x00, 0x00,
        0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    std::vector<uint8_t> message = unknown;
    message.insert(message.end(), good.begin(), good.end());
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), message));
    CHECK_EQ(wire.v1.size(), static_cast<size_t>(0));
    CHECK_EQ(client.header_parse_fail_count(), static_cast<unsigned>(1));
    // The body-layer counter is a different failure and must stay untouched.
    CHECK_EQ(client.pdu_parse_fail_count(), static_cast<unsigned>(0));

    // A known command whose pduLength contradicts the buffer is the other header
    // rejection, and it is counted too.
    const std::vector<uint8_t> lying_length = {0x0B, 0x00, 0x00, 0x00,
                                               0x40, 0x00, 0x00, 0x00,
                                               0x00, 0x00, 0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), lying_length));
    CHECK_EQ(client.header_parse_fail_count(), static_cast<unsigned>(2));

    // The counter restarts with the channel, like every per-session counter.
    client.Reset();
    CHECK_EQ(client.header_parse_fail_count(), static_cast<unsigned>(0));
}

int main() {
    return ::rtsc::test::run_all("rtsc_rdpgfx_client_tests");
}
