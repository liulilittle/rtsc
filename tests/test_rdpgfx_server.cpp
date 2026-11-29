// Tests for the server-role RDPGFX channel ([MS-RDPEGFX] 2.2 / 3.3.5), driven
// through a real DrdynvcServer with an in-memory send sink.

#include <cstdint>
#include <memory>
#include <vector>

#include "rtsc/channel/drdynvc_server.h"
#include "rtsc/channel/rdpgfx_server.h"
#include "rtsc/proto/channel.h"
#include "rtsc/proto/drdynvc.h"
#include "rtsc/proto/rdpgfx.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

using rtsc::channel::DrdynvcServer;
using rtsc::channel::RdpGfxServer;
using rtsc::proto::ChannelPduHeader;
using rtsc::proto::DynvcCmd;
using rtsc::proto::DynvcPdu;
using rtsc::proto::FragmentChannelMessage;
using rtsc::proto::RdpGfxCmdId;
using rtsc::proto::RdpGfxHeader;
using rtsc::proto::Status;

struct Sent {
    std::vector<std::vector<uint8_t>> pdus;
    void Add(const std::vector<uint8_t>& p) { pdus.push_back(p); }
};

std::vector<uint8_t> Chunk(const std::vector<uint8_t>& dvc_pdu) {
    auto chunks = FragmentChannelMessage(dvc_pdu, 1600);
    CHECK(!chunks.empty());
    return chunks.front();
}

std::vector<uint8_t> DvcBytes(const std::vector<uint8_t>& chunk) {
    return std::vector<uint8_t>(
        chunk.begin() + static_cast<std::ptrdiff_t>(ChannelPduHeader::kSize),
        chunk.end());
}

// Reassembles the payload of every sent PDU back into the graphics messages.
// The captured chunks still carry the static-channel CHANNEL_PDU_HEADER, which
// must be stripped before the DYNVC reassembler sees them.
std::vector<std::vector<uint8_t>> GraphicsMessages(const Sent& sent) {
    std::vector<std::vector<uint8_t>> out;
    rtsc::proto::DynvcReassembler reasm;
    for (const auto& chunk : sent.pdus) {
        if (chunk.size() < ChannelPduHeader::kSize) continue;
        const std::vector<uint8_t> pdu(
            chunk.begin() + static_cast<std::ptrdiff_t>(ChannelPduHeader::kSize),
            chunk.end());
        DynvcPdu parsed;
        if (DynvcPdu::parse(pdu.data(), pdu.size(), parsed) != Status::Ok) {
            continue;
        }
        std::vector<uint8_t> message;
        bool overflowed = false;
        if (!reasm.Feed(parsed, message, &overflowed)) continue;
        if (!message.empty()) out.push_back(message);
    }
    return out;
}

uint16_t CmdAt(const std::vector<uint8_t>& m) {
    return static_cast<uint16_t>(m[0] | (static_cast<uint16_t>(m[1]) << 8));
}

// Reads the RDPGFX command id out of one captured static-channel write, through
// the same parsing path the production consumer uses: strip CHANNEL_PDU_HEADER,
// parse the DYNVC PDU, read the graphics header from its payload. Reading a
// fixed offset here (or the chunk's first byte) would see the channel/DYNVC
// header and never match -- which is exactly how a passing sink silently became
// a frame that was sent in full.
uint16_t GfxCmdAt(const std::vector<uint8_t>& chunk) {
    if (chunk.size() < ChannelPduHeader::kSize + rtsc::proto::DynvcHeader::kSize) {
        return 0xFFFF;
    }
    const std::vector<uint8_t> pdu(
        chunk.begin() + static_cast<std::ptrdiff_t>(ChannelPduHeader::kSize),
        chunk.end());
    DynvcPdu d;
    if (DynvcPdu::parse(pdu.data(), pdu.size(), d) != Status::Ok ||
        d.data.size() < 2) {
        return 0xFFFF;
    }
    return static_cast<uint16_t>(d.data[0] |
                                 (static_cast<uint16_t>(d.data[1]) << 8));
}

struct Capture {
    uint16_t last_w = 0;
    uint16_t last_h = 0;
    bool fail_next = false;
    bool operator()(uint16_t w, uint16_t h, std::vector<uint8_t>& rgba) {
        if (fail_next) return false;
        last_w = w;
        last_h = h;
        rgba.assign(static_cast<size_t>(w) * h * 4, 0x42);
        return true;
    }
};

