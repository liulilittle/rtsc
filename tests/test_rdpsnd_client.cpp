// rdpsnd virtual channel handler tests ([MS-RDPEA]).
//
// A mock AudioPlayer records the PCM and format it is asked to play, and the
// handler's outbound channel messages are captured so the Client Audio Formats,
// Quality Mode, Training Confirm and Wave Confirm PDUs can be inspected.

#include "rtsc/channel/rdpsnd_client.h"

#include <cstdint>
#include <optional>
#include <vector>

#include "rtsc/proto/channel.h"
#include "rtsc/proto/rdpsnd.h"
#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

namespace {

class MockPlayer final : public rtsc::audio::AudioSink {
 public:
    void Submit(const std::vector<uint8_t>& pcm,
                const rtsc::audio::PcmFormat& format) override {
        ++plays;
        last_pcm = pcm;
        last_channels = format.channels;
        last_rate = format.samples_per_sec;
        last_bits = format.bits_per_sample;
    }
    void SetVolume(uint16_t left, uint16_t right) override {
        ++volume_calls;
        last_volume = static_cast<uint32_t>(left) |
                      (static_cast<uint32_t>(right) << 16);
    }
    bool ok() const override { return true; }

    unsigned plays = 0;
    std::vector<uint8_t> last_pcm;
    uint16_t last_channels = 0;
    uint32_t last_rate = 0;
    uint16_t last_bits = 0;
    unsigned volume_calls = 0;
    uint32_t last_volume = 0;
};

// Wraps one rdpsnd PDU in a channel message (CHANNEL_PDU_HEADER + PDU).
std::vector<std::vector<uint8_t>> ChannelChunks(const std::vector<uint8_t>& pdu,
                                                size_t chunk_size = 1600) {
    return FragmentChannelMessage(pdu, chunk_size);
}

// Feeds a whole rdpsnd PDU to the handler as one channel message.
void FeedPdu(rtsc::channel::RdpsndClient& c, SndMsgType type,
             const std::vector<uint8_t>& body) {
    const auto pdu = BuildSndPdu(type, body);
    const auto chunks = ChannelChunks(pdu);
    for (const auto& chunk : chunks) c.OnChannelData(chunk.data(), chunk.size());
}

bool ParseSent(const std::vector<uint8_t>& message, SndPdu& out) {
    if (message.size() < ChannelPduHeader::kSize + SndProlog::kSize) {
        return false;
    }
    return SndPdu::parse(message.data() + ChannelPduHeader::kSize,
                         message.size() - ChannelPduHeader::kSize, out) ==
           Status::Ok;
}

std::optional<std::vector<uint8_t>> FindSentBody(
    const std::vector<std::vector<uint8_t>>& sent, SndMsgType type) {
    for (const auto& message : sent) {
        SndPdu pdu;
        if (ParseSent(message, pdu) && pdu.prolog.msg_type == type) {
            return pdu.body;
        }
    }
    return std::nullopt;
}

SndAudioFormat PcmFormat(uint16_t channels, uint32_t rate) {
    SndAudioFormat f;
    f.format_tag = 1;
    f.channels = channels;
    f.samples_per_sec = rate;
    f.avg_bytes_per_sec = rate * channels * 2;
    f.block_align = static_cast<uint16_t>(channels * 2);
    f.bits_per_sample = 16;
    return f;
}

std::vector<uint8_t> ServerFormatsBody(const std::vector<SndAudioFormat>& formats,
                                       uint16_t version) {
    ByteWriter w;
    w.u32le(0x00000001);
    w.u32le(0xFFFFFFFF);
    w.u32le(0);
    w.u16le(0);
    w.u16le(static_cast<uint16_t>(formats.size()));
    w.u8(0);
    w.u16le(version);
    w.u8(0);
    for (const auto& f : formats) f.write(w);
    return w.take();
}

std::vector<uint8_t> Wave2Body(uint16_t time_stamp, uint8_t block_no,
                               const std::vector<uint8_t>& data,
                               uint16_t format_no = 0) {
    ByteWriter w;
    w.u16le(time_stamp);
    w.u16le(format_no);  // index into the client's format list
    w.u8(block_no);
    w.u8(0); w.u8(0); w.u8(0);
    w.u32le(0x11223344);
    w.bytes(data.data(), data.size());
    return w.take();
}

// One SNDC_WAVE WaveInfo packet. BodySize is the WaveInfo packet plus the Wave
// data minus the 4-byte header (8 more than the whole sample).
std::vector<uint8_t> WaveInfoPdu(uint16_t body_size, uint16_t time_stamp,
                                 uint16_t format_no, uint8_t block_no,
                                 const std::vector<uint8_t>& first4) {
    ByteWriter w;
    w.u8(static_cast<uint8_t>(SndMsgType::kWave));
    w.u8(0);
    w.u16le(body_size);
    w.u16le(time_stamp);
    w.u16le(format_no);
    w.u8(block_no);
    w.u8(0); w.u8(0); w.u8(0);
    w.bytes(first4.data(), first4.size());
    return w.take();
}

// One SNDC_WAVE Wave continuation: 4-byte bPad plus the rest of the sample.
// The Wave PDU has no RDPSND header of its own ([MS-RDPEA] 2.2.3.4).
std::vector<uint8_t> WaveContPdu(uint32_t pad,
                                 const std::vector<uint8_t>& data) {
    ByteWriter w;
    w.u32le(pad);
    if (!data.empty()) w.bytes(data.data(), data.size());
    return w.take();
}

void FeedMessage(rtsc::channel::RdpsndClient& c,
                 const std::vector<uint8_t>& message) {
    for (const auto& chunk : ChannelChunks(message)) {
        c.OnChannelData(chunk.data(), chunk.size());
    }
}

std::vector<uint8_t> Concat(const std::vector<std::vector<uint8_t>>& parts) {
    std::vector<uint8_t> out;
    for (const auto& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

}  // namespace

RTSC_TEST(rdpsnd_server_formats_triggers_client_formats) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });

    const std::vector<SndAudioFormat> formats = {
        PcmFormat(1, 8000),    // lower priority
        PcmFormat(2, 44100),   // preferred
        PcmFormat(2, 48000),
    };
    FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody(formats, 8));

    CHECK_EQ(client.server_formats_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.server_version(), static_cast<uint16_t>(8));
    // The handler must pick the 44100 Hz stereo PCM format.
    const SndAudioFormat& chosen = client.selected_format();
    CHECK_EQ(chosen.samples_per_sec, static_cast<uint32_t>(44100));
    CHECK_EQ(chosen.channels, static_cast<uint16_t>(2));
    CHECK_EQ(chosen.bits_per_sample, static_cast<uint16_t>(16));

    // Client Audio Formats PDU ...
    const auto cf = FindSentBody(sent, SndMsgType::kFormats);
    CHECK(cf.has_value());
    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(1));
    if (cf.has_value()) {
        CHECK(cf->size() >= static_cast<size_t>(20));
        const uint32_t flags = static_cast<uint32_t>((*cf)[0]) |
                               (static_cast<uint32_t>((*cf)[1]) << 8) |
                               (static_cast<uint32_t>((*cf)[2]) << 16) |
                               (static_cast<uint32_t>((*cf)[3]) << 24);
        CHECK((flags & kSndCapsAlive) != 0);
        CHECK((flags & kSndCapsVolume) != 0);
        CHECK_EQ((*cf)[14], static_cast<uint8_t>(1));  // wNumberOfFormats
        CHECK_EQ((*cf)[17], static_cast<uint8_t>(8));  // wVersion
    }
    // ... followed by the mandatory Quality Mode PDU (version >= 6).
    const auto qm = FindSentBody(sent, SndMsgType::kQualityMode);
    CHECK(qm.has_value());
    CHECK_EQ(client.quality_mode_count(), static_cast<unsigned>(1));
}

