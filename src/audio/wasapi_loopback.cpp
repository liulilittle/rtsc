// WASAPI loopback capture source for the rdpsnd virtual channel (batch797).
//
// Captures the audio the host is rendering (the system mix) so the RDP server
// can redirect "play on this computer" like mstsc. The whole file is Windows
// only: the Linux build gate asserts that `windows.h` never appears in its
// build log, and AudioCaptureSource itself stays platform neutral.
//
// Thread model: COM is initialised apartment-threaded on the creating thread
// and every WASAPI call (Start / Stop / Poll) happens on that same session
// thread, which is what [MS-Learn] IAudioCaptureClient requires -- a GetBuffer
// and its ReleaseBuffer must be issued by one thread. RdpsndServer guarantees
// single-thread use per session, and destruction happens there too, so
// releasing the COM objects stays on the thread that created them.
//
// Failure policy: the factory returns nullptr when anything is unavailable
// (no render endpoint, Initialize failure, unsupported engine format). It never
// returns a silently-dead source, because the host treats a null factory result
// as "keep the default silence" while the operator believes audio is captured.

#include "rtsc/audio/audio_source.h"

#if defined(_WIN32)

#include <Windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>

#include <cmath>
#include <cstdint>
#include <vector>

#include <objbase.h>

namespace rtsc::audio {
namespace {

// Upper bound on bytes a single Poll() may return. The endpoint buffer is
// drained to AUDCLNT_S_BUFFER_EMPTY, but a pathological driver must not be able
// to make one Poll grow without limit (the handler copies into a vector).
constexpr size_t kMaxPollBytes = 1u << 20;  // 1 MiB

// One engine packet = frames * blockAlign. Guarded so a corrupt frame count
// cannot produce an allocation the size of the machine's memory.
constexpr uint32_t kMaxPacketFrames = 1u << 20;

class WasapiLoopbackSource final : public AudioCaptureSource {
 public:
    // Returns nullptr unless a shared-mode loopback stream could be opened on
    // the default render endpoint with a playable engine format. See the file
    // comment: fail-closed, never a silent placeholder.
    static std::unique_ptr<WasapiLoopbackSource> Create() {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        // RPC_E_CHANGED_MODE means this thread's COM apartment mode was already
        // chosen elsewhere; the calls below still work, so it is not fatal.
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return nullptr;

        auto source =
            std::unique_ptr<WasapiLoopbackSource>(new WasapiLoopbackSource());
        if (!source->Open()) return nullptr;
        return source;
    }

    ~WasapiLoopbackSource() override {
        // Same thread as creation (RdpsndServer contract), so releasing the
        // COM pointers here satisfies the co-located-release requirement.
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

    WasapiLoopbackSource(const WasapiLoopbackSource&) = delete;
    WasapiLoopbackSource& operator=(const WasapiLoopbackSource&) = delete;

    bool Start() override {
        if (!audio_client_) {
            ++stats_.start_failed;
            return false;
        }
        if (running_) return true;
        const HRESULT hr = audio_client_->Start();
        if (FAILED(hr)) {
            ++stats_.start_failed;
            return false;
        }
        running_ = true;
        return true;
    }

    void Stop() override {
        if (!audio_client_ || !running_) return;
        audio_client_->Stop();
        DrainEmpty();
        running_ = false;
    }

    bool Poll(std::vector<uint8_t>& pcm) override {
        pcm.clear();
        if (!running_ || !capture_client_) return false;

        size_t produced = 0;
        while (produced < kMaxPollBytes) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            const HRESULT hr =
                capture_client_->GetBuffer(&data, &frames, &flags, nullptr,
                                           nullptr);
            if (hr == AUDCLNT_S_BUFFER_EMPTY) break;
            if (hr == AUDCLNT_E_OUT_OF_ORDER) {
                // Our own GetBuffer/ReleaseBuffer pairing was broken: that is
                // an implementation error, not a slow client. Fail closed.
                ++stats_.rejected;
                ++stats_.device_lost;
                running_ = false;
                break;
            }
            if (FAILED(hr)) {
                // *_E_DEVICE_INVALIDATED / *_E_RESOURCES_INVALIDATED /
                // *_E_SERVICE_NOT_RUNNING: the capture path is gone. Fail
                // closed (ok() becomes false); no silent retry loop here --
                // the diagnostic lanes report why the stream went silent.
                ++stats_.device_lost;
                running_ = false;
                break;
            }
            if (frames > 0) {
                const size_t bytes = static_cast<size_t>(frames) * block_align_;
                if (frames <= kMaxPacketFrames &&
                    bytes <= kMaxPollBytes - produced && data != nullptr) {
                    AppendConverted(pcm, data, bytes, flags);
                    produced += bytes;
                } else {
                    ++stats_.rejected;
                }
            }
            if (FAILED(capture_client_->ReleaseBuffer(frames))) {
                ++stats_.rejected;
                ++stats_.device_lost;
                running_ = false;
                break;
            }
        }
        return produced > 0;
    }

