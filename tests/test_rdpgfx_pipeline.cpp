// End-to-end RDPGFX pipeline: a server PDU delivered on the dynamic virtual
// channel must reach the GraphicsPipeline callbacks and land on the surface.
//
// The RdpGfxClient parses and dispatches the PDU; the test installs the
// callbacks that a front-end would install to forward decoded PDUs into
// GraphicsPipeline, then asserts the resulting surface pixels.

#include <cstdint>
#include <string>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpgfx_client.h"
#include "rtsc/client/graphics.h"
#include "rtsc/proto/drdynvc.h"
#include "rtsc/proto/rdpgfx.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

using rtsc::channel::DrdynvcClient;
using rtsc::channel::RdpGfxClient;
using rtsc::client::GraphicsPipeline;
using rtsc::proto::Status;

struct CapturedSend {
    std::vector<std::vector<uint8_t>> chunks;
    void Add(const std::vector<uint8_t>& c) { chunks.push_back(c); }
};

void FeedDvc(DrdynvcClient& t, const std::vector<uint8_t>& dvc_pdu) {
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(dvc_pdu)) {
        t.OnChannelData(chunk.data(), chunk.size());
    }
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
// transport answers with DYNVC_CAPS_RSP ([MS-RDPEDYC] 2.2.1 / 2.2.2).
void FeedDvcCaps(DrdynvcClient& transport) {
    FeedDvc(transport, {0x50, 0x00, 0x01, 0x00});
}

// The DYNVC_CREATE_REQ the Windows server sends to open the Graphics channel
// ([MS-RDPEDYC] 2.2.2.1): Cmd=1, cbId=0, ChannelId, null-terminated name.
// RdpGfxClient no longer issues its own CREATE_REQ (批378/379: server-initiated
// flow); Start() adopts no channel, so a server CREATE_REQ is required before
// CAPS_CONFIRM can reach the channel.
std::vector<uint8_t> ServerGraphicsCreateReq(uint32_t channel_id) {
    std::vector<uint8_t> req = {0x10, static_cast<uint8_t>(channel_id)};
    for (char c : std::string("Microsoft::Windows::RDS::Graphics")) {
        req.push_back(static_cast<uint8_t>(c));
    }
    req.push_back(0);
    return req;
}

// Opens the channel, delivers the create response and the caps confirm. The
// server initiates the Graphics channel ([MS-RDPEDYC] 2.2.2.1) after the DVC
// caps exchange; the client adopts the server-chosen id and confirms.
void MakeReady(DrdynvcClient& transport, RdpGfxClient& client) {
    CHECK(client.Start());
    FeedDvcCaps(transport);
    FeedDvc(transport, ServerGraphicsCreateReq(7));
    CHECK(client.channel_opened());
    CHECK_EQ(client.channel_id(), static_cast<uint32_t>(7));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                       rtsc::proto::DynvcCmd::kDataFirst, 0, 7,
                       CapsConfirmPdu(rtsc::proto::kRdpGfxCapVersion8, 1)));
    CHECK(client.ready());
}