RTSC_TEST(rdpsnd_reliable_sender_failure_is_nonfatal) {
    MockPlayer player;
    rtsc::channel::RdpsndClient client(
        &player, [](const std::vector<uint8_t>&) {});
    unsigned calls = 0;
    client.SetReliableSendFn([&](const std::vector<uint8_t>&) {
        ++calls;
        return false;
    });
    FeedPdu(client, SndMsgType::kFormats,
             ServerFormatsBody({PcmFormat(2, 44100)}, 8));
    CHECK(calls >= 1);
}

RTSC_TEST(rdpsnd_wave2_plays_and_confirms) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });

    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const std::vector<uint8_t> pcm = {0x01, 0x02, 0x03, 0x04,
                                      0x05, 0x06, 0x07, 0x08};
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(0x4242, 9, pcm));

    CHECK_EQ(client.wave2_count(), static_cast<unsigned>(1));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK(player.last_pcm == pcm);
    CHECK_EQ(player.last_rate, static_cast<uint32_t>(44100));
    CHECK_EQ(player.last_channels, static_cast<uint16_t>(2));
    CHECK_EQ(client.bytes_played(), pcm.size());
    CHECK(client.audio_received());

    const auto confirm = FindSentBody(sent, SndMsgType::kWaveConfirm);
    CHECK(confirm.has_value());
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));
    if (confirm.has_value()) {
        CHECK_EQ(confirm->size(), static_cast<size_t>(4));
        CHECK_EQ((*confirm)[0], static_cast<uint8_t>(0x42));  // wTimeStamp low
        CHECK_EQ((*confirm)[2], static_cast<uint8_t>(9));     // cConfirmedBlockNo
    }
}