// Fails the test when `cond` is false; unlike CHECK it stops the case, so a
// later step cannot run against a state it never reached.
#define REQUIRE(cond)                                                     \
    do {                                                                  \
        ++::rtsc::test::check_count();                                    \
        if (!(cond)) {                                                    \
            ::rtsc::test::report_failure(__FILE__, __LINE__, #cond);      \
            return;                                                       \
        }                                                                 \
    } while (0)

}  // namespace

// Start opens the Graphics channel; the client's CREATE_RSP brings it up and the
// client's CAPS_ADVERTISE is answered with a CAPS_CONFIRM.
RTSC_TEST(rdpgfx_server_capability_exchange_confirm) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    CHECK(gfx.Start());
    CHECK(gfx.channel_opened());
    CHECK_EQ(sent.pdus.size(), static_cast<size_t>(1));  // CREATE_REQ

    // The peer answers the CREATE_REQ with S_OK.
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());

    // A frame before the exchange completes must not reach the wire: the client
    // ignores graphics PDUs until CAPS_CONFIRM.
    const size_t before = sent.pdus.size();
    CHECK(!gfx.SendFrame(64, 64));
    CHECK_EQ(sent.pdus.size(), before);

    // The client advertises its capability sets (the project's minimal list).
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    transport.OnChannelData(Chunk(rtsc::proto::BuildDynvcPdu(
                                     DynvcCmd::kDataFirst, 0,
                                     gfx.channel_id(), adv))
                                .data(),
                            Chunk(rtsc::proto::BuildDynvcPdu(
                                      DynvcCmd::kDataFirst, 0,
                                      gfx.channel_id(), adv))
                                .size());
    CHECK(gfx.ready());
    CHECK_EQ(gfx.advertise_count(), static_cast<unsigned>(1));
    CHECK_EQ(gfx.confirm_count(), static_cast<unsigned>(1));

    const auto messages = GraphicsMessages(sent);
    CHECK(messages.size() >= 1);
    CHECK(CmdAt(messages.back()) == static_cast<uint16_t>(RdpGfxCmdId::kCapsConfirm));
    rtsc::proto::RdpGfxCapSet set;
    CHECK(rtsc::proto::ParseRdpGfxCapsConfirm(messages.back().data(),
                                              messages.back().size(), set) ==
          Status::Ok);
    CHECK(set.version == rtsc::proto::kRdpGfxCapVersion8 ||
          set.version == rtsc::proto::kRdpGfxCapVersion81);
}

// After CAPS_CONFIRM the server MUST create and map its primary surface before
// any frame ([MS-RDPEGFX] 3.2.5.1: "the target surface identified in the
// surfaceId field MUST exist on the client"; 2.2.2.9 / 2.2.2.15 are the commands
// that make it exist). Omitting them left the two builders with no production
// caller, and a client that enforces 3.2.5.1 drops every WIRE_TO_SURFACE.
RTSC_TEST(rdpgfx_server_confirms_then_creates_and_maps_the_surface) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    // The confirm is followed by CREATE_SURFACE + MAP_SURFACE_TO_OUTPUT on the
    // same channel message, both before the first frame.
    CHECK(gfx.SendFrame(64, 48));
    const auto messages = GraphicsMessages(sent);
    REQUIRE(messages.size() >= 3);
    // The tail is START_FRAME / WIRE_TO_SURFACE_1 / END_FRAME; the three PDUs
    // before it are CAPS_CONFIRM / CREATE_SURFACE / MAP_SURFACE_TO_OUTPUT.
    CHECK(CmdAt(messages[messages.size() - 6]) ==
          static_cast<uint16_t>(RdpGfxCmdId::kCapsConfirm));
    CHECK(CmdAt(messages[messages.size() - 5]) ==
          static_cast<uint16_t>(RdpGfxCmdId::kCreateSurface));
    CHECK(CmdAt(messages[messages.size() - 4]) ==
          static_cast<uint16_t>(RdpGfxCmdId::kMapSurfaceToOutput));

    rtsc::proto::RdpGfxCreateSurface cs;
    CHECK(rtsc::proto::ParseRdpGfxCreateSurface(
              messages[messages.size() - 5].data(),
              messages[messages.size() - 5].size(), cs) == Status::Ok);
    CHECK_EQ(cs.surface_id, static_cast<uint16_t>(0));
    CHECK_EQ(cs.width, static_cast<uint16_t>(64));
    CHECK_EQ(cs.height, static_cast<uint16_t>(48));
    CHECK_EQ(cs.pixel_format,
             static_cast<uint8_t>(rtsc::proto::kRdpGfxPixelFormatXrgb8888));

    rtsc::proto::RdpGfxMapSurfaceToOutput mo;
    CHECK(rtsc::proto::ParseRdpGfxMapSurfaceToOutput(
              messages[messages.size() - 4].data(),
              messages[messages.size() - 4].size(), mo) == Status::Ok);
    CHECK_EQ(mo.surface_id, static_cast<uint16_t>(0));
    CHECK_EQ(mo.output_origin_x, static_cast<uint32_t>(0));
    CHECK_EQ(mo.output_origin_y, static_cast<uint32_t>(0));

    // Exactly once: a second frame must not re-announce the surface.
    const unsigned create_before = gfx.create_surface_count();
    const unsigned map_before = gfx.map_surface_count();
    CHECK(gfx.SendFrame(64, 48));
    CHECK_EQ(gfx.create_surface_count(), create_before);
    CHECK_EQ(gfx.map_surface_count(), map_before);
}

