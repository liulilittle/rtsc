// WASAPI capture-endpoint device (microphone / line-in), Windows only.
//
// See wasapi_capture.h for the thread model and failure policy. The file is
// wholly inside `#if defined(_WIN32)` because the Linux build gate asserts that
// windows.h never appears in a source; the header stays platform neutral.

#include "rtsc/audio/wasapi_capture.h"

#if defined(_WIN32)

// Windows.h defines min/max as macros, which would rewrite std::min below.
#define NOMINMAX
#include <Windows.h>
#undef NOMINMAX
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include <objbase.h>

namespace rtsc::audio {

namespace {

constexpr uint32_t kMaxPacketFrames = 1u << 20;
// One 20 ms block of the negotiated format; Read() bounds itself to this so a
// slow consumer cannot grow without limit.
constexpr size_t kMaxReadBytes = 1u << 20;

class Device final : public WasapiCaptureDevice {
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
        StopThread();
        // Same thread as creation (the GUI installs and destroys per session).
        if (capture_client_) {
            capture_client_->Release();
            capture_client_ = nullptr;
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
    void Close() override {
        if (!opened_.exchange(false)) return;
        if (audio_client_ != nullptr) {
            audio_client_->Stop();
            DrainEmpty();
        }
        if (started_.exchange(false)) {
            if (thread_.joinable()) thread_.join();
        }
    }

    bool ok() const override {
        return opened_.load() && audio_client_ != nullptr;
    }

    bool Read(std::vector<uint8_t>& pcm, size_t max_bytes) override {
        std::lock_guard<std::mutex> lock(mutex_);
        pcm.clear();
        if (!ok()) return false;
        const size_t budget = std::min(max_bytes, kMaxReadBytes);
        while (pcm.size() < budget) {
            const size_t got = PopLocked(static_cast<size_t>(budget - pcm.size()));
            if (got == 0) break;
            pcm.insert(pcm.end(), queue_.begin(), queue_.begin() + got);
            queue_.erase(queue_.begin(), queue_.begin() + got);
        }
        return !pcm.empty();
    }

 private:
    Device() = default;

    bool ProbeFormat() {
        HRESULT hr = ::CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(&enumerator_));
        if (FAILED(hr) || enumerator_ == nullptr) return false;
        hr = enumerator_->GetDefaultAudioEndpoint(eCapture, eConsole, &device_);
        if (FAILED(hr) || device_ == nullptr) return false;
        hr = device_->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(&audio_client_));
        if (FAILED(hr) || audio_client_ == nullptr) return false;

        WAVEFORMATEX* mix = nullptr;
        hr = audio_client_->GetMixFormat(&mix);
        if (FAILED(hr) || mix == nullptr) return false;

        // Only what the RDPEAI channel can carry: PCM int16 or IEEE float at
        // 1..2 channels. Anything else is refused rather than mislabelled.
        WORD tag = mix->wFormatTag;
        if (tag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22) {
            const GUID* sub = reinterpret_cast<const GUID*>(
                reinterpret_cast<const BYTE*>(mix) + 24);
            tag = static_cast<WORD>(sub->Data1 & 0xFFFF);
        }
        const bool usable = mix->nChannels >= 1 && mix->nChannels <= 2 &&
                            mix->nSamplesPerSec > 0 && mix->nBlockAlign > 0 &&
                            ((tag == WAVE_FORMAT_PCM &&
                              mix->wBitsPerSample == 16) ||
                             (tag == WAVE_FORMAT_IEEE_FLOAT &&
                              mix->wBitsPerSample == 32));
        if (!usable) {
            ::CoTaskMemFree(mix);
            return false;
        }
        channels_ = static_cast<uint16_t>(mix->nChannels);
        rate_ = mix->nSamplesPerSec;
        block_align_ = mix->nBlockAlign;
        is_float_ = (tag == WAVE_FORMAT_IEEE_FLOAT);
        // Keep the whole blob including cbSize extension bytes: Initialize needs
        // the extensible SubFormat GUID, and copying only the fixed WAVEFORMATEX
        // truncates it into AUDCLNT_E_UNSUPPORTED_FORMAT.
        mix_bytes_.assign(reinterpret_cast<const uint8_t*>(mix),
                          reinterpret_cast<const uint8_t*>(mix) +
                              sizeof(WAVEFORMATEX) + mix->cbSize);
        ::CoTaskMemFree(mix);
        // The endpoint's own block align describes its engine format (here
        // 32-bit float); the wire contract is always 16-bit PCM because
        // AppendConverted() converts float to int16. Report the OUTPUT layout,
        // otherwise blockAlign would contradict bitsPerSample.
        format_ = BuildFormat(channels_, rate_,
                              static_cast<uint16_t>(channels_ * 2));
        return true;
    }

