// Tests for tools/rtsc_server/diag_format.cpp.
#include "diag_format.h"

#include <memory>
#include <string>
#include <vector>

#include "rtsc/audio/audio_source.h"
#include "rtsc/channel/cliprdr_server.h"
#include "rtsc/channel/drdynvc_server.h"
#include "rtsc/proto/cliprdr.h"
#include "rtsc/proto/drdynvc.h"
#include "rtsc/channel/rdpdr_server.h"
#include "rtsc/channel/rdpgfx_server.h"
#include "rtsc/channel/rdpsnd_server.h"
#include "rtsc/server/server.h"
#include "test_main.h"

namespace {

using rtsc::server::diag::FormatSessionDiagLine;
using rtsc::server::diag::SessionDiagSample;

RTSC_TEST(session_diag_line_has_all_three_channels) {
    SessionDiagSample s;
    s.session_id = 7;
    s.has_cliprdr = true;
    s.cliprdr.monitor_ready = 11;
    s.cliprdr.clip_caps = 12;
    s.cliprdr.client_caps = 13;
    s.cliprdr.remote_format_list = 14;
    s.cliprdr.local_format_list = 15;
    s.cliprdr.format_data_request = 16;
    s.cliprdr.format_data_applied = 17;
    s.cliprdr.format_data_apply_fail = 18;
    s.cliprdr.format_list_response = 19;
    s.cliprdr.format_list_response_received = 20;
    s.cliprdr.temp_directory = 21;
    s.cliprdr.lock_clipdata = 22;
    s.cliprdr.unlock_clipdata = 23;
    s.cliprdr.malformed_pdu = 24;
    s.has_rdpdr = true;
    s.rdpdr.server_announce = 31;
    s.rdpdr.server_capability = 32;
    s.rdpdr.client_announce = 33;
    s.rdpdr.client_name = 34;
    s.rdpdr.clientid_confirm = 35;
    s.rdpdr.client_capability = 36;
    s.rdpdr.device_list_announce = 37;
    s.rdpdr.device_reply = 38;
    s.rdpdr.device_io_request = 39;
    s.rdpdr.device_io_completion = 40;
    s.rdpdr.device_io_timeout = 41;
    s.rdpdr.unknown_completion = 42;
    s.rdpdr.out_of_order = 43;
    s.rdpdr.outstanding = 44;
    s.rdpdr.malformed_pdu = 45;
    s.has_rdpsnd = true;
    s.rdpsnd.server_formats = 51;
    s.rdpsnd.client_formats = 52;
    s.rdpsnd.training_sent = 53;
    s.rdpsnd.training_confirm = 54;
    s.rdpsnd.wave2 = 55;
    s.rdpsnd.wave_confirm = 56;
    s.rdpsnd.quality_mode = 57;
    s.rdpsnd.quality_mode_timeout = 58;
    s.rdpsnd.close_sent = 59;
    s.rdpsnd.out_of_order = 60;
    s.rdpsnd.malformed_pdu = 61;
    // batch751: the streaming window ([MS-RDPEA] design 7.1 FP3). A silent client
    // fills the window; a silent capture source never even reaches it. Both look
    // like "no wave_confirm" without these.
    s.rdpsnd.in_flight = 62;
    s.rdpsnd.dropped_blocks = 63;
    s.rdpsnd.bytes_sent = 64;

    const std::string line = FormatSessionDiagLine(s);
    CHECK(line.find("session 7:") != std::string::npos);
    // cliprdr half: the capability pair and the data-request/applied pair must
    // stay distinguishable, as must lock/unlock.
    CHECK(line.find("monitor_ready=11") != std::string::npos);
    CHECK(line.find("caps=12/13") != std::string::npos);
    CHECK(line.find("remote_lists=14 local_lists=15") != std::string::npos);
    CHECK(line.find("data_req=16 data_applied=17 apply_fail=18") !=
          std::string::npos);
    CHECK(line.find("resp=19/20") != std::string::npos);
    CHECK(line.find("temp_dir=21") != std::string::npos);
    CHECK(line.find("locks=22/23") != std::string::npos);
    CHECK(line.find("cliprdr") != std::string::npos &&
          line.find("malformed=24") != std::string::npos);
    // rdpdr half: io request/completion and timeout are separate lanes.
    CHECK(line.find("announce=31 srv_caps=32") != std::string::npos);
    CHECK(line.find("client_announce=33 name=34 confirm=35") !=
          std::string::npos);
    CHECK(line.find("caps=36 list=37 reply=38") != std::string::npos);
    CHECK(line.find("io=39/40") != std::string::npos);
    CHECK(line.find("io_timeout=41") != std::string::npos);
    CHECK(line.find("unknown_completion=42 out_of_order=43") !=
          std::string::npos);
    CHECK(line.find("outstanding=44") != std::string::npos);
    CHECK(line.find("malformed=45") != std::string::npos);
    // rdpsnd half: the quality-mode pair (grants/timeouts) is one lane, the
    // training pair another.
    CHECK(line.find("formats=51/52") != std::string::npos);
    CHECK(line.find("training=53/54") != std::string::npos);
    CHECK(line.find("wave2=55 wave_confirm=56") != std::string::npos);
    CHECK(line.find("qm=57/58") != std::string::npos);
    CHECK(line.find("close=59 out_of_order=60 malformed=61") !=
          std::string::npos);
    // batch751: the streaming window, so a stalled confirm stream is told apart
    // from a silent capture source.
    CHECK(line.find("in_flight=62 dropped=63 bytes_sent=64") !=
          std::string::npos);
}

RTSC_TEST(session_diag_line_omits_absent_channels_and_zero_state_is_zeros) {
    SessionDiagSample s;
    s.session_id = 3;
    // No channel was created for this session (e.g. rdpsnd disabled): the line
    // must not invent a half, and must still name the session.
    const std::string line = FormatSessionDiagLine(s);
    CHECK(line == "session 3:");
}

RTSC_TEST(session_diag_mapping_reads_each_channel_counter) {
    // The mapping is the part that can silently swap two counters: drive the
    // real channel objects through the same entry points the session uses and
    // check that each snapshot field carries the right number.
    std::vector<std::vector<uint8_t>> cliprdr_sent;
    rtsc::channel::CliprdrServer cliprdr(
        nullptr, [&](const std::vector<uint8_t>& m) { cliprdr_sent.push_back(m); });
    cliprdr.Start();  // sends Clipboard Capabilities + Monitor Ready
    rtsc::server::diag::CliprdrCounters clip;
    rtsc::server::diag::FillCliprdrCounters(cliprdr, clip);
    CHECK_EQ(clip.monitor_ready, cliprdr.monitor_ready_count());
    CHECK_EQ(clip.clip_caps, cliprdr.clip_caps_count());
    CHECK_EQ(clip.malformed_pdu, cliprdr.malformed_pdu_count());
    // Drive one real timeout so the mapping is checked against a non-zero value:
    // with both sides at zero the assertion cannot tell a swapped field from a
    // missing one.
    cliprdr.SetFormatRequestTimeoutMs(50);
    // CLIPRDR_CAPS from the client: cCapabilitiesSets + pad1 + one general set
    // (version 2, flags). The server needs it before serving a data request.
    const std::vector<uint8_t> client_caps = {
        0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x0C, 0x00,
        0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    for (const auto& chunk :
         rtsc::proto::FragmentChannelMessage(client_caps, 1600)) {
        cliprdr.OnChannelData(chunk.data(), chunk.size());
    }
    CHECK(cliprdr.RequestClientFormat(rtsc::proto::kCfUnicodeText));
    cliprdr.Poll(std::chrono::steady_clock::now() + std::chrono::milliseconds(200));
    CHECK_EQ(cliprdr.format_request_timeout_count(), static_cast<unsigned>(1));
    rtsc::server::diag::FillCliprdrCounters(cliprdr, clip);
    CHECK_EQ(clip.req_timeouts, cliprdr.format_request_timeout_count());
    CHECK_EQ(clip.req_timeouts, static_cast<unsigned>(1));
    // batch754: drive the request/answer halves so the mapping is checked against
    // non-zero values (with both sides at zero a swapped field is invisible).
    // FILECONTENTS_REQUEST -> the server answers and counts request + response.
    cliprdr.EnableFileClip();
    rtsc::proto::CliprdrFileContentsRequest fcr;
    fcr.stream_id = 1;
    fcr.lindex = 0;
    fcr.dw_flags = rtsc::proto::kFileContentsSize;
    fcr.n_position_low = 0;
    fcr.n_position_high = 0;
    fcr.cb_requested = 8;
    for (const auto& chunk :
         rtsc::proto::FragmentChannelMessage(
             rtsc::proto::BuildCliprdrPdu(
                 rtsc::proto::CliprdrMsgType::kFileContentsRequest, 0,
                 fcr.encode()),
             1600)) {
        cliprdr.OnChannelData(chunk.data(), chunk.size());
    }
    CHECK_EQ(cliprdr.file_contents_request_received(),
             static_cast<unsigned>(1));
    CHECK_EQ(cliprdr.file_contents_response_sent(),
             static_cast<unsigned>(1));
    rtsc::server::diag::FillCliprdrCounters(cliprdr, clip);
    CHECK_EQ(clip.format_data_request_sent,
             cliprdr.format_data_request_sent());
    CHECK_EQ(clip.format_data_response,
             cliprdr.format_data_response_sent());
    CHECK_EQ(clip.format_data_response_received,
             cliprdr.format_data_response_received());
    CHECK_EQ(clip.file_contents_request,
             cliprdr.file_contents_request_received());
    CHECK_EQ(clip.file_contents_rejected,
             cliprdr.file_contents_request_rejected());
    CHECK_EQ(clip.file_contents_response,
             cliprdr.file_contents_response_sent());
    CHECK_EQ(clip.file_contents_response,
             static_cast<unsigned>(1));
    CHECK_EQ(clip.file_contents_response_received,
             cliprdr.file_contents_response_received());
    // Start() must have moved the two counters it is responsible for; a mapping
    // that read a neighbour field would show zero here.
    CHECK(clip.monitor_ready >= 1);
    CHECK(clip.clip_caps >= 1);

    std::vector<std::vector<uint8_t>> rdpdr_sent;
    rtsc::channel::RdpdrServer rdpdr(
        [&](const std::vector<uint8_t>& m) { rdpdr_sent.push_back(m); });
    rdpdr.Start();  // sends the Server Announce
    rtsc::server::diag::RdpdrCounters rd;
    rtsc::server::diag::FillRdpdrCounters(rdpdr, rd);
    CHECK_EQ(rd.server_announce, rdpdr.server_announce_count());
    CHECK_EQ(rd.server_announce, static_cast<unsigned>(1));
    CHECK_EQ(rd.outstanding, rdpdr.outstanding_count());
    CHECK_EQ(rd.outstanding, static_cast<size_t>(0));

    // rdpsnd needs a capture source; a silent one is enough to read the
    // pre-negotiation counters.
    class SilentSource final : public rtsc::audio::AudioCaptureSource {
     public:
        bool Start() override { return true; }
        void Stop() override {}
        bool Poll(std::vector<uint8_t>& pcm) override {
            pcm.clear();
            return false;
        }
        rtsc::audio::PcmFormat format() const override {
            return rtsc::audio::PcmFormat{2, 44100, 16};
        }
        bool ok() const override { return true; }
    };
    rtsc::channel::RdpsndServer rdpsnd(std::make_unique<SilentSource>(),
                                      [](const std::vector<uint8_t>&) {});
    rtsc::server::diag::RdpsndCounters snd;
    rtsc::server::diag::FillRdpsndCounters(rdpsnd, snd);
    CHECK_EQ(snd.server_formats, rdpsnd.server_formats_count());
    CHECK_EQ(snd.client_formats, rdpsnd.client_formats_count());
    // batch751: the streaming window must be mapped too. Without these three the
    // mapping test passes while a dropped field silently reads as 0 forever.
    CHECK_EQ(snd.in_flight, rdpsnd.in_flight());
    CHECK_EQ(snd.dropped_blocks, rdpsnd.dropped_blocks());
    CHECK_EQ(snd.bytes_sent, rdpsnd.bytes_sent());
    CHECK_EQ(snd.in_flight, static_cast<size_t>(0));
    CHECK_EQ(snd.dropped_blocks, static_cast<unsigned>(0));
    CHECK_EQ(snd.bytes_sent, static_cast<size_t>(0));
}

// batch751: the zero-valued mapping above cannot prove the window fields are
// wired -- a dropped mapping reads 0 exactly like a silent source. Drive the
// server into kReady with a source that produces blocks and let the window fill,
// then require the mapped values to equal the handler's own (non-zero) ones.
// The local client-answer feeders (this suite has no shared rdpsnd helper).
void FeedSnd(rtsc::channel::RdpsndServer& s, rtsc::proto::SndMsgType type,
             const std::vector<uint8_t>& body) {
    const auto pdu = rtsc::proto::BuildSndPdu(type, body);
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(pdu)) {
        s.OnChannelData(chunk.data(), chunk.size());
    }
}

rtsc::proto::SndAudioFormat AdvertisedSndFormat() {
    rtsc::proto::SndAudioFormat f;
    f.format_tag = rtsc::proto::SndAudioFormat::kFormatPcm;
    f.channels = 2;
    f.samples_per_sec = 44100;
    f.avg_bytes_per_sec = 176400;
    f.block_align = 4;
    f.bits_per_sample = 16;
    return f;
}

RTSC_TEST(session_diag_maps_the_rdpsnd_streaming_window) {
    class BlockSource final : public rtsc::audio::AudioCaptureSource {
     public:
        bool Start() override { return true; }
        void Stop() override {}
        bool Poll(std::vector<uint8_t>& pcm) override {
            pcm = {0x01, 0x02, 0x03, 0x04};
            return true;
        }
        rtsc::audio::PcmFormat format() const override {
            return rtsc::audio::PcmFormat{2, 44100, 16};
        }
        bool ok() const override { return true; }
    };
    rtsc::channel::RdpsndServer rdpsnd(
        std::make_unique<BlockSource>(),
        [](const std::vector<uint8_t>&) {});
    rdpsnd.Start();
    // The client answers formats, quality mode and training confirm, moving the
    // channel to kReady ([MS-RDPEA] 3.1.5).
    FeedSnd(rdpsnd, rtsc::proto::SndMsgType::kFormats,
          rtsc::proto::BuildClientFormatsBody(
              static_cast<uint32_t>(rtsc::proto::kSndCapsAlive), 0xFFFFFFFF, 0, 0, 8,
              {AdvertisedSndFormat()}));
    FeedSnd(rdpsnd, rtsc::proto::SndMsgType::kQualityMode,
            rtsc::proto::BuildQualityModeBody(rtsc::proto::kQualityHigh));
    FeedSnd(rdpsnd, rtsc::proto::SndMsgType::kTraining,
            rtsc::proto::BuildTrainingConfirmBody(0, 0));
    CHECK(rdpsnd.phase() == rtsc::channel::RdpsndServer::Phase::kReady);

    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 6; ++i) {
        rdpsnd.Poll(t0 + std::chrono::milliseconds(i * 20));
    }
    CHECK(rdpsnd.wave2_count() > 0);
    CHECK(rdpsnd.in_flight() > 0);
    CHECK(rdpsnd.bytes_sent() > 0);

