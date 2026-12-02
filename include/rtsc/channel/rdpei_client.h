// Audio input redirection (RDPEAI) client channel handler ([MS-RDPEAI] 3.2/3.3).
//
// This is the client half of "use my microphone in the remote session": the
// server drives Version -> Formats -> Open, and once Open succeeds this handler
// captures PCM from an injected device and streams it as DataIncoming + Data.
//
// It rides on a drdynvc dynamic channel named "AUDIO_INPUT" ([MS-RDPEAI] 2.1),
// following the same shape as RdpUsbClient: Start() creates the channel, the
// drdynvc listener callbacks drive the state machine, and Reset() drops the
// per-session state after a transport replacement.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/proto/rdpei.h"

namespace rtsc::audio {
class WavRecorder;
}  // namespace rtsc::audio

namespace rtsc::channel {

// Platform-neutral capture device. Distinct from audio::AudioCaptureSource,
// which is the *server* side's system-mix loopback source; this one is the
// client's microphone/input endpoint and is opened with the format the server
// asked for in MSG_SNDIN_OPEN.
class IAudioCaptureDevice {
 public:
    virtual ~IAudioCaptureDevice() = default;

    // True when the device can capture exactly this format. The client's Sound
    // Formats answer must be a subset of what the server offered *and* of what
    // the device can actually produce; without this query the handler could
    // only promise every server format and let Open fail later.
    virtual bool Supports(const rtsc::proto::SndinAudioFormat& format) const = 0;
    // Opens the device for `format`. Returns false when the device cannot
    // produce that format; the handler then answers OpenReply with a failure.
    virtual bool Open(const rtsc::proto::SndinAudioFormat& format) = 0;
    virtual void Close() = 0;
    // Reads encoded PCM. Returns false when no full block is available; the
    // handler treats that as silence rather than as end-of-stream.
    virtual bool Read(std::vector<uint8_t>& pcm) = 0;
    virtual bool ok() const = 0;
};

// Description of one delivered audio block, so the sink can interpret the bytes.
struct RdpeiPcmInfo {
    uint16_t channels = 0;
    uint32_t samples_per_sec = 0;
    uint16_t bits_per_sample = 0;
};

// Receives the audio the client captured. A null sink is allowed: the data is
// still counted, which keeps the operator-visible diagnostics honest.
class IRdpeiDataSink {
 public:
    virtual ~IRdpeiDataSink() = default;
    virtual void OnAudio(const std::vector<uint8_t>& pcm,
                         const RdpeiPcmInfo& info) = 0;
};

class RdpeiClient : public IDrdynvcListener {
 public:
    static constexpr const char* kChannelName = "AUDIO_INPUT";
    // The highest protocol version this client speaks ([MS-RDPEAI] 2.2.2.1).
    static constexpr uint32_t kMaxVersion = 2;

    // Ownership: transport, device and sink are borrowed and must outlive this
    // object (the GUI owns them for the whole session).
    RdpeiClient(DrdynvcClient* transport, IAudioCaptureDevice* device,
                IRdpeiDataSink* sink);
    ~RdpeiClient() override;

    RdpeiClient(const RdpeiClient&) = delete;
    RdpeiClient& operator=(const RdpeiClient&) = delete;

    void set_capture_device(IAudioCaptureDevice* device) { device_ = device; }
    void set_data_sink(IRdpeiDataSink* sink) { sink_ = sink; }

    // Optional WAV recorder: it owns no state of its own, the handler drives it.
    // Installed by --record-microphone; without it nothing is written to disk.
    // Borrowed and must outlive this handler (the GUI owns it).
    void set_recorder(rtsc::audio::WavRecorder* recorder) {
        recorder_ = recorder;
    }

    // The path of the recording the handler opened for the current MSG_SNDIN_OPEN
    // (empty when none). The handler owns the format, so the operator is told
    // where the bytes landed instead of guessing a name from the start time.
    const std::string& recording_path() const { return recording_path_; }

    // The format MSG_SNDIN_OPEN negotiated, or {} before the server opened a
    // capture. A caller that keeps its own copy of the stream (a recording, a
    // level meter) needs the exact geometry to describe the bytes; reading it
    // from here keeps one source of truth instead of a second guess.
    const rtsc::proto::SndinAudioFormat& current_format() const {
        return current_open_.capture_format;
    }

