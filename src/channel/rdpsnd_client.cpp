// rdpsnd (audio output) static virtual channel handler ([MS-RDPEA]).

#include "rtsc/channel/rdpsnd_client.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace rtsc::channel {

namespace {

constexpr uint32_t kFullVolume = 0xFFFFFFFFu;
// wVersion reported by this client. Version 8 makes the server use the single
// Wave2 PDU per audio sample instead of the older WaveInfo + Wave pair.
constexpr uint16_t kClientVersion = rtsc::proto::kSndVersionWin8;

}  // namespace

RdpsndClient::RdpsndClient(AudioSink* sink, SendFn send)
    : sink_(sink), send_(std::move(send)) {}

RdpsndClient::~RdpsndClient() = default;

void RdpsndClient::Reset() {
    reassembler_.Reset();
    pending_wave_.reset();
    skip_wave_body_size_.reset();
    close_received_ = false;
    server_formats_.clear();
    client_formats_.clear();
    selected_format_ = {};
    server_version_ = 0;
    // The counters are diagnostics for one session; a reconnect starts a new
    // one, so they restart with it.
    server_formats_count_ = 0;
    client_formats_count_ = 0;
    quality_mode_count_ = 0;
    wave2_count_ = 0;
    wave_confirm_count_ = 0;
    wave_reject_count_ = 0;
    malformed_pdu_count_ = 0;
    training_confirm_count_ = 0;
    close_count_ = 0;
    format_reject_count_ = 0;
    bytes_played_ = 0;
    audio_received_ = false;
}

void RdpsndClient::OnChannelData(const uint8_t* data, size_t size) {
    if (data == nullptr || size < rtsc::proto::ChannelPduHeader::kSize) {
        ++malformed_pdu_count_;
        return;
    }

    rtsc::proto::ChannelPduHeader header;
    if (rtsc::proto::ChannelPduHeader::parse(data, size, header) !=
        rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        return;
    }
    bool complete = false;
    std::vector<uint8_t> message;
    const rtsc::proto::Status st = reassembler_.Feed(
        header, data + rtsc::proto::ChannelPduHeader::kSize,
        size - rtsc::proto::ChannelPduHeader::kSize, complete, message);
    if (st != rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        reassembler_.Reset();
        return;
    }
    if (!complete) return;
    OnMessage(message);
}

void RdpsndClient::OnMessage(const std::vector<uint8_t>& message) {
    size_t offset = 0;
    while (offset < message.size()) {
        // A Wave PDU that follows a WaveInfo has no header of its own
        // ([MS-RDPEA] 2.2.3.4): consume it as the continuation, never as a new
        // PDU, whatever its leading bytes look like.
        if (pending_wave_.has_value() || skip_wave_body_size_.has_value()) {
            if (!HandleWaveContinuation(message, offset)) return;
            continue;
        }
        if (offset + rtsc::proto::SndProlog::kSize > message.size()) {
            ++malformed_pdu_count_;
            return;
        }
        rtsc::proto::SndProlog prolog;
        if (rtsc::proto::SndProlog::parse(message.data() + offset,
                                         message.size() - offset, prolog) !=
            rtsc::proto::Status::Ok) {
            ++malformed_pdu_count_;
            return;
        }

        // SNDC_WAVE carries a WaveInfo PDU whose BodySize is not a plain body
        // length, so it is handled separately from the length-prefixed types.
        if (prolog.msg_type == rtsc::proto::SndMsgType::kWave) {
            if (!HandleWavePdu(message, offset)) return;
            continue;
        }

        const size_t body_begin = offset + rtsc::proto::SndProlog::kSize;
        if (body_begin + prolog.body_size > message.size()) {
            ++malformed_pdu_count_;
            return;
        }
        const std::vector<uint8_t> body(message.begin() + body_begin,
                                        message.begin() + body_begin +
                                            prolog.body_size);
        OnPdu(prolog, body);
        offset = body_begin + prolog.body_size;
    }
}

