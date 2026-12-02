// WASAPI render-endpoint device (audio playback) for the rdpsnd client.
//
// See wasapi_render.h for the thread model and failure policy. The file is
// wholly inside `#if defined(_WIN32)` because the Linux build gate asserts that
// windows.h never appears in a source; the header stays platform neutral.
//
// The render path mirrors the capture path (wasapi_capture.cpp): CoInitialize
// on the creating thread, IMMDeviceEnumerator -> default eRender endpoint ->
// IAudioClient -> IAudioRenderClient. Playback buffers are handed one Submit
// at a time; a small bound keeps a slow render client from growing unbounded.

#include "rtsc/audio/wasapi_render.h"
#include "rtsc/audio/sink_queue.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace rtsc::audio {

std::vector<uint8_t> BuildWasapiRenderFormat(const PcmFormat& format) {
    if (format.bits_per_sample != 16 || format.channels == 0 ||
        format.channels > 8 || format.samples_per_sec == 0) {
        return {};
    }
    const uint16_t block_align =
        static_cast<uint16_t>(format.channels * (format.bits_per_sample / 8));
    const uint32_t avg_bytes =
        format.samples_per_sec * static_cast<uint32_t>(block_align);

    std::vector<uint8_t> b(18, 0);
    // WAVEFORMATEX (18 bytes, WAVE_FORMAT_PCM, cbSize = 0)
    const auto put16 = [&b](size_t off, uint16_t v) {
        b[off] = static_cast<uint8_t>(v & 0xFF);
        b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    };
    const auto put32 = [&b](size_t off, uint32_t v) {
        b[off] = static_cast<uint8_t>(v & 0xFF);
        b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        b[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        b[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    };
    put16(0, 0x0001);              // wFormatTag = WAVE_FORMAT_PCM
    put16(2, format.channels);     // nChannels
    put32(4, avg_bytes);           // nAvgBytesPerSec
    put32(8, format.samples_per_sec);  // nSamplesPerSec
    put16(12, block_align);
    put16(14, format.bits_per_sample);
    // cbSize = 0 (already zeroed).
    return b;
}

void ConvertPcmToEngineFormat(const std::vector<uint8_t>& pcm_int16,
                              bool endpoint_float,
                              std::vector<uint8_t>& out) {
    out.clear();
    if (!endpoint_float) {
        out.assign(pcm_int16.begin(), pcm_int16.end());
        return;
    }
    const size_t samples = pcm_int16.size() / 2;
    out.resize(samples * sizeof(float));
    if (samples == 0) return;
    for (size_t i = 0; i < samples; ++i) {
        const uint16_t u = static_cast<uint16_t>(pcm_int16[2 * i]) |
                           (static_cast<uint16_t>(pcm_int16[2 * i + 1]) << 8);
        const int16_t sample = static_cast<int16_t>(u);
        // Scale like the capture path: /32768 clamps to [-1, 1].
        float f = static_cast<float>(sample) / 32768.0f;
        if (f > 1.0f) f = 1.0f;
        if (f < -1.0f) f = -1.0f;
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        const size_t o = i * 4;
        out[o] = static_cast<uint8_t>(bits & 0xFF);
        out[o + 1] = static_cast<uint8_t>((bits >> 8) & 0xFF);
        out[o + 2] = static_cast<uint8_t>((bits >> 16) & 0xFF);
        out[o + 3] = static_cast<uint8_t>((bits >> 24) & 0xFF);
    }
}

}  // namespace rtsc::audio

#if defined(_WIN32)

#define NOMINMAX
#include <Windows.h>
#undef NOMINMAX
#include <audioclient.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <condition_variable>
#include <mutex>
#include <vector>

#include <objbase.h>

namespace rtsc::audio {

namespace {

class Device final : public WasapiRenderDevice {
 public:
    static Device* OpenDefault() {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return nullptr;
        auto* d = new Device();
        if (!d->ProbeFormat()) {
            delete d;
            return nullptr;
        }
        return d;
    }

    ~Device() override {
        Close();
        if (render_client_) {
            render_client_->Release();
            render_client_ = nullptr;
        }
        if (audio_client_) {
            audio_client_->Release();
            audio_client_ = nullptr;
        }
        if (device_) {
            device_->Release();
            device_ = nullptr;
        }
        if (enumerator_) {
            enumerator_->Release();
            enumerator_ = nullptr;
        }
        ::CoUninitialize();
    }

    bool Open() override { return OpenFormat(format_); }

    void Submit(const std::vector<uint8_t>& pcm) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ok() || pcm.empty()) return;
        // Delegate to the shared bounded queue (same policy as the waveOut
        // backend): a format change invalidates buffered PCM and the cap keeps
        // a slow render client from growing the queue without limit, dropping
        // the oldest blocks first.
        queue_.Submit(pcm, format_);
        cv_.notify_one();
    }

    void Close() override {
        if (!opened_.exchange(false)) return;
        StopThread();
        if (audio_client_ != nullptr) audio_client_->Stop();
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.Clear();
        played_ = 0;
    }

    bool ok() const override {
        return opened_.load() && audio_client_ != nullptr &&
               render_client_ != nullptr;
    }

    uint64_t played_bytes() const override { return played_.load(); }

 private:
    Device() = default;

    bool ProbeFormat() {
        HRESULT hr = ::CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(&enumerator_));
        if (FAILED(hr) || enumerator_ == nullptr) return false;
        hr = enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device_);
        if (FAILED(hr) || device_ == nullptr) return false;
        hr = device_->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(&audio_client_));
        if (FAILED(hr) || audio_client_ == nullptr) return false;

        WAVEFORMATEX* mix = nullptr;
        hr = audio_client_->GetMixFormat(&mix);
        if (FAILED(hr) || mix == nullptr) return false;
        format_.channels = mix->nChannels;
        format_.samples_per_sec = mix->nSamplesPerSec;
        format_.bits_per_sample = 16;
        if (format_.channels == 0 || format_.channels > 8 ||
            format_.samples_per_sec == 0) {
            ::CoTaskMemFree(mix);
            return false;
        }
        // Decide whether the engine delivers 16-bit PCM or IEEE float32 so
        // ConvertPcmToEngineFormat knows whether to scale. Same SubFormat
        // parsing as the loopback source: WAVE_FORMAT_EXTENSIBLE wraps the
        // ordinary tag in the leading bytes of a GUID.
        WORD effective_tag = mix->wFormatTag;
        if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22) {
            const WORD sub = *reinterpret_cast<const WORD*>(
                reinterpret_cast<const BYTE*>(mix) + 24);
            effective_tag = sub;
        }
        is_float_ = (effective_tag == WAVE_FORMAT_IEEE_FLOAT);
        // Keep the whole blob including cbSize extension bytes: Initialize needs
        // the extensible SubFormat GUID, and copying only the fixed WAVEFORMATEX
        // truncates it into AUDCLNT_E_UNSUPPORTED_FORMAT (same as the capture
        // path).
        mix_bytes_.assign(reinterpret_cast<const uint8_t*>(mix),
                          reinterpret_cast<const uint8_t*>(mix) +
                              sizeof(WAVEFORMATEX) + mix->cbSize);
        ::CoTaskMemFree(mix);
        return true;
    }

    bool OpenFormat(const PcmFormat& format) {
        (void)format;
        if (audio_client_ == nullptr) return false;
        if (mix_bytes_.empty()) return false;
        constexpr REFERENCE_TIME kBufferDuration = 10000000;  // 1 s
        HRESULT hr = audio_client_->Initialize(
            AUDCLNT_SHAREMODE_SHARED, 0, kBufferDuration, 0,
            reinterpret_cast<const WAVEFORMATEX*>(mix_bytes_.data()), nullptr);
        if (FAILED(hr)) return false;
        hr = audio_client_->GetService(
            __uuidof(IAudioRenderClient),
            reinterpret_cast<void**>(&render_client_));
        if (FAILED(hr) || render_client_ == nullptr) return false;
        hr = audio_client_->Start();
        if (FAILED(hr)) return false;
        opened_.store(true);
        started_.store(true);
        thread_ = std::thread([this] { PlaybackThread(); });
        return true;
    }

    // Runs on the playback thread: pulls submitted PCM off the queue, converts
    // to the endpoint engine format, and writes it into the shared-mode render
    // buffer. GetBuffer / ReleaseBuffer pairs stay on this one thread, which is
    // what [MS-Learn] IAudioRenderClient requires.
    void PlaybackThread() {
        while (started_.load()) {
            std::vector<std::vector<uint8_t>> blocks;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                // Park until there is work or the session ends. Re-locking the
                // queue and continuing on an empty queue burned a full core for
                // the whole session (measured 99% of a core at idle); the wait
                // predicate is what actually releases the CPU.
                cv_.wait(lock, [this] {
                    return !started_.load() || !queue_.empty();
                });
                if (!started_.load() && queue_.empty()) return;
                if (queue_.empty()) continue;
                blocks = queue_.Take();
            }
            if (render_client_ == nullptr) break;
            std::lock_guard<std::mutex> lock(com_render_mutex_);
            for (auto& block : blocks) {
                if (!WriteOne(block)) break;
            }
            // Give the engine time to consume the buffer so we do not reclaim
            // the whole pad in one tight loop (shared mode paces itself).
            ::Sleep(20);
        }
    }

    bool WriteOne(const std::vector<uint8_t>& block) {
        std::vector<uint8_t> engine;
        ConvertPcmToEngineFormat(block, is_float_, engine);
        const size_t frame_bytes =
            static_cast<size_t>(format_.channels) * (format_.bits_per_sample / 8);
        if (frame_bytes == 0) return false;
        const UINT32 frames =
            static_cast<UINT32>(engine.size() / frame_bytes);
        if (frames == 0) return false;
        UINT32 pad = 0;
        HRESULT hr = audio_client_->GetBufferSize(&pad);
        if (FAILED(hr)) return false;
        const UINT32 to_write = std::min(frames, pad);
        if (to_write == 0) return false;
        BYTE* data = nullptr;
        hr = render_client_->GetBuffer(to_write, &data);
        if (FAILED(hr) || data == nullptr) return false;
        std::memcpy(data, engine.data(),
                    static_cast<size_t>(to_write) * frame_bytes);
        hr = render_client_->ReleaseBuffer(to_write, 0);
        if (SUCCEEDED(hr)) {
            played_ += static_cast<size_t>(to_write) * frame_bytes;
        }
        return SUCCEEDED(hr);
    }

    void StopThread() {
        started_.store(false);
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    SinkQueue queue_;
    std::atomic<bool> opened_{false};
    std::atomic<bool> started_{false};
    std::atomic<uint64_t> played_{0};
    std::thread thread_;
    std::mutex com_render_mutex_;
    std::vector<uint8_t> mix_bytes_;
    bool is_float_ = false;

    IMMDeviceEnumerator* enumerator_ = nullptr;
    IMMDevice* device_ = nullptr;
    IAudioClient* audio_client_ = nullptr;
    IAudioRenderClient* render_client_ = nullptr;
};

}  // namespace

