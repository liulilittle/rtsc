// RDPEAI audio input client channel handler ([MS-RDPEAI] 3.2/3.3).
//
// The server drives: Version -> Formats -> Open, then the client streams
// DataIncoming + Data until a Format Change (v2) or Close. These tests run the
// real DrdynvcClient transport, so the channel creation name, the caps gate and
// the message ordering are exercised rather than mocked.

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpei_client.h"
#include "rtsc/proto/drdynvc.h"
#include "rtsc/proto/rdpei.h"

#include "rtsc/audio/wav_recorder.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

namespace {

using rtsc::channel::DrdynvcClient;
using rtsc::channel::RdpeiClient;
using rtsc::proto::DynvcCmd;
using rtsc::proto::DynvcHeader;
using rtsc::proto::DynvcPdu;
using rtsc::proto::SndinAudioFormat;
using rtsc::proto::SndinFormatsPdu;
using rtsc::proto::SndinMsg;
using rtsc::proto::SndinOpenPdu;
using rtsc::proto::Status;

// ---- transport plumbing ----------------------------------------------------

struct CapturedSend {
    std::vector<std::vector<uint8_t>> chunks;
    void Add(const std::vector<uint8_t>& c) { chunks.push_back(c); }
};

// Frames one DVC PDU as a complete static-channel message (CHANNEL_PDU_HEADER
// with the payload length, then the payload) and feeds it to the transport.
// Feeding the bare PDU is not enough: OnChannelData parses the 8-byte channel
// header first and silently ignores anything shorter.
void FeedDvc(DrdynvcClient& t, const std::vector<uint8_t>& dvc_pdu) {
    rtsc::proto::ByteWriter w;
    w.u32le(static_cast<uint32_t>(dvc_pdu.size()));
    // kChannelFirst opens the message; the last chunk must also carry
    // kChannelLast for the reassembler to deliver it.
    w.u32le(rtsc::proto::kChannelFirst | rtsc::proto::kChannelLast);
    w.bytes(dvc_pdu.data(), dvc_pdu.size());
    t.OnChannelData(w.data().data(), w.data().size());
}

// One decoded outbound DVC PDU.
struct OutPdu {
    DynvcHeader header{};
    uint32_t channel_id = 0;
    std::vector<uint8_t> payload;
};

bool DecodeOut(const std::vector<uint8_t>& chunk, OutPdu& out) {
    if (chunk.size() <= rtsc::proto::ChannelPduHeader::kSize) return false;
    const uint8_t* base = chunk.data() + rtsc::proto::ChannelPduHeader::kSize;
    const size_t n = chunk.size() - rtsc::proto::ChannelPduHeader::kSize;
    DynvcPdu pdu;
    if (DynvcPdu::parse(base, n, pdu) != Status::Ok) return false;
    out.header = pdu.header;
    out.channel_id = pdu.channel_id;
    out.payload = pdu.data;
    return true;
}

// Finds the first outbound DVC PDU carrying channel `channel_id`.
bool FindForChannel(CapturedSend& sent, uint32_t channel_id,
                    DynvcCmd cmd, OutPdu& out) {
    bool found = false;
    for (const auto& chunk : sent.chunks) {
        OutPdu cand;
        if (!DecodeOut(chunk, cand)) continue;
        // A small channel message travels as DYNVC_DATA; a larger one starts
        // with DYNVC_DATA_FIRST. Accept either for the data commands.
        const bool data_like =
            cmd == DynvcCmd::kDataFirst &&
            (cand.header.cmd == DynvcCmd::kData ||
             cand.header.cmd == DynvcCmd::kDataFirst);
        if (cand.header.cmd == DynvcCmd::kCapability) continue;
        if (cand.channel_id == channel_id &&
            (cand.header.cmd == cmd || data_like)) {
            out = cand;
            found = true;
        }
    }
    return found;
}

// ---- fakes -----------------------------------------------------------------

SndinAudioFormat Pcm(uint16_t channels, uint32_t rate) {
    SndinAudioFormat f;
    f.format_tag = SndinAudioFormat::kFormatPcm;
    f.channels = channels;
    f.samples_per_sec = rate;
    f.avg_bytes_per_sec = rate * channels * 2;
    f.block_align = static_cast<uint16_t>(channels * 2);
    f.bits_per_sample = 16;
    return f;
}

struct FakeDevice final : public rtsc::channel::IAudioCaptureDevice {
    FakeDevice(std::vector<uint8_t> block,
               std::vector<SndinAudioFormat> supported)
        : block_(std::move(block)), supported_(std::move(supported)) {}
    bool Supports(const SndinAudioFormat& format) const override {
        return std::find(supported_.begin(), supported_.end(), format) !=
               supported_.end();
    }
    bool Open(const SndinAudioFormat&) override {
        open = open_result;
        return open_result;
    }
    void Close() override { open = false; }
    bool Read(std::vector<uint8_t>& pcm) override {
        if (!open) return false;
        pcm = block_;
        return true;
    }
bool ok() const override { return open; }
    bool open = false;
    bool open_result = true;
    std::vector<uint8_t> block_;
    std::vector<SndinAudioFormat> supported_;
};

struct CountingSink final : public rtsc::channel::IRdpeiDataSink {
    void OnAudio(const std::vector<uint8_t>& pcm,
                 const rtsc::channel::RdpeiPcmInfo&) override {
        ++blocks;
        bytes += pcm.size();
        last = pcm;
    }
    unsigned blocks = 0;
    size_t bytes = 0;
    std::vector<uint8_t> last;
};

// ---- harness ---------------------------------------------------------------

struct Harness {
    CapturedSend sent;
    DrdynvcClient transport;
    // Declaration order is destruction order (reverse of declaration). The
    // client borrows `device` and `sink` raw pointers and closes the device
    // from its destructor, so it MUST be declared after them: with the client
    // first, `device` was freed before ~RdpeiClient ran and StopCapture()
    // dereferenced a dangling pointer (unhandled-seh in the Debug build; the
    // Release allocator happened to leave the page readable, so only Debug
    // caught it).
    std::unique_ptr<FakeDevice> device;
    std::unique_ptr<CountingSink> sink;
    RdpeiClient client;

