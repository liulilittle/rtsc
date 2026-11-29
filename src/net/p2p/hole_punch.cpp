#include "rtsc/net/p2p/hole_punch.h"

#include <algorithm>
#include <cstring>

namespace rtsc::p2p {

namespace {

// Magic cookie stamped on every punch/heartbeat datagram so the peer can
// distinguish them from unrelated UDP traffic on the same port.
inline constexpr uint32_t kPunchMagic = 0x52545343u;  // "RTSC"

std::vector<uint8_t> MakePunchFrame() {
    std::vector<uint8_t> f(4);
    f[0] = static_cast<uint8_t>(kPunchMagic >> 24);
    f[1] = static_cast<uint8_t>(kPunchMagic >> 16);
    f[2] = static_cast<uint8_t>(kPunchMagic >> 8);
    f[3] = static_cast<uint8_t>(kPunchMagic);
    return f;
}

bool IsPunchFrame(const uint8_t* data, size_t size) {
    return size >= 4 &&
           static_cast<uint32_t>((static_cast<uint32_t>(data[0]) << 24) |
                                 (static_cast<uint32_t>(data[1]) << 16) |
                                 (static_cast<uint32_t>(data[2]) << 8) |
                                 static_cast<uint32_t>(data[3])) == kPunchMagic;
}

}  // namespace

HolePunch::HolePunch(std::unique_ptr<PunchSocket> socket, ClockNow now,
                     OnPunchResult on_result, const Config& config)
    : socket_(std::move(socket)),
      now_(std::move(now)),
      on_result_(std::move(on_result)),
      config_(config) {
    if (config_.max_attempts <= 0) config_.max_attempts = 1;
    if (config_.min_gap_ms < 0) config_.min_gap_ms = 0;
    if (config_.response_window_ms <= 0) config_.response_window_ms = 1000;
    if (config_.heartbeat_interval_ms <= 0)
        config_.heartbeat_interval_ms = 1000;
}

void HolePunch::AddPeerCandidate(const SignalingCandidate& cand) {
    AddPeerCandidate(cand, false);
}

void HolePunch::AddPeerCandidate(const SignalingCandidate& cand,
                                 bool predictive) {
    peer_candidates_.push_back(cand);
    candidate_predictive_.push_back(predictive);
}

void HolePunch::SendPunch(const SignalingCandidate& cand) {
    UdpEndpoint to;
    to.host = cand.host;
    to.port = cand.port;
    const std::vector<uint8_t> frame = MakePunchFrame();
    socket_->SendTo(to, frame.data(), frame.size());
}

void HolePunch::TickHeartbeat(uint64_t now_ms) {
    if (last_heartbeat_ms_ == 0) last_heartbeat_ms_ = now_ms;
    if (now_ms - last_heartbeat_ms_ >=
        static_cast<uint64_t>(config_.heartbeat_interval_ms)) {
        // Heartbeat goes to the candidate we last punched (keeps that pinhole
        // open). If nothing was punched yet there is nothing to keep open.
        if (current_ >= 0 && static_cast<size_t>(current_) < attempts_.size()) {
            const SignalingCandidate& c = attempts_[static_cast<size_t>(current_)].target;
            SendPunch(c);
        }
        last_heartbeat_ms_ = now_ms;
    }
}

void HolePunch::Mark(PunchResult r) {
    result_ = r;
    done_ = true;
    if (on_result_) on_result_(r);
}

void HolePunch::Step() {
    if (done_) return;

    const uint64_t now_ms = now_();

    // Drain at most one inbound datagram this step.
    uint8_t buf[1500];
    UdpEndpoint from;
    const int n = socket_->ReceiveFrom(buf, sizeof(buf), from);
    if (n > 0 && IsPunchFrame(buf, static_cast<size_t>(n))) {
        // A punch/heartbeat arrived from the peer: their NAT pinhole toward us
        // is open. Record it against the candidate we are currently punching
        // (if any) so the peer endpoint is validated.
        if (current_ >= 0 &&
            static_cast<size_t>(current_) < attempts_.size()) {
            PunchAttempt& a = attempts_[static_cast<size_t>(current_)];
            if (a.target.host == from.host && a.target.port == from.port) {
                a.received = true;
            }
        }
        if (phase_ == Phase::kHeartbeating) {
            // Already had a pinhole open both ways.
            Mark(PunchResult::kConnected);
            return;
        }
        // We have now received from the peer; once we have also sent to them
        // (which we did in this or a prior step) the pinhole is open both ways.
        if (current_ >= 0 &&
            static_cast<size_t>(current_) < attempts_.size() &&
            attempts_[static_cast<size_t>(current_)].sent) {
            Mark(PunchResult::kConnected);
            return;
        }
        // Otherwise note receipt and keep punching until our send is confirmed.
        result_ = PunchResult::kReceived;
        if (on_result_) on_result_(PunchResult::kReceived);
        phase_ = Phase::kHeartbeating;
        last_heartbeat_ms_ = now_ms;
        return;
    }

    // State machine.
    switch (phase_) {
        case Phase::kIdle: {
            // Advance to the next candidate that has not been exhausted.
            while (candidate_index_ < peer_candidates_.size()) {
                const SignalingCandidate& c = peer_candidates_[candidate_index_];
                PunchAttempt a;
                a.target = c;
                a.attempt_number = 0;
                a.predictive = candidate_index_ < candidate_predictive_.size() &&
                               candidate_predictive_[candidate_index_];
                attempts_.push_back(std::move(a));
                current_ = static_cast<std::ptrdiff_t>(attempts_.size()) - 1;
                candidate_start_ms_ = now_ms;
                last_send_ms_ = 0;
                sends_this_candidate_ = 0;
                phase_ = Phase::kPunching;
                break;
            }
            if (phase_ == Phase::kIdle) {
                // No candidates left and nothing succeeded.
                Mark(PunchResult::kFailed);
                return;
            }
            // Fall through to punching phase.
        }
        case Phase::kPunching: {
            PunchAttempt& a = attempts_[static_cast<size_t>(current_)];

            // Respect the minimum gap between sends to this candidate.
            if (last_send_ms_ != 0 &&
                now_ms - last_send_ms_ <
                    static_cast<uint64_t>(config_.min_gap_ms)) {
                TickHeartbeat(now_ms);
                return;
            }

            // Candidate window exhausted?
            if (now_ms - candidate_start_ms_ >=
                static_cast<uint64_t>(config_.response_window_ms)) {
                if (a.sent && a.received) {
                    Mark(PunchResult::kConnected);
                    return;
                }
                if (a.sent) {
                    // We sent but never heard back: try the next candidate.
                    ++candidate_index_;
                    if (candidate_index_ >= peer_candidates_.size()) {
                        Mark(PunchResult::kFailed);
                        return;
                    }
                    current_ = -1;
                    phase_ = Phase::kIdle;
                    TickHeartbeat(now_ms);
                    return;
                }
                if (sends_this_candidate_ <
                    static_cast<unsigned>(config_.max_attempts)) {
                    // Window not exhausted on attempts: keep punching.
                } else {
                    ++candidate_index_;
                    if (candidate_index_ >= peer_candidates_.size()) {
                        Mark(PunchResult::kFailed);
                        return;
                    }
                    current_ = -1;
                    phase_ = Phase::kIdle;
                    TickHeartbeat(now_ms);
                    return;
                }
            }

            // Send one punch packet if we still have attempts for this candidate.
            if (sends_this_candidate_ <
                static_cast<unsigned>(config_.max_attempts)) {
                SendPunch(a.target);
                a.sent = true;
                a.result = PunchResult::kSent;
                last_send_ms_ = now_ms;
                ++sends_this_candidate_;
                ++a.attempt_number;
                result_ = PunchResult::kSent;
                if (on_result_) on_result_(PunchResult::kSent);
            }
            TickHeartbeat(now_ms);
            return;
        }
        case Phase::kHeartbeating: {
            // Keep the open pinhole alive until the caller decides we are done
            // (the session reports Connected and switches to the UdpTransport).
            TickHeartbeat(now_ms);
            return;
        }
        case Phase::kDone:
            return;
    }
}

}  // namespace rtsc::p2p