// [MS-RDPEGFX] 1.5.2 / 3.2.5.16: the server MUST process CACHE_IMPORT_OFFER and
// MUST respond with CACHE_IMPORT_REPLY. This server counted the offer and
// answered nothing, so a client that offered its persistent cache never learned
// which entries were imported.
RTSC_TEST(rdpgfx_server_answers_cache_import_offer_with_a_reply) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries = {
        {0x1111111111111111ull, 4096},
        {0x2222222222222222ull, 8192},
    };
    const std::vector<uint8_t> offer =
        rtsc::proto::WriteRdpGfxCacheImportOffer(entries);
    REQUIRE(!offer.empty());
    const auto offer_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), offer));
    transport.OnChannelData(offer_chunk.data(), offer_chunk.size());

    CHECK_EQ(gfx.cache_import_offer_count(), static_cast<unsigned>(1));
    // A reply went out on the same channel. Parse through GraphicsMessages,
    // exactly as the frame test does: Sent holds whole static-channel chunks
    // (CHANNEL_PDU_HEADER + one DYNVC PDU), so the graphics PDU is only visible
    // after the DYNVC layer -- stripping a fixed 8 bytes here would eat the
    // first two bytes of RDPGFX_HEADER and misread every command id.
    bool saw_reply = false;
    size_t replies = 0;
    for (const auto& m : GraphicsMessages(sent)) {
        if (CmdAt(m) != static_cast<uint16_t>(RdpGfxCmdId::kCacheImportReply)) {
            continue;
        }
        ++replies;
        saw_reply = true;
        // importedEntriesCount = 0: this server keeps no bitmap cache, so it
        // imports nothing but still answers, as 3.2.5.16 requires.
        rtsc::proto::RdpGfxCacheImportReply reply;
        CHECK(rtsc::proto::ParseRdpGfxCacheImportReply(m.data(), m.size(),
                                                       reply) == Status::Ok);
        CHECK_EQ(reply.imported_entries_count, static_cast<uint16_t>(0));
        CHECK(reply.cache_slots.empty());
    }
    CHECK(saw_reply);
    CHECK_EQ(replies, static_cast<size_t>(1));

    // A malformed offer is counted as malformed, never answered.
    const size_t malformed_before = gfx.malformed_pdu_count();
    const std::vector<uint8_t> short_offer = {0x10, 0x00, 0x00, 0x00,
                                              0x0A, 0x00, 0x00, 0x00};
    const auto short_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), short_offer));
    transport.OnChannelData(short_chunk.data(), short_chunk.size());
    CHECK(gfx.malformed_pdu_count() > malformed_before);
}