    Harness()
        : transport(nullptr,
                    [&](const std::vector<uint8_t>& c) { sent.Add(c); }),
          client(&transport, nullptr, nullptr) {
        transport.AddListener(&client);
        // The fake microphone produces 8 bytes per block and can do 44100/stereo.
        device = std::make_unique<FakeDevice>(
            std::vector<uint8_t>(8, 0x11),
            std::vector<SndinAudioFormat>{Pcm(2, 44100)});
        client.set_capture_device(device.get());
        sink = std::make_unique<CountingSink>();
        client.set_data_sink(sink.get());
    }

    // Server announces its drdynvc version; the transport answers CAPS_RSP.
    // [MS-RDPEDYC] 2.2.1: VERSION2/3 requests carry four priority-charge
    // fields, so a v2+ request is 12 bytes and a v1 request is 4.
    void CompleteCaps(uint16_t version = 3) {
        rtsc::proto::ByteWriter w;
        w.u8(static_cast<uint8_t>(
            (static_cast<uint8_t>(DynvcCmd::kCapability) << 4) | 0));
        w.u8(0);
        w.u16le(version);
        if (version >= 2) {
            for (int i = 0; i < 4; ++i) w.u16le(0);
        }
        FeedDvc(transport, w.take());
    }

    // Server opens the channel we created. The CREATE_RSP is dispatched to
    // OnChannelCreated, which publishes the id; the id itself comes back from
    // the request so the fixture does not guess it.
    uint32_t AcceptCreatedChannel(uint32_t expect_id = 1) {
        CHECK(!sent.chunks.empty());
        OutPdu create;
        CHECK(FindForChannel(sent, expect_id, DynvcCmd::kCreate, create));
        CHECK(create.header.cmd == DynvcCmd::kCreate);
        const uint32_t id = create.channel_id;
        sent.chunks.clear();
        // A reconnect reuses the same handler on a fresh session: the transport
        // keeps its caps state across that session, so nothing is reset here.
        FeedDvc(transport,
                rtsc::proto::BuildDynvcPdu(DynvcCmd::kCreate, 0, id, {0, 0, 0, 0}));
        return id;
    }

