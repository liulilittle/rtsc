// Server relay foundation (批780): bidirectional pump, session map, idle
// timeout, and the draft relay frame codec. All seams are injectable so the
// logic is tested without real sockets or spawned threads.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "rtsc/net/relay/relay.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

using namespace rtsc::relay;

// A scripted byte transport on the net::Transport seam. It never blocks: reads
// drain a canned queue and then report kReadTimeout (a silent-but-alive peer),
// or report EOF/error when requested. Writes are captured and can be made to
// fail after a byte budget to exercise backpressure.
class ScriptedTransport : public rtsc::net::Transport {
 public:
    std::vector<uint8_t> to_read;
    std::vector<uint8_t> written;
    size_t read_offset = 0;
    bool eof_on_drain = false;
    bool error_on_read = false;
    int read_calls = 0;
    int write_calls = 0;
    // -1 => unlimited; otherwise fail once `written` reaches this many bytes.
    long long write_budget = -1;
    bool closed = false;

    int Read(uint8_t* buf, size_t size) override {
        ++read_calls;
        if (error_on_read) return -1;
        if (read_offset >= to_read.size()) {
            return eof_on_drain ? 0 : rtsc::net::kReadTimeout;
        }
        const size_t n = (std::min)(size, to_read.size() - read_offset);
        std::memcpy(buf, to_read.data() + read_offset, n);
        read_offset += n;
        return static_cast<int>(n);
    }
    bool Write(const uint8_t* data, size_t size) override {
        ++write_calls;
        if (write_budget >= 0 &&
            static_cast<long long>(written.size()) + static_cast<long long>(size) >
                write_budget) {
            return false;
        }
        written.insert(written.end(), data, data + size);
        return true;
    }
    void Close() override { closed = true; }
};

std::vector<uint8_t> Bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

std::string Text(const std::vector<uint8_t>& v) {
    return std::string(v.begin(), v.end());
}

}  // namespace

// ---- RelaySession bidirectional pump --------------------------------------

RTSC_TEST(relay_pump_forwards_both_directions) {
    ScriptedTransport client;
    ScriptedTransport target;
    client.to_read = Bytes("HELLO-FROM-CLIENT");
    target.to_read = Bytes("HELLO-FROM-TARGET");
    client.eof_on_drain = true;
    target.eof_on_drain = true;

    RelaySession session(client, target);
    session.Drain(1000);

    CHECK(Text(target.written) == "HELLO-FROM-CLIENT");
    CHECK(Text(client.written) == "HELLO-FROM-TARGET");
    CHECK(session.state() == RelayState::kClosed);
}

RTSC_TEST(relay_pump_step_is_bounded_and_injectable) {
    // A single step moves at most the chunk cap in one direction; no threads
    // are started by the session itself.
    ScriptedTransport client;
    ScriptedTransport target;
    client.to_read = Bytes("0123456789");
    client.eof_on_drain = true;
    target.eof_on_drain = true;

    RelaySession session(client, target, 4);
    CHECK(session.Step(Direction::kClientToTarget) == StepResult::kProgress);
    CHECK_EQ(target.written.size(), static_cast<size_t>(4));
    CHECK(Text(target.written) == "0123");
    CHECK_EQ(session.counters().bytes_client_to_target, static_cast<uint64_t>(4));
}

RTSC_TEST(relay_pump_one_side_eof_drains_other_side) {
    ScriptedTransport client;  // EOF immediately
    client.eof_on_drain = true;
    ScriptedTransport target;
    target.to_read = Bytes("TAIL");
    target.eof_on_drain = true;

    RelaySession session(client, target);
    session.Drain(1000);

    CHECK(Text(client.written) == "TAIL");
    CHECK(session.state() == RelayState::kClosed);
    CHECK(client.closed);
    CHECK(target.closed);
}

RTSC_TEST(relay_pump_read_error_propagates_and_closes_both) {
    ScriptedTransport client;
    client.error_on_read = true;
    ScriptedTransport target;
    target.to_read = Bytes("DATA");

    RelaySession session(client, target);
    session.Drain(1000);

    CHECK(session.state() == RelayState::kError);
    CHECK(client.closed);
    CHECK(target.closed);
}