RTSC_TEST(rdpsnd_wave2_split_across_chunks) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const std::vector<uint8_t> pcm = {1, 2, 3, 4, 5, 6, 7, 8};
    const auto pdu = BuildSndPdu(SndMsgType::kWave2, Wave2Body(7, 3, pcm));
    // Split the Wave2 PDU into 3-byte chunks to exercise reassembly.
    const auto chunks = ChannelChunks(pdu, 3);
    CHECK(chunks.size() > 1);
    for (const auto& chunk : chunks) {
        client.OnChannelData(chunk.data(), chunk.size());
    }

    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK(player.last_pcm == pcm);
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));
}

RTSC_TEST(rdpsnd_training_confirm_echoes_fields) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });

    ByteWriter w;
    w.u16le(0xCAFE);  // wTimeStamp
    w.u16le(0x0100);  // wPackSize
    FeedPdu(client, SndMsgType::kTraining, w.take());

    const auto confirm = FindSentBody(sent, SndMsgType::kTraining);
    CHECK(confirm.has_value());
    CHECK_EQ(client.training_confirm_count(), static_cast<unsigned>(1));
    if (confirm.has_value()) {
        CHECK_EQ(confirm->size(), static_cast<size_t>(4));
        CHECK_EQ((*confirm)[0], static_cast<uint8_t>(0xFE));
        CHECK_EQ((*confirm)[1], static_cast<uint8_t>(0xCA));
        CHECK_EQ((*confirm)[2], static_cast<uint8_t>(0x00));
        CHECK_EQ((*confirm)[3], static_cast<uint8_t>(0x01));
    }
}

// The Volume PDU body is exactly 4 bytes ([MS-RDPEA] 2.2.4.1); a longer body
// is malformed and must not change the sink volume.
RTSC_TEST(rdpsnd_set_volume_body_must_be_exact) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });

    FeedPdu(client, SndMsgType::kSetVolume, {0x12, 0x34, 0x56, 0x78, 0x9A});
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(0));

    FeedPdu(client, SndMsgType::kSetVolume, {0x12, 0x34, 0x56, 0x78});
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(1));
    CHECK_EQ(player.last_volume, static_cast<uint32_t>(0x78563412));
}

RTSC_TEST(rdpsnd_set_volume_reaches_player) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });

    const std::vector<uint8_t> vol = {0x34, 0x12, 0x78, 0x56};
    FeedPdu(client, SndMsgType::kSetVolume, vol);
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(1));
    CHECK_EQ(player.last_volume, static_cast<uint32_t>(0x56781234));
}

RTSC_TEST(rdpsnd_wave_info_pair_plays_and_confirms) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    // Whole sample is 8 bytes: BodySize = 8 + 8. The WaveInfo carries the
    // first 4 bytes and the Wave PDU carries the remaining 4 after its bPad.
    const auto info = WaveInfoPdu(16, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80});
    FeedMessage(client, Concat({info, cont}));

    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    const std::vector<uint8_t> want = {0x10, 0x20, 0x30, 0x40,
                                       0x50, 0x60, 0x70, 0x80};
    CHECK(player.last_pcm == want);
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));
}
RTSC_TEST(rdpsnd_unknown_format_is_ignored) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    // A non-PCM format (e.g. A-law) is not playable by this backend.
    SndAudioFormat f = PcmFormat(2, 44100);
    f.format_tag = 6;
    f.bits_per_sample = 8;
    FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody({f}, 8));

    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(0));
    CHECK_EQ(player.plays, static_cast<unsigned>(0));
}