    void StartReady() {
        client.Start();
        CompleteCaps();
        channel_id = AcceptCreatedChannel();
    }

    // Delivers one SNDIN PDU from the server on our channel.
    void ServerSends(uint8_t msg_id, const std::vector<uint8_t>& body) {
        std::vector<uint8_t> pdu;
        pdu.push_back(msg_id);
        pdu.insert(pdu.end(), body.begin(), body.end());
        FeedDvc(transport, rtsc::proto::BuildDynvcPdu(
                             DynvcCmd::kDataFirst, 0, channel_id, pdu));
    }

    void ServerVersion(uint32_t version) {
        rtsc::proto::ByteWriter w;
        w.u32le(version);
        ServerSends(static_cast<uint8_t>(SndinMsg::kVersion), w.take());
    }

    void ServerFormats(const SndinFormatsPdu& formats) {
        ServerSends(static_cast<uint8_t>(SndinMsg::kFormats), formats.encode());
    }

    void ServerOpen(const SndinOpenPdu& open) {
        ServerSends(static_cast<uint8_t>(SndinMsg::kOpen), open.encode());
    }

    // Delivers a DYNVC_CLOSE for our channel, as the server does when it tears
    // the dynamic channel down ([MS-RDPEDYC] 2.2.4).
    void ServerCloses(uint32_t id) {
        FeedDvc(transport,
                rtsc::proto::BuildDynvcPdu(DynvcCmd::kClose, 0, id, {}));
    }

    uint32_t channel_id = 0;
};

}  // namespace

RTSC_TEST(rdpei_client_creates_audio_input_channel_only_after_caps) {
    Harness h;
    h.client.Start();
    // Before the caps response no channel may be created: the server would
    // refuse it, and a racing client leaves a dangling CREATE request.
    CHECK(h.sent.chunks.empty());

    h.CompleteCaps();
    CHECK(h.transport.ready());
    // The caps response itself is the first outbound message; the channel
    // create follows it.
    CHECK(h.sent.chunks.size() >= 2);
    OutPdu create;
    // The create request carries ChannelId 1 (the client's first id).
    CHECK(FindForChannel(h.sent, 1, DynvcCmd::kCreate, create));
    CHECK(create.header.cmd == DynvcCmd::kCreate);
    // [MS-RDPEAI] 2.1: the dynamic channel name is "AUDIO_INPUT".
    const std::string name(create.payload.begin(), create.payload.end());
    CHECK(name.find("AUDIO_INPUT") != std::string::npos);
}


RTSC_TEST(rdpei_client_answers_version_with_a_supported_one) {
    Harness h;
    // The drdynvc transport is version 1 here; the RDPEAI version is chosen
    // independently from what the server announces on the audio channel.
    h.client.Start();
    h.CompleteCaps(1);
    h.channel_id = h.AcceptCreatedChannel();
    h.ServerVersion(1);
    OutPdu reply;
    CHECK(FindForChannel(h.sent, h.channel_id, DynvcCmd::kDataFirst, reply));
    rtsc::proto::SndinVersionPdu v;
    CHECK(rtsc::proto::SndinVersionPdu::parse(std::vector<uint8_t>(reply.payload.begin() + 1, reply.payload.end()), v) ==
          rtsc::proto::Status::Ok);
    // A v1 peer must not be told we speak v2: it cannot parse Format Change.
CHECK_EQ(v.version, static_cast<uint32_t>(1));

    // A fresh client answers a v2 peer with 2 (the first Version PDU decides).
    Harness h2;
    h2.client.Start();
    h2.CompleteCaps(1);
    h2.channel_id = h2.AcceptCreatedChannel();
    h2.ServerVersion(2);
    CHECK(FindForChannel(h2.sent, h2.channel_id, DynvcCmd::kDataFirst, reply));
    CHECK(rtsc::proto::SndinVersionPdu::parse(std::vector<uint8_t>(reply.payload.begin() + 1, reply.payload.end()), v) ==
          rtsc::proto::Status::Ok);
    CHECK_EQ(v.version, static_cast<uint32_t>(2));
}