WasapiRenderDevice* OpenWasapiRenderDevice() { return Device::OpenDefault(); }

namespace {

// Thin adapter from WasapiRenderDevice to the AudioSink interface used by the
// rdpsnd handler. The format is fixed by the endpoint; Submit forwards to the
// device's queue. Volume is accepted but not applied (wasapi shared-mode
// renders at the system mixer level, like the capture path).
class RenderSink final : public AudioSink {
 public:
    explicit RenderSink(WasapiRenderDevice* device) : device_(device) {}
    ~RenderSink() override { delete device_; }

    void Submit(const std::vector<uint8_t>& pcm,
                const PcmFormat& format) override {
        (void)format;
        if (device_ != nullptr) {
            if (!opened_) {
                opened_ = device_->Open();
            }
            if (opened_) device_->Submit(pcm);
        }
    }
    void SetVolume(uint16_t, uint16_t) override {}
    bool ok() const override { return device_ != nullptr && device_->ok(); }

 private:
    WasapiRenderDevice* device_;
    bool opened_ = false;
};

}  // namespace

std::unique_ptr<AudioSink> MakeWasapiRenderSink(WasapiRenderDevice* device) {
    if (device == nullptr) return nullptr;
    return std::make_unique<RenderSink>(device);
}

}  // namespace rtsc::audio

#else  // !_WIN32

namespace rtsc::audio {

WasapiRenderDevice* OpenWasapiRenderDevice() { return nullptr; }

std::unique_ptr<AudioSink> MakeWasapiRenderSink(WasapiRenderDevice*) {
    return nullptr;
}

}  // namespace rtsc::audio

#endif  // _WIN32