RTSC_TEST(rdpsnd_wave2_out_of_range_format_is_rejected) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));
    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(1));

    // wFormatNo indexes the client's own format list ([MS-RDPEA] 2.2.3.4 and
    // 3.1.1.2). Index 1 does not exist when the client advertised one format:
    // the sample must be dropped, not silently played with format 0.
    const std::vector<uint8_t> pcm = {1, 2, 3, 4};
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(7, 3, pcm, 1));

    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.bytes_played(), static_cast<size_t>(0));
    CHECK(!client.audio_received());
    CHECK_EQ(client.format_reject_count(), static_cast<unsigned>(1));
    // A rejected sample was never consumed, so no Wave Confirm is owed.
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());
}

RTSC_TEST(rdpsnd_wave_info_out_of_range_format_is_rejected) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const auto info = WaveInfoPdu(16, 0x2222, 1, 4,  // out-of-range wFormatNo
                                  {0x10, 0x20, 0x30, 0x40});
    // The continuation must be swallowed whole (8 + BodySize - 12 bytes); the
    // Set Volume that follows in the same message proves the offset resyncs.
    const auto cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80});
    const auto volume = BuildSndPdu(SndMsgType::kSetVolume,
                                    {0x34, 0x12, 0x78, 0x56});
    FeedMessage(client, Concat({info, cont, volume}));

    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.format_reject_count(), static_cast<unsigned>(1));
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(1));
    CHECK_EQ(player.last_volume, static_cast<uint32_t>(0x56781234));
}
// A Wave2 PDU before any format exchange has no format list at all: the index
// is necessarily out of range and must be rejected.
RTSC_TEST(rdpsnd_wave2_without_format_exchange_is_rejected) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });

    const std::vector<uint8_t> pcm = {9, 9};
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(1, 0, pcm));

    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.format_reject_count(), static_cast<unsigned>(1));
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());
}


// A Wave2 payload must be a whole number of PCM frames: 2 ch * 16 bit is a
// 4-byte frame, so 6 bytes cut a sample in half and must not reach the sink.
RTSC_TEST(rdpsnd_wave2_rejects_partial_frame) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const std::vector<uint8_t> partial = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(0x4242, 9, partial));

    CHECK_EQ(client.wave2_count(), static_cast<unsigned>(1));
    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.bytes_played(), static_cast<size_t>(0));
    CHECK(!client.audio_received());
    CHECK_EQ(client.wave_reject_count(), static_cast<unsigned>(1));
    // A rejected sample was not consumed, so no Wave Confirm is owed.
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());

    const std::vector<uint8_t> whole(8, 0x5A);
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(0x4243, 10, whole));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK(player.last_pcm == whole);
    CHECK_EQ(client.wave_reject_count(), static_cast<unsigned>(1));
}

// A blockAlign that contradicts channels*bits/8 makes the format ambiguous;
// the sample is dropped rather than decoded with a guessed frame size.
RTSC_TEST(rdpsnd_wave2_rejects_contradictory_block_align) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    SndAudioFormat bad = PcmFormat(2, 44100);
    bad.block_align = 3;
    FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody({bad}, 8));

    const std::vector<uint8_t> pcm(8, 0x33);
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(7, 3, pcm));

    // The self-inconsistent format is not advertised: no Client Audio
    // Formats go out, and the Wave2 index is rejected as unknown.
    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.format_reject_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.wave_reject_count(), static_cast<unsigned>(0));
    CHECK(!FindSentBody(sent, SndMsgType::kFormats).has_value());
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());
}

// The Wave/WaveInfo path assembles its payload from several PDUs; the total
// must still be frame-aligned before it is played.
RTSC_TEST(rdpsnd_wave_info_rejects_partial_frame) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    // 6-byte sample = one 4-byte frame plus half of the next.
    const auto info = WaveInfoPdu(14, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(0, {0x50, 0x60});
    FeedMessage(client, Concat({info, cont}));

    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.wave_reject_count(), static_cast<unsigned>(1));
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());
}

