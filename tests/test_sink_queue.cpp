// Playback queue policy tests: a format change invalidates buffered PCM (the
// device reopens with the new format), the queue is bounded (oldest dropped),
// Take empties it, and Clear forgets the format so the next Submit re-arms a
// device reopen.

#include "rtsc/audio/sink_queue.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::audio::PcmFormat;
using rtsc::audio::SinkQueue;

RTSC_TEST(sink_queue_format_change_drops_old_buffers) {
    SinkQueue q;
    PcmFormat a{2, 44100, 16};
    PcmFormat b{1, 48000, 16};
    q.Submit({1, 2, 3, 4}, a);
    q.Submit({5, 6, 7, 8}, a);
    q.Submit({9, 10}, b);

    auto taken = q.Take();
    CHECK_EQ(taken.size(), static_cast<size_t>(1));
    CHECK(taken[0] == std::vector<uint8_t>({9, 10}));
    CHECK(q.empty());
    CHECK(q.have_format());
    CHECK_EQ(q.format().samples_per_sec, static_cast<uint32_t>(48000));
    CHECK_EQ(q.dropped(), static_cast<size_t>(0));
}

RTSC_TEST(sink_queue_buffer_bound_drops_oldest) {
    SinkQueue q;
    PcmFormat f{2, 44100, 16};
    const std::vector<uint8_t> buf(64, 0x11);
    for (size_t i = 0; i < SinkQueue::kMaxBuffers + 10; ++i) {
        q.Submit(buf, f);
    }
    CHECK_EQ(q.size(), SinkQueue::kMaxBuffers);
    CHECK_EQ(q.dropped(), static_cast<size_t>(10));

    auto taken = q.Take();
    CHECK_EQ(taken.size(), SinkQueue::kMaxBuffers);
    CHECK(q.empty());
}

RTSC_TEST(sink_queue_byte_bound_drops_oldest) {
    SinkQueue q;
    PcmFormat f{2, 44100, 16};
    const std::vector<uint8_t> big(SinkQueue::kMaxBytes / 2 + 10, 0x22);
    q.Submit(big, f);
    q.Submit(big, f);
    CHECK(q.bytes() <= SinkQueue::kMaxBytes);
    CHECK_EQ(q.size(), static_cast<size_t>(1));
    CHECK_EQ(q.dropped(), static_cast<size_t>(1));
}

RTSC_TEST(sink_queue_take_empties_and_clear_forgets_format) {
    SinkQueue q;
    PcmFormat f{2, 44100, 16};
    q.Submit({1}, f);
    auto taken = q.Take();
    CHECK_EQ(taken.size(), static_cast<size_t>(1));
    CHECK(q.empty());

    q.Submit({2}, f);
    q.Clear();
    CHECK(q.empty());
    CHECK(!q.have_format());

    // After Clear the next Submit is a format change again (reopen re-armed).
    q.Submit({3}, f);
    CHECK(q.have_format());
    CHECK_EQ(q.size(), static_cast<size_t>(1));
}

RTSC_TEST(sink_queue_empty_submit_is_ignored) {
    SinkQueue q;
    PcmFormat f{2, 44100, 16};
    q.Submit({}, f);
    CHECK(q.empty());
    CHECK(!q.have_format());
}

int main() { return ::rtsc::test::run_all("rtsc_sink_queue_tests"); }