    rtsc::server::diag::RdpsndCounters snd;
    rtsc::server::diag::FillRdpsndCounters(rdpsnd, snd);
    CHECK_EQ(snd.wave2, rdpsnd.wave2_count());
    CHECK_EQ(snd.in_flight, rdpsnd.in_flight());
    CHECK_EQ(snd.dropped_blocks, rdpsnd.dropped_blocks());
    CHECK_EQ(snd.bytes_sent, rdpsnd.bytes_sent());
    CHECK(snd.in_flight > 0);
    CHECK(snd.bytes_sent > 0);
}

}  // namespace

// DR_CORE_USER_LOGGEDON is the PDU that moves the rdpdr channel to kReady
// ([MS-RDPEFS] 2.2.2.4 / 3.3.1.4). It was counted by the channel but had no
// snapshot field, so the per-session diagnostic line could not tell a session
// that reached kReady from one that stalled at ClientId Confirm -- exactly the
// question the counters exist to answer. Both the mapping and the formatted
// text must carry it.
RTSC_TEST(session_diag_maps_user_loggedon) {
    rtsc::server::diag::CliprdrCounters clip;
    rtsc::server::diag::RdpdrCounters rd;
    rtsc::server::diag::RdpsndCounters snd;
    rtsc::server::diag::SessionDiagSample s;
    s.session_id = 1;
    s.has_rdpdr = true;
    s.rdpdr = rd;
    s.rdpdr.user_loggedon = 3;
    const std::string line = FormatSessionDiagLine(s);
    CHECK(line.find("user_loggedon=3") != std::string::npos);
}