// BodySize is authoritative: the continuation length comes from the preceding
// WaveInfo, never from the packet's own header or "rest of the message".
RTSC_TEST(rdpsnd_wave_info_continuation_length_comes_from_body_size) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const auto info = WaveInfoPdu(16, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80});
    const auto volume = BuildSndPdu(SndMsgType::kSetVolume,
                                    {0x01, 0x02, 0x03, 0x04});
    FeedMessage(client, Concat({info, cont, volume}));

    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(player.last_pcm.size(), static_cast<size_t>(8));
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(1));
}

// Wave.bPad MUST be 0x00000000 ([MS-RDPEA] 2.2.3.4).
RTSC_TEST(rdpsnd_wave_info_rejects_nonzero_continuation_pad) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const auto info = WaveInfoPdu(16, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(1, {0x50, 0x60, 0x70, 0x80});
    const auto volume = BuildSndPdu(SndMsgType::kSetVolume,
                                    {0x01, 0x02, 0x03, 0x04});
    FeedMessage(client, Concat({info, cont, volume}));

    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.wave_reject_count(), static_cast<unsigned>(1));
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(1));
}

// The spec requires the whole sample to be larger than its 4 inline bytes, so
// BodySize must exceed 12.
RTSC_TEST(rdpsnd_wave_info_rejects_sample_without_continuation) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const auto info = WaveInfoPdu(12, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto volume = BuildSndPdu(SndMsgType::kSetVolume,
                                    {0x01, 0x02, 0x03, 0x04});
    FeedMessage(client, Concat({info, volume}));

    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(client.wave_reject_count(), static_cast<unsigned>(1));
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());
}

// A truncated continuation drops the pending sample but must not wedge the
// parser: the next complete pair still plays.
RTSC_TEST(rdpsnd_wave_info_truncated_continuation_recovers) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    // BodySize 20 promises 8 continuation bytes but only 4 arrive.
    const auto info = WaveInfoPdu(20, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto short_cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80});
    FeedMessage(client, Concat({info, short_cont}));
    CHECK_EQ(player.plays, static_cast<unsigned>(0));

    const auto info2 = WaveInfoPdu(16, 0x3333, 0, 5,
                                   {0x01, 0x02, 0x03, 0x04});
    const auto cont2 = WaveContPdu(0, {0x05, 0x06, 0x07, 0x08});
    FeedMessage(client, Concat({info2, cont2}));

    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(player.last_pcm.size(), static_cast<size_t>(8));
}
// After a reconnect the server re-runs the format exchange. Reset() must drop
// the old session's formats and counters so the new Server Audio Formats PDU
// is answered with a fresh Client Audio Formats PDU.
// [MS-RDPEA] 3.2.5.2.1.7: after a Close PDU the client MUST NOT render audio
// received afterwards; only Training and Server Audio Formats may follow, and a
// Formats PDU restarts the whole protocol.
RTSC_TEST(rdpsnd_close_stops_rendering_until_formats_restart) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const std::vector<uint8_t> pcm(8, 0x11);
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(1, 1, pcm));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));

    FeedPdu(client, SndMsgType::kClose, {});
    CHECK_EQ(client.close_count(), static_cast<unsigned>(1));

    FeedPdu(client, SndMsgType::kWave2, Wave2Body(2, 2, pcm));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));

    FeedPdu(client, SndMsgType::kSetVolume, {0x34, 0x12, 0x78, 0x56});
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(0));

    // Training is explicitly allowed after Close.
    FeedPdu(client, SndMsgType::kTraining, BuildTrainingBody(0, 0));
    CHECK_EQ(client.training_confirm_count(), static_cast<unsigned>(1));

    // A Server Audio Formats PDU restarts the protocol.
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(3, 3, pcm));
    CHECK_EQ(player.plays, static_cast<unsigned>(2));
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(2));
}


// A repeated Close PDU is out of sequence and ignored, not counted twice.
RTSC_TEST(rdpsnd_repeated_close_is_ignored) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));
    FeedPdu(client, SndMsgType::kClose, {});
    FeedPdu(client, SndMsgType::kClose, {});
    CHECK_EQ(client.close_count(), static_cast<unsigned>(1));
}