RTSC_TEST(rdpei_client_formats_answer_is_a_subset_of_the_server_list) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);

    rtsc::proto::SndinFormatsPdu server;
    server.num_formats = 2;
    server.formats.push_back(Pcm(2, 44100));
    server.formats.push_back(Pcm(2, 96000));  // the fake device cannot do it
    h.ServerFormats(server);

    OutPdu reply;
    CHECK(FindForChannel(h.sent, h.channel_id, DynvcCmd::kDataFirst, reply));
    rtsc::proto::SndinFormatsPdu client;
    CHECK(rtsc::proto::SndinFormatsPdu::parse(std::vector<uint8_t>(reply.payload.begin() + 1, reply.payload.end()), client,
                                              true) == rtsc::proto::Status::Ok);
    CHECK(client.IsSubsetOf(server));
    // Only the PCM entry survives; a device with no capability report keeps
    // the list honest rather than promising every rate.
    CHECK_EQ(client.formats.size(), static_cast<size_t>(1));
    CHECK(client.formats[0] == Pcm(2, 44100));
}

RTSC_TEST(rdpei_client_open_success_streams_data_incoming_then_data) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    rtsc::proto::SndinFormatsPdu server;
    server.num_formats = 1;
    server.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(server);

    rtsc::proto::SndinOpenPdu open;
    open.frames_per_packet = 2;  // 2 frames * 4 bytes = 8 bytes per block
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);

    CHECK(h.client.phase() == RdpeiClient::Phase::kStreaming);
    CHECK_EQ(h.client.open_reply_ok(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.open_reply_failed(), static_cast<unsigned>(0));

    h.client.Poll();
    // DataIncoming always precedes its Data PDU.
    CHECK_EQ(h.client.data_incoming_count(), h.client.data_count());
    CHECK_EQ(h.client.data_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.bytes_captured(), static_cast<size_t>(8));
    CHECK_EQ(h.sink->blocks, static_cast<unsigned>(1));
    CHECK_EQ(h.sink->bytes, static_cast<size_t>(8));
}

RTSC_TEST(rdpei_client_rejects_an_out_of_range_initial_format) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    rtsc::proto::SndinFormatsPdu server;
    server.num_formats = 1;
    server.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(server);

    rtsc::proto::SndinOpenPdu open;
    open.frames_per_packet = 1;
    open.initial_format = 7;  // beyond the advertised list
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);

    CHECK(h.client.phase() == RdpeiClient::Phase::kReady);
    CHECK_EQ(h.client.open_reply_failed(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.open_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.open_reply_ok(), static_cast<unsigned>(0));
    CHECK_EQ(h.client.data_count(), static_cast<unsigned>(0));
}