void RdpsndClient::OnPdu(const rtsc::proto::SndProlog& prolog,
                         const std::vector<uint8_t>& body) {
    // After SNDC_CLOSE only a Training PDU (answered) and a Server Audio
    // Formats PDU (which restarts the protocol) may be processed; anything
    // else is out of sequence and MUST be ignored ([MS-RDPEA] 3.2.5.2.1.7).
    if (close_received_ &&
        prolog.msg_type != rtsc::proto::SndMsgType::kFormats &&
        prolog.msg_type != rtsc::proto::SndMsgType::kTraining) {
        return;
    }
    switch (prolog.msg_type) {
        case rtsc::proto::SndMsgType::kFormats:
            OnServerFormats(body);
            break;
        case rtsc::proto::SndMsgType::kWave2:
            OnWave2(body);
            break;
        case rtsc::proto::SndMsgType::kTraining:
            OnTraining(body);
            break;
        case rtsc::proto::SndMsgType::kSetVolume:
            OnSetVolume(body);
            break;
        case rtsc::proto::SndMsgType::kClose:
            OnClose();
            break;
        case rtsc::proto::SndMsgType::kSetPitch:
        case rtsc::proto::SndMsgType::kCryptKey:
        case rtsc::proto::SndMsgType::kWaveEncrypt:
        case rtsc::proto::SndMsgType::kUdpWave:
        case rtsc::proto::SndMsgType::kUdpWaveLast:
        case rtsc::proto::SndMsgType::kQualityMode:
        case rtsc::proto::SndMsgType::kWaveConfirm:
        default:
            break;
    }
}

bool RdpsndClient::HandleWaveContinuation(const std::vector<uint8_t>& message,
                                          size_t& offset) {
    const size_t body_size = pending_wave_.has_value()
                                 ? pending_wave_->body_size
                                 : *skip_wave_body_size_;
    if (body_size <= 12) {
        pending_wave_.reset();
        skip_wave_body_size_.reset();
        return false;
    }
    // Wave PDU = bPad(4) + data; data size = BodySize - (WaveInfo packet size
    // without its header) = BodySize - 12 ([MS-RDPEA] 2.2.3.4, 3.3.5.2.1.1).
    const size_t data_len = body_size - 12;
    const size_t packet_end = offset + 4 + data_len;
    if (packet_end > message.size()) {
        // Truncated continuation: drop the pending sample and stop parsing so
        // the bytes are never misinterpreted as PDUs. Counted: a peer that
        // streams half a Wave is otherwise indistinguishable from silence.
        ++malformed_pdu_count_;
        pending_wave_.reset();
        skip_wave_body_size_.reset();
        return false;
    }
    const uint8_t* pad = message.data() + offset;
    const bool pad_ok =
        pad[0] == 0 && pad[1] == 0 && pad[2] == 0 && pad[3] == 0;
    offset = packet_end;
    if (!pending_wave_.has_value()) {
        // A rejected WaveInfo still owns a Wave PDU on the wire: swallow it
        // exactly so the next PDU is not misparsed.
        skip_wave_body_size_.reset();
        return true;
    }
    PendingWave wave = std::move(*pending_wave_);
    pending_wave_.reset();
    if (!pad_ok) {
        // Wave.bPad MUST be zero ([MS-RDPEA] 2.2.3.4).
        ++wave_reject_count_;
        return true;
    }
    wave.data.insert(wave.data.end(), pad + 4, pad + 4 + data_len);
    PlaySample(wave.data, wave.format_no, wave.time_stamp, wave.block_no);
    return true;
}
bool RdpsndClient::HandleWavePdu(const std::vector<uint8_t>& message,
                                size_t& offset) {
    using rtsc::proto::SndProlog;
    using rtsc::proto::SndWaveInfo;
    const size_t prolog_end = offset + SndProlog::kSize;
    if (prolog_end > message.size()) return false;
    rtsc::proto::SndProlog prolog;
    if (SndProlog::parse(message.data() + offset, message.size() - offset,
                         prolog) != rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        return false;
    }

    // BodySize for SNDC_WAVE is the WaveInfo packet plus the Wave data minus
    // the 4-byte header, i.e. 8 bytes more than the whole audio sample. The
    // Wave PDU carries the remainder after the WaveInfo inline 4 bytes, so
    // its data length is BodySize - 12 ([MS-RDPEA] 2.2.3.3/2.2.3.4).

    if (message.size() - offset < SndProlog::kSize + SndWaveInfo::kFixedSize) {
        ++malformed_pdu_count_;
        return false;
    }
    // The fixed part includes the first 4 bytes of the sample.
    const std::vector<uint8_t> info_body(
        message.begin() + static_cast<std::ptrdiff_t>(prolog_end),
        message.begin() + static_cast<std::ptrdiff_t>(prolog_end +
                                                     SndWaveInfo::kFixedSize));
    rtsc::proto::SndWaveInfo info;
    if (SndWaveInfo::parse(info_body, info) != rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        return false;
    }
    offset = prolog_end + SndWaveInfo::kFixedSize;
    // BodySize <= 12 leaves a sample of at most the 4 inline bytes; the spec
    // requires a sample larger than 4 bytes (section 3.3.5.2.1.1).
    if (prolog.body_size <= 12) {
        ++wave_reject_count_;
        return false;
    }
    // The SNDC_WAVE path runs before the OnPdu close gate. A late WaveInfo
    // after Close is out of sequence: ignore the sample, but remember its
    // length so the following Wave PDU is swallowed exactly and the next PDU
    // is not misparsed ([MS-RDPEA] 3.2.5.2.1.7). A new Formats PDU clears it.
    if (close_received_) {
        skip_wave_body_size_ = prolog.body_size;
        return true;
    }
    if (!CheckWaveFormat(info.format_no)) {
        skip_wave_body_size_ = prolog.body_size;
        return true;
    }
    PendingWave wave;
    wave.time_stamp = info.time_stamp;
    wave.format_no = info.format_no;
    wave.block_no = info.block_no;
    wave.body_size = prolog.body_size;
    wave.data = std::move(info.data);
    pending_wave_ = std::move(wave);
    return true;
}