RTSC_TEST(relay_pump_backpressure_never_buffers_unbounded) {
    // The target refuses writes after 8 bytes. The client offers far more than
    // the pending cap; the session must stop (error + close both) with pending
    // never exceeding the cap rather than accumulating without bound.
    ScriptedTransport client;
    client.to_read.assign(100000, 0x41);
    client.eof_on_drain = true;
    ScriptedTransport target;
    target.write_budget = 8;

    const size_t cap = 64;
    RelaySession session(client, target, 32, cap);
    size_t peak = 0;
    for (size_t i = 0; i < 2000 && session.state() == RelayState::kActive; ++i) {
        session.Step(Direction::kClientToTarget);
        peak = (std::max)(peak, session.pending(Direction::kClientToTarget));
    }

    CHECK(peak <= cap);
    CHECK(session.state() == RelayState::kError);
    CHECK(target.written.size() <= 8u);
    CHECK(client.closed);
    CHECK(target.closed);
}

// ---- SessionMap ------------------------------------------------------------

RTSC_TEST(relay_session_map_insert_find_erase_both_directions) {
    SessionMap map;
    CHECK(map.Insert(100, 1000));
    CHECK(map.Insert(200, 2000));
    CHECK_EQ(map.size(), static_cast<size_t>(2));

    uint64_t target = 0;
    CHECK(map.FindByClient(100, target));
    CHECK_EQ(target, static_cast<uint64_t>(1000));

    uint32_t client = 0;
    CHECK(map.FindByTarget(2000, client));
    CHECK_EQ(client, static_cast<uint32_t>(200));

    CHECK(map.EraseByClient(100));
    CHECK(!map.FindByClient(100, target));
    CHECK(!map.FindByTarget(1000, client));
    CHECK_EQ(map.size(), static_cast<size_t>(1));

    CHECK(map.EraseByTarget(2000));
    CHECK_EQ(map.size(), static_cast<size_t>(0));
}

RTSC_TEST(relay_session_map_rejects_duplicate_client_id_without_overwrite) {
    // D-state consistency: a duplicate session id must be refused, and the
    // existing binding must remain untouched.
    SessionMap map;
    CHECK(map.Insert(100, 1000));
    CHECK(!map.Insert(100, 9999));
    uint64_t target = 0;
    CHECK(map.FindByClient(100, target));
    CHECK_EQ(target, static_cast<uint64_t>(1000));
    CHECK_EQ(map.size(), static_cast<size_t>(1));
}

RTSC_TEST(relay_session_map_rejects_duplicate_target_id_without_overwrite) {
    SessionMap map;
    CHECK(map.Insert(100, 1000));
    CHECK(!map.Insert(200, 1000));
    uint32_t client = 0;
    CHECK(map.FindByTarget(1000, client));
    CHECK_EQ(client, static_cast<uint32_t>(100));
    CHECK_EQ(map.size(), static_cast<size_t>(1));
}

RTSC_TEST(relay_session_map_is_thread_safe) {
    // The contract is explicit: SessionMap serializes access with an internal
    // mutex, so concurrent inserts from multiple threads are safe and unique.
    SessionMap map;
    const int threads = 4;
    const int per_thread = 200;
    std::vector<std::thread> workers;
    for (int t = 0; t < threads; ++t) {
        workers.emplace_back([&map, t, per_thread] {
            for (int i = 0; i < per_thread; ++i) {
                const uint32_t id = static_cast<uint32_t>(t * per_thread + i);
                map.Insert(id, static_cast<uint64_t>(id) + 1);
            }
        });
    }
    for (auto& w : workers) w.join();
    CHECK_EQ(map.size(), static_cast<size_t>(threads * per_thread));
    uint64_t target = 0;
    CHECK(map.FindByClient(0, target));
    CHECK_EQ(target, static_cast<uint64_t>(1));
}

// ---- Idle timeout pure function -------------------------------------------

RTSC_TEST(relay_idle_timeout_boundary_is_inclusive) {
    // Definition: timed out when (now - last) >= threshold, with saturating
    // subtraction. Equality is a timeout; one millisecond before is not.
    const uint64_t last = 1000;
    const uint64_t threshold = 500;
    CHECK(!IsIdleTimedOut(last, last + threshold - 1, threshold));
    CHECK(IsIdleTimedOut(last, last + threshold, threshold));
    CHECK(IsIdleTimedOut(last, last + threshold + 1, threshold));
    CHECK(IsIdleTimedOut(0, threshold, threshold));  // zero boundary
}

RTSC_TEST(relay_idle_timeout_saturating_clock) {
    // A backwards/saturated clock (now < last) must never report a timeout.
    CHECK(!IsIdleTimedOut(5000, 1000, 500));
    CHECK(!IsIdleTimedOut(5000, 5000, 500));
}

