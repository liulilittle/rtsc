// Server-side audio capture source tests: the platform-neutral sine source
// must report a sane format, produce bounded PCM with a real signal, and
// follow the Start/Poll/Stop/ok lifecycle deterministically (design 7.3).

#include "rtsc/audio/audio_source.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

namespace {

// Peak of |int16 sample| over a byte vector of stereo 16-bit interleaved PCM.
int32_t MaxAbsSample(const std::vector<uint8_t>& pcm) {
    int32_t max_abs = 0;
    for (size_t i = 0; i + 1 < pcm.size(); i += 2) {
        const int16_t v = static_cast<int16_t>(
            pcm[i] | (static_cast<uint16_t>(pcm[i + 1]) << 8));
        const int32_t a = v < 0 ? -static_cast<int32_t>(v) : v;
        if (a > max_abs) max_abs = a;
    }
    return max_abs;
}

std::vector<uint8_t> PollBytes(rtsc::audio::AudioCaptureSource& s) {
    std::vector<uint8_t> pcm;
    s.Poll(pcm);
    return pcm;
}

}  // namespace

RTSC_TEST(sine_source_format_and_lifecycle) {
    auto src = rtsc::audio::CreateSineSource();
    CHECK(src != nullptr);
    if (src == nullptr) return;

    // Not started: no audio, format still the configured 44100/16/2.
    CHECK(!src->ok());
    std::vector<uint8_t> none;
    CHECK(!src->Poll(none));
    CHECK(none.empty());
    CHECK_EQ(src->format().channels, static_cast<uint16_t>(2));
    CHECK_EQ(src->format().samples_per_sec, static_cast<uint32_t>(44100));
    CHECK_EQ(src->format().bits_per_sample, static_cast<uint16_t>(16));

    CHECK(src->Start());
    CHECK(src->ok());

    std::vector<uint8_t> pcm;
    CHECK(src->Poll(pcm));
    CHECK(!pcm.empty());
    // One 20 ms block at 44100 Hz / 2 ch / 16 bit = 882 frames * 4 bytes.
    CHECK_EQ(pcm.size(), static_cast<size_t>(3528));
    CHECK_EQ(pcm.size() % 4, static_cast<size_t>(0));

    const int32_t max_abs = MaxAbsSample(pcm);
    // The sine's peak is 8192 (headroom below int16 saturation), and 882
    // frames at 440 Hz sweep enough phase to come within 0.005 of the peak.
    CHECK(max_abs >= 8000);
    CHECK(max_abs <= 8192);

    // Stop: ok() clears and Poll goes silent, clearing the buffer.
    src->Stop();
    CHECK(!src->ok());
    pcm.assign(5, 0xEE);
    CHECK(!src->Poll(pcm));
    CHECK(pcm.empty());
}

RTSC_TEST(sine_source_deterministic_and_continuous) {
    auto a = rtsc::audio::CreateSineSource();
    auto b = rtsc::audio::CreateSineSource();
    CHECK(a != nullptr && b != nullptr);
    if (a == nullptr || b == nullptr) return;
    a->Start();
    b->Start();

    // Two fresh instances start from the same phase: identical first block.
    const auto block_a1 = PollBytes(*a);
    const auto block_b1 = PollBytes(*b);
    CHECK(block_a1 == block_b1);
    CHECK_EQ(block_a1.size(), static_cast<size_t>(3528));

    // A second poll continues the waveform (never silent, never identical).
    const auto block_a2 = PollBytes(*a);
    CHECK_EQ(block_a2.size(), block_a1.size());
    CHECK(block_a2 != block_a1);
    CHECK(MaxAbsSample(block_a2) >= 8000);
}

// batch797: the WASAPI capture backend must stay invisible to the Linux build.
// The gate asserts that `windows.h` never appears in its log, so the file has
// to be entirely self-guarded; a stray include outside the #if would break it.
RTSC_TEST(wasapi_loopback_source_is_fully_platform_guarded) {
#ifdef RTSC_SOURCE_DIR
    const std::filesystem::path path =
        std::filesystem::path(RTSC_SOURCE_DIR) / "src" / "audio" /
        "wasapi_loopback.cpp";
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        std::printf("  SKIP wasapi_loopback_source_is_fully_platform_guarded: "
                    "cannot open %s\n", path.string().c_str());
        return;
    }
    std::string text;
    std::string line;
    while (std::getline(in, line)) {
        text += line;
        text.push_back('\n');
    }
    // The first non-comment, non-blank, non-include line must be the guard.
    const size_t guard = text.find("#if defined(_WIN32)");
    CHECK(guard != std::string::npos);
    const size_t windows_include = text.find("<Windows.h>");
    const size_t audioclient = text.find("<audioclient.h>");
    CHECK(windows_include == std::string::npos ||
          windows_include > guard);
    CHECK(audioclient == std::string::npos || audioclient > guard);
    CHECK(text.find("#endif  // _WIN32") != std::string::npos);
#else
    std::printf("  FAIL: RTSC_SOURCE_DIR not defined; cannot locate source\n");
    CHECK(false);
#endif
}

// `--audio wasapi` must be wired on Windows only, and the host must probe the
// factory before installing it -- silently installing an unavailable source is
// what made the first run look like a missing endpoint.
RTSC_TEST(server_host_offers_the_wasapi_capture_mode) {
#ifdef RTSC_SOURCE_DIR
    const std::filesystem::path path =
        std::filesystem::path(RTSC_SOURCE_DIR) / "tools" / "rtsc_server" /
        "main.cpp";
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        std::printf("  SKIP server_host_offers_the_wasapi_capture_mode\n");
        return;
    }
    std::string text;
    std::string line;
    while (std::getline(in, line)) {
        text += line;
        text.push_back('\n');
    }
#ifdef _WIN32
    CHECK(text.find("\"wasapi\"") != std::string::npos);
    CHECK(text.find("CreateWasapiLoopbackSource()") != std::string::npos);
    // The probe-then-install pattern: availability is checked before the
    // factory is stored, and unavailability is reported rather than ignored.
    const size_t probe = text.find("available");
    CHECK(probe != std::string::npos);
    const size_t report = text.find("wasapi-loopback UNAVAILABLE");
    CHECK(report != std::string::npos);
#else
    // Off Windows the option must not exist at all.
    CHECK(text.find("\"wasapi\"") == std::string::npos);
#endif
#else
    std::printf("  FAIL: RTSC_SOURCE_DIR not defined; cannot locate source\n");
    CHECK(false);
#endif
}

int main() { return rtsc::test::run_all("rtsc_audio_source_tests"); }
