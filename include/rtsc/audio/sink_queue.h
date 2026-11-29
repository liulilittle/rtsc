// Platform-neutral playback queue policy for the rdpsnd audio sink.
//
// The waveOut sink (src/audio/audio_win32.cpp) owns the device and its worker
// thread. This class owns the queue policy that is independent of the platform
// and therefore unit-testable:
//   * a format change invalidates everything already buffered -- the device is
//     about to reopen with the new format, so old-format PCM can never be
//     played by it;
//   * the queue is bounded, so a peer that streams faster than the device can
//     play cannot grow it without limit; the oldest buffers are dropped
//     (freshness is worth more than completeness for real-time audio).

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/audio/audio_sink.h"

namespace rtsc::audio {

class SinkQueue {
 public:
    // Roughly 1.3 s of 20 ms blocks, and 1 MiB of buffered PCM.
    static constexpr size_t kMaxBuffers = 64;
    static constexpr size_t kMaxBytes = 1u << 20;

    // Empty buffers are ignored. A buffer of a new format replaces the whole
    // queue; once the bounds are exceeded the oldest buffers are dropped.
    void Submit(const std::vector<uint8_t>& pcm, const PcmFormat& format) {
        if (pcm.empty()) return;
        if (!have_format_ || format_.channels != format.channels ||
            format_.samples_per_sec != format.samples_per_sec ||
            format_.bits_per_sample != format.bits_per_sample) {
            queue_.clear();
            bytes_ = 0;
            format_ = format;
            have_format_ = true;
        }
        queue_.push_back(pcm);
        bytes_ += pcm.size();
        while (queue_.size() > kMaxBuffers || bytes_ > kMaxBytes) {
            bytes_ -= queue_.front().size();
            queue_.erase(queue_.begin());
            ++dropped_;
        }
    }

    // Hands the buffered buffers to the worker and empties the queue.
    std::vector<std::vector<uint8_t>> Take() {
        std::vector<std::vector<uint8_t>> out;
        out.swap(queue_);
        bytes_ = 0;
        return out;
    }

    // Drops everything and forgets the format, so the next Submit re-arms a
    // device reopen.
    void Clear() {
        queue_.clear();
        bytes_ = 0;
        have_format_ = false;
    }

    bool empty() const { return queue_.empty(); }
    size_t size() const { return queue_.size(); }
    size_t bytes() const { return bytes_; }
    size_t dropped() const { return dropped_; }
    bool have_format() const { return have_format_; }
    const PcmFormat& format() const { return format_; }

 private:
    std::vector<std::vector<uint8_t>> queue_;
    PcmFormat format_{2, 44100, 16};
    size_t bytes_ = 0;
    size_t dropped_ = 0;
    bool have_format_ = false;
};

}  // namespace rtsc::audio