// A second Server Audio Formats PDU restarts negotiation: the completed Wave
// pair stays playable under the old format, and audio after the restart uses
// the new format.
RTSC_TEST(rdpsnd_renegotiation_selects_new_format) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const auto info = WaveInfoPdu(16, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80});
    FeedMessage(client, Concat({info, cont}));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));

    // New format: mono 48000.
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(1, 48000)}, 8));

    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));

    // Audio of the new stream is played with the new format.
    const std::vector<uint8_t> pcm = {0x01, 0x02};
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(3, 1, pcm));
    CHECK_EQ(player.plays, static_cast<unsigned>(2));
    CHECK_EQ(player.last_channels, static_cast<uint16_t>(1));
    CHECK_EQ(player.last_rate, static_cast<uint32_t>(48000));
}

// Renegotiation also clears the "swallow the continuation" state left by a
// rejected WaveInfo, so the new stream first pair is not eaten.
RTSC_TEST(rdpsnd_renegotiation_clears_skip_state) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    // Out-of-range wFormatNo rejects the sample and arms the continuation skip.
    const auto bad = WaveInfoPdu(16, 0x2222, 5, 4,
                                 {0x10, 0x20, 0x30, 0x40});
    FeedMessage(client, bad);
    CHECK_EQ(client.format_reject_count(), static_cast<unsigned>(1));

    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const auto info = WaveInfoPdu(16, 0x3333, 0, 5,
                                  {0x01, 0x02, 0x03, 0x04});
    const auto cont = WaveContPdu(0, {0x05, 0x06, 0x07, 0x08});
    FeedMessage(client, Concat({info, cont}));

    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(player.last_pcm.size(), static_cast<size_t>(8));
}

RTSC_TEST(rdpsnd_reset_allows_a_second_format_exchange) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });

    const std::vector<SndAudioFormat> formats = {PcmFormat(2, 44100)};
    FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody(formats, 8));
    CHECK_EQ(client.server_formats_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(1));

    client.Reset();
    CHECK_EQ(client.server_formats_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.server_version(), static_cast<uint16_t>(0));
    CHECK_EQ(client.selected_format().samples_per_sec, static_cast<uint32_t>(0));

    sent.clear();
    FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody(formats, 8));
    CHECK_EQ(client.server_formats_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(1));
    CHECK(FindSentBody(sent, SndMsgType::kFormats).has_value());
}

// A late SNDC_WAVE pair after Close is out of sequence: the Wave path bypasses
// the OnPdu close gate, so it must discard the sample (and swallow exactly its
// continuation) instead of playing it. A new Formats PDU re-arms playback.
RTSC_TEST(rdpsnd_close_discards_late_wave) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));
    FeedPdu(client, SndMsgType::kClose, {});

    const auto info = WaveInfoPdu(16, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80});
    FeedMessage(client, Concat({info, cont,
                                BuildSndPdu(SndMsgType::kTraining,
                                            BuildTrainingBody(0, 0))}));
    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    // The continuation must be swallowed exactly so the following (allowed)
    // Training PDU is still parsed.
    CHECK_EQ(client.training_confirm_count(), static_cast<unsigned>(1));

    // The close gate must also swallow the pair so the next PDU is parsed.
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));
    FeedMessage(client, Concat({info, cont}));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
}
// A renegotiation whose new list has no playable format must drop the old
// selection: a stale Wave2 for the previous format must not keep playing.
RTSC_TEST(rdpsnd_renegotiation_without_playable_format_drops_selection) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));
    const std::vector<uint8_t> pcm(8, 0x11);
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(1, 1, pcm));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));

    SndAudioFormat other = PcmFormat(2, 44100);
    other.format_tag = 2;  // not PCM: nothing playable in the new list
    FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody({other}, 8));
    CHECK_EQ(client.selected_format().format_tag, static_cast<uint16_t>(0));

    FeedPdu(client, SndMsgType::kWave2, Wave2Body(2, 1, pcm));
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    CHECK_EQ(client.format_reject_count(), static_cast<unsigned>(1));
}
// Geometry that contradicts itself (channels/rate/blockAlign/avgBytesPerSec)
// must not be advertised: the client would otherwise confirm a format it can
// never play, leaving the audio permanently silent.
RTSC_TEST(rdpsnd_select_format_rejects_bad_geometry) {
    struct Case {
        SndAudioFormat format;
        const char* what;
    };
    SndAudioFormat zero_channels = PcmFormat(0, 44100);
    SndAudioFormat zero_rate = PcmFormat(2, 0);
    SndAudioFormat bad_average = PcmFormat(2, 44100);
    bad_average.avg_bytes_per_sec = 12345;
    const Case cases[] = {
        {zero_channels, "channels=0"},
        {zero_rate, "rate=0"},
        {bad_average, "avg_bytes_per_sec mismatch"},
    };
    for (const Case& c : cases) {
        MockPlayer player;
        std::vector<std::vector<uint8_t>> sent;
        rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
            sent.push_back(m);
        });
        FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody({c.format}, 8));
        CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(0));
        CHECK(!FindSentBody(sent, SndMsgType::kFormats).has_value());

        const std::vector<uint8_t> pcm(8, 0x11);
        FeedPdu(client, SndMsgType::kWave2, Wave2Body(7, 1, pcm));
        CHECK_EQ(player.plays, static_cast<unsigned>(0));
        CHECK_EQ(client.format_reject_count(), static_cast<unsigned>(1));
    }
}