void RdpsndClient::OnServerFormats(const std::vector<uint8_t>& body) {
    rtsc::proto::SndServerFormats formats;
    if (rtsc::proto::SndServerFormats::parse(body, formats) !=
        rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        return;
    }
    // A Server Audio Formats PDU restarts the whole audio redirection protocol,
    // including after a Close PDU. Any half-assembled Wave sample belongs to the
    // previous format and its index, so both the pending sample and the
    // continuation-skip state are dropped instead of crossing the restart
    // boundary.
    close_received_ = false;
    pending_wave_.reset();
    skip_wave_body_size_.reset();
    server_formats_ = formats.formats;
    server_version_ = formats.version;
    ++server_formats_count_;

    const rtsc::proto::SndAudioFormat* chosen =
        SelectFormat(formats.formats);
    if (chosen == nullptr) {
        // D8: the restart invalidates the previous selection. Without a
        // playable format the client advertises nothing, so a late Wave2 for
        // the old format must be rejected instead of played with stale state.
        selected_format_ = {};
        client_formats_.clear();
        return;
    }

    selected_format_ = *chosen;
    SendClientFormats(*chosen);
    // The Quality Mode PDU is required when both peers are at least version 6.
    if (formats.version >= 6) {
        const std::vector<uint8_t> quality =
            rtsc::proto::BuildQualityModeBody(rtsc::proto::kQualityHigh);
        SendRdpsnd(rtsc::proto::SndMsgType::kQualityMode, quality);
        ++quality_mode_count_;
    }
}

void RdpsndClient::OnWave2(const std::vector<uint8_t>& body) {
    rtsc::proto::SndWave2 wave;
    if (rtsc::proto::SndWave2::parse(body, wave) != rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        return;
    }
    if (!CheckWaveFormat(wave.format_no)) return;
    ++wave2_count_;
    PlaySample(wave.data, wave.format_no, wave.time_stamp, wave.block_no);
}

bool RdpsndClient::CheckWaveFormat(uint16_t format_no) {
    // wFormatNo is a zero-based index into the list this client sent in its
    // Client Audio Formats and Version PDU ([MS-RDPEA] 2.2.3.3/2.2.3.4 and
    // 3.1.1.2). An out-of-range index is malformed input: the sample is dropped
    // and not acknowledged, never played with a substituted format.
    if (format_no < client_formats_.size()) return true;
    ++format_reject_count_;
    return false;
}

void RdpsndClient::OnTraining(const std::vector<uint8_t>& body) {
    rtsc::proto::SndTraining training;
    if (rtsc::proto::SndTraining::parse(body, training) !=
        rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        return;
    }
    const std::vector<uint8_t> confirm =
        rtsc::proto::BuildTrainingConfirmBody(training.time_stamp,
                                              training.pack_size);
    SendRdpsnd(rtsc::proto::SndMsgType::kTraining, confirm);
    ++training_confirm_count_;
}

void RdpsndClient::OnSetVolume(const std::vector<uint8_t>& body) {
    // The Volume PDU body is exactly dwVolume ([MS-RDPEA] 2.2.4.1).
    if (body.size() != 4) return;
    const uint32_t volume = static_cast<uint32_t>(body[0]) |
                            (static_cast<uint32_t>(body[1]) << 8) |
                            (static_cast<uint32_t>(body[2]) << 16) |
                            (static_cast<uint32_t>(body[3]) << 24);
    if (sink_ != nullptr) {
        sink_->SetVolume(static_cast<uint16_t>(volume & 0xFFFF),
                         static_cast<uint16_t>(volume >> 16));
    }
}