RTSC_TEST(relay_idle_timeout_zero_threshold) {
    // A zero threshold means "immediately idle" at any non-backwards now.
    CHECK(IsIdleTimedOut(100, 100, 0));
    CHECK(IsIdleTimedOut(100, 101, 0));
}

// ---- Draft relay frame codec ----------------------------------------------

RTSC_TEST(relay_frame_codec_roundtrip_and_layout) {
    RelayFrame frame;
    frame.session_id = 0x01020304u;
    frame.type = FrameType::kData;
    frame.payload = Bytes("payload-123");

    const std::vector<uint8_t> wire = EncodeRelayFrame(frame);
    CHECK_EQ(wire.size(), kRelayHeaderSize + frame.payload.size());
    // Fixed little-endian layout: [session id:4][type:1][length:4][payload].
    CHECK_EQ(wire[0], static_cast<uint8_t>(0x04));
    CHECK_EQ(wire[1], static_cast<uint8_t>(0x03));
    CHECK_EQ(wire[2], static_cast<uint8_t>(0x02));
    CHECK_EQ(wire[3], static_cast<uint8_t>(0x01));
    CHECK_EQ(wire[4], static_cast<uint8_t>(FrameType::kData));
    CHECK_EQ(wire[5], static_cast<uint8_t>(11));  // length low byte, LE
    CHECK_EQ(wire[6], static_cast<uint8_t>(0));
    CHECK_EQ(wire[7], static_cast<uint8_t>(0));
    CHECK_EQ(wire[8], static_cast<uint8_t>(0));

    RelayFrame out;
    size_t consumed = 0;
    CHECK(DecodeRelayFrame(wire.data(), wire.size(), out, consumed));
    CHECK_EQ(consumed, wire.size());
    CHECK_EQ(out.session_id, static_cast<uint32_t>(0x01020304));
    CHECK(out.type == FrameType::kData);
    CHECK(out.payload == frame.payload);
}

RTSC_TEST(relay_frame_codec_all_types_roundtrip) {
    for (FrameType type : {FrameType::kData, FrameType::kConnect,
                           FrameType::kDisconnect, FrameType::kKeepalive}) {
        RelayFrame frame;
        frame.session_id = 7;
        frame.type = type;
        frame.payload = type == FrameType::kKeepalive
                            ? std::vector<uint8_t>{}
                            : Bytes("x");
        const std::vector<uint8_t> wire = EncodeRelayFrame(frame);
        RelayFrame out;
        size_t consumed = 0;
        CHECK(DecodeRelayFrame(wire.data(), wire.size(), out, consumed));
        CHECK(out.type == type);
        CHECK(out.payload == frame.payload);
    }
}

RTSC_TEST(relay_frame_codec_rejects_malformed) {
    RelayFrame frame;
    frame.session_id = 1;
    frame.type = FrameType::kData;
    frame.payload = Bytes("abcd");
    const std::vector<uint8_t> wire = EncodeRelayFrame(frame);

    RelayFrame out;
    size_t consumed = 0;
    // Truncated header.
    CHECK(!DecodeRelayFrame(wire.data(), kRelayHeaderSize - 1, out, consumed));
    // Truncated payload: declared length 4 but only 2 bytes present.
    CHECK(!DecodeRelayFrame(wire.data(), kRelayHeaderSize + 2, out, consumed));
    // Unknown frame type (byte 4 = 0x7F).
    std::vector<uint8_t> bad_type = wire;
    bad_type[4] = 0x7F;
    CHECK(!DecodeRelayFrame(bad_type.data(), bad_type.size(), out, consumed));
    // Absurd declared length must be rejected, not trusted for allocation.
    std::vector<uint8_t> bad_len = wire;
    bad_len[5] = 0xFF;
    bad_len[6] = 0xFF;
    bad_len[7] = 0xFF;
    bad_len[8] = 0x7F;
    CHECK(!DecodeRelayFrame(bad_len.data(), bad_len.size(), out, consumed));
    // Null pointer with a non-zero size.
    CHECK(!DecodeRelayFrame(nullptr, wire.size(), out, consumed));
}

RTSC_TEST(relay_frame_encode_rejects_oversize_payload) {
    RelayFrame frame;
    frame.session_id = 1;
    frame.type = FrameType::kData;
    frame.payload.assign(kMaxRelayPayloadBytes + 1, 0);
    CHECK(EncodeRelayFrame(frame).empty());
}

int main() { return ::rtsc::test::run_all("rtsc_relay_tests"); }