// The mapping must expose the channel counter. NOTE: user_loggedon_count and
// clientid_confirm_count both move 0 -> 1 in the same handshake step and can
// never differ afterwards (SendUserLoggedOn runs once per session), so a
// "reads the neighbour field" mutation of this one line is INDISTINGUISHABLE
// here. The field is still asserted end to end (structure + mapping + text);
// the gap is recorded as unverified rather than papered over.
RTSC_TEST(session_diag_reads_the_user_loggedon_counter) {
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpdrServer rdpdr(
        [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    rdpdr.Start();
    rtsc::server::diag::RdpdrCounters rd;
    rtsc::server::diag::FillRdpdrCounters(rdpdr, rd);
    // Before any client announce both are zero; the point of this check is
    // that the two fields are independent, so assert both are present and
    // equal their own counter (never the neighbour's).
    CHECK_EQ(rd.user_loggedon, rdpdr.user_loggedon_count());
    CHECK_EQ(rd.clientid_confirm, rdpdr.clientid_confirm_count());
    CHECK_EQ(rd.user_loggedon, static_cast<unsigned>(0));
    CHECK_EQ(rd.clientid_confirm, static_cast<unsigned>(0));
}

// The RDPGFX half must appear (structure + mapping + text) exactly like the
// other three channels: a session whose Graphics channel never opened, one
// whose surface was never created and one that streamed frames are otherwise
// indistinguishable on the operator's diagnostic line.
RTSC_TEST(session_diag_line_has_the_rdpgfx_half) {
    rtsc::server::diag::SessionDiagSample s;
    s.session_id = 9;
    s.has_rdpgfx = true;
    s.rdpgfx.caps_request = 71;
    s.rdpgfx.caps_response = 72;
    s.rdpgfx.create_request = 73;
    s.rdpgfx.create_response = 74;
    s.rdpgfx.advertise_received = 75;
    s.rdpgfx.confirm_sent = 76;
    s.rdpgfx.create_surface_sent = 77;
    s.rdpgfx.map_surface_sent = 78;
    s.rdpgfx.reset_graphics_sent = 82;
    s.rdpgfx.frames_in_flight = 3;
    s.rdpgfx.client_queue_depth = 4096;
    s.rdpgfx.acks_suspended = true;
    s.rdpgfx.frame_acknowledge_received = 91;
    s.rdpgfx.qoe_frame_acknowledge_received = 92;
    s.rdpgfx.cache_import_offer_received = 93;
    s.rdpgfx.cache_import_reply_sent = 94;
    s.rdpgfx.frames_sent = 79;
    s.rdpgfx.refused_data = 80;
    s.rdpgfx.drdynvc_malformed = 81;
    s.rdpgfx.rdpgfx_malformed = 82;
    const std::string line = rtsc::server::diag::FormatSessionDiagLine(s);
    CHECK(line.find("caps=71/72") != std::string::npos);
    CHECK(line.find("create=73/74") != std::string::npos);
    CHECK(line.find("advertise=75 confirm=76") != std::string::npos);
    CHECK(line.find("create_surface=77 map_surface=78") != std::string::npos);
    CHECK(line.find("reset_gfx=82") != std::string::npos);
    CHECK(line.find("frames=79") != std::string::npos);
    CHECK(line.find("ack=91/92") != std::string::npos);
    CHECK(line.find("cache_import=93/94") != std::string::npos);
    CHECK(line.find("in_flight=3 qdepth=4096 suspended") != std::string::npos);
    CHECK(line.find("refused_data=80 drdynvc_malformed=81 close=0 client_channels=0 malformed=82") !=
          std::string::npos);
}

// The mapping must read each RDPGFX counter from the channel object, not from a
// neighbour field: a surface-creation count that actually carried the confirm
// count would report "no surface" on every healthy session.
RTSC_TEST(session_diag_maps_the_rdpgfx_counters) {
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::DrdynvcServer transport(
        [&](const std::vector<uint8_t>& p) { sent.push_back(p); });
    class Source final : public rtsc::server::DesktopSource {
     public:
        bool Capture(uint16_t w, uint16_t h,
                     std::vector<uint8_t>& rgba) override {
            rgba.assign(static_cast<size_t>(w) * h * 4, 0);
            return true;
        }
    } source;
    rtsc::channel::RdpGfxServer gfx(transport, [&](uint16_t w, uint16_t h,
                                                   std::vector<uint8_t>& rgba) {
        return source.Capture(w, h, rgba);
    });
    CHECK(gfx.Start());
    const std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kCreate, 0, gfx.channel_id(), {0, 0, 0, 0});
    auto chunk = rtsc::proto::FragmentChannelMessage(rsp, 1600);
    transport.OnChannelData(chunk.front().data(), chunk.front().size());

    // Before any frame nothing but the capability exchange has happened.
    rtsc::server::diag::RdpGfxServerCounters early;
    rtsc::server::diag::FillRdpGfxServerCounters(gfx, transport, early);
    CHECK_EQ(early.caps_request, transport.caps_request_count());
    CHECK_EQ(early.create_surface_sent, static_cast<unsigned>(0));
    CHECK_EQ(early.map_surface_sent, static_cast<unsigned>(0));

    const std::vector<uint8_t> adv = rtsc::proto::WriteRdpGfxCapsAdvertiseMinimal();
    const auto adv_pdu = rtsc::proto::BuildDynvcPdu(rtsc::proto::DynvcCmd::kDataFirst,
                                                    0, gfx.channel_id(), adv);
    auto adv_chunks = rtsc::proto::FragmentChannelMessage(adv_pdu, 1600);
    for (const auto& c : adv_chunks) {
        transport.OnChannelData(c.data(), c.size());
    }
    CHECK(gfx.ready());
    CHECK(gfx.SendFrame(16, 12));

    rtsc::server::diag::RdpGfxServerCounters full;
    rtsc::server::diag::FillRdpGfxServerCounters(gfx, transport, full);
    CHECK_EQ(full.create_surface_sent, gfx.create_surface_count());
    CHECK_EQ(full.create_surface_sent, static_cast<unsigned>(1));
    CHECK_EQ(full.map_surface_sent, gfx.map_surface_count());
    CHECK_EQ(full.map_surface_sent, static_cast<unsigned>(1));
    CHECK_EQ(full.frames_sent, gfx.frame_send_count());
    CHECK_EQ(full.confirm_sent, gfx.confirm_count());
    CHECK_EQ(full.advertise_received, gfx.advertise_count());

    // The flow-control mapping is the part that silently breaks: a server whose
    // ack counter read a neighbour field would report zero acknowledgements on
    // every healthy session.
    const std::vector<uint8_t> ack =
        rtsc::proto::WriteRdpGfxFrameAcknowledge(4096, 1, 1);
    const auto ack_pdu = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kDataFirst, 0, gfx.channel_id(), ack);
    auto ack_chunks = rtsc::proto::FragmentChannelMessage(ack_pdu, 1600);
    for (const auto& c : ack_chunks) {
        transport.OnChannelData(c.data(), c.size());
    }
    rtsc::server::diag::RdpGfxServerCounters acked;
    rtsc::server::diag::FillRdpGfxServerCounters(gfx, transport, acked);
    CHECK_EQ(acked.frame_acknowledge_received, static_cast<unsigned>(1));
    CHECK_EQ(acked.frames_in_flight, gfx.frames_in_flight());
    CHECK_EQ(acked.client_queue_depth, static_cast<uint32_t>(4096));
    CHECK(!acked.acks_suspended);
}

