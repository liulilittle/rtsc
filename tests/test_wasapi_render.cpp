// WASAPI render-endpoint tests (audio playback) for the rdpsnd client.
//
// The real WASAPI render endpoint is exercised on Windows exactly like the
// capture tests exercise the capture endpoint: OpenDefault() must fail closed
// (return nullptr) when no shared-mode render stream with a usable format can
// be opened -- the factory never hands back a silently-dead device.
//
// The format builder is pure logic and therefore unit-tested on every platform.

#include "rtsc/audio/wasapi_render.h"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

#if defined(_WIN32)

RTSC_TEST(wasapi_render_reports_a_format_or_nothing) {
    auto device = rtsc::audio::OpenWasapiRenderDevice();
    if (device == nullptr) {
        std::printf("  SKIP no WASAPI render endpoint on this host\n");
        return;
    }
    const rtsc::audio::PcmFormat f = device->format();
    CHECK(f.channels >= 1);
    CHECK(f.channels <= 8);
    CHECK(f.samples_per_sec > 0);
    CHECK_EQ(f.bits_per_sample, static_cast<uint16_t>(16));
}

RTSC_TEST(wasapi_render_submit_close_is_bounded) {
    auto device = rtsc::audio::OpenWasapiRenderDevice();
    if (device == nullptr) {
        std::printf("  SKIP no WASAPI render endpoint on this host\n");
        return;
    }
    CHECK(device->Open());
    CHECK(device->ok());
    // A short block of silence; play must accept it and stay healthy.
    std::vector<uint8_t> pcm(device->format().channels * 2 * 480,
                             0x00);
    device->Submit(pcm);
    CHECK(device->ok());
    // The worker must drain the queue into the render client's buffer, not just
    // park it: give it a beat and assert real bytes were written.
    for (int i = 0; i < 20 && device->played_bytes() == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(device->played_bytes() > 0);
    device->Close();
    CHECK(!device->ok());
}

#endif  // _WIN32

RTSC_TEST(wasapi_render_format_builds_waveformatex_pcm) {
    rtsc::audio::PcmFormat f;
    f.channels = 2;
    f.samples_per_sec = 44100;
    f.bits_per_sample = 16;
    const std::vector<uint8_t> bytes =
        rtsc::audio::BuildWasapiRenderFormat(f);
    CHECK_EQ(bytes.size(), static_cast<size_t>(18));
    // wFormatTag = WAVE_FORMAT_PCM (0x0001)
    CHECK_EQ(bytes[0], static_cast<uint8_t>(0x01));
    CHECK_EQ(bytes[1], static_cast<uint8_t>(0x00));
    // nChannels = 2
    CHECK_EQ(bytes[2], static_cast<uint8_t>(0x02));
    CHECK_EQ(bytes[3], static_cast<uint8_t>(0x00));
    // nSamplesPerSec = 44100 (0x0000AC44)
    CHECK_EQ(bytes[8], static_cast<uint8_t>(0x44));
    CHECK_EQ(bytes[9], static_cast<uint8_t>(0xAC));
    CHECK_EQ(bytes[10], static_cast<uint8_t>(0x00));
    CHECK_EQ(bytes[11], static_cast<uint8_t>(0x00));
    // wBitsPerSample = 16
    CHECK_EQ(bytes[14], static_cast<uint8_t>(0x10));
    CHECK_EQ(bytes[15], static_cast<uint8_t>(0x00));
    // cbSize = 0 (plain PCM, not extensible)
    CHECK_EQ(bytes[16], static_cast<uint8_t>(0x00));
    CHECK_EQ(bytes[17], static_cast<uint8_t>(0x00));
}

RTSC_TEST(wasapi_render_format_derives_block_and_avg_bytes) {
    rtsc::audio::PcmFormat f;
    f.channels = 1;
    f.samples_per_sec = 16000;
    f.bits_per_sample = 16;
    const std::vector<uint8_t> bytes =
        rtsc::audio::BuildWasapiRenderFormat(f);
    // nBlockAlign = channels * bits/8 = 2
    CHECK_EQ(bytes[12], static_cast<uint8_t>(0x02));
    CHECK_EQ(bytes[13], static_cast<uint8_t>(0x00));
    // nAvgBytesPerSec = rate * blockAlign = 32000 (0x00007D00)
    CHECK_EQ(bytes[4], static_cast<uint8_t>(0x00));
    CHECK_EQ(bytes[5], static_cast<uint8_t>(0x7D));
    CHECK_EQ(bytes[6], static_cast<uint8_t>(0x00));
    CHECK_EQ(bytes[7], static_cast<uint8_t>(0x00));
}

RTSC_TEST(wasapi_render_format_rejects_unsupported_bits) {
    rtsc::audio::PcmFormat f;
    f.channels = 2;
    f.samples_per_sec = 44100;
    f.bits_per_sample = 24;
    // The rdpsnd handler only ever produces 16-bit PCM; the builder must refuse
    // anything else rather than emit a WAVEFORMATEX that mislabels the stream.
    const std::vector<uint8_t> bytes =
        rtsc::audio::BuildWasapiRenderFormat(f);
    CHECK(bytes.empty());
}

#if !defined(_WIN32)

RTSC_TEST(wasapi_render_is_absent_off_windows) {
    // The Linux build gate asserts windows.h never appears in the sources; the
    // factory stub keeps the seam available without a backend.
    CHECK(rtsc::audio::OpenWasapiRenderDevice() == nullptr);
}

RTSC_TEST(wasapi_render_format_builds_waveformatex_pcm_off_windows) {
    // The format builder is platform neutral; it must behave identically on the
    // Linux gate so both platforms agree on the WAVEFORMATEX bytes a render
    // endpoint would see.
    rtsc::audio::PcmFormat f;
    f.channels = 2;
    f.samples_per_sec = 44100;
    f.bits_per_sample = 16;
    const std::vector<uint8_t> bytes =
        rtsc::audio::BuildWasapiRenderFormat(f);
    CHECK_EQ(bytes.size(), static_cast<size_t>(18));
    CHECK_EQ(bytes[0], static_cast<uint8_t>(0x01));
    CHECK_EQ(bytes[2], static_cast<uint8_t>(0x02));
    CHECK_EQ(bytes[8], static_cast<uint8_t>(0x44));
    CHECK_EQ(bytes[9], static_cast<uint8_t>(0xAC));
    CHECK_EQ(bytes[14], static_cast<uint8_t>(0x10));
}

#endif

// A guard that cannot read its source must not read as a silent pass: the
// reason is checked non-empty and printed with the SKIP marker.
[[maybe_unused]] void SkipTest(const char* test_name, const std::string& why) {
    CHECK(!why.empty());
    std::printf("  SKIP %s: %s\n", test_name, why.c_str());
}

// Structural guard: the render device's Submit must hand buffers to SinkQueue
// (the same bounded, format-aware queue the waveOut backend uses) instead of a
// hand-rolled capacity check. A hand-rolled queue in wasapi_render.cpp was
// found to mis-account queued bytes when a Submit overflowed the cap (it
// charged the overflow only after pushing, dropping the wrong block).
RTSC_TEST(wasapi_render_pcm_to_float_converts_samples) {
    // 0x4000 (16384) / 32768 = exactly 0.5f (0x3F000000).
    const std::vector<uint8_t> pcm = {
        0x00, 0x40,  // 16384
        0x00, 0x80,  // -32768 -> exactly -1.0f (0xBF800000)
    };
    std::vector<uint8_t> out;
    rtsc::audio::ConvertPcmToEngineFormat(pcm, true, out);
    CHECK_EQ(out.size(), static_cast<size_t>(8));
    // +0.5f
    CHECK(out[0] == 0x00 && out[1] == 0x00 && out[2] == 0x00 &&
          out[3] == 0x3F);
    // -1.0f
    CHECK(out[4] == 0x00 && out[5] == 0x00 && out[6] == 0x80 &&
          out[7] == 0xBF);
}

RTSC_TEST(wasapi_render_pcm_to_pcm_copies_bytes) {
    const std::vector<uint8_t> pcm = {0x11, 0x22, 0x33, 0x44};
    std::vector<uint8_t> out;
    rtsc::audio::ConvertPcmToEngineFormat(pcm, false, out);
    CHECK(out == pcm);
}

RTSC_TEST(wasapi_render_submit_delegates_to_sink_queue) {
    const std::string src = [] {
        std::ifstream in("src/audio/wasapi_render.cpp",
                         std::ios::binary);
        if (!in) return std::string();
        std::stringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }();
    if (src.empty()) {
        SkipTest("wasapi_render_submit_delegates_to_sink_queue",
                 "cannot open src/audio/wasapi_render.cpp");
        return;
    }
    CHECK(src.find("queue_.Submit(pcm, format_);") != std::string::npos);
}

RTSC_TEST(wasapi_render_playback_thread_waits_instead_of_spinning) {
    // The playback thread runs for the whole session, so an idle loop that
    // re-locks the queue and continues on an empty queue burns a full core:
    // measured 99% of a core at idle with the queue permanently empty,
    // against 0.4% before the session existed. The thread must block on the
    // queue condition variable and be woken by Submit/Stop.
    const std::string src = [] {
        std::ifstream in("src/audio/wasapi_render.cpp", std::ios::binary);
        if (!in) return std::string();
        std::stringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }();
    if (src.empty()) {
        SkipTest("wasapi_render_playback_thread_waits_instead_of_spinning",
                 "cannot open src/audio/wasapi_render.cpp");
        return;
    }
    // A condition-variable wait with a predicate is the only construct that
    // parks the thread; a bare `continue` on an empty queue spins.
    CHECK(src.find("cv_.wait(") != std::string::npos);
    // And the inverse: no early continue inside the queue-empty branch.
    const size_t empty_branch = src.find("queue_.empty()");
    CHECK(empty_branch != std::string::npos);
    const size_t branch_end =
        src.find("continue;", empty_branch);
    const size_t wait_pos = src.find("cv_.wait(");
    CHECK(branch_end == std::string::npos || wait_pos < empty_branch ||
          branch_end > wait_pos);
}

int main() { return rtsc::test::run_all("rtsc_wasapi_render_tests"); }