// [MS-RDPEGFX] 2.2.2.14 / 3.3.5.14: RESET_GRAPHICS announces the Graphics
// Output Buffer size and monitor layout, and resets the protocol to its initial
// state -- so every surface created before it is gone and the next frame must
// re-create and re-map the primary surface.
RTSC_TEST(rdpgfx_server_reset_graphics_announces_geometry_and_drops_surfaces) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    // A first frame creates the primary surface.
    CHECK(gfx.SendFrame(32, 16));
    CHECK_EQ(gfx.create_surface_count(), static_cast<unsigned>(1));

    // RESET_GRAPHICS at the session's geometry, with one primary monitor.
    rtsc::proto::MonitorDef mon;
    mon.left = 0;
    mon.top = 0;
    mon.right = 31;   // inclusive ([MS-RDPBCGR] 2.2.1.3.6.1)
    mon.bottom = 15;
    mon.flags = rtsc::proto::MonitorDef::kPrimary;
    CHECK(gfx.SendResetGraphics(32, 16, {mon}));
    CHECK_EQ(gfx.reset_graphics_count(), static_cast<unsigned>(1));

    const auto messages = GraphicsMessages(sent);
    REQUIRE(messages.size() >= 4);
    // The tail is START/WIRE/END for the frame plus the RESET_GRAPHICS PDU.
    CHECK(CmdAt(messages.back()) ==
          static_cast<uint16_t>(RdpGfxCmdId::kResetGraphics));
    rtsc::proto::RdpGfxResetGraphics rg;
    CHECK(rtsc::proto::ParseRdpGfxResetGraphics(messages.back().data(),
                                                messages.back().size(), rg) ==
          Status::Ok);
    CHECK_EQ(rg.width, static_cast<uint32_t>(32));
    CHECK_EQ(rg.height, static_cast<uint32_t>(16));
    CHECK_EQ(rg.monitor_count, static_cast<uint32_t>(1));
    REQUIRE(rg.monitors.size() == 1);
    CHECK_EQ(rg.monitors[0].right, static_cast<int32_t>(31));
    CHECK(rg.monitors[0].primary());

    // The reset dropped the surface: the next frame re-creates and re-maps it.
    const unsigned create_before = gfx.create_surface_count();
    CHECK(gfx.SendFrame(32, 16));
    CHECK_EQ(gfx.create_surface_count(), create_before + 1);

    // Out-of-range geometry is refused rather than put on the wire.
    CHECK(!gfx.SendResetGraphics(0, 16, {}));
    CHECK(!gfx.SendResetGraphics(40000, 16, {}));
    CHECK(!gfx.SendResetGraphics(32, 16, std::vector<rtsc::proto::MonitorDef>(
                                            rtsc::proto::MonitorDef::kMaxMonitors + 1)));
}

// [MS-RDPEGFX] 3.2.1.2 / 3.2.5.13: the server keeps the Unacknowledged Frames
// ADM element and MUST apply flow control from FRAME_ACKNOWLEDGE. Before this,
// the ack callback had no production caller and the counter was always zero --
// a client that acknowledged every frame left no trace, so a lagging peer and a
// healthy one looked identical.
RTSC_TEST(rdpgfx_server_tracks_frame_acknowledgements) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    CHECK(gfx.SendFrame(8, 8));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(1));
    CHECK_EQ(gfx.frame_send_count(), static_cast<unsigned>(1));
    CHECK(gfx.ShouldBackpressure(1));   // window full at 1 in flight
    CHECK(!gfx.ShouldBackpressure(2));  // but not yet at 2

    CHECK(gfx.SendFrame(8, 8));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(2));
    CHECK(gfx.ShouldBackpressure(2));  // window full
    CHECK(!gfx.ShouldBackpressure(0));  // 0 = no limit

    // The client acknowledges frame 1 (the id of the first frame).
    const std::vector<uint8_t> ack =
        rtsc::proto::WriteRdpGfxFrameAcknowledge(0, 1, 1);
    const auto ack_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), ack));
    transport.OnChannelData(ack_chunk.data(), ack_chunk.size());
    CHECK_EQ(gfx.frame_acknowledge_count(), static_cast<unsigned>(1));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(1));
    CHECK(!gfx.ShouldBackpressure(2));
    CHECK_EQ(gfx.client_queue_depth(), static_cast<uint32_t>(0));

    // SUSPEND_FRAME_ACKNOWLEDGEMENT clears the ADM element and stops throttling.
    const std::vector<uint8_t> suspend =
        rtsc::proto::WriteRdpGfxFrameAcknowledge(
            rtsc::proto::kRdpGfxSuspendFrameAcknowledgement, 2, 2);
    const auto suspend_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), suspend));
    transport.OnChannelData(suspend_chunk.data(), suspend_chunk.size());
    CHECK(gfx.acknowledgements_suspended());
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(0));
    CHECK(!gfx.ShouldBackpressure(1));

    // A normal ack resumes acknowledgement and reports the queue depth.
    const std::vector<uint8_t> resume =
        rtsc::proto::WriteRdpGfxFrameAcknowledge(4096, 3, 3);
    const auto resume_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), resume));
    transport.OnChannelData(resume_chunk.data(), resume_chunk.size());
    CHECK(!gfx.acknowledgements_suspended());
    CHECK_EQ(gfx.client_queue_depth(), static_cast<uint32_t>(4096));

    // A malformed ack is counted as malformed, never as an acknowledgement.
    const size_t malformed_before = gfx.malformed_pdu_count();
    const std::vector<uint8_t> short_ack = {0x0D, 0x00, 0x00, 0x00,
                                            0x0C, 0x00, 0x00, 0x00};
    const auto short_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), short_ack));
    transport.OnChannelData(short_chunk.data(), short_chunk.size());
    CHECK(gfx.malformed_pdu_count() > malformed_before);
}

