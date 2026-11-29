// WASAPI render-endpoint device (audio playback) for the rdpsnd client.
//
// Counterpart of wasapi_capture / wasapi_loopback: this one renders PCM to the
// host's default audio output so the RDP server's audio ("play on this
// computer") can be heard locally. The header is platform neutral; the Win32
// implementation lives in src/audio/wasapi_render.cpp and returns nullptr on
// every other platform (the seam stays linkable for the Linux build gate).
//
// Thread model (from [MS-Learn] IAudioRenderClient): the render client's
// GetBuffer / ReleaseBuffer pair must be issued by one thread and the COM
// Release must come from the thread that created the pointers. So Open()
// creates the COM objects on the calling thread, and the destructor releases
// them on the same thread.
//
// Failure policy mirrors the capture device: OpenWasapiRenderDevice() returns
// nullptr when no shared-mode render stream with a usable format can be
// opened. A null device tells the rdpsnd handler "no playback device", which
// is honest; a silently-dead device would look like a muted one.

#pragma once

#include <cstdint>
#include <vector>

#include "rtsc/audio/audio_sink.h"

namespace rtsc::audio {

// Serialises a 16-bit PCM format as a WAVEFORMATEX blob (WAVE_FORMAT_PCM,
// 18 bytes, cbSize = 0). Returns an empty vector when the format is not a
// 16-bit PCM layout the WASAPI renderer can initialise with. Pure logic, so it
// is unit-tested on every platform.
std::vector<uint8_t> BuildWasapiRenderFormat(const PcmFormat& format);

// Converts interleaved 16-bit PCM (the rdpsnd wire contract) into the endpoint
// engine format: copies the bytes unchanged for a 16-bit PCM endpoint, or
// scales to interleaved IEEE float32 for a float32 endpoint. `samples` counts
// int16 samples on input (pcm_int16.size() / 2). Pure logic, unit-tested on
// every platform.
void ConvertPcmToEngineFormat(const std::vector<uint8_t>& pcm_int16,
                              bool endpoint_float,
                              std::vector<uint8_t>& out);

class WasapiRenderDevice {
 public:
    virtual ~WasapiRenderDevice() = default;
    WasapiRenderDevice(const WasapiRenderDevice&) = delete;
    WasapiRenderDevice& operator=(const WasapiRenderDevice&) = delete;

    // Returns nullptr unless a shared-mode render stream with a usable format
    // can be opened on the default output endpoint.
    static WasapiRenderDevice* OpenDefault();

    // The PCM format this endpoint was opened with. Valid after Open().
    const PcmFormat& format() const { return format_; }

    // Starts rendering. Returns false when the endpoint cannot be opened or is
    // already open.
    virtual bool Open() = 0;

    // Enqueues interleaved int16 PCM for playback.
    virtual void Submit(const std::vector<uint8_t>& pcm) = 0;

    // Stops rendering and releases the stream.
    virtual void Close() = 0;

    // True while rendering and healthy.
    virtual bool ok() const = 0;

    // Cumulative bytes actually written into the render client's buffer (not
    // merely enqueued). Monotonic; resets to 0 at Close.
    virtual uint64_t played_bytes() const = 0;

 protected:
    WasapiRenderDevice() = default;

    PcmFormat format_{2, 44100, 16};
};

// Creates the platform render device, or nullptr when no usable output
// endpoint is available. Windows only; returns nullptr elsewhere.
WasapiRenderDevice* OpenWasapiRenderDevice();

// Adapts a WasapiRenderDevice into an AudioSink so the rdpsnd handler can play
// through it. The sink owns the device; the caller owns the sink. Returns
// nullptr when `device` is null.
std::unique_ptr<AudioSink> MakeWasapiRenderSink(WasapiRenderDevice* device);

}  // namespace rtsc::audio