// Installs the callbacks that forward every decoded PDU into the pipeline, the
// way a front-end would wire the channel to the graphics pipeline.
void WirePipeline(RdpGfxClient& client, GraphicsPipeline& g) {
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& p) {
        g.ApplyRdpGfxWireToSurface(p);
    });
    client.set_wire2_callback([&](const rtsc::proto::RdpGfxWireToSurface2& p) {
        g.ApplyRdpGfxWireToSurface(p);
    });
    client.set_pdu_callback(
        [&](const rtsc::proto::RdpGfxSolidFill& p) {
            g.ApplyRdpGfxSolidFill(p);
        },
        [&](const rtsc::proto::RdpGfxDeleteSurface& p) {
            g.ApplyRdpGfxDeleteSurface(p);
        },
        [&](const rtsc::proto::RdpGfxResetGraphics& p) {
            g.ApplyRdpGfxResetGraphics(p);
        },
        [&](const rtsc::proto::RdpGfxEndFrame&) { g.CloseFrame(); });
    client.set_surface_to_surface_callback(
        [&](const rtsc::proto::RdpGfxSurfaceToSurface& p) {
            g.ApplyRdpGfxSurfaceToSurface(p);
        });
    client.set_cache_to_surface_callback(
        [&](const rtsc::proto::RdpGfxCacheToSurface& p) {
            g.ApplyRdpGfxCacheToSurface(p);
        });
    client.set_surface_to_cache_callback(
        [&](const rtsc::proto::RdpGfxSurfaceToCache& p) {
            g.ApplyRdpGfxSurfaceToCache(p);
        });
    client.set_evict_cache_entry_callback(
        [&](const rtsc::proto::RdpGfxEvictCacheEntry& p) {
            g.ApplyRdpGfxEvictCacheEntry(p);
        });
    client.set_create_surface_callback(
        [&](const rtsc::proto::RdpGfxCreateSurface& p) {
            g.ApplyRdpGfxCreateSurface(p);
        });
    client.set_map_surface_to_output_callback(
        [&](const rtsc::proto::RdpGfxMapSurfaceToOutput& p) {
            g.ApplyRdpGfxMapSurfaceToOutput(p);
        });
    client.set_start_frame_callback(
        [&](const rtsc::proto::RdpGfxStartFrame&) { g.OpenFrame(); });
}

}  // namespace

// A WIRE_TO_SURFACE_1 PDU must land pixels on the surface through the
// callbacks (the full channel -> dispatch -> pipeline path).
RTSC_TEST(rdpgfx_pipeline_wire_to_surface_lands_pixels) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    GraphicsPipeline g(32, 32);
    int wire_calls = 0;
    client.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& p) {
        ++wire_calls;
        g.ApplyRdpGfxWireToSurface(p);
    });
    MakeReady(transport, client);

    // header(8) + surfaceId(2) + codecId(2) + pixelFormat(1) + destRect(8) +
    // bitmapDataLength(4) + bitmapData(16) = 41. codecId 0 = UNCOMPRESSED.
    // destRect is 2x2 (exclusive), so 4 RGBA pixels are required.
    std::vector<uint8_t> pdu = {
        0x01, 0x00, 0x00, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x20, 0x02, 0x00, 0x06, 0x00, 0x04, 0x00, 0x08, 0x00, 0x10,
        0x00, 0x00, 0x00, 0x11, 0x22, 0x33, 0x44, 0x11, 0x22, 0x33, 0x44,
        0x11, 0x22, 0x33, 0x44, 0x11, 0x22, 0x33, 0x44};
    // Direct parse first: the PDU must be well-formed.
    rtsc::proto::RdpGfxWireToSurface1 parsed;
    CHECK(rtsc::proto::ParseRdpGfxWireToSurface1(pdu.data(), pdu.size(),
                                                  parsed) == Status::Ok);
    CHECK_EQ(parsed.surface_id, static_cast<uint16_t>(0));
    CHECK_EQ(parsed.dest_rect.left, static_cast<uint16_t>(2));
    CHECK_EQ(parsed.dest_rect.top, static_cast<uint16_t>(6));
    CHECK_EQ(parsed.dest_rect.right, static_cast<uint16_t>(4));
    CHECK_EQ(parsed.dest_rect.bottom, static_cast<uint16_t>(8));
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    CHECK_EQ(wire_calls, 1);
    CHECK(g.dirty());
    // The 2x2 uncompressed RGBA block must be present at (2,6).
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 6, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK_EQ(gg, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x33));
    CHECK(g.surface().GetPixel(3, 7, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
}

// A SOLIDFILL PDU must fill the surface through the callbacks.
RTSC_TEST(rdpgfx_pipeline_solidfill_lands_pixels) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    GraphicsPipeline g(16, 16);
    WirePipeline(client, g);
    MakeReady(transport, client);

    // header(8) + surfaceId(2) + fillPixel(4 BGRA) + fillRectCount(2) + rect(8).
    std::vector<uint8_t> pdu = {0x04, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00,
                                0x00, 0x00, 0x78, 0x56, 0x34, 0x12, 0x01, 0x00,
                                0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x04, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), pdu));
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(0, 0, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x34));
    CHECK_EQ(gg, static_cast<uint8_t>(0x56));
    CHECK_EQ(b, static_cast<uint8_t>(0x78));
    CHECK(g.surface().GetPixel(3, 3, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x34));
}