// batch742: the RDPGFX diagnostic half must keep the two protocol layers'
// rejects apart. The drdynvc transport drops malformed DYNVC frames on its own
// ([MS-RDPEDYC] framing / unknown command) while the graphics handler drops
// malformed RDPGFX PDUs; folding both into one number leaves an operator unable
// to tell a broken channel from a broken graphics payload.
RTSC_TEST(session_diag_separates_drdynvc_and_rdpgfx_rejects) {
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::DrdynvcServer transport(
        [&](const std::vector<uint8_t>& p) { sent.push_back(p); });
    class Source final : public rtsc::server::DesktopSource {
     public:
        bool Capture(uint16_t w, uint16_t h,
                     std::vector<uint8_t>& rgba) override {
            rgba.assign(static_cast<size_t>(w) * h * 4, 0);
            return true;
        }
    } source;
    rtsc::channel::RdpGfxServer gfx(transport, [&](uint16_t w, uint16_t h,
                                                   std::vector<uint8_t>& rgba) {
        return source.Capture(w, h, rgba);
    });
    CHECK(gfx.Start());

    // A DYNVC command id this server does not serve (0x09) is a transport-level
    // reject, counted by DrdynvcServer alone. BuildDynvcPdu refuses SoftSync,
    // so the header bytes are written directly.
    rtsc::proto::DynvcHeader dh;
    dh.cmd = static_cast<rtsc::proto::DynvcCmd>(0x09);
    dh.cb_id = 0;  // one-byte ChannelId
    rtsc::proto::ByteWriter dw;
    dh.write(dw);
    const uint8_t wire_channel = static_cast<uint8_t>(gfx.channel_id());
    dw.u8(wire_channel);
    const std::vector<uint8_t> dvc_bad = dw.take();
    auto chunks = rtsc::proto::FragmentChannelMessage(dvc_bad, 1600);
    for (const auto& c : chunks) {
        transport.OnChannelData(c.data(), c.size());
    }

    // A graphics-level reject: a cache import offer shorter than its header.
    const std::vector<uint8_t> gfx_bad = {0x10, 0x00, 0x00, 0x00,
                                          0x0A, 0x00, 0x00, 0x00};
    const auto gfx_pdu = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kDataFirst, 0, gfx.channel_id(), gfx_bad);
    auto gfx_chunks = rtsc::proto::FragmentChannelMessage(gfx_pdu, 1600);
    for (const auto& c : gfx_chunks) {
        transport.OnChannelData(c.data(), c.size());
    }

    CHECK_EQ(transport.malformed_pdu_count(), static_cast<unsigned>(1));
    CHECK_EQ(gfx.malformed_pdu_count(), static_cast<unsigned>(1));

    // batch753: a CLOSE for a channel this server never opened (or already
    // closed) is counted by DrdynvcServer::OnClose but had no diagnostic lane,
    // so a peer that floods closes looked identical to one that never sent any.
    const std::vector<uint8_t> stray_close = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kClose, 0, gfx.channel_id() + 9000, {});
    auto stray_chunks = rtsc::proto::FragmentChannelMessage(stray_close, 1600);
    for (const auto& c : stray_chunks) {
        transport.OnChannelData(c.data(), c.size());
    }
    CHECK(transport.close_count() >= 1);

    rtsc::server::diag::RdpGfxServerCounters c;
    rtsc::server::diag::FillRdpGfxServerCounters(gfx, transport, c);
    CHECK_EQ(c.drdynvc_malformed, transport.malformed_pdu_count());
    CHECK_EQ(c.rdpgfx_malformed, gfx.malformed_pdu_count());
    CHECK_EQ(c.drdynvc_close, transport.close_count());
    // batch757: the peer-opened channel count must come from the real object.
    CHECK_EQ(c.client_channels, transport.client_channel_count());

    SessionDiagSample s;
    s.has_rdpgfx = true;
    s.rdpgfx = c;
    const std::string line = FormatSessionDiagLine(s);
    CHECK(line.find("drdynvc_malformed=1") != std::string::npos);
    CHECK(line.find("malformed=1") != std::string::npos);
    CHECK(line.find("close=") != std::string::npos);
}