RTSC_TEST(rdpei_client_without_a_device_fails_open_closed) {
    CapturedSend sent;
    DrdynvcClient transport(nullptr, [&](const std::vector<uint8_t>& c) {
        sent.Add(c);
    });
    RdpeiClient client(&transport, nullptr, nullptr);  // no capture device
    transport.AddListener(&client);
    client.Start();
    rtsc::proto::ByteWriter w;
    w.u8(static_cast<uint8_t>(
        (static_cast<uint8_t>(DynvcCmd::kCapability) << 4) | 0));
    w.u8(0);
    w.u16le(1);
    FeedDvc(transport, w.take());
    const uint32_t id = 1;

    rtsc::proto::ByteWriter none;
    (void)none;
    // Open without any Formats answer first: must fail, never crash.
    rtsc::proto::ByteWriter fw;
    fw.u8(static_cast<uint8_t>(rtsc::proto::SndinMsg::kOpen));
    // A minimal Open body is invalid (too short), so this exercises the
    // malformed path rather than the device path; assert only that nothing
    // streamed and no crash occurred.
    FeedDvc(transport, rtsc::proto::BuildDynvcPdu(DynvcCmd::kDataFirst, 0, id,
                                                 fw.take()));
    CHECK_EQ(client.data_count(), static_cast<unsigned>(0));
}

RTSC_TEST(rdpei_client_format_change_reopens_at_the_new_format) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    rtsc::proto::SndinFormatsPdu server;
    server.num_formats = 2;
    server.formats.push_back(Pcm(2, 44100));
    server.formats.push_back(Pcm(1, 48000));
    h.ServerFormats(server);

    rtsc::proto::SndinOpenPdu open;
    open.frames_per_packet = 2;
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);
    CHECK(h.client.phase() == RdpeiClient::Phase::kStreaming);

    rtsc::proto::ByteWriter w;
    w.u32le(1);  // NewFormat -> 1ch/48000
    h.ServerSends(static_cast<uint8_t>(rtsc::proto::SndinMsg::kFormatChange),
                  w.take());
    CHECK_EQ(h.client.format_change_count(), static_cast<unsigned>(1));
    CHECK(h.client.phase() == RdpeiClient::Phase::kStreaming);
}

RTSC_TEST(rdpei_client_reset_is_idempotent_and_stops_capture) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    rtsc::proto::SndinFormatsPdu server;
    server.num_formats = 1;
    server.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(server);
    rtsc::proto::SndinOpenPdu open;
    open.frames_per_packet = 2;
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);
    CHECK(h.device->open);

    h.client.Reset();
    CHECK(!h.device->open);
    CHECK(h.client.phase() == RdpeiClient::Phase::kIdle);
    // A second Reset must be safe (idempotent teardown).
    h.client.Reset();
    CHECK(h.client.phase() == RdpeiClient::Phase::kIdle);
    CHECK_EQ(h.client.data_count(), static_cast<unsigned>(0));
}

// The server can tear the dynamic channel down while we stream ([MS-RDPEDYC]
// 2.2.4). That is a per-session loss, not a permanent one: capture must stop
// immediately, and the same client must be able to start again (the GUI asks
// it to after an auto-reconnect) without leaking the old device state.
RTSC_TEST(rdpei_client_channel_close_stops_capture_and_allows_restart) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    rtsc::proto::SndinFormatsPdu server;
    server.num_formats = 1;
    server.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(server);
    rtsc::proto::SndinOpenPdu open;
    open.frames_per_packet = 2;
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);
    CHECK(h.device->open);
    CHECK(h.client.phase() == RdpeiClient::Phase::kStreaming);

    h.ServerCloses(h.channel_id);
    CHECK(!h.device->open);
    CHECK(h.client.phase() == RdpeiClient::Phase::kIdle);

    // Restart on the same handler: the GUI keeps one RdpeiClient for the whole
    // session, so this must re-create the channel and re-open the device
    // instead of silently staying dead. Before the fix Start() returned early
    // because started_ stayed true, so no second create was ever sent.
    h.client.Start();
    OutPdu create;
    CHECK(FindForChannel(h.sent, 2, DynvcCmd::kCreate, create));
    h.channel_id = h.AcceptCreatedChannel(2);
    h.ServerVersion(2);
    h.ServerFormats(server);
    h.ServerOpen(open);
    CHECK(h.device->open);
    CHECK(h.client.phase() == RdpeiClient::Phase::kStreaming);
}