// [MS-RDPEGFX] 3.2.1.2 Unacknowledged Frames is a list of frames sent but not
// yet acknowledged; RESET_GRAPHICS returns the protocol to its initial state, so
// the frames of the old protocol period are no longer "in flight" in the new one.
// Keeping them made an acknowledgement that was still in transit decrement the
// counter of the new period, and left ShouldBackpressure throttling frames of a
// protocol whose frames had all been dropped.
RTSC_TEST(rdpgfx_server_reset_graphics_clears_in_flight_frames) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    // Two frames with no acknowledgement: the window is full.
    CHECK(gfx.SendFrame(8, 8));
    CHECK(gfx.SendFrame(8, 8));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(2));

    rtsc::proto::MonitorDef mon;
    mon.left = 0;
    mon.top = 0;
    mon.right = 7;
    mon.bottom = 7;
    mon.flags = rtsc::proto::MonitorDef::kPrimary;
    CHECK(gfx.SendResetGraphics(8, 8, {mon}));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(0));
    CHECK(!gfx.ShouldBackpressure(1));

    // The suspension flag is the client's state, not the server's frame bookkeeping:
    // RESET_GRAPHICS returns the protocol to its initial state but the client has
    // not opted back into acknowledgements (only a FRAME_ACKNOWLEDGE whose
    // queueDepth is not SUSPEND does that), so the server must go on treating
    // acknowledgements as suspended.
    CHECK(!gfx.acknowledgements_suspended());
    CHECK(gfx.SendFrame(8, 8));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(1));

    // A frame sent after the reset is the only one in flight; a stale
    // acknowledgement from the old period names an id the new element does not
    // hold, so it must leave the count at what this period actually sent.
    const std::vector<uint8_t> stale_ack =
        rtsc::proto::WriteRdpGfxFrameAcknowledge(0, 1, 1);
    const auto stale_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), stale_ack));
    transport.OnChannelData(stale_chunk.data(), stale_chunk.size());
    CHECK_EQ(gfx.frame_acknowledge_count(), static_cast<unsigned>(1));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(1));
}

// The real session wiring installs a geometry provider: RESET_GRAPHICS must be
// sent when the capability exchange completes, not from Start() (no graphics PDU
// may precede the exchange, [MS-RDPEGFX] 1.7). Calling it at start-up left
// reset_graphics_sent at zero on every live session.
RTSC_TEST(rdpgfx_server_reset_graphics_follows_the_capability_exchange) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.set_geometry_provider([] {
        rtsc::proto::MonitorDef mon;
        mon.left = 0;
        mon.top = 0;
        mon.right = 31;
        mon.bottom = 15;
        mon.flags = rtsc::proto::MonitorDef::kPrimary;
        rtsc::channel::RdpGfxServer::Geometry g;
        g.width = 32;
        g.height = 16;
        g.monitors.push_back(mon);
        return g;
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    // Before the client's CAPS_ADVERTISE nothing but the confirm may follow.
    CHECK_EQ(gfx.reset_graphics_count(), static_cast<unsigned>(0));

    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());
    CHECK_EQ(gfx.confirm_count(), static_cast<unsigned>(1));
    CHECK_EQ(gfx.reset_graphics_count(), static_cast<unsigned>(1));

    // The order on the wire is CAPS_CONFIRM then RESET_GRAPHICS, and the first
    // frame follows the reset.

    CHECK(gfx.SendFrame(32, 16));
    const auto messages = GraphicsMessages(sent);
    REQUIRE(messages.size() >= 4);
    // Four messages: CAPS_CONFIRM, RESET_GRAPHICS, then the frame's
    // START/WIRE/END arrive as one message each -- so the head is at -5 only
    // when the frame produced more than one PDU. Assert on the first four in
    // wire order instead of a fixed tail.
    CHECK(CmdAt(messages[0]) == static_cast<uint16_t>(RdpGfxCmdId::kCapsConfirm));
    CHECK(CmdAt(messages[1]) ==
          static_cast<uint16_t>(RdpGfxCmdId::kResetGraphics));
    bool saw_create = false;
    bool saw_map = false;
    bool saw_start = false;
    for (const auto& m : messages) {
        if (CmdAt(m) == static_cast<uint16_t>(RdpGfxCmdId::kCreateSurface)) {
            saw_create = true;
        }
        if (CmdAt(m) == static_cast<uint16_t>(RdpGfxCmdId::kMapSurfaceToOutput)) {
            saw_map = true;
        }
        if (CmdAt(m) == static_cast<uint16_t>(RdpGfxCmdId::kStartFrame)) {
            saw_start = true;
        }
    }
    CHECK(saw_create);
    CHECK(saw_map);
    CHECK(saw_start);

    rtsc::proto::RdpGfxResetGraphics rg;
    CHECK(rtsc::proto::ParseRdpGfxResetGraphics(
              messages[1].data(), messages[1].size(), rg) == Status::Ok);
    CHECK_EQ(rg.width, static_cast<uint32_t>(32));
    CHECK_EQ(rg.height, static_cast<uint32_t>(16));
}