// The skip path swallows the headerless continuation of a rejected WaveInfo
// exactly, so the following SetVolume is still parsed.
RTSC_TEST(rdpsnd_skip_path_swallows_headerless_continuation) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    // format_no 99 was never advertised, so the WaveInfo is skipped.
    const auto info = WaveInfoPdu(20, 0x2222, 99, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80, 0x90, 0xA0, 0xB0, 0xC0});
    const auto volume = BuildSndPdu(SndMsgType::kSetVolume,
                                    {0x01, 0x02, 0x03, 0x04});
    FeedMessage(client, Concat({info, cont, volume}));

    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    CHECK_EQ(player.volume_calls, static_cast<unsigned>(1));
    CHECK(!FindSentBody(sent, SndMsgType::kWaveConfirm).has_value());
}
// A WaveInfo and its headerless Wave PDU may arrive in separate channel
// messages; the pending sample must still complete ([MS-RDPEA] 1.3.2.2).
RTSC_TEST(rdpsnd_wave_pair_completes_across_messages) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    const auto info = WaveInfoPdu(16, 0x2222, 0, 4,
                                  {0x10, 0x20, 0x30, 0x40});
    const auto cont = WaveContPdu(0, {0x50, 0x60, 0x70, 0x80});
    FeedMessage(client, info);
    CHECK_EQ(player.plays, static_cast<unsigned>(0));
    FeedMessage(client, cont);
    CHECK_EQ(player.plays, static_cast<unsigned>(1));
    const std::vector<uint8_t> want = {0x10, 0x20, 0x30, 0x40,
                                       0x50, 0x60, 0x70, 0x80};
    CHECK(player.last_pcm == want);
    CHECK_EQ(client.wave_confirm_count(), static_cast<unsigned>(1));
}

// Only 16-bit PCM is playable by this backend; an 8-bit-only offer must not be
// advertised ([MS-RDPEA] 3.1.1.2: advertise only what the client can consume).
RTSC_TEST(rdpsnd_non16bit_pcm_not_advertised) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    SndAudioFormat f = PcmFormat(2, 44100);
    f.bits_per_sample = 8;
    f.block_align = 2;
    f.avg_bytes_per_sec = 44100 * 2 * 1;
    FeedPdu(client, SndMsgType::kFormats, ServerFormatsBody({f}, 8));

    CHECK_EQ(client.client_formats_count(), static_cast<unsigned>(0));
    const std::vector<uint8_t> pcm = {1, 2, 3, 4};
    FeedPdu(client, SndMsgType::kWave2, Wave2Body(1, 0, pcm));
    CHECK_EQ(player.plays, static_cast<unsigned>(0));
}

// Client-side framing/parse errors are counted, and Reset clears them.
RTSC_TEST(rdpsnd_client_malformed_counters) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    const uint8_t tiny[3] = {1, 2, 3};
    client.OnChannelData(tiny, sizeof(tiny));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // A trailing fragment after a complete PDU is a framing error.
    std::vector<uint8_t> message =
        BuildSndPdu(SndMsgType::kSetVolume, {1, 2, 3, 4});
    message.push_back(0xAA);
    FeedMessage(client, message);
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(2));

