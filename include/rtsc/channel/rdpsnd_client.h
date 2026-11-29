// rdpsnd (audio output) static virtual channel handler ([MS-RDPEA]).
//
// The connection driver hands this class the raw MCS Send Data user_data of the
// rdpsnd channel, which is a CHANNEL_PDU_HEADER followed by one or more rdpsnd
// PDUs. The handler reassembles the chunked channel message, runs the audio
// output virtual channel protocol, and submits decoded PCM to an AudioPlayer.
//
// Initialization: the server first sends a Server Audio Formats and Version PDU
// (SNDC_FORMATS). The handler answers with a Client Audio Formats and Version
// PDU (advertising TSSNDCAPS_ALIVE and one 16-bit PCM format chosen from the
// server's list) and, for protocol versions >= 6, a Quality Mode PDU. The
// server then streams Wave2 (SNDC_WAVE2) PDUs, and the handler replies with a
// Wave Confirm PDU (SNDC_WAVECONFIRM) for each consumed sample.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "rtsc/audio/audio_sink.h"
#include "rtsc/proto/channel.h"
#include "rtsc/proto/rdpsnd.h"

namespace rtsc::channel {

// Audio backend sink (see rtsc/audio/audio_sink.h). Implemented by the
// platform audio layer (waveOut) or by a test double. The interface is
// deliberately identical to the channel handler's needs so the GUI can hand its
// sink straight to the handler.
using AudioSink = rtsc::audio::AudioSink;

class RdpsndClient {
 public:
    // Receives a complete channel message: CHANNEL_PDU_HEADER + rdpsnd PDU(s).
    // The caller wraps it in an MCS Send Data Request and writes it.
    using SendFn = std::function<void(const std::vector<uint8_t>&)>;
    using ReliableSendFn = std::function<bool(const std::vector<uint8_t>&)>;

    RdpsndClient(AudioSink* sink, SendFn send);
    ~RdpsndClient();
    void SetReliableSendFn(ReliableSendFn send) {
        reliable_send_ = std::move(send);
    }

    RdpsndClient(const RdpsndClient&) = delete;
    RdpsndClient& operator=(const RdpsndClient&) = delete;

    // Feeds one inbound virtual-channel chunk (the MCS Send Data user_data).
    // A message may be split across calls.
    void OnChannelData(const uint8_t* data, size_t size);

    // Drops the per-session protocol state after the transport was replaced
    // (auto-reconnect, [MS-RDPBCGR] 1.3.5). The configuration (audio sink,
    // send function) is kept; every negotiated format and the reassembly
    // buffer are not. The server re-runs the format exchange in the new
    // session, which repopulates them.
    void Reset();

    // ---- diagnostics -------------------------------------------------------
    unsigned server_formats_count() const { return server_formats_count_; }
    unsigned client_formats_count() const { return client_formats_count_; }
    unsigned quality_mode_count() const { return quality_mode_count_; }
    unsigned wave2_count() const { return wave2_count_; }
    unsigned wave_confirm_count() const { return wave_confirm_count_; }
    unsigned training_confirm_count() const { return training_confirm_count_; }
    unsigned close_count() const { return close_count_; }
    // Wave/Wave2 samples dropped because wFormatNo indexed outside the
    // client format list (malformed server input).
    unsigned format_reject_count() const { return format_reject_count_; }
    // Wave/Wave2 samples dropped because their payload length is not a whole
    // number of sample frames for the selected format (malformed server audio).
    unsigned wave_reject_count() const { return wave_reject_count_; }
    // Framing/parse errors on the client side: short blocks, bad channel
    // headers, reassembly failures, trailing fragments, malformed PDUs.
    unsigned malformed_pdu_count() const { return malformed_pdu_count_; }
    size_t bytes_played() const { return bytes_played_; }
    bool audio_received() const { return audio_received_; }
    uint16_t server_version() const { return server_version_; }
    rtsc::proto::SndAudioFormat selected_format() const {
        return selected_format_;
    }

 private:
    struct PendingWave {
        uint16_t time_stamp = 0;
        uint16_t format_no = 0;
        uint8_t block_no = 0;
        // WaveInfo BodySize: WaveInfo packet plus the Wave data, minus the
        // 4-byte RDPSND header. It is 8 bytes more than the whole sample.
        uint16_t body_size = 0;
        std::vector<uint8_t> data;
    };

    void OnMessage(const std::vector<uint8_t>& message);
    void OnPdu(const rtsc::proto::SndProlog& prolog,
               const std::vector<uint8_t>& body);
    // Consumes one SNDC_WAVE packet at `offset` and advances it. Returns false
    // when the packet is malformed or truncated.
    bool HandleWavePdu(const std::vector<uint8_t>& message, size_t& offset);
    // Consumes the headerless Wave PDU that continues a WaveInfo
    // ([MS-RDPEA] 2.2.3.4). Returns false when it is truncated.
    bool HandleWaveContinuation(const std::vector<uint8_t>& message,
                              size_t& offset);
    void OnServerFormats(const std::vector<uint8_t>& body);
    void OnWave2(const std::vector<uint8_t>& body);
    void OnTraining(const std::vector<uint8_t>& body);
    void OnSetVolume(const std::vector<uint8_t>& body);
    bool CheckWaveFormat(uint16_t format_no);
    void OnClose();

    static const rtsc::proto::SndAudioFormat* SelectFormat(
        const std::vector<rtsc::proto::SndAudioFormat>& formats);

    void SendRdpsnd(rtsc::proto::SndMsgType type,
                    const std::vector<uint8_t>& body);
    void SendClientFormats(const rtsc::proto::SndAudioFormat& format);
    void SendWaveConfirm(uint16_t time_stamp, uint8_t block_no);
    void PlaySample(const std::vector<uint8_t>& data, uint16_t format_no,
                    uint16_t time_stamp, uint8_t block_no);

    AudioSink* sink_;
    SendFn send_;
    ReliableSendFn reliable_send_;

    rtsc::proto::ChannelReassembler reassembler_;
    std::optional<PendingWave> pending_wave_;
    // A rejected WaveInfo still has a Wave continuation PDU on the wire; that
    // payload must be swallowed, not parsed as a fresh WaveInfo. The stored
    // BodySize gives the continuation's exact length ([MS-RDPEA] 2.2.3.4).
    std::optional<uint16_t> skip_wave_body_size_;
    // Set by SNDC_CLOSE: the client MUST NOT render audio received afterwards;
    // only Training (answered) and Server Audio Formats (protocol restart) are
    // allowed ([MS-RDPEA] 3.2.5.2.1.7).
    bool close_received_ = false;

    std::vector<rtsc::proto::SndAudioFormat> server_formats_;
    std::vector<rtsc::proto::SndAudioFormat> client_formats_;
    rtsc::proto::SndAudioFormat selected_format_;
    uint16_t server_version_ = 0;

    unsigned server_formats_count_ = 0;
    unsigned client_formats_count_ = 0;
    unsigned quality_mode_count_ = 0;
    unsigned wave2_count_ = 0;
    unsigned wave_confirm_count_ = 0;
    unsigned training_confirm_count_ = 0;
    unsigned close_count_ = 0;
    unsigned format_reject_count_ = 0;
    unsigned wave_reject_count_ = 0;
    unsigned malformed_pdu_count_ = 0;
    size_t bytes_played_ = 0;
    bool audio_received_ = false;
};

}  // namespace rtsc::channel
