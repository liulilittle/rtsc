// WAV recording sink for the RDPEAI audio input.
//
// The client streams captured microphone PCM to the remote session. This sink
// writes a copy of every delivered block to a RIFF/WAVE file so the capture can
// be verified without a peer, and so an operator keeps evidence of what was
// redirected (privacy: opt-in, off by default).
//
// Format policy: interleaved signed little-endian PCM, which is exactly what the
// capture path produces (rtsc::audio::PcmFormat). The geometry is fixed by
// Open(); a block whose length is not a whole number of frames is refused rather
// than appended, because partial frames would corrupt the stream. Changing the
// negotiated format means starting a new recording (Close then Open), never
// appending under the old header.

#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

namespace rtsc::audio {

class WavRecorder {
 public:
    WavRecorder() = default;
    ~WavRecorder() { Close(); }

    WavRecorder(const WavRecorder&) = delete;
    WavRecorder& operator=(const WavRecorder&) = delete;

    // "rtsc-recording-YYYYMMDD-HHMMSS.wav" for `now` interpreted as UTC. UTC is
    // deliberate: the name is a stable identifier, not a local-time greeting,
    // and a fixed input makes the format testable across time zones.
    static std::string DefaultRecordingName(std::time_t now);

    // Creates the file and writes the placeholder RIFF/fmt/data headers. The
    // sizes are patched on every write (and on Close), so an interrupted
    // session still leaves a playable file.
    bool Open(const std::string& path, uint16_t channels,
              uint32_t samples_per_sec, uint16_t bits_per_sample);

    // Appends one PCM block. A block that is not a whole number of frames is
    // refused, and an empty block is a no-op; the file stays valid either way.
    bool Write(const std::vector<uint8_t>& pcm);

    void Close();

    bool ok() const { return file_ != nullptr; }
    const std::string& path() const { return path_; }
    uint64_t data_bytes() const { return data_bytes_; }

    // Header/patch helpers exposed for the suite: the 44-byte canonical layout
    // and the little-endian patch are otherwise only observable by reading a
    // real file back.
    static std::vector<uint8_t> BuildHeader(uint16_t channels,
                                            uint32_t samples_per_sec,
                                            uint16_t bits_per_sample);
    static void PatchSizes(std::vector<uint8_t>& header, uint32_t data_bytes);

 private:
    bool SeekTo(uint32_t offset) const;
    bool WriteAt(uint32_t offset, const void* data, size_t size) const;
    bool Append(const void* data, size_t size) const;
    bool RewriteSizes();

    std::FILE* file_ = nullptr;
    std::string path_;
    uint16_t channels_ = 0;
    uint32_t samples_per_sec_ = 0;
    uint16_t bits_per_sample_ = 0;
    uint64_t data_bytes_ = 0;
};

}  // namespace rtsc::audio