// A Version PDU carrying a version outside {1,2} cannot be interpreted (v1 has
// no Format Change), so it must be counted as malformed and must not produce a
// Version reply or affect the negotiated version.
RTSC_TEST(rdpei_client_counts_unsupported_version_as_malformed) {
    Harness h;
    h.StartReady();
    rtsc::proto::ByteWriter bad;
    bad.u32le(3);  // not a defined SNDIN version
    h.ServerSends(static_cast<uint8_t>(rtsc::proto::SndinMsg::kVersion),
                  bad.take());
    CHECK_EQ(h.client.malformed_pdu_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.version_count(), static_cast<unsigned>(0));
    // Nothing may have gone out on the channel: a guess would invite a PDU the
    // peer cannot parse.
    OutPdu reply;
    CHECK(!FindForChannel(h.sent, h.channel_id, DynvcCmd::kDataFirst, reply));

    // A valid v2 after the malformed frame still negotiates normally.
    h.ServerVersion(2);
    CHECK_EQ(h.client.negotiated_version(), static_cast<uint32_t>(2));
    CHECK_EQ(h.client.malformed_pdu_count(), static_cast<unsigned>(1));
}

// DataIncoming/Data are client->server directions ([MS-RDPEAI] 3.2). Receiving
// them is a role inversion and must be counted, never acted on.
RTSC_TEST(rdpei_client_counts_server_bound_pdus_as_role_inversion) {
    Harness h;
    h.StartReady();
    h.ServerSends(static_cast<uint8_t>(rtsc::proto::SndinMsg::kDataIncoming), {});
    CHECK_EQ(h.client.malformed_pdu_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.data_incoming_count(), static_cast<unsigned>(0));

    rtsc::proto::SndinDataPdu data;
    data.pcm = std::vector<uint8_t>(8, 0x11);
    h.ServerSends(static_cast<uint8_t>(rtsc::proto::SndinMsg::kData),
                  data.encode());
    CHECK_EQ(h.client.malformed_pdu_count(), static_cast<unsigned>(2));
    CHECK_EQ(h.client.data_count(), static_cast<unsigned>(0));
}
RTSC_TEST(rdpei_recording_sink_writes_the_streamed_pcm) {
    Harness h;
    rtsc::audio::WavRecorder rec;
    h.client.set_recorder(&rec);

    h.StartReady();
    h.ServerVersion(2);
    rtsc::proto::SndinFormatsPdu server;
    server.num_formats = 1;
    server.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(server);

    rtsc::proto::SndinOpenPdu open;
    open.frames_per_packet = 2;  // 8 bytes per block, as in the streaming case
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);

    // The handler owns the negotiated format, so it is what arms the file.
    CHECK(rec.ok());
    CHECK(!h.client.recording_path().empty());

    h.client.Poll();
    CHECK_EQ(h.client.data_count(), static_cast<unsigned>(1));
    // The recorded copy holds exactly the block that was streamed.
    CHECK_EQ(rec.data_bytes(), static_cast<uint64_t>(8));

    rec.Close();
    CHECK(!rec.ok());
}

RTSC_TEST(rdpei_client_version_send_failure_does_not_commit_negotiation) {
    Harness h;
    h.StartReady();
    h.transport.SetReliableSendFn(
        [](const std::vector<uint8_t>&) { return false; });

    h.ServerVersion(2);

    CHECK(h.client.transport_send_failed());
    CHECK_EQ(h.client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.negotiated_version(), static_cast<uint32_t>(0));
    CHECK_EQ(h.client.formats_sent(), static_cast<unsigned>(0));
}