    // Creates the AUDIO_INPUT dynamic channel. No-op until the drdynvc caps
    // exchange completed; a create sent earlier would be refused by the server.
    void Start();

    // Drops the per-session state after the transport was replaced
    // (auto-reconnect, [MS-RDPBCGR] 1.3.5). The configuration (transport,
    // device, sink) is kept. A later Start() re-runs the whole sequence.
    void Reset();

    // Pulls one block from the capture device and streams it. Called from the
    // session loop while streaming; emits nothing unless Open succeeded.
    void Poll();

    // ---- diagnostics -------------------------------------------------------
    enum class Phase {
        kIdle,
        kAwaitChannelCreated,
        kReady,
        kStreaming,
    };
    static const char* to_string(Phase p);
    Phase phase() const { return phase_; }
    uint16_t drdynvc_version() const { return dvc_version_; }
    uint32_t negotiated_version() const { return negotiated_version_; }

    unsigned version_count() const { return version_count_; }
    unsigned formats_received() const { return formats_received_; }
    unsigned formats_sent() const { return formats_sent_; }
    unsigned open_count() const { return open_count_; }
    unsigned open_reply_ok() const { return open_reply_ok_; }
    unsigned open_reply_failed() const { return open_reply_failed_; }
    unsigned data_incoming_count() const { return data_incoming_count_; }
    unsigned data_count() const { return data_count_; }
    unsigned format_change_count() const { return format_change_count_; }
    unsigned malformed_pdu_count() const { return malformed_pdu_count_; }
    unsigned dropped_blocks() const { return dropped_blocks_; }
    size_t bytes_captured() const { return bytes_captured_; }
    bool transport_send_failed() const { return transport_send_failed_; }
    unsigned transport_send_fail_count() const {
        return transport_send_fail_count_;
    }

    // ---- IDrdynvcListener --------------------------------------------------
    void OnCapsResponse(uint16_t version) override;
    void OnChannelCreated(uint32_t channel_id) override;
    void OnChannelData(uint32_t channel_id,
                       const std::vector<uint8_t>& data) override;
    void OnChannelClosed(uint32_t channel_id) override;

 private:
    void OnMessage(const std::vector<uint8_t>& message);
    bool SendSndin(rtsc::proto::SndinMsg msg,
                   const std::vector<uint8_t>& body);
    // Builds the client's Sound Formats answer: the local device's formats
    // filtered down to what the server offered (a subset, as required by
    // [MS-RDPEAI] 3.2.5.1.5). With no device the list is empty, so the server
    // never opens the capture.
    rtsc::proto::SndinFormatsPdu BuildClientFormats(
        const rtsc::proto::SndinFormatsPdu& server_formats) const;
    void StopCapture();

    DrdynvcClient* transport_;
    IAudioCaptureDevice* device_;
    IRdpeiDataSink* sink_;
    rtsc::audio::WavRecorder* recorder_ = nullptr;
    std::string recording_path_;

    Phase phase_ = Phase::kIdle;
    uint32_t channel_id_ = 0;
    bool started_ = false;
    uint16_t dvc_version_ = 0;
    uint32_t negotiated_version_ = 0;
    bool got_server_version_ = false;
    bool got_server_formats_ = false;

    // The formats this client advertised (the subset); MSG_SNDIN_OPEN's
    // initialFormat indexes into this list, so it must be bounds-checked.
    rtsc::proto::SndinFormatsPdu advertised_;
    rtsc::proto::SndinOpenPdu current_open_;

    unsigned version_count_ = 0;
    unsigned formats_received_ = 0;
    unsigned formats_sent_ = 0;
    unsigned open_count_ = 0;
    unsigned open_reply_ok_ = 0;
    unsigned open_reply_failed_ = 0;
    unsigned data_incoming_count_ = 0;
    unsigned data_count_ = 0;
    unsigned format_change_count_ = 0;
    unsigned malformed_pdu_count_ = 0;
    unsigned dropped_blocks_ = 0;
    size_t bytes_captured_ = 0;
    bool transport_send_failed_ = false;
    unsigned transport_send_fail_count_ = 0;
};

}  // namespace rtsc::channel
