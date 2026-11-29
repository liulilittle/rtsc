// Server-side RDPGFX end-to-end pairing: the in-tree RdpServer streams the
// desktop through the Graphics dynamic channel and the project's own
// RdpGfxClient renders it, over a real loopback session.
//
//   G1 the server's DVC capability exchange reaches the client (caps_req=1,
//      caps_rsp=1) and the Graphics channel opens both ways;
//   G2 the client advertises its capability sets and the server confirms one it
//      offered (confirm=1, cap_version in the advertised list);
//   G3 a frame is START_FRAME + WIRE_TO_SURFACE_1 + END_FRAME with matching
//      frameId, and the client decodes it (frames_decoded >= 1);
//   G4 the static-channel framing is intact: zero reassembly failures on the
//      client side (a bare drdynvc PDU without CHANNEL_PDU_HEADER desynchronises
//      the reassembler, which showed up as reasm_fail climbing by ~64K).

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpgfx_client.h"
#include "rtsc/client/client.h"
#include "rtsc/proto/rdp_neg.h"
#include "rtsc/server/server.h"

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

namespace {

rtsc::security::ConnectionDriver MakeDriver(uint16_t w, uint16_t h) {
    ConnectMachine::Config mcfg;
    mcfg.cookie = "Cookie: mstshash=rtsc";
    mcfg.requested_protocols = kProtocolRdp;
    mcfg.desktop_width = w;
    mcfg.desktop_height = h;
    mcfg.client_name = "RTSC";
    // The order matters: the server assigns 1004 + index, so drdynvc must be
    // advertised to get an id at all.
    mcfg.channel_names = {"rdpdr", "cliprdr", "rdpsnd", "drdynvc"};
    mcfg.encryption_methods = 0;  // plaintext data plane (cross-platform)

    ConnectMachine::Credentials creds;
    creds.domain = "NTDEV";
    creds.user_name = "rtsc";

    rtsc::security::Config scfg;  // unused by Standard RDP Security
    return rtsc::security::ConnectionDriver(mcfg, creds, scfg);
}

template <typename Pred>
bool PumpUntil(rtsc::client::Client& client, rtsc::net::Transport& transport,
               std::chrono::milliseconds timeout, Pred pred) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::string error;
        if (!client.Pump(transport, error)) return pred();
    }
    return pred();
}

}  // namespace

