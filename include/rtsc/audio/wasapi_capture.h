// WASAPI capture-endpoint device (microphone / line-in) for the RDPEAI client.
//
// Counterpart of wasapi_loopback.cpp: that one captures what the host renders
// for the server's rdpsnd channel; this one captures an *input* endpoint so a
// client can redirect a local microphone into the session ([MS-RDPEAI] 2.1).
//
// Thread model, from [MS-Learn] IAudioCaptureClient: a GetBuffer call and its
// ReleaseBuffer must be issued by one thread, and the interface's Release must
// come from the same thread as the IAudioClient::GetService that produced it.
// So Open() creates the COM objects on the calling thread and then starts a
// dedicated capture thread; every GetBuffer/ReleaseBuffer pair runs there, and
// the destructor joins the thread before releasing the pointers on the thread
// that created them.
//
// Failure policy mirrors the loopback source: CreateWasapiCaptureDevice()
// returns nullptr when no shared-mode capture stream with a usable format can be
// opened. A null device tells the RDPEAI handler "no microphone", which is
// honest; a silently-dead device would look like a muted one.

#pragma once

#include <cstdint>
#include <vector>

#include "rtsc/proto/rdpei.h"

namespace rtsc::audio {

class WasapiCaptureDevice {
 public:
    virtual ~WasapiCaptureDevice() = default;

    // Returns nullptr unless a shared-mode capture stream with a usable format
    // can be opened on the default input endpoint.
    static WasapiCaptureDevice* OpenDefault();
    WasapiCaptureDevice(const WasapiCaptureDevice&) = delete;
    WasapiCaptureDevice& operator=(const WasapiCaptureDevice&) = delete;

    // The PCM format this endpoint will deliver. Fixed at creation; the server
    // may still ask for a different format and Open() will refuse it.
    const rtsc::proto::SndinAudioFormat& format() const { return format_; }

    // Starts capturing. Returns false when the endpoint cannot be opened or the
    // negotiated format does not match format().
    virtual bool Open() = 0;
    virtual void Close() = 0;

    // True while capturing and healthy.
    virtual bool ok() const = 0;

    // Reads interleaved int16 PCM captured since the last call, bounded to
    // `max_bytes` (the caller sizes the buffer to the block it will forward).
    // Returns false when nothing new is available.
    virtual bool Read(std::vector<uint8_t>& pcm, size_t max_bytes) = 0;

 protected:
    // Protected so the Win32 backend derives from it; creation stays via
    // OpenDefault() / OpenWasapiCaptureDevice() so no half-open device can be
    // built directly.
    WasapiCaptureDevice() = default;

    rtsc::proto::SndinAudioFormat format_{};

 private:
    bool OpenFormat(const rtsc::proto::SndinAudioFormat& requested);
    void CaptureThread();
};

// Creates the platform capture device, or nullptr when no shared-mode input
// stream with a usable format is available. Windows only; returns nullptr on
// every other platform (the seam stays linkable for the Linux build gate).
WasapiCaptureDevice* OpenWasapiCaptureDevice();

}  // namespace rtsc::audio