// A complete frame puts START_FRAME, one WIRE_TO_SURFACE_1 per band and
// END_FRAME on the wire, all carrying the same frameId ([MS-RDPEGFX] 3.3.5.12).
RTSC_TEST(rdpgfx_server_frame_is_start_wire_end) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());

    CHECK(gfx.SendFrame(32, 16));
    CHECK_EQ(cap.last_w, static_cast<uint16_t>(32));
    CHECK_EQ(cap.last_h, static_cast<uint16_t>(16));
    CHECK_EQ(gfx.frame_send_count(), static_cast<unsigned>(1));

    const auto messages = GraphicsMessages(sent);
    CHECK(messages.size() >= 3);
    // The frame is the last three graphics messages: START_FRAME,
    // WIRE_TO_SURFACE_1 (one band), END_FRAME. Earlier entries are the CAPS
    // exchange PDUs, which are not part of the frame.
    std::vector<std::vector<uint8_t>> tail(
        messages.end() - static_cast<std::ptrdiff_t>(3), messages.end());
    CHECK_EQ(tail.size(), static_cast<size_t>(3));
    CHECK(CmdAt(tail[0]) == static_cast<uint16_t>(RdpGfxCmdId::kStartFrame));
    CHECK(CmdAt(tail[1]) == static_cast<uint16_t>(RdpGfxCmdId::kWireToSurface1));
    CHECK(CmdAt(tail.back()) == static_cast<uint16_t>(RdpGfxCmdId::kEndFrame));

    rtsc::proto::RdpGfxStartFrame sf;
    CHECK(rtsc::proto::ParseRdpGfxStartFrame(tail[0].data(), tail[0].size(),
                                             sf) == Status::Ok);
    rtsc::proto::RdpGfxEndFrame ef;
    CHECK(rtsc::proto::ParseRdpGfxEndFrame(tail.back().data(), tail.back().size(),
                                           ef) == Status::Ok);
    CHECK_EQ(sf.frame_id, ef.frame_id);

    // The surface id is 0 (primary), the bitmap covers the whole buffer, and
    // the pixel payload reached the wire unchanged.
    rtsc::proto::RdpGfxWireToSurface1 w;
    CHECK(rtsc::proto::ParseRdpGfxWireToSurface1(tail[1].data(), tail[1].size(),
                                                 w) == Status::Ok);
    CHECK_EQ(w.surface_id, static_cast<uint16_t>(0));
    CHECK_EQ(w.dest_rect.left, static_cast<uint16_t>(0));
    CHECK_EQ(w.dest_rect.top, static_cast<uint16_t>(0));
    CHECK_EQ(w.dest_rect.right, static_cast<uint16_t>(32));
    CHECK_EQ(w.dest_rect.bottom, static_cast<uint16_t>(16));
    CHECK_EQ(w.bitmap_data_length, static_cast<uint32_t>(32 * 16 * 4));
    CHECK_EQ(w.bitmap_data[0], static_cast<uint8_t>(0x42));
}

// The bitmap may not exceed the negotiated width*height*4: a capture that
// returned less would make the declared length disagree with the body.
RTSC_TEST(rdpgfx_server_frame_refuses_a_short_capture) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());

    const size_t before = sent.pdus.size();
    cap.fail_next = true;
    CHECK(!gfx.SendFrame(32, 16));
    CHECK_EQ(sent.pdus.size(), before);
    CHECK_EQ(gfx.frame_send_count(), static_cast<unsigned>(0));

    // A zero geometry cannot be encoded either.
    CHECK(!gfx.SendFrame(0, 16));
    CHECK_EQ(gfx.frame_send_count(), static_cast<unsigned>(0));
}

