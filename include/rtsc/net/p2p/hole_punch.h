#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "rtsc/net/p2p/signaling.h"
#include "rtsc/net/p2p/udp_wrapper.h"
#include "rtsc/net/p2p/stun.h"

namespace rtsc::p2p {

// Outcome of one hole-punch attempt against a single peer candidate.
enum class PunchResult {
    kUnknown,     // no attempt yet / not yet determinable
    kSent,        // punch packet dispatched to the peer candidate
    kReceived,    // a punch packet arrived from the peer (NAT pinhole open)
    kConnected,   // bidirectional exchange observed; pinhole open both ways
    kFailed,      // exhausted retries without any sign of life
};

// One punch attempt: target candidate, packet sent, response seen.
struct PunchAttempt {
    SignalingCandidate target;
    bool sent = false;
    bool received = false;
    PunchResult result = PunchResult::kUnknown;
    unsigned attempt_number = 0;
    bool predictive = false;   // port-prediction candidate (low confidence)
    bool confirmed = false;    // upgraded to confirmed when punch succeeds on it
};

// Injection seam: the datagram socket used for punching and heartbeats. Tests
// substitute a scripted socket; production wires a real UDP socket bound to a
// local port and connected to nothing (send-to-any).
class PunchSocket {
  public:
    virtual ~PunchSocket() = default;

    // Sends one datagram to `to`. Returns false on immediate send error.
    virtual bool SendTo(const UdpEndpoint& to, const uint8_t* data,
                        size_t size) = 0;

    // Bounded receive: >0 bytes read, 0 when no datagram within the bound,
    // <0 on socket error. Fills `from` with the sender endpoint.
    virtual int ReceiveFrom(uint8_t* buf, size_t size,
                            UdpEndpoint& from) = 0;

    virtual void Close() = 0;
    virtual UdpEndpoint local_endpoint() const = 0;
};

// The hole-punch engine: two endpoints simultaneously send UDP punch packets
// to each other's public candidates (simultaneous-send / first-send-then-receive),
// then keep the NAT pinhole open with heartbeats until the session reports
// Connected. Every seam (socket, clock, session callback) is injectable so the
// timing state machine is fully testable without real sockets or threads.
//
// The NAT type judgment (from ClassifyNat) tells the engine how aggressive the
// retry schedule should be: symmetric NATs get more attempts with longer
// backoff because the mapped endpoint is per-destination.
class HolePunch {
  public:
    using ClockNow = std::function<uint64_t()>;  // monotonic milliseconds
    using OnPunchResult = std::function<void(PunchResult)>;

    struct Config {
        // How many punch packets to send per candidate before giving up.
        int max_attempts = 6;
        // Minimum gap (ms) between consecutive punch packets to one candidate.
        int min_gap_ms = 100;
        // How long (ms) to wait for a peer punch packet before declaring
        // failure for this candidate.
        int response_window_ms = 2000;
        // Heartbeat interval (ms) once a pinhole is open, to keep the NAT
        // mapping alive while the session moves to Connected.
        int heartbeat_interval_ms = 1000;
        // NAT class (from ClassifyNat): shapes the retry schedule.
        NatType nat_type = NatType::kUnknown;
    };

    HolePunch(std::unique_ptr<PunchSocket> socket, ClockNow now,
              OnPunchResult on_result, const Config& config = {});

    HolePunch(const HolePunch&) = delete;
    HolePunch& operator=(const HolePunch&) = delete;

    // One bounded unit of work. Call repeatedly (driven by the caller's loop)
    // until IsDone() returns true. Each call sends at most one punch packet
    // and drains at most one inbound datagram.
    void Step();

    bool IsDone() const { return done_; }
    PunchResult result() const { return result_; }

    // Feed one peer candidate discovered via signaling. The engine punches it
    // in FIFO order; the first candidate that yields kConnected wins.
    void AddPeerCandidate(const SignalingCandidate& cand);

    // Same as above, but marks the candidate as predictive (low confidence)
    // when `predictive` is true. A successful punch upgrades it to confirmed.
    void AddPeerCandidate(const SignalingCandidate& cand, bool predictive);

    // Local endpoint (for logging / signaling submission).
    UdpEndpoint local_endpoint() const { return socket_->local_endpoint(); }

    // Current attempt being worked on (for test introspection).
    const PunchAttempt* current_attempt() const {
        return current_ >= 0 ? &attempts_.at(static_cast<size_t>(current_))
                             : nullptr;
    }
    const std::vector<PunchAttempt>& attempts() const { return attempts_; }

  private:
    enum class Phase { kIdle, kPunching, kHeartbeating, kDone };

    void SendPunch(const SignalingCandidate& cand);
    void TickHeartbeat(uint64_t now_ms);
    void Mark(PunchResult r);

    std::unique_ptr<PunchSocket> socket_;
    ClockNow now_;
    OnPunchResult on_result_;
    Config config_;

    Phase phase_ = Phase::kIdle;
    PunchResult result_ = PunchResult::kUnknown;
    bool done_ = false;

    std::vector<SignalingCandidate> peer_candidates_;
    size_t candidate_index_ = 0;   // next candidate to start punching
    std::vector<PunchAttempt> attempts_;
    std::ptrdiff_t current_ = -1;  // index into attempts_ of the active attempt
    std::vector<bool> candidate_predictive_;  // per-candidate prediction flag

    uint64_t last_send_ms_ = 0;   // last punch send time (for min_gap_ms)
    uint64_t candidate_start_ms_ = 0;  // when this candidate's window opened
    uint64_t last_heartbeat_ms_ = 0;
    unsigned sends_this_candidate_ = 0;
};

}  // namespace rtsc::p2p
