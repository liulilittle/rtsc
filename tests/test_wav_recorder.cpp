// WAV recording sink tests.
//
// The recorder is what keeps evidence of the redirected microphone capture and
// what makes a capture verifiable without a peer, so the header layout, the size
// patching and the refusal of partial frames are asserted directly.

#include "rtsc/audio/wav_recorder.h"

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

namespace {

std::FILE* OpenReadBinary(const std::string& path) {
#if defined(_WIN32)
    std::FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0) return nullptr;
    return f;
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

std::vector<uint8_t> ReadWholeFile(const std::string& path) {
    std::FILE* f = OpenReadBinary(path);
    if (f == nullptr) return {};
    std::vector<uint8_t> out;
    uint8_t buf[512];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        out.insert(out.end(), buf, buf + n);
    }
    std::fclose(f);
    return out;
}

uint16_t Le16(const std::vector<uint8_t>& b, size_t at) {
    return static_cast<uint16_t>(static_cast<uint16_t>(b[at]) |
                                 (static_cast<uint16_t>(b[at + 1]) << 8));
}

uint32_t Le32(const std::vector<uint8_t>& b, size_t at) {
    return static_cast<uint32_t>(b[at]) |
           (static_cast<uint32_t>(b[at + 1]) << 8) |
           (static_cast<uint32_t>(b[at + 2]) << 16) |
           (static_cast<uint32_t>(b[at + 3]) << 24);
}

bool TagIs(const std::vector<uint8_t>& b, size_t at, const char* tag) {
    for (size_t i = 0; i < 4; ++i) {
        if (b[at + i] != static_cast<uint8_t>(tag[i])) return false;
    }
    return true;
}

}  // namespace

RTSC_TEST(wav_recorder_default_name_is_utc_and_stable) {
    // 2026-11-25T07:08:09Z
    std::tm tm{};
    tm.tm_year = 2026 - 1900;
    tm.tm_mon = 11 - 1;
    tm.tm_mday = 25;
    tm.tm_hour = 7;
    tm.tm_min = 8;
    tm.tm_sec = 9;
#if defined(_WIN32)
    const std::time_t t = _mkgmtime(&tm);
#else
    const std::time_t t = timegm(&tm);
#endif
    CHECK(rtsc::audio::WavRecorder::DefaultRecordingName(t) ==
          "rtsc-recording-20261125-070809.wav");
    // A different instant changes the name, so two recordings never collide.
    CHECK(rtsc::audio::WavRecorder::DefaultRecordingName(t + 1) !=
          rtsc::audio::WavRecorder::DefaultRecordingName(t));
}

RTSC_TEST(wav_recorder_header_is_canonical_44_bytes) {
    const std::vector<uint8_t> h =
        rtsc::audio::WavRecorder::BuildHeader(2, 44100, 16);
    CHECK_EQ(h.size(), static_cast<size_t>(44));
    CHECK(TagIs(h, 0, "RIFF"));
    CHECK(TagIs(h, 8, "WAVE"));
    CHECK(TagIs(h, 12, "fmt "));
    CHECK(TagIs(h, 36, "data"));
    CHECK_EQ(Le32(h, 16), static_cast<uint32_t>(16));   // fmt chunk size
    CHECK_EQ(Le16(h, 20), static_cast<uint16_t>(1));    // PCM
    CHECK_EQ(Le16(h, 22), static_cast<uint16_t>(2));    // channels
    CHECK_EQ(Le32(h, 24), static_cast<uint32_t>(44100));
    CHECK_EQ(Le32(h, 28), static_cast<uint32_t>(176400));  // byte rate
    CHECK_EQ(Le16(h, 32), static_cast<uint16_t>(4));       // block align
    CHECK_EQ(Le16(h, 34), static_cast<uint16_t>(16));      // bits

    // PatchSizes fills both length fields from the data size.
    std::vector<uint8_t> patched = h;
    rtsc::audio::WavRecorder::PatchSizes(patched, 8);
    CHECK_EQ(Le32(patched, 4), static_cast<uint32_t>(36 + 8));
    CHECK_EQ(Le32(patched, 40), static_cast<uint32_t>(8));
}

RTSC_TEST(wav_recorder_round_trips_pcm_and_patches_sizes) {
    const std::string path = "wav_recorder_roundtrip.tmp";
    std::remove(path.c_str());
    {
        rtsc::audio::WavRecorder rec;
        CHECK(rec.Open(path, 2, 44100, 16));
        CHECK(rec.ok());
        const std::vector<uint8_t> block_a(8, 0x11);
        const std::vector<uint8_t> block_b(8, 0x22);
        CHECK(rec.Write(block_a));
        CHECK(rec.Write(block_b));
        CHECK_EQ(rec.data_bytes(), static_cast<uint64_t>(16));
        rec.Close();
        CHECK(!rec.ok());
    }
    // Read the closed file back: the destructor must not reopen or truncate it.
    const std::vector<uint8_t> on_disk = ReadWholeFile(path);
    CHECK_EQ(on_disk.size(), static_cast<size_t>(44 + 16));
    CHECK(TagIs(on_disk, 0, "RIFF"));
    CHECK(TagIs(on_disk, 36, "data"));
    CHECK_EQ(Le32(on_disk, 4), static_cast<uint32_t>(36 + 16));
    CHECK_EQ(Le32(on_disk, 40), static_cast<uint32_t>(16));
    CHECK(on_disk[44] == 0x11 && on_disk[52] == 0x22);
    std::remove(path.c_str());
}

RTSC_TEST(wav_recorder_refuses_invalid_geometry_and_partial_frames) {
    const std::string path = "wav_recorder_guard.tmp";
    std::remove(path.c_str());

    rtsc::audio::WavRecorder bad;
    CHECK(!bad.Open("", 2, 44100, 16));
    CHECK(!bad.ok());
    CHECK(!bad.Open(path, 0, 44100, 16));
    CHECK(!bad.ok());
    // 12-bit samples cannot be stored in a whole number of bytes per sample.
    CHECK(!bad.Open(path, 2, 44100, 12));
    CHECK(!bad.ok());
    CHECK(OpenReadBinary(path) == nullptr);  // no file is created

    rtsc::audio::WavRecorder rec;
    CHECK(rec.Open(path, 2, 44100, 16));
    // 2 bytes is half a stereo frame: appending it would corrupt the stream.
    CHECK(!rec.Write(std::vector<uint8_t>{1, 2}));
    CHECK_EQ(rec.data_bytes(), static_cast<uint64_t>(0));
    // An empty block is a no-op, not a failure.
    CHECK(rec.Write({}));
    CHECK_EQ(rec.data_bytes(), static_cast<uint64_t>(0));
    // A whole frame goes through.
    CHECK(rec.Write(std::vector<uint8_t>{1, 2, 3, 4}));
    CHECK_EQ(rec.data_bytes(), static_cast<uint64_t>(4));
    rec.Close();
    std::remove(path.c_str());
}

int main() { return ::rtsc::test::run_all("rtsc_wav_recorder_tests"); }