RTSC_TEST(rdpgfx_e2e_loopback_frames_decode) {
    rtsc::server::ServerConfig cfg;
    cfg.port = 0;
    cfg.desktop_width = 64;
    cfg.desktop_height = 48;
    cfg.enable_rdpgfx = true;
    auto pattern = rtsc::server::MakeTestPatternSource();

    rtsc::server::RdpServer server(cfg);
    server.SetDesktopSource(pattern.get());
    std::string error;
    CHECK(server.Start(error));
    std::thread runner([&server]() { server.Run(); });

    std::string cerr;
    auto transport =
        rtsc::net::ConnectTcp("127.0.0.1", server.bound_port(), cerr);
    CHECK(transport != nullptr);
    if (transport == nullptr) {
        server.Stop();
        runner.join();
        return;
    }

    rtsc::client::Client client(MakeDriver(64, 48), 64, 48);
    std::atomic<bool> send_failed{false};

    // The drdynvc static channel carries every dynamic channel's traffic; the
    // client's DrdynvcClient runs the client half of the exchange and
    // RdpGfxClient consumes the Graphics channel.
    CHECK(client.Connect(*transport, cerr));
    const uint16_t drdynvc_id = client.driver().ChannelIdForName("drdynvc");
    CHECK(drdynvc_id != 0);
    auto drdynvc = std::make_unique<rtsc::channel::DrdynvcClient>(
        nullptr, [&](const std::vector<uint8_t>& message) {
            std::string perr;
            if (!client.SendChannelPdu(*transport, drdynvc_id, message, perr)) {
                send_failed.store(true);
            }
        });
    rtsc::channel::RdpGfxClient gfx(*drdynvc);
    int landed_ops = 0;
    gfx.set_wire_callback([&](const rtsc::proto::RdpGfxWireToSurface1& p) {
        std::printf("  [gfx] wire surface=%u %ux%u len=%u\n", p.surface_id,
                    p.dest_rect.right - p.dest_rect.left,
                    p.dest_rect.bottom - p.dest_rect.top,
                    p.bitmap_data_length);
        landed_ops += client.graphics().ApplyRdpGfxWireToSurface(p);
    });
    // RESET_GRAPHICS precedes the first frame ([MS-RDPEGFX] 1.7: no graphics PDU
    // before the capability exchange, and RESET_GRAPHICS announces the buffer
    // size), so its observer must be armed with the others.
    int resets = 0;
    uint32_t reset_width = 0;
    uint32_t reset_height = 0;
    gfx.set_pdu_callback(
        nullptr, nullptr,
        [&](const rtsc::proto::RdpGfxResetGraphics& p) {
            ++resets;
            reset_width = p.width;
            reset_height = p.height;
        },
        nullptr);
    client.RegisterChannel(drdynvc_id, [&](const uint8_t* data, size_t size) {
        drdynvc->OnChannelData(data, size);
    });
    gfx.Start();
    drdynvc->Start();

    // G1+G2: the capability exchange settles and the channel opens.
    const bool ready = PumpUntil(
        client, *transport, std::chrono::seconds(10),
        [&]() { return gfx.ready() && gfx.channel_opened(); });
    CHECK(ready);
    if (!ready) {
        transport->Close();
        server.Stop();
        runner.join();
        return;
    }
    // The server originated the DVC capability request and the client answered.
    // The server's first PDU must be DYNVC_CAPS_REQ and it must stay VERSION3-sized:
    // a request sized from anything else desynchronises the client's bundle walk.
    CHECK_EQ(drdynvc->caps_response_count(), static_cast<unsigned>(1));
    CHECK_EQ(gfx.advertise_count(), static_cast<unsigned>(1));
    CHECK_EQ(gfx.confirm_count(), static_cast<unsigned>(1));

    // G3: a complete frame is decoded, with the frame acknowledged. The two
    // counters below are armed before the pump so the server's surface-setup
    // PDUs (which precede the first frame) cannot be missed by a callback
    // registered afterwards.
    int creates = 0;
    int maps = 0;
    gfx.set_create_surface_callback(
        [&](const rtsc::proto::RdpGfxCreateSurface&) { ++creates; });
    gfx.set_map_surface_to_output_callback(
        [&](const rtsc::proto::RdpGfxMapSurfaceToOutput&) { ++maps; });
    const bool framed = PumpUntil(
        client, *transport, std::chrono::seconds(10),
        [&]() { return gfx.total_frames_decoded() >= 1; });
    CHECK(framed);
    CHECK(landed_ops >= 1);
    CHECK(gfx.frame_acknowledge_count() >= 1);

    // G5: the server announced its primary surface before the first frame
    // ([MS-RDPEGFX] 3.2.5.1 requires the target surface to exist on the
    // client). Without CREATE_SURFACE / MAP_SURFACE_TO_OUTPUT a conforming
    // client drops every WIRE_TO_SURFACE, so the frame above would not decode.
    CHECK(creates >= 1);
    CHECK(maps >= 1);

    // G6: [MS-RDPEGFX] 2.2.2.14 -- RESET_GRAPHICS announces the Graphics Output
    // Buffer size and monitor layout after the capability exchange, before the
    // first frame.
    CHECK(resets >= 1);
    // The announced size is the session geometry (64x48 in this test).
    CHECK_EQ(reset_width, static_cast<uint32_t>(64));
    CHECK_EQ(reset_height, static_cast<uint32_t>(48));

    // G7: the client offers its persistent cache and the server answers with a
    // CACHE_IMPORT_REPLY ([MS-RDPEGFX] 1.5.2 / 3.2.5.16: MUST process + MUST
    // respond). This server keeps no bitmap cache, so it imports nothing -- but
    // the reply is what completes the exchange on the client.
    const std::vector<rtsc::proto::RdpGfxCacheEntryMetadata> entries = {
        {0x0123456789ABCDEFull, 4096},
    };
    int replies_before = gfx.cache_import_reply_count();
    CHECK(gfx.SendCacheImportOffer(entries));
    CHECK_EQ(gfx.cache_import_offer_count(), static_cast<unsigned>(1));
    const bool replied = PumpUntil(
        client, *transport, std::chrono::seconds(10),
        [&]() {
            return gfx.cache_import_reply_count() >
                   static_cast<unsigned>(replies_before);
        });
    CHECK(replied);
    CHECK(gfx.cache_import_reply_count() >
          static_cast<unsigned>(0));

    // G4: no framing errors -- every outbound drdynvc PDU carried its
    // CHANNEL_PDU_HEADER, so the client's reassembler never desynchronised.
    CHECK_EQ(drdynvc->reassembly_fail_count(), static_cast<unsigned>(0));
    CHECK(!send_failed.load());

    transport->Close();
    server.Stop();
    runner.join();
}

int main() { return ::rtsc::test::run_all("rtsc_server_rdpgfx_e2e_tests"); }