// A CAPS_ADVERTISE that does not offer VERSION8 cannot be confirmed: confirming
// an unoffered version makes the client ignore the whole stream.
RTSC_TEST(rdpgfx_server_rejects_an_unoffered_capability_set) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());

    // Advertise only VERSION107, which this server does not confirm.
    rtsc::proto::ByteWriter w;
    w.u16le(static_cast<uint16_t>(RdpGfxCmdId::kCapsAdvertise));
    w.u16le(0);
    w.u32le(8 + 2 + 8 + 4);
    w.u16le(1);
    w.u32le(rtsc::proto::kRdpGfxCapVersion107);
    w.u32le(4);
    w.u32le(0);
    const std::vector<uint8_t> adv = w.take();
    const auto chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(chunk.data(), chunk.size());
    CHECK(!gfx.ready());
    CHECK_EQ(gfx.confirm_count(), static_cast<unsigned>(0));
    CHECK(gfx.malformed_pdu_count() >= 1);
    CHECK(!gfx.SendFrame(8, 8));
}

// A DYNVC_CLOSE drops the channel: frames stop and the state is reported.
RTSC_TEST(rdpgfx_server_channel_close_resets_ready) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    const std::vector<uint8_t> close_pdu =
        rtsc::proto::BuildDynvcPdu(DynvcCmd::kClose, 0, gfx.channel_id(), {});
    transport.OnChannelData(Chunk(close_pdu).data(), Chunk(close_pdu).size());
    CHECK(!gfx.channel_opened());
    CHECK(!gfx.ready());
    CHECK(!gfx.SendFrame(8, 8));
}

// A frame is bounded by START_FRAME and END_FRAME ([MS-RDPEGFX] 3.3.5.11/.12).
// When the transport rejects a WIRE_TO_SURFACE band the server stops pushing
// that frame, but it must still close the frame it opened: an unterminated
// START_FRAME leaves the client's frame context open, so every later frame
// whose id differs is dropped as a mismatch and the session goes black.
RTSC_TEST(rdpgfx_server_closes_the_frame_when_a_band_send_fails) {
    // The send hook refuses the WIRE_TO_SURFACE band that follows START_FRAME,
    // which is the failure a frame must survive: the real transport cannot fail
    // mid-frame (its send function is void), so the hook is the injection point.
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());
    const auto pre = GraphicsMessages(sent);  // exchange messages only
    // The hook refuses the WIRE_TO_SURFACE band that follows START_FRAME.
    gfx.set_send_hook([&](const std::vector<uint8_t>& pdu) {
        // The hook sees the graphics PDU itself, not a channel chunk.
        const uint16_t cmd =
            static_cast<uint16_t>(pdu[0] | (static_cast<uint16_t>(pdu[1]) << 8));
        if (cmd == static_cast<uint16_t>(RdpGfxCmdId::kWireToSurface1)) {
            return false;
        }
        return true;
    });
    CHECK(!gfx.SendFrame(32, 16));
    // The refused band aborts the frame's body, but the frame STARTED must be
    // closed: a client keeps its frame context open until END_FRAME, and every
    // later frame whose id differs is then dropped as a mismatch.
    const auto messages = GraphicsMessages(sent);
    REQUIRE(messages.size() == pre.size() + 4);
    CHECK(CmdAt(messages.back()) ==
          static_cast<uint16_t>(RdpGfxCmdId::kEndFrame));
    rtsc::proto::RdpGfxStartFrame sf;
    CHECK(rtsc::proto::ParseRdpGfxStartFrame(
              messages[pre.size() + 2].data(), messages[pre.size() + 2].size(),
              sf) == Status::Ok);
    rtsc::proto::RdpGfxEndFrame ef;
    CHECK(rtsc::proto::ParseRdpGfxEndFrame(messages.back().data(),
                                           messages.back().size(), ef) == Status::Ok);
    CHECK_EQ(sf.frame_id, ef.frame_id);
    // The aborted attempt is not counted as a delivered frame.
    CHECK_EQ(gfx.frame_send_count(), static_cast<unsigned>(0));
}

