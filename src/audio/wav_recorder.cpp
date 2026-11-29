// WAV recording sink: RIFF/WAVE header, PCM append, size patching.

#include "rtsc/audio/wav_recorder.h"

#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "rtsc/proto/byte_order.h"

namespace rtsc::audio {
namespace {

constexpr uint32_t kRiffSizeBase = 36;   // RIFF size = 4 + (8 + 16) + (8 + data)
constexpr uint16_t kFormatPcm = 1;

std::string TwoDigits(int value) {
    std::string s = std::to_string(value);
    if (s.size() < 2) s.insert(s.begin(), '0');
    return s;
}

}  // namespace

std::string WavRecorder::DefaultRecordingName(std::time_t now) {
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    return std::string("rtsc-recording-") + TwoDigits(tm.tm_year + 1900) +
           TwoDigits(tm.tm_mon + 1) + TwoDigits(tm.tm_mday) + "-" +
           TwoDigits(tm.tm_hour) + TwoDigits(tm.tm_min) + TwoDigits(tm.tm_sec) +
           ".wav";
}

std::vector<uint8_t> WavRecorder::BuildHeader(uint16_t channels,
                                              uint32_t samples_per_sec,
                                              uint16_t bits_per_sample) {
    rtsc::proto::ByteWriter w;
    // chunkID "RIFF"
    w.u8('R');
    w.u8('I');
    w.u8('F');
    w.u8('F');
    w.u32le(kRiffSizeBase);  // patched by PatchSizes
    // format "WAVE"
    w.u8('W');
    w.u8('A');
    w.u8('V');
    w.u8('E');
    // subchunk1 "fmt "
    w.u8('f');
    w.u8('m');
    w.u8('t');
    w.u8(' ');
    w.u32le(16);  // fmt chunk size for plain PCM
    w.u16le(kFormatPcm);
    w.u16le(channels);
    w.u32le(samples_per_sec);
    const uint16_t block_align =
        static_cast<uint16_t>(channels * bits_per_sample / 8);
    const uint32_t byte_rate = samples_per_sec * block_align;
    w.u32le(byte_rate);
    w.u16le(block_align);
    w.u16le(bits_per_sample);
    // subchunk2 "data"
    w.u8('d');
    w.u8('a');
    w.u8('t');
    w.u8('a');
    w.u32le(0);  // patched by PatchSizes
    return w.take();
}

void WavRecorder::PatchSizes(std::vector<uint8_t>& header,
                             uint32_t data_bytes) {
    if (header.size() < 44) return;
    auto put32 = [&header](size_t at, uint32_t v) {
        header[at + 0] = static_cast<uint8_t>(v & 0xFF);
        header[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        header[at + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        header[at + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    };
    put32(4, kRiffSizeBase + data_bytes);
    put32(40, data_bytes);
}

bool WavRecorder::SeekTo(uint32_t offset) const {
    return file_ != nullptr &&
           std::fseek(file_, static_cast<long>(offset), SEEK_SET) == 0;
}

bool WavRecorder::WriteAt(uint32_t offset, const void* data, size_t size) const {
    if (!SeekTo(offset)) return false;
    return std::fwrite(data, 1, size, file_) == size;
}

bool WavRecorder::Append(const void* data, size_t size) const {
    // From the end: after RewriteSizes rewound to patch the header, the next PCM
    // block must land after the last block, not on top of it.
    if (file_ == nullptr || size == 0) return file_ != nullptr;
    return std::fseek(file_, 0, SEEK_END) == 0 &&
           std::fwrite(data, 1, size, file_) == size;
}

bool WavRecorder::Open(const std::string& path, uint16_t channels,
                       uint32_t samples_per_sec, uint16_t bits_per_sample) {
    Close();
    if (path.empty() || channels == 0 || samples_per_sec == 0 ||
        bits_per_sample == 0 || bits_per_sample % 8 != 0) {
        return false;
    }
    std::FILE* f = nullptr;
#if defined(_WIN32)
    if (fopen_s(&f, path.c_str(), "wb") != 0) f = nullptr;
#else
    f = std::fopen(path.c_str(), "wb");
#endif
    if (f == nullptr) return false;
    const std::vector<uint8_t> header =
        BuildHeader(channels, samples_per_sec, bits_per_sample);
    if (std::fwrite(header.data(), 1, header.size(), f) != header.size()) {
        std::fclose(f);
        return false;
    }
    file_ = f;
    path_ = path;
    channels_ = channels;
    samples_per_sec_ = samples_per_sec;
    bits_per_sample_ = bits_per_sample;
    data_bytes_ = 0;
    return true;
}

bool WavRecorder::RewriteSizes() {
    if (file_ == nullptr) return false;
    const uint32_t n = static_cast<uint32_t>(data_bytes_);
    std::vector<uint8_t> header =
        BuildHeader(channels_, samples_per_sec_, bits_per_sample_);
    PatchSizes(header, n);
    return WriteAt(0, header.data(), header.size());
}

bool WavRecorder::Write(const std::vector<uint8_t>& pcm) {
    if (file_ == nullptr) return false;
    if (pcm.empty()) return true;  // nothing to append, nothing to fail
    const size_t block_align =
        static_cast<size_t>(channels_) * (bits_per_sample_ / 8);
    if (block_align == 0 || pcm.size() % block_align != 0) {
        return false;  // a partial frame would corrupt the stream
    }
    if (!Append(pcm.data(), pcm.size())) {
        return false;
    }
    data_bytes_ += pcm.size();
    return RewriteSizes();
}

void WavRecorder::Close() {
    if (file_ == nullptr) return;
    RewriteSizes();
    std::fflush(file_);
    std::fclose(file_);
    file_ = nullptr;
}

}  // namespace rtsc::audio
