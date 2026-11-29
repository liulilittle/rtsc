// Server relay foundation (批780). Cross-NAT/public relaying is a server-side
// byte-pump: a RelaySession joins two net::Transport streams and copies bytes
// both ways. Every seam (transport, scheduling, time) is injectable, so the
// logic is tested without sockets or spawned threads.

#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "rtsc/net/transport.h"

namespace rtsc::relay {

// One half of a relay session. kClientToTarget copies client -> target;
// kTargetToClient copies target -> client. Both run until both sides end.
enum class Direction { kClientToTarget, kTargetToClient };

enum class RelayState {
    kActive,  // forwarding
    kClosed,  // both directions saw orderly EOF; transports closed
    kError,   // a read/write failed; transports closed
};

enum class StepResult {
    kProgress,  // bytes moved this step
    kIdle,      // source silent (kReadTimeout); nothing moved
    kDone,      // this direction reached orderly EOF
    kClosed,    // session already closed/errored
    kError,     // a transport failed this step
};

struct RelayCounters {
    uint64_t bytes_client_to_target = 0;
    uint64_t bytes_target_to_client = 0;
};

// Bidirectional relay pump over two abstract byte streams. The caller drives
// it with Step() (one bounded unit of work, no threads started) or Drain()
// (repeated Step until both directions finish or `max_steps` is reached).
//
// Backpressure: each direction holds at most `pending_cap` bytes not yet
// written; when the destination refuses a write the session fails fast and
// closes both transports instead of accumulating without bound.
// All methods are single-threaded; the caller serializes Step/Drain calls.
class RelaySession {
  public:
    explicit RelaySession(net::Transport& client, net::Transport& target,
                          size_t chunk_size = 4096,
                          size_t pending_cap = 1024u * 1024u);

    StepResult Step(Direction direction);
    void Drain(size_t max_steps = 100000);

    RelayState state() const noexcept { return state_; }
    const RelayCounters& counters() const noexcept { return counters_; }
    size_t pending(Direction direction) const noexcept;

  private:
    StepResult Fail();
    void MaybeFinish();

    net::Transport& client_;
    net::Transport& target_;
    size_t chunk_size_;
    size_t pending_cap_;
    RelayState state_ = RelayState::kActive;
    RelayCounters counters_;
    bool c2t_done_ = false;
    bool t2c_done_ = false;
    std::vector<uint8_t> pending_c2t_;
    std::vector<uint8_t> pending_t2c_;
};

// Bidirectional client-session <-> target-connection map. Duplicate ids in
// either direction are rejected without modifying the existing binding
// (state consistency). Thread-safe: every operation takes an internal mutex,
// so concurrent callers never observe a half-updated pair.
class SessionMap {
  public:
    bool Insert(uint32_t client_session_id, uint64_t target_connection);
    bool FindByClient(uint32_t client_session_id, uint64_t& target) const;
    bool FindByTarget(uint64_t target_connection, uint32_t& client) const;
    bool EraseByClient(uint32_t client_session_id);
    bool EraseByTarget(uint64_t target_connection);
    size_t size() const;

  private:
    mutable std::mutex mutex_;
    std::unordered_map<uint32_t, uint64_t> by_client_;
    std::unordered_map<uint64_t, uint32_t> by_target_;
};

// Idle-timeout predicate over monotonic millisecond timestamps. Subtraction
// saturates at zero (a backwards/saturated clock never times out). A session
// is timed out when (now - last_activity) >= threshold; equality times out.
bool IsIdleTimedOut(uint64_t last_activity_ms, uint64_t now_ms,
                    uint64_t threshold_ms);

// ---------------------------------------------------------------------------
// Draft relay frame format (documentation + pure codec).
//
// All integer fields are little-endian. A frame is a fixed 9-byte header
// followed by `length` payload bytes:
//
//   offset  size  field
//   0       4     session_id   uint32, relay session identifier
//   4       1     type         uint8, one of FrameType
//   5       4     length       uint32, payload byte count (LE)
//   9       N     payload      N = length bytes
//
// This is a transport-agnostic framing for the server-relay control/data
// plane; it is not RDGSP and is not wire-compatible with the RD Gateway.
// Decode validates the type, bounds length by kMaxRelayPayloadBytes, and
// rejects truncation; it never trusts length for allocation.
// ---------------------------------------------------------------------------

enum class FrameType : uint8_t {
    kData = 0,
    kConnect = 1,
    kDisconnect = 2,
    kKeepalive = 3,
    kAuth = 4,
};

constexpr size_t kRelayHeaderSize = 9;
constexpr uint32_t kMaxRelayPayloadBytes = 16u * 1024u * 1024u;

struct RelayFrame {
    uint32_t session_id = 0;
    FrameType type = FrameType::kData;
    std::vector<uint8_t> payload;
};

// Returns an empty vector when the payload exceeds kMaxRelayPayloadBytes.
std::vector<uint8_t> EncodeRelayFrame(const RelayFrame& frame);

// On success fills `out`, sets `consumed = kRelayHeaderSize + payload.size()`,
// and returns true. Rejects null data, truncated headers/payloads, unknown
// types, and lengths above kMaxRelayPayloadBytes.
bool DecodeRelayFrame(const uint8_t* data, size_t size, RelayFrame& out,
                      size_t& consumed);

}  // namespace rtsc::relay