// [MS-RDPEGFX] 3.2.5.13: once processed, the frameId MUST be removed from the
// Unacknowledged Frames ADM element. The element is a set of frame ids, so a
// second FRAME_ACKNOWLEDGE naming an id that is no longer in flight must not
// change the window at all. A counter decremented on every ack instead lets a
// replayed id drive frames_in_flight to zero while later frames are still
// unacknowledged, which silently widens ShouldBackpressure's window and floods
// a client that is actually lagging.
RTSC_TEST(rdpgfx_server_ignores_a_replayed_frame_acknowledgement) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    // Two frames (ids 1 and 2), then frame 1 is acknowledged twice.
    CHECK(gfx.SendFrame(8, 8));
    CHECK(gfx.SendFrame(8, 8));
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(2));

    const auto send_ack = [&](uint32_t queue_depth, uint32_t frame_id) {
        const std::vector<uint8_t> ack =
            rtsc::proto::WriteRdpGfxFrameAcknowledge(queue_depth, frame_id, 1);
        const auto chunk =
            Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                             gfx.channel_id(), ack));
        transport.OnChannelData(chunk.data(), chunk.size());
    };

    send_ack(0, 1);
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(1));
    CHECK_EQ(gfx.frame_acknowledge_count(), static_cast<unsigned>(1));

    // The replay names an id that was already removed: no state may change, so
    // the one frame that really is in flight still fills a window of 1.
    send_ack(0, 1);
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(1));
    CHECK_EQ(gfx.frame_acknowledge_count(), static_cast<unsigned>(2));
    CHECK(gfx.ShouldBackpressure(1));
    CHECK(!gfx.ShouldBackpressure(2));

    // An id this server never sent is unknown, not "one more removal".
    send_ack(0, 999);
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(1));
    CHECK_EQ(gfx.frame_acknowledge_count(), static_cast<unsigned>(3));

    // Acknowledging frame 2 out of order drains the window normally.
    send_ack(0, 2);
    CHECK_EQ(gfx.frames_in_flight(), static_cast<uint32_t>(0));
    CHECK(!gfx.ShouldBackpressure(2));
}

// batch740: DYNVC_CLOSE ends the channel session, so its per-session counters
// restart exactly as RdpGfxClient::OnChannelClosed does for the other end. A
// count left behind attributes the dead session's totals to whatever the
// operator reads next; with a client-initiated close the frame and surface
// counters are the ones an operator would misread as a stalled new session.
RTSC_TEST(rdpgfx_server_channel_close_restarts_per_session_counters) {
    Sent sent;
    DrdynvcServer transport([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    Capture cap;
    RdpGfxServer gfx(transport, [&cap](uint16_t w, uint16_t h,
                                       std::vector<uint8_t>& rgba) {
        return cap(w, h, rgba);
    });
    gfx.Start();
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    transport.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    const std::vector<uint8_t> adv =
        rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), adv));
    transport.OnChannelData(adv_chunk.data(), adv_chunk.size());
    CHECK(gfx.ready());

    CHECK(gfx.SendFrame(8, 8));
    CHECK_EQ(gfx.frame_send_count(), static_cast<unsigned>(1));
    CHECK(gfx.create_surface_count() >= static_cast<unsigned>(1));
    CHECK(gfx.map_surface_count() >= static_cast<unsigned>(1));

    // Exercise the remaining counters so their restart is observable rather
    // than vacuously zero.
    rtsc::proto::MonitorDef mon;
    mon.left = 0;
    mon.top = 0;
    mon.right = 7;   // inclusive ([MS-RDPBCGR] 2.2.1.3.6.1)
    mon.bottom = 7;
    mon.flags = rtsc::proto::MonitorDef::kPrimary;
    CHECK(gfx.SendResetGraphics(8, 8, {mon}));
    CHECK(gfx.reset_graphics_count() >= static_cast<unsigned>(1));

    const std::vector<uint8_t> short_offer = {0x10, 0x00, 0x00, 0x00,
                                              0x0A, 0x00, 0x00, 0x00};
    const auto short_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0,
                                         gfx.channel_id(), short_offer));
    transport.OnChannelData(short_chunk.data(), short_chunk.size());
    CHECK(gfx.malformed_pdu_count() >= static_cast<unsigned>(1));

    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries = {
        {0x1111111111111111ull, 4096}};
    const auto offer_chunk =
        Chunk(rtsc::proto::BuildDynvcPdu(
            DynvcCmd::kDataFirst, 0, gfx.channel_id(),
            rtsc::proto::WriteRdpGfxCacheImportOffer(entries)));
    transport.OnChannelData(offer_chunk.data(), offer_chunk.size());
    CHECK(gfx.cache_import_offer_count() >= static_cast<unsigned>(1));
    CHECK(gfx.cache_import_reply_count() >= static_cast<unsigned>(1));

    const std::vector<uint8_t> close_pdu =
        rtsc::proto::BuildDynvcPdu(DynvcCmd::kClose, 0, gfx.channel_id(), {});
    transport.OnChannelData(Chunk(close_pdu).data(), Chunk(close_pdu).size());
    CHECK(!gfx.channel_opened());
    CHECK(!gfx.ready());

    CHECK_EQ(gfx.frame_send_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.create_surface_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.map_surface_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.advertise_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.confirm_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.reset_graphics_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.cache_import_offer_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.cache_import_reply_count(), static_cast<unsigned>(0));
    CHECK_EQ(gfx.malformed_pdu_count(), static_cast<unsigned>(0));
}

int main() { return ::rtsc::test::run_all("rtsc_rdpgfx_server_tests"); }