    PcmFormat format() const override { return format_; }
    bool ok() const override { return running_ && audio_client_ != nullptr; }
    Stats stats() const override { return stats_; }

 private:
    WasapiLoopbackSource() = default;

    bool Open() {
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

        // The engine mix format decides what we can advertise. Only 16-bit PCM
        // and 32-bit IEEE float map onto the 16-bit PCM end-to-end contract;
        // anything else is refused (fail closed) instead of being mislabelled.
        //
        // WAVE_FORMAT_EXTENSIBLE (0xFFFE) wraps a sub-format GUID whose first
        // two bytes equal the ordinary format tag, so the same PCM/float test
        // applies after reading it. A plain tag==1/3 is the non-extensible form
        // of exactly the same two cases; real engines usually hand back
        // extensible, and refusing that made the backend look unavailable.
        WORD effective_tag = mix->wFormatTag;
        if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22) {
            // The SubFormat GUID follows the fixed WAVEFORMATEX fields:
            // wFormatTag..nBlockAlign is 16 bytes, then cbSize (2) and the
            // extension. Offsetof(SubFormat) == 24; the padding that makes
            // sizeof(WAVEFORMATEX) 18 must not be counted.
            const GUID* sub = reinterpret_cast<const GUID*>(
                reinterpret_cast<const BYTE*>(mix) + 24);
            effective_tag = static_cast<WORD>(sub->Data1 & 0xFFFF);
        }
        const bool usable = mix->nChannels >= 1 && mix->nChannels <= 2 &&
                            mix->nSamplesPerSec > 0 && mix->nBlockAlign > 0 &&
                            ((effective_tag == WAVE_FORMAT_PCM &&
                              mix->wBitsPerSample == 16) ||
                             (effective_tag == WAVE_FORMAT_IEEE_FLOAT &&
                              mix->wBitsPerSample == 32));
        if (!usable) {
            ::CoTaskMemFree(mix);
            return false;
        }
        channels_ = static_cast<uint16_t>(mix->nChannels);
        samples_per_sec_ = mix->nSamplesPerSec;
        block_align_ = mix->nBlockAlign;
        is_float_ = (effective_tag == WAVE_FORMAT_IEEE_FLOAT);

        // Keep the whole blob, including cbSize extension bytes: Initialize
        // needs the extensible SubFormat GUID, and copying only the fixed
        // WAVEFORMATEX truncates it into AUDCLNT_E_UNSUPPORTED_FORMAT.
        mix_bytes_.assign(reinterpret_cast<const uint8_t*>(mix),
                          reinterpret_cast<const uint8_t*>(mix) +
                              sizeof(WAVEFORMATEX) + mix->cbSize);
        ::CoTaskMemFree(mix);

        // Loopback is shared-mode only ([MS-Learn]); no event callback because
        // event-driven loopback capture is unreliable pre-Win10-1703 and the
        // handler polls on a 20 ms cadence anyway.
        constexpr REFERENCE_TIME kBufferDuration = 10000000;  // 1 s
        hr = audio_client_->Initialize(
            AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
            kBufferDuration, 0,
            reinterpret_cast<WAVEFORMATEX*>(mix_bytes_.data()), nullptr);
        if (FAILED(hr)) return false;

        hr = audio_client_->GetService(
            __uuidof(IAudioCaptureClient),
            reinterpret_cast<void**>(&capture_client_));
        if (FAILED(hr) || capture_client_ == nullptr) return false;

        format_ = PcmFormat{channels_, samples_per_sec_, 16};
        return true;
    }

    // Converts one engine packet to interleaved int16 when the engine delivers
    // float, otherwise copies. AUDCLNT_BUFFERFLAGS_SILENT means the engine
    // handed us silence: emit zero samples so timestamps stay continuous.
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

    // Drains whatever is buffered without emitting it, so a restart does not
    // inherit a half-consumed packet ordering.
    void DrainEmpty() {
        if (!capture_client_) return;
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

    IMMDeviceEnumerator* enumerator_ = nullptr;
    IMMDevice* device_ = nullptr;
    IAudioClient* audio_client_ = nullptr;
    IAudioCaptureClient* capture_client_ = nullptr;

    std::vector<uint8_t> mix_bytes_;  // full extensible blob for Initialize
    uint16_t channels_ = 2;
    uint32_t samples_per_sec_ = 44100;
    uint16_t block_align_ = 4;
    bool is_float_ = false;
    bool running_ = false;
    PcmFormat format_{2, 44100, 16};
    Stats stats_;
};

}  // namespace

std::unique_ptr<AudioCaptureSource> CreateWasapiLoopbackSource() {
    return WasapiLoopbackSource::Create();
}

}  // namespace rtsc::audio

#else  // !_WIN32

// Platform-neutral stub: the interface stays available everywhere so the Linux
// build keeps compiling, but there is no capture backend to offer.
namespace rtsc::audio {

std::unique_ptr<AudioCaptureSource> CreateWasapiLoopbackSource() {
    return nullptr;
}

}  // namespace rtsc::audio

#endif  // _WIN32