// batch746: the server's Format Data Request timeout must be visible. Without
// it an operator seeing data_req>0 with no data_applied cannot tell "the client
// is slow" from "the request was released by a timeout and never answered".
RTSC_TEST(session_diag_has_the_rdpgfx_separation_and_cliprdr_timeouts) {
    SessionDiagSample s;
    s.has_cliprdr = true;
    s.cliprdr.malformed_pdu = 1;
    s.cliprdr.format_data_request = 2;
    s.cliprdr.format_data_applied = 1;
    s.cliprdr.req_timeouts = 3;
    const std::string line = FormatSessionDiagLine(s);
    CHECK(line.find("data_req=2") != std::string::npos);
    CHECK(line.find("req_timeouts=3") != std::string::npos);
    // A snapshot built without the field still prints, so "never timed out" is
    // distinguishable from "field missing".
    SessionDiagSample z;
    z.has_cliprdr = true;
    CHECK(FormatSessionDiagLine(z).find("req_timeouts=0") != std::string::npos);
}

// batch754: the server's clipboard request/answer counters were counted but had
// no diagnostic lane. data_req>0 with data_applied==0 and no answer counted is
// indistinguishable from an answer that arrived and was dropped, and a peer that
// floods FILECONTENTS requests looked identical to one that never sent any.
RTSC_TEST(session_diag_has_the_cliprdr_request_and_answer_counters) {
    SessionDiagSample s;
    s.has_cliprdr = true;
    s.cliprdr.format_data_request = 1;
    s.cliprdr.format_data_request_sent = 2;
    s.cliprdr.format_data_response = 3;
    s.cliprdr.format_data_response_received = 4;
    s.cliprdr.file_contents_request = 5;
    s.cliprdr.file_contents_rejected = 6;
    s.cliprdr.file_contents_response = 7;
    s.cliprdr.file_contents_response_received = 8;
    const std::string line = FormatSessionDiagLine(s);
    CHECK(line.find("data_req=1") != std::string::npos);
    CHECK(line.find("data_req_sent=2") != std::string::npos);
    CHECK(line.find("data_resp=3") != std::string::npos);
    CHECK(line.find("data_resp_recv=4") != std::string::npos);
    CHECK(line.find("fc_req=5") != std::string::npos);
    CHECK(line.find("fc_rej=6") != std::string::npos);
    CHECK(line.find("fc_resp=7") != std::string::npos);
    CHECK(line.find("fc_resp_recv=8") != std::string::npos);
    // A snapshot built without the fields still prints zeros, so "never saw one"
    // is distinguishable from "field missing".
    SessionDiagSample z;
    z.has_cliprdr = true;
    const std::string zero = FormatSessionDiagLine(z);
    CHECK(zero.find("data_req_sent=0") != std::string::npos);
    CHECK(zero.find("fc_resp_recv=0") != std::string::npos);
}

