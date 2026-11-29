#include "rtsc/net/relay/relay.h"

#include <algorithm>
#include <utility>

namespace rtsc::relay {

RelaySession::RelaySession(net::Transport& client, net::Transport& target,
                           size_t chunk_size, size_t pending_cap)
    : client_(client),
      target_(target),
      chunk_size_(chunk_size == 0 ? 1 : chunk_size),
      pending_cap_(pending_cap) {}

void RelaySession::MaybeFinish() {
    if (state_ == RelayState::kActive && c2t_done_ && t2c_done_) {
        client_.Close();
        target_.Close();
        state_ = RelayState::kClosed;
    }
}

StepResult RelaySession::Fail() {
    client_.Close();
    target_.Close();
    state_ = RelayState::kError;
    return StepResult::kError;
}

size_t RelaySession::pending(Direction direction) const noexcept {
    return direction == Direction::kClientToTarget ? pending_c2t_.size()
                                                   : pending_t2c_.size();
}

StepResult RelaySession::Step(Direction direction) {
    if (state_ != RelayState::kActive) return StepResult::kClosed;

    net::Transport& src =
        direction == Direction::kClientToTarget ? client_ : target_;
    net::Transport& dst =
        direction == Direction::kClientToTarget ? target_ : client_;
    std::vector<uint8_t>& pending =
        direction == Direction::kClientToTarget ? pending_c2t_ : pending_t2c_;
    uint64_t& bytes =
        direction == Direction::kClientToTarget ? counters_.bytes_client_to_target
                                                : counters_.bytes_target_to_client;
    bool& done =
        direction == Direction::kClientToTarget ? c2t_done_ : t2c_done_;

    if (done) return StepResult::kDone;

    // Flush bytes left over from a prior step before reading more, so a silent
    // destination applies backpressure instead of letting pending grow.
    if (!pending.empty()) {
        if (!dst.Write(pending.data(), pending.size())) return Fail();
        bytes += pending.size();
        pending.clear();
    }

    std::vector<uint8_t> chunk(chunk_size_);
    const int n = src.Read(chunk.data(), chunk.size());
    if (n == net::kReadTimeout) return StepResult::kIdle;
    if (n == 0) {
        done = true;
        MaybeFinish();
        return StepResult::kDone;
    }
    if (n < 0) return Fail();

    const size_t got = static_cast<size_t>(n);
    if (pending.size() + got > pending_cap_) {
        // Destination cannot keep up; fail fast rather than buffer without
        // bound. `pending` stays at its pre-read size.
        return Fail();
    }
    chunk.resize(got);
    if (!dst.Write(chunk.data(), chunk.size())) return Fail();
    bytes += got;
    return StepResult::kProgress;
}

void RelaySession::Drain(size_t max_steps) {
    size_t steps = 0;
    while (state_ == RelayState::kActive && steps < max_steps) {
        // Step() returns immediately for a direction that already saw EOF, so
        // stepping both each turn is cheap and ensures the other side still
        // drains once one side finishes.
        Step(Direction::kClientToTarget);
        ++steps;
        if (state_ != RelayState::kActive) break;
        Step(Direction::kTargetToClient);
        ++steps;
    }
}

bool SessionMap::Insert(uint32_t client_session_id, uint64_t target_connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (by_client_.find(client_session_id) != by_client_.end()) return false;
    if (by_target_.find(target_connection) != by_target_.end()) return false;
    by_client_.emplace(client_session_id, target_connection);
    by_target_.emplace(target_connection, client_session_id);
    return true;
}

bool SessionMap::FindByClient(uint32_t client_session_id, uint64_t& target) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = by_client_.find(client_session_id);
    if (it == by_client_.end()) return false;
    target = it->second;
    return true;
}

bool SessionMap::FindByTarget(uint64_t target_connection, uint32_t& client) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = by_target_.find(target_connection);
    if (it == by_target_.end()) return false;
    client = it->second;
    return true;
}

bool SessionMap::EraseByClient(uint32_t client_session_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = by_client_.find(client_session_id);
    if (it == by_client_.end()) return false;
    by_target_.erase(it->second);
    by_client_.erase(it);
    return true;
}

bool SessionMap::EraseByTarget(uint64_t target_connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = by_target_.find(target_connection);
    if (it == by_target_.end()) return false;
    by_client_.erase(it->second);
    by_target_.erase(it);
    return true;
}

size_t SessionMap::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return by_client_.size();
}

bool IsIdleTimedOut(uint64_t last_activity_ms, uint64_t now_ms,
                    uint64_t threshold_ms) {
    if (now_ms < last_activity_ms) return false;
    return (now_ms - last_activity_ms) >= threshold_ms;
}

std::vector<uint8_t> EncodeRelayFrame(const RelayFrame& frame) {
    if (frame.payload.size() > kMaxRelayPayloadBytes) return {};
    const uint32_t length = static_cast<uint32_t>(frame.payload.size());
    std::vector<uint8_t> wire;
    wire.reserve(kRelayHeaderSize + frame.payload.size());
    for (int i = 0; i < 4; ++i) {
        wire.push_back(static_cast<uint8_t>(frame.session_id >> (8 * i)));
    }
    wire.push_back(static_cast<uint8_t>(frame.type));
    for (int i = 0; i < 4; ++i) {
        wire.push_back(static_cast<uint8_t>(length >> (8 * i)));
    }
    wire.insert(wire.end(), frame.payload.begin(), frame.payload.end());
    return wire;
}

bool DecodeRelayFrame(const uint8_t* data, size_t size, RelayFrame& out,
                      size_t& consumed) {
    if (data == nullptr || size < kRelayHeaderSize) return false;

    uint32_t session_id = 0;
    for (int i = 0; i < 4; ++i) {
        session_id |= static_cast<uint32_t>(data[i]) << (8 * i);
    }
    const uint8_t type_byte = data[4];
    if (type_byte > static_cast<uint8_t>(FrameType::kAuth)) return false;

    uint32_t length = 0;
    for (int i = 0; i < 4; ++i) {
        length |= static_cast<uint32_t>(data[5 + i]) << (8 * i);
    }
    if (length > kMaxRelayPayloadBytes) return false;
    if (size - kRelayHeaderSize < static_cast<size_t>(length)) return false;

    out.session_id = session_id;
    out.type = static_cast<FrameType>(type_byte);
    out.payload.assign(data + kRelayHeaderSize,
                       data + kRelayHeaderSize + length);
    consumed = kRelayHeaderSize + static_cast<size_t>(length);
    return true;
}

}  // namespace rtsc::relay
