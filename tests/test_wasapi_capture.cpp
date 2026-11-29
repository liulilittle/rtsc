// WASAPI capture-endpoint tests (microphone / line-in) for the RDPEAI client.
//
// [MS-Learn] IAudioCaptureClient requires a GetBuffer and its ReleaseBuffer to
// be issued by one thread, and the interface's Release must come from the same
// thread as the IAudioClient::GetService that produced it. The device built here
// therefore owns one capture thread: Open() starts it, Read() drains packets on
// it, Close() stops it, and the destructor releases the COM pointers there too.
//
// On Windows the tests exercise the real endpoint. Every assertion is written so
// "no capture endpoint on this machine" fails closed (nullptr device) instead of
// crashing or pretending silence is data.

#include "rtsc/audio/wasapi_capture.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

#if defined(_WIN32)

RTSC_TEST(wasapi_capture_reports_a_pcm_format_or_nothing) {
    auto device = rtsc::audio::OpenWasapiCaptureDevice();
    if (device == nullptr) {
        // No capture endpoint: the factory must fail closed rather than hand
        // back a device that silently produces nothing.
        std::printf("  SKIP no WASAPI capture endpoint on this host\n");
        return;
    }
    const rtsc::proto::SndinAudioFormat f = device->format();
    CHECK_EQ(f.format_tag, rtsc::proto::SndinAudioFormat::kFormatPcm);
    CHECK(f.channels >= 1);
    CHECK(f.channels <= 2);
    CHECK(f.samples_per_sec > 0);
    CHECK_EQ(f.bits_per_sample, static_cast<uint16_t>(16));
    CHECK_EQ(f.block_align,
             static_cast<uint16_t>(f.channels * f.bits_per_sample / 8));
    // avgBytesPerSec is the byte rate the server uses to size its buffers.
    CHECK_EQ(f.avg_bytes_per_sec,
             f.samples_per_sec * static_cast<uint32_t>(f.block_align));
}

RTSC_TEST(wasapi_capture_open_read_close_is_bounded) {
    auto device = rtsc::audio::OpenWasapiCaptureDevice();
    if (device == nullptr) {
        std::printf("  SKIP no WASAPI capture endpoint on this host\n");
        return;
    }
    CHECK(device->Open());
    CHECK(device->ok());
    std::vector<uint8_t> pcm;
    bool produced = false;
    for (int i = 0; i < 40 && !produced; ++i) {
        produced = device->Read(pcm, 1u << 20);
    }
    if (produced) {
        CHECK(!pcm.empty());
        CHECK_EQ(pcm.size() % device->format().block_align,
                 static_cast<size_t>(0));
    }
    device->Close();
    CHECK(!device->ok());
    // A closed device reports no data instead of replaying the last block.
    std::vector<uint8_t> none;
    CHECK(!device->Read(none, 1u << 20));
    CHECK(none.empty());
}

#else

RTSC_TEST(wasapi_capture_is_absent_off_windows) {
    // The Linux build gate asserts windows.h never appears in the sources; the
    // factory stub keeps the seam available without a backend.
    CHECK(rtsc::audio::OpenWasapiCaptureDevice() == nullptr);
}

#endif

int main() { return rtsc::test::run_all("rtsc_wasapi_capture_tests"); }