// batch757: DrdynvcServer counts the channels the *peer* opened, but no
// diagnostic lane showed it. create_request/create_response count the ones this
// server opened, so a session whose client pushed its own DVC channel was
// indistinguishable from one that never did.
RTSC_TEST(session_diag_reports_client_initiated_channels) {
    SessionDiagSample s;
    s.has_rdpgfx = true;
    s.rdpgfx.client_channels = 3;
    const std::string line = FormatSessionDiagLine(s);
    CHECK(line.find(" client_channels=3") != std::string::npos);
    // An all-zero snapshot must still name it.
    SessionDiagSample z;
    z.has_rdpgfx = true;
    CHECK(FormatSessionDiagLine(z).find(" client_channels=0") != std::string::npos);
}
// batch757: the peer-opened channel count must be mapped from the real object,
// not just printable -- a POD-only assertion cannot tell a swapped field from a
// missing one while both are zero.
RTSC_TEST(session_diag_maps_the_client_initiated_channel_count) {
    class NullSource final : public rtsc::audio::AudioCaptureSource {
     public:
        bool Start() override { return true; }
        void Stop() override {}
        bool Poll(std::vector<uint8_t>& pcm) override {
            pcm.clear();
            return false;
        }
        rtsc::audio::PcmFormat format() const override {
            return rtsc::audio::PcmFormat{2, 44100, 16};
        }
        bool ok() const override { return true; }
    };
    rtsc::channel::DrdynvcServer dvc(
        [](const std::vector<uint8_t>&) {});
    dvc.set_create_handler([](const std::string& name) {
        return name == "Microsoft::Windows::RDS::Graphics";
    });
    rtsc::channel::RdpGfxServer gfx(dvc, [&](uint16_t w, uint16_t h,
                                           std::vector<uint8_t>& rgba) {
        rgba.assign(static_cast<size_t>(w) * h * 4, 0);
        return true;
    });

    const std::string accepted = "Microsoft::Windows::RDS::Graphics";
    std::vector<uint8_t> body(accepted.begin(), accepted.end());
    body.push_back(0);
    const std::vector<uint8_t> req = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kCreate, 0, 7, body);
    for (const auto& chunk :
         rtsc::proto::FragmentChannelMessage(req, 1600)) {
        dvc.OnChannelData(chunk.data(), chunk.size());
    }
    CHECK_EQ(dvc.client_channel_count(), static_cast<unsigned>(1));
    rtsc::server::diag::RdpGfxServerCounters c;
    rtsc::server::diag::FillRdpGfxServerCounters(gfx, dvc, c);
    CHECK_EQ(c.client_channels, dvc.client_channel_count());
    CHECK_EQ(c.client_channels, static_cast<unsigned>(1));
}
// batch797: the capture-source health lanes. A started handler with wave2==0 is
// ambiguous between "the engine produced nothing" and "the source was refused
// or lost its device"; without these three the operator cannot tell them apart.
RTSC_TEST(session_diag_reports_capture_health) {
    SessionDiagSample s;
    s.session_id = 4;
    s.has_rdpsnd = true;
    const std::string zero = FormatSessionDiagLine(s);
    CHECK(zero.find("capture(start_failed=0 device_lost=0 rejected=0)") !=
          std::string::npos);

    SessionDiagSample h;
    h.session_id = 5;
    h.has_rdpsnd = true;
    h.rdpsnd.capture_start_failed = 1;
    h.rdpsnd.capture_device_lost = 2;
    h.rdpsnd.capture_rejected = 3;
    const std::string line = FormatSessionDiagLine(h);
    CHECK(line.find("capture(start_failed=1 device_lost=2 rejected=3)") !=
          std::string::npos);
}