    bool OpenFormat(const rtsc::proto::SndinAudioFormat&) {
        if (audio_client_ == nullptr) return false;
        if (mix_bytes_.empty()) return false;
        constexpr REFERENCE_TIME kBufferDuration = 10000000;  // 1 s
        HRESULT hr = audio_client_->Initialize(
            AUDCLNT_SHAREMODE_SHARED, 0, kBufferDuration, 0,
            reinterpret_cast<WAVEFORMATEX*>(mix_bytes_.data()), nullptr);
        if (FAILED(hr)) return false;
        hr = audio_client_->GetService(
            __uuidof(IAudioCaptureClient),
            reinterpret_cast<void**>(&capture_client_));
        if (FAILED(hr) || capture_client_ == nullptr) return false;
        started_.store(true);
        thread_ = std::thread([this] { CaptureThread(); });
        opened_.store(true);
        return true;
    }

    // Runs on the capture thread: every GetBuffer/ReleaseBuffer pair here, which
    // is what [MS-Learn] IAudioCaptureClient requires.
    void CaptureThread() {
        while (started_.load()) {
            std::vector<uint8_t> block;
            if (!DrainOnce(block)) {
                Sleep(5);
                continue;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.insert(queue_.end(), block.begin(), block.end());
            const size_t cap = 4u << 20;
            if (queue_.size() > cap) queue_.erase(queue_.begin(), queue_.begin() + (queue_.size() - cap));
        }
    }

    bool DrainOnce(std::vector<uint8_t>& out) {
        out.clear();
        if (capture_client_ == nullptr) return false;
        for (;;) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            const HRESULT hr =
                capture_client_->GetBuffer(&data, &frames, &flags, nullptr,
                                           nullptr);
            if (hr == AUDCLNT_S_BUFFER_EMPTY) break;
            if (FAILED(hr)) {
                // *_E_DEVICE_INVALIDATED / *_E_RESOURCES_INVALIDATED /
                // *_E_SERVICE_NOT_RUNNING: report the loss instead of spinning.
                started_.store(false);
                return false;
            }
            if (frames > 0 && data != nullptr && frames <= kMaxPacketFrames) {
                AppendConverted(out, data,
                                static_cast<size_t>(frames) * block_align_,
                                flags);
            }
            capture_client_->ReleaseBuffer(frames);
        }
        return !out.empty();
    }

    void DrainEmpty() {
        if (capture_client_ == nullptr) return;
        for (;;) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            const HRESULT hr =
                capture_client_->GetBuffer(&data, &frames, &flags, nullptr,
                                           nullptr);
            if (FAILED(hr)) break;
            capture_client_->ReleaseBuffer(0);
            if (hr == AUDCLNT_S_BUFFER_EMPTY) break;
        }
    }

    size_t PopLocked(size_t n) {
        if (queue_.empty()) return 0;
        const size_t got = std::min(n, queue_.size());
        // Popping from the front of a vector is O(n); the queue is bounded and
        // small (a few blocks), so an index would be premature complexity.
        return got;
    }

    void AppendConverted(std::vector<uint8_t>& out, const BYTE* data,
                         size_t bytes, DWORD flags) {
        const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
        if (!is_float_) {
            out.insert(out.end(), data, data + bytes);
            return;
        }
        const size_t samples = bytes / sizeof(float);
        const float* in = reinterpret_cast<const float*>(data);
        out.reserve(out.size() + samples * sizeof(int16_t));
        for (size_t i = 0; i < samples; ++i) {
            int16_t v = 0;
            if (!silent) {
                const double s = static_cast<double>(in[i]) * 32767.0;
                if (s >= 32767.0) {
                    v = 32767;
                } else if (s <= -32768.0) {
                    v = -32768;
                } else {
                    v = static_cast<int16_t>(std::lround(s));
                }
            }
            const uint16_t u = static_cast<uint16_t>(v);
            out.push_back(static_cast<uint8_t>(u & 0xFF));
            out.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
        }
    }

    void StopThread() {
        started_.store(false);
        if (thread_.joinable()) thread_.join();
    }

    static rtsc::proto::SndinAudioFormat BuildFormat(uint16_t channels,
                                                     uint32_t rate,
                                                     uint16_t block_align) {
        rtsc::proto::SndinAudioFormat f{};
        f.format_tag = rtsc::proto::SndinAudioFormat::kFormatPcm;
        f.channels = channels;
        f.samples_per_sec = rate;
        f.avg_bytes_per_sec = rate * block_align;
        f.block_align = block_align;
        f.bits_per_sample = 16;
        f.cb_size = 0;
        return f;
    }

    IMMDeviceEnumerator* enumerator_ = nullptr;
    IMMDevice* device_ = nullptr;
    IAudioClient* audio_client_ = nullptr;
    IAudioCaptureClient* capture_client_ = nullptr;

    uint16_t channels_ = 2;
    uint32_t rate_ = 44100;
    uint16_t block_align_ = 4;
    bool is_float_ = false;
    std::vector<uint8_t> mix_bytes_;

    std::atomic<bool> started_{false};
    std::atomic<bool> opened_{false};
    std::thread thread_;
    std::mutex mutex_;
    std::vector<uint8_t> queue_;
};

}  // namespace

WasapiCaptureDevice* OpenWasapiCaptureDevice() { return Device::OpenDefault(); }

}  // namespace rtsc::audio

#else  // !_WIN32

#include "rtsc/audio/wasapi_capture.h"

namespace rtsc::audio {

WasapiCaptureDevice* OpenWasapiCaptureDevice() { return nullptr; }

}  // namespace rtsc::audio

#endif  // _WIN32
