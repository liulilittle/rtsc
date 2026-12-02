// Audio input redirection (RDPEAI) client channel handler ([MS-RDPEAI] 3.2/3.3).

#include "rtsc/channel/rdpei_client.h"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <utility>

#include "rtsc/audio/wav_recorder.h"

namespace rtsc::channel {

namespace {

// HRESULT(E_FAIL): the capture device could not be opened or the requested
// format/index was unusable ([MS-RDPEAI] 3.2.5.1.6 requires an HRESULT whose
// top bit is set for a failure).
constexpr uint32_t kHresultFailure = 0x80004005;
constexpr uint32_t kSndinOk = 0;

}  // namespace

const char* RdpeiClient::to_string(Phase p) {
    switch (p) {
        case Phase::kIdle: return "idle";
        case Phase::kAwaitChannelCreated: return "await-channel";
        case Phase::kReady: return "ready";
        case Phase::kStreaming: return "streaming";
    }
    return "unknown";
}

RdpeiClient::RdpeiClient(DrdynvcClient* transport, IAudioCaptureDevice* device,
                         IRdpeiDataSink* sink)
    : transport_(transport), device_(device), sink_(sink) {
    if (transport_ != nullptr) transport_->AddListener(this);
}

RdpeiClient::~RdpeiClient() {
    StopCapture();
    // The handler registered itself with the transport; undo that before the
    // transport is destroyed out from under the listener list.
    if (transport_ != nullptr) transport_->RemoveListener(this);
}

void RdpeiClient::Start() {
    if (started_ || transport_ == nullptr) return;
    started_ = true;
    phase_ = Phase::kAwaitChannelCreated;
    // DrdynvcClient::CreateChannel refuses to send before the caps exchange
    // finished, so calling it unconditionally here would silently drop the
    // create. Gate on ready() instead and keep waiting for the caps response.
    if (!transport_->ready()) return;
    channel_id_ = transport_->CreateChannel(kChannelName);
}

void RdpeiClient::Reset() {
    StopCapture();
    if (transport_ != nullptr) transport_->RemoveListener(this);
    started_ = false;
    phase_ = Phase::kIdle;
    channel_id_ = 0;
    dvc_version_ = 0;
    negotiated_version_ = 0;
    got_server_version_ = false;
    got_server_formats_ = false;
    advertised_ = rtsc::proto::SndinFormatsPdu{};
    current_open_ = rtsc::proto::SndinOpenPdu{};
    version_count_ = 0;
    formats_received_ = 0;
    formats_sent_ = 0;
    open_count_ = 0;
    open_reply_ok_ = 0;
    open_reply_failed_ = 0;
    data_incoming_count_ = 0;
    data_count_ = 0;
    format_change_count_ = 0;
    malformed_pdu_count_ = 0;
    dropped_blocks_ = 0;
    bytes_captured_ = 0;
    transport_send_failed_ = false;
    transport_send_fail_count_ = 0;
    if (transport_ != nullptr) transport_->AddListener(this);
}

void RdpeiClient::OnCapsResponse(uint16_t version) {
    dvc_version_ = version;
    // The caps answer may arrive after Start(): create the channel now that
    // the transport is usable.
    if (started_ && phase_ == Phase::kAwaitChannelCreated && channel_id_ == 0 &&
        transport_ != nullptr && transport_->ready()) {
        channel_id_ = transport_->CreateChannel(kChannelName);
    }
}

void RdpeiClient::OnChannelCreated(uint32_t channel_id) {
    if (phase_ != Phase::kAwaitChannelCreated) return;
    channel_id_ = channel_id;
    phase_ = Phase::kReady;
}

void RdpeiClient::OnChannelClosed(uint32_t channel_id) {
    if (channel_id != channel_id_) return;
    StopCapture();
    channel_id_ = 0;
    phase_ = Phase::kIdle;
    got_server_version_ = false;
    got_server_formats_ = false;
    advertised_ = rtsc::proto::SndinFormatsPdu{};
    transport_send_failed_ = false;
    transport_send_fail_count_ = 0;
    // The per-session capability flag must clear with the session, exactly as
    // RdpUsbClient does for URBDRC ([MS-RDPEDYC] 2.2.4): without it Start()
    // stays gated on started_ and a client reused after an auto-reconnect can
    // never open a new AUDIO_INPUT channel.
    started_ = false;
}

void RdpeiClient::OnChannelData(uint32_t channel_id,
                                const std::vector<uint8_t>& data) {
    if (channel_id != channel_id_) return;
    if (data.empty()) {
        ++malformed_pdu_count_;
        return;
    }
    OnMessage(data);
}

bool RdpeiClient::SendSndin(rtsc::proto::SndinMsg msg,
                            const std::vector<uint8_t>& body) {
    if (transport_ == nullptr || channel_id_ == 0) {
        transport_send_failed_ = true;
        ++transport_send_fail_count_;
        return false;
    }
    std::vector<uint8_t> pdu;
    pdu.push_back(static_cast<uint8_t>(msg));
    pdu.insert(pdu.end(), body.begin(), body.end());
    const bool sent = transport_->SendChannelData(channel_id_, pdu);
    if (!sent) {
        transport_send_failed_ = true;
        ++transport_send_fail_count_;
        return false;
    }
    return true;
}

rtsc::proto::SndinFormatsPdu RdpeiClient::BuildClientFormats(
    const rtsc::proto::SndinFormatsPdu& server_formats) const {
    rtsc::proto::SndinFormatsPdu out;
    if (device_ == nullptr) {
        // No capture device: advertise nothing. The server will never Open,
        // which is the honest answer rather than promising a format we cannot
        // produce.
        return out;
    }
    // The client owns no static format table: the device declares what it can
    // do. Advertise the server's formats that the device actually supports, so
    // the answer is a subset on both sides of the negotiation and the server
    // never Opens an unusable format.
    for (const auto& f : server_formats.formats) {
        if (device_->Supports(f)) out.formats.push_back(f);
    }
    out.num_formats = static_cast<uint32_t>(out.formats.size());
    return out;
}

void RdpeiClient::OnMessage(const std::vector<uint8_t>& message) {
    if (transport_send_failed_) return;
    const uint8_t id = message[0];
    const std::vector<uint8_t> body(message.begin() + 1, message.end());
    switch (static_cast<rtsc::proto::SndinMsg>(id)) {
        case rtsc::proto::SndinMsg::kVersion: {
            rtsc::proto::SndinVersionPdu pdu;
            if (rtsc::proto::SndinVersionPdu::parse(body, pdu) !=
                rtsc::proto::Status::Ok) {
                ++malformed_pdu_count_;
                return;
            }
            // [MS-RDPEAI] 3.2.5.1.3: the client answers with its own Version
            // PDU, capped by what the server supports. Version 1 has no Format
            // Change, so announcing 2 to a v1 peer would invite a PDU it cannot
            // parse.
            const uint32_t negotiated = std::min(pdu.version, kMaxVersion);
            rtsc::proto::SndinVersionPdu reply;
            reply.version = negotiated;
            if (!SendSndin(rtsc::proto::SndinMsg::kVersion, reply.encode())) {
                return;
            }
            negotiated_version_ = negotiated;
            ++version_count_;
            got_server_version_ = true;
            break;
        }
        case rtsc::proto::SndinMsg::kFormats: {
            rtsc::proto::SndinFormatsPdu server;
            // Server->client: cbSizeFormatsPacket is arbitrary and MUST be
            // ignored, so skip its validation.
            if (rtsc::proto::SndinFormatsPdu::parse(body, server, false) !=
                rtsc::proto::Status::Ok) {
                ++malformed_pdu_count_;
                return;
            }
            const rtsc::proto::SndinFormatsPdu advertised =
                BuildClientFormats(server);
            if (!SendSndin(rtsc::proto::SndinMsg::kFormats,
                           advertised.encode())) {
                return;
            }
            ++formats_received_;
            got_server_formats_ = true;
            advertised_ = advertised;
            ++formats_sent_;
            break;
        }
        case rtsc::proto::SndinMsg::kOpen: {
            rtsc::proto::SndinOpenPdu open;
            if (rtsc::proto::SndinOpenPdu::parse(body, open) !=
                rtsc::proto::Status::Ok) {
                ++malformed_pdu_count_;
                return;
            }
            ++open_count_;
            // initialFormat indexes the list the *client* sent. An index past
            // it is a malformed request, not a reason to guess a format.
            if (open.initial_format >= advertised_.formats.size() ||
                device_ == nullptr || !got_server_formats_) {
                rtsc::proto::SndinOpenReplyPdu reply;
                reply.result_hresult = kHresultFailure;
                if (!SendSndin(rtsc::proto::SndinMsg::kOpenReply,
                               reply.encode())) {
                    return;
                }
                ++open_reply_failed_;
                return;
            }
            const rtsc::proto::SndinAudioFormat chosen =
                advertised_.formats[open.initial_format];
            if (!device_->Open(chosen)) {
                rtsc::proto::SndinOpenReplyPdu reply;
                reply.result_hresult = kHresultFailure;
                if (!SendSndin(rtsc::proto::SndinMsg::kOpenReply,
                               reply.encode())) {
                    return;
                }
                ++open_reply_failed_;
                return;
            }
            // A recorder is armed on the negotiated format: it owns no format of
            // its own, so opening the capture is the only place the geometry is
            // known. Closing first drops any previous session's file.
            if (recorder_ != nullptr) {
                recorder_->Close();
                const rtsc::proto::SndinAudioFormat& f = chosen;
                const std::string name =
                    rtsc::audio::WavRecorder::DefaultRecordingName(
                        std::time(nullptr));
                if (recorder_->Open(name, f.channels, f.samples_per_sec,
                                    f.bits_per_sample)) {
                    recording_path_ = recorder_->path();
                } else {
                    recording_path_.clear();
                }
            }
            rtsc::proto::SndinOpenReplyPdu reply;
            reply.result_hresult = kSndinOk;
            if (!SendSndin(rtsc::proto::SndinMsg::kOpenReply,
                           reply.encode())) {
                StopCapture();
                recording_path_.clear();
                return;
            }
            current_open_ = open;
            ++open_count_;
            ++open_reply_ok_;
            phase_ = Phase::kStreaming;
            break;
        }
        case rtsc::proto::SndinMsg::kFormatChange: {
            // Only meaningful for protocol version 2+ ([MS-RDPEAI] 2.2.2.1).
            if (negotiated_version_ < 2) {
                ++malformed_pdu_count_;
                return;
            }
            rtsc::proto::SndinFormatChangePdu change;
            if (rtsc::proto::SndinFormatChangePdu::parse(body, change) !=
                rtsc::proto::Status::Ok) {
                ++malformed_pdu_count_;
                return;
            }
            ++format_change_count_;
            if (change.new_format >= advertised_.formats.size()) {
                ++malformed_pdu_count_;
                return;
            }
            // Re-open the device at the new format; a failure leaves the old
            // stream state untouched rather than half-switching.
            const rtsc::proto::SndinAudioFormat next =
                advertised_.formats[change.new_format];
            StopCapture();
            if (device_ != nullptr && device_->Open(next)) {
                phase_ = Phase::kStreaming;
            } else {
                phase_ = Phase::kReady;
            }
            break;
        }
        default:
            // DataIncoming / Data are server-bound directions; receiving them
            // is a role inversion, counted rather than acted on.
            ++malformed_pdu_count_;
            break;
    }
}

void RdpeiClient::Poll() {
    if (transport_send_failed_ || phase_ != Phase::kStreaming ||
        device_ == nullptr) return;
    if (!device_->ok()) {
        ++dropped_blocks_;
        return;
    }
    std::vector<uint8_t> block;
    if (!device_->Read(block)) {
        // No full block yet: silence is not end-of-stream.
        return;
    }
    const size_t frame_bytes = current_open_.capture_format.frame_bytes();
    if (frame_bytes == 0 ||
        current_open_.frames_per_packet == 0) {
        ++malformed_pdu_count_;
        return;
    }
    const size_t want = frame_bytes * current_open_.frames_per_packet;
    // Never send a partial block: the server decodes exactly FramesPerPacket
    // frames per Data PDU.
    if (block.size() < want) {
        ++dropped_blocks_;
        return;
    }
    block.resize(want);

    // DataIncoming announces the following Data PDU ([MS-RDPEAI] 2.2.2.5/6).
    rtsc::proto::SndinDataIncomingPdu incoming;
    if (!SendSndin(rtsc::proto::SndinMsg::kDataIncoming, incoming.encode())) {
        return;
    }
    ++data_incoming_count_;

    rtsc::proto::SndinDataPdu data;
    data.pcm = block;
    if (!SendSndin(rtsc::proto::SndinMsg::kData, data.encode())) return;
    ++data_count_;
    bytes_captured_ += block.size();

    if (sink_ != nullptr) {
        RdpeiPcmInfo info{current_open_.capture_format.channels,
                          current_open_.capture_format.samples_per_sec,
                          current_open_.capture_format.bits_per_sample};
        sink_->OnAudio(block, info);
    }
    // The recorded copy mirrors exactly the bytes the server received.
    if (recorder_ != nullptr && recorder_->ok()) recorder_->Write(block);
}

void RdpeiClient::StopCapture() {
    if (device_ != nullptr && device_->ok()) device_->Close();
}

}  // namespace rtsc::channel