client.Reset();
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
}

// batch749: the audio handler's own PDU parse failures were silent. A server
// that sends a truncated Server Audio Formats body, a truncated Training body or
// a Wave2 whose fixed part is missing produces no sound and no diagnostic, so
// "the peer never started the exchange" is indistinguishable from "the peer sent
// an unparseable PDU". The WaveInfo pair's failure path must be counted too.
RTSC_TEST(rdpsnd_client_counts_silent_parse_failures) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));

    // SNDC_FORMATS body shorter than its 20-byte fixed part: silently dropped
    // before, so the channel would never have negotiated anything.
    FeedPdu(client, SndMsgType::kFormats, {1, 0, 2, 0});
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.server_formats_count(), static_cast<unsigned>(0));

    // SNDC_TRAINING body shorter than wTimeStamp + wPackSize: no confirm is sent
    // and nothing was counted before.
    FeedPdu(client, SndMsgType::kTraining, {1, 0, 2});
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(2));
    CHECK_EQ(client.training_confirm_count(), static_cast<unsigned>(0));

    // SNDC_WAVE2 missing its fixed part (header only).
    const auto wave2 = BuildSndPdu(SndMsgType::kWave2, {});
    FeedMessage(client, wave2);
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(3));
    CHECK_EQ(client.wave2_count(), static_cast<unsigned>(0));

    // SNDC_WAVE whose WaveInfo fixed part does not fit in the message.
    const std::vector<uint8_t> wave_trunc = {
        static_cast<uint8_t>(SndMsgType::kWave), 0, 0x10, 0x00, 0xAA, 0xBB};
    FeedMessage(client, wave_trunc);
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(4));

    // SNDC_WAVECONFIRM is ignored by this handler, so it stays at four.
    FeedPdu(client, SndMsgType::kWaveConfirm, {1, 0, 2, 0});
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(4));

    // Per-session: the counters restart like every other channel diagnostic.
    client.Reset();
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
}

// batch752: the Wave continuation pair has two failure paths that were silent:
// a BodySize that leaves no room for the 4-byte bPad, and a truncated Wave PDU
// that ends before its declared length. Both drop a sample with no counter, so
// a peer streaming a half-cut Wave looked like a peer that never streamed.
RTSC_TEST(rdpsnd_client_counts_wave_continuation_failures) {
    MockPlayer player;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::RdpsndClient client(&player, [&](const std::vector<uint8_t>& m) {
        sent.push_back(m);
    });
    FeedPdu(client, SndMsgType::kFormats,
            ServerFormatsBody({PcmFormat(2, 44100)}, 8));

    // A WaveInfo declaring BodySize <= 12 is rejected by HandleWavePdu and stops
    // the walk, so its continuation is never reached; that path is wave_reject.
    const auto tiny_info = WaveInfoPdu(8, 0x2222, 0, 0, {0x10, 0x20, 0x30, 0x40});
    const auto tiny_cont = WaveContPdu(0, {});
    FeedMessage(client, Concat({tiny_info, tiny_cont}));
    CHECK_EQ(client.wave_reject_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
    CHECK_EQ(player.plays, static_cast<unsigned>(0));

    // The same BodySize accepted as a pending sample, whose Wave PDU is then cut
    // short: the "no room for bPad" guard.
    const auto edge_info = WaveInfoPdu(13, 0x3333, 0, 1, {0x10, 0x20, 0x30, 0x40});
    FeedMessage(client, Concat({edge_info, tiny_cont}));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // A well-formed WaveInfo whose Wave PDU is truncated before BodySize - 12
    // bytes arrive: the truncated-continuation path.
    const auto good_info = WaveInfoPdu(24, 0x4444, 0, 2, {0x10, 0x20, 0x30, 0x40});
    const auto short_cont = WaveContPdu(0, {0x50, 0x60});
    FeedMessage(client, Concat({good_info, short_cont}));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(2));
    CHECK_EQ(player.plays, static_cast<unsigned>(0));

    // The counter restarts with the session.
    client.Reset();
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
}
int main() { return ::rtsc::test::run_all("rtsc_rdpsnd_client_tests"); }