void RdpsndClient::OnClose() {
    ++close_count_;
    close_received_ = true;
    pending_wave_.reset();
    skip_wave_body_size_.reset();
}

const rtsc::proto::SndAudioFormat* RdpsndClient::SelectFormat(
    const std::vector<rtsc::proto::SndAudioFormat>& formats) {
    const rtsc::proto::SndAudioFormat* best = nullptr;
    int best_score = -1;
    for (const auto& format : formats) {
        // A format whose geometry contradicts itself can never be played
        // (PlaySample would reject every frame), so do not advertise it.
        const size_t frame_bytes = rtsc::proto::SndPcmFrameBytes(format);
        if (frame_bytes == 0 || format.channels > 2 ||
            format.samples_per_sec == 0 ||
            (format.block_align != 0 && format.block_align != frame_bytes) ||
            (format.avg_bytes_per_sec != 0 &&
             format.avg_bytes_per_sec !=
                 format.samples_per_sec * frame_bytes)) {
            continue;
        }
        int score = -1;
        if (format.format_tag == rtsc::proto::SndAudioFormat::kFormatPcm &&
            format.bits_per_sample == 16) {
            if (format.samples_per_sec == 44100 && format.channels == 2) {
                score = 100;
            } else if (format.samples_per_sec == 48000 &&
                       format.channels == 2) {
                score = 90;
            } else if (format.samples_per_sec == 44100 &&
                       format.channels == 1) {
                score = 80;
            } else if (format.channels == 2) {
                score = 50;
            } else {
                score = 40;
            }
        }
        if (score > best_score) {
            best_score = score;
            best = &format;
        }
    }
    return best;
}

void RdpsndClient::SendRdpsnd(rtsc::proto::SndMsgType type,
                              const std::vector<uint8_t>& body) {
    if (!send_ && !reliable_send_) return;
    const std::vector<uint8_t> pdu = rtsc::proto::BuildSndPdu(type, body);
    const std::vector<std::vector<uint8_t>> chunks =
        rtsc::proto::FragmentChannelMessage(pdu,
                                            rtsc::proto::kDefaultChannelChunkSize);
    for (const auto& chunk : chunks) {
        if (reliable_send_ && !reliable_send_(chunk)) return;
        if (!reliable_send_) send_(chunk);
    }
}

void RdpsndClient::SendClientFormats(
    const rtsc::proto::SndAudioFormat& format) {
    const uint32_t flags = rtsc::proto::kSndCapsAlive |
                           rtsc::proto::kSndCapsVolume;
    const std::vector<uint8_t> body = rtsc::proto::BuildClientFormatsBody(
        flags, kFullVolume, 0, 0, kClientVersion, {format});
    SendRdpsnd(rtsc::proto::SndMsgType::kFormats, body);
    client_formats_ = {format};
    ++client_formats_count_;
}

void RdpsndClient::SendWaveConfirm(uint16_t time_stamp, uint8_t block_no) {
    const std::vector<uint8_t> body =
        rtsc::proto::BuildWaveConfirmBody(time_stamp, block_no);
    SendRdpsnd(rtsc::proto::SndMsgType::kWaveConfirm, body);
    ++wave_confirm_count_;
}

void RdpsndClient::PlaySample(const std::vector<uint8_t>& data,
                              uint16_t format_no, uint16_t time_stamp,
                              uint8_t block_no) {
    // Callers validate format_no against the advertised list first
    // (CheckWaveFormat); this is the single owner of that rule.
    const rtsc::proto::SndAudioFormat& format = client_formats_[format_no];
    // A sample must be a whole number of PCM frames; a partial frame means the
    // server cut a block mid-sample and it cannot be played. A non-zero
    // blockAlign that contradicts the channel/bit geometry is self-inconsistent.
    const size_t frame_bytes = rtsc::proto::SndPcmFrameBytes(format);
    if (frame_bytes == 0 || data.size() % frame_bytes != 0 ||
        (format.block_align != 0 && format.block_align != frame_bytes)) {
        ++wave_reject_count_;
        return;
    }
    if (sink_ != nullptr && !data.empty()) {
        rtsc::audio::PcmFormat pcm_format;
        pcm_format.channels = format.channels;
        pcm_format.samples_per_sec = format.samples_per_sec;
        pcm_format.bits_per_sample = format.bits_per_sample;
        sink_->Submit(data, pcm_format);
        bytes_played_ += data.size();
        audio_received_ = true;
    }
    SendWaveConfirm(time_stamp, block_no);
}

}  // namespace rtsc::channel