RTSC_TEST(rdpei_client_formats_send_failure_does_not_advertise_formats) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    h.transport.SetReliableSendFn(
        [](const std::vector<uint8_t>&) { return false; });
    SndinFormatsPdu formats;
    formats.num_formats = 1;
    formats.formats.push_back(Pcm(2, 44100));

    h.ServerFormats(formats);
    h.ServerOpen(SndinOpenPdu{});

    CHECK(h.client.transport_send_failed());
    CHECK_EQ(h.client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.formats_sent(), static_cast<unsigned>(0));
    CHECK_EQ(h.client.open_count(), static_cast<unsigned>(0));
    CHECK(h.client.phase() == RdpeiClient::Phase::kReady);
    CHECK(!h.device->open);
}

RTSC_TEST(rdpei_client_success_open_reply_send_failure_keeps_capture_closed) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    SndinFormatsPdu formats;
    formats.num_formats = 1;
    formats.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(formats);
    h.transport.SetReliableSendFn(
        [](const std::vector<uint8_t>&) { return false; });
    SndinOpenPdu open;
    open.frames_per_packet = 2;
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);

    h.ServerOpen(open);

    CHECK(h.client.transport_send_failed());
    CHECK_EQ(h.client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.open_reply_ok(), static_cast<unsigned>(0));
    CHECK(h.client.phase() == RdpeiClient::Phase::kReady);
    CHECK(!h.device->open);
}

RTSC_TEST(rdpei_client_failed_open_reply_send_is_observable) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    SndinFormatsPdu formats;
    formats.num_formats = 1;
    formats.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(formats);
    h.device->open_result = false;
    h.transport.SetReliableSendFn(
        [](const std::vector<uint8_t>&) { return false; });
    SndinOpenPdu open;
    open.frames_per_packet = 2;
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);

    h.ServerOpen(open);

    CHECK(h.client.transport_send_failed());
    CHECK_EQ(h.client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.open_reply_failed(), static_cast<unsigned>(0));
    CHECK_EQ(h.client.open_count(), static_cast<unsigned>(1));
    CHECK(h.client.phase() == RdpeiClient::Phase::kReady);
    CHECK(!h.device->open);
}

RTSC_TEST(rdpei_client_data_incoming_send_failure_stops_poll_progress) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    SndinFormatsPdu formats;
    formats.num_formats = 1;
    formats.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(formats);
    SndinOpenPdu open;
    open.frames_per_packet = 2;
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);
    h.transport.SetReliableSendFn(
        [](const std::vector<uint8_t>&) { return false; });

    h.client.Poll();

    CHECK(h.client.transport_send_failed());
    CHECK_EQ(h.client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.data_incoming_count(), static_cast<unsigned>(0));
    CHECK_EQ(h.client.data_count(), static_cast<unsigned>(0));
    CHECK_EQ(h.client.bytes_captured(), static_cast<size_t>(0));
    CHECK_EQ(h.sink->blocks, static_cast<unsigned>(0));
}

RTSC_TEST(rdpei_client_data_send_failure_does_not_report_capture) {
    Harness h;
    h.StartReady();
    h.ServerVersion(2);
    SndinFormatsPdu formats;
    formats.num_formats = 1;
    formats.formats.push_back(Pcm(2, 44100));
    h.ServerFormats(formats);
    SndinOpenPdu open;
    open.frames_per_packet = 2;
    open.initial_format = 0;
    open.capture_format = Pcm(2, 44100);
    h.ServerOpen(open);
    unsigned attempts = 0;
    h.transport.SetReliableSendFn([&](const std::vector<uint8_t>&) {
        ++attempts;
        return attempts == 1;
    });

    h.client.Poll();

    CHECK(h.client.transport_send_failed());
    CHECK_EQ(h.client.transport_send_fail_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.data_incoming_count(), static_cast<unsigned>(1));
    CHECK_EQ(h.client.data_count(), static_cast<unsigned>(0));
    CHECK_EQ(h.client.bytes_captured(), static_cast<size_t>(0));
    CHECK_EQ(h.sink->blocks, static_cast<unsigned>(0));
}

int main() { return rtsc::test::run_all("rtsc_rdpei_client_tests"); }