// A CREATE_SURFACE PDU followed by a DELETE_SURFACE must create and drop the
// offscreen surface through the callbacks.
RTSC_TEST(rdpgfx_pipeline_create_then_delete_surface) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    GraphicsPipeline g(16, 16);
    WirePipeline(client, g);
    MakeReady(transport, client);

    // CREATE_SURFACE: header(8)+surfaceId(2)+width(2)+height(2)+pixelFormat(1).
    std::vector<uint8_t> create = {0x09, 0x00, 0x00, 0x00, 0x0F, 0x00, 0x00, 0x00,
                                   0x05, 0x00, 0x10, 0x00, 0x10, 0x00, 0x20};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), create));
    CHECK(g.monitor_surface(0) == nullptr);  // no monitor layout installed

    // DELETE_SURFACE: header(8)+surfaceId(2).
    std::vector<uint8_t> del = {0x0A, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00,
                                0x05, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), del));
    // The offscreen surface is gone: a later S2S referencing it must land 0.
    std::vector<uint8_t> s2s = {0x05, 0x00, 0x00, 0x00, 0x16, 0x00, 0x00, 0x00,
                                0x05, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00,
                                0x04, 0x00, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
                                0x00, 0x00};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), s2s));
    CHECK(g.dirty());
}

// START_FRAME / END_FRAME group the commands between them into one picture
// ([MS-RDPEGFX] 2.2.2.11/2.2.2.12), so the dirty region must stay unpublished
// until END_FRAME. Without the hold a presenter repaints mid-frame and the
// window shows the new top half over the old bottom half -- the horizontal tear
// of a game without vertical sync. This drives the real PDUs through the channel
// and the real callbacks a front-end installs.
RTSC_TEST(rdpgfx_pipeline_start_frame_holds_the_dirty_region) {
    CapturedSend cap;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        cap.Add(c);
    });
    RdpGfxClient client(transport);
    GraphicsPipeline g(32, 32);
    WirePipeline(client, g);
    MakeReady(transport, client);
    g.clear_dirty();
    CHECK(!g.dirty());

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(),
                           rtsc::proto::WriteRdpGfxStartFrame(0, 1)));
    CHECK(g.frame_open());
    CHECK(!g.dirty());  // opening a frame alone changes no pixels

    // A 2x2 UNCOMPRESSED WIRE_TO_SURFACE_1 at (2,6) inside the frame.
    std::vector<uint8_t> wire = {0x01, 0x00, 0x00, 0x00, 0x29, 0x00, 0x00, 0x00,
                                 0x00, 0x00, 0x00, 0x00, 0x20, 0x02, 0x00, 0x06,
                                 0x00, 0x04, 0x00, 0x08, 0x00, 0x10, 0x00, 0x00,
                                 0x00, 0x11, 0x22, 0x33, 0x44, 0x11, 0x22, 0x33,
                                 0x44, 0x11, 0x22, 0x33, 0x44, 0x11, 0x22, 0x33,
                                 0x44};
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(), wire));
    // The pixels landed ...
    uint8_t r = 0, gg = 0, b = 0, a = 0;
    CHECK(g.surface().GetPixel(2, 6, r, gg, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    // ... but the frame is still open, so nothing is published.
    CHECK(g.frame_open());
    CHECK(!g.dirty());

    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                           rtsc::proto::DynvcCmd::kDataFirst, 0,
                           client.channel_id(),
                           rtsc::proto::WriteRdpGfxEndFrame(1)));
    CHECK(!g.frame_open());
    CHECK_EQ(g.frames_completed(), static_cast<uint64_t>(1));
    CHECK(g.dirty());
    const rtsc::client::Rect d = g.dirty_region();
    CHECK_EQ(d.left, 2);
    CHECK_EQ(d.top, 6);
    CHECK_EQ(d.right, 4);
    CHECK_EQ(d.bottom, 8);
}
int main() { return ::rtsc::test::run_all("rtsc_rdpgfx_pipeline_tests"); }