// The mapping must read the source's own stats, not a neighbour field: with
// every field zero a swapped mapping is invisible, so the FakeSource carries
// non-zero values on all three lanes.
RTSC_TEST(session_diag_maps_the_capture_health_counters) {
    class StatSource final : public rtsc::audio::AudioCaptureSource {
     public:
        bool Start() override { return false; }
        void Stop() override {}
        bool Poll(std::vector<uint8_t>& pcm) override {
            pcm.clear();
            return false;
        }
        rtsc::audio::PcmFormat format() const override {
            return rtsc::audio::PcmFormat{2, 44100, 16};
        }
        bool ok() const override { return false; }
        Stats stats() const override { return Stats{7, 8, 9}; }
    };
    rtsc::channel::RdpsndServer rdpsnd(std::make_unique<StatSource>(),
                                      [](const std::vector<uint8_t>&) {});
    // Start() fails closed; the handler must still have snapshotted the
    // source's start_failed (that is the whole point of the lane).
    rdpsnd.Start();
    CHECK(!rdpsnd.started());
    rtsc::server::diag::RdpsndCounters c;
    rtsc::server::diag::FillRdpsndCounters(rdpsnd, c);
    CHECK_EQ(c.capture_start_failed, static_cast<unsigned>(7));
    CHECK_EQ(c.capture_device_lost, static_cast<unsigned>(8));
    CHECK_EQ(c.capture_rejected, static_cast<unsigned>(9));
}

int main() { return ::rtsc::test::run_all("rtsc_server_diag_format_tests"); }
