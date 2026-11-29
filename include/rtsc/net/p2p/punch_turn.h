#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/net/p2p/hole_punch.h"
#include "rtsc/net/p2p/signaling.h"
#include "rtsc/net/p2p/session.h"
#include "rtsc/net/p2p/stun.h"
#include "rtsc/net/p2p/udp_wrapper.h"
#include "rtsc/net/transport.h"

namespace rtsc::p2p {

// Status of the punch-turn coordinator.
enum class PunchTurnStatus {
    kIdle,        // not started
    kGathering,   // discovering STUN candidates
    kSignaling,   // exchanging candidates via SignalExchange
    kPunching,    // hole-punch attempts in progress
    kRelaying,    // TURN relay fallback active
    kConnected,   // a path (punch or relay) is established
    kFailed,      // both punch and relay exhausted
};

// Injection seam for opening a TURN relay transport. Production wires to
// OpenRelayTransport (net::ConnectTcp); tests substitute a scripted factory.
class RelayTransportFactory {
public:
    virtual ~RelayTransportFactory() = default;

    // Opens a relay transport to `relay_host:relay_port`, sends a CONNECT frame
    // naming `target_host:target_port`, and returns the transport positioned at
    // the start of the relayed byte stream. Returns nullptr with `error` set on
    // failure.
    virtual std::unique_ptr<net::Transport> Open(
        const std::string& relay_host, uint16_t relay_port,
        const std::string& target_host, uint16_t target_port,
        uint32_t session_id, std::string& error) = 0;
};

struct PunchTurnConfig {
    // Hole-punch timing (per side).
    HolePunch::Config punch;
    // Relay (TURN) fallback endpoint.
    std::string relay_host;
    uint16_t relay_port = 0;
    // Target that the relay should connect to (the peer's listener).
    std::string target_host;
    uint16_t target_port = 0;
    uint32_t session_id = 0;
    // NAT class (from ClassifyNat): symmetric => more attempts + longer backoff.
    NatType nat_type = NatType::kUnknown;
    // When true, skip punching and go straight to relay (tests the fallback).
    bool prefer_relay = false;
    // Symmetric NAT port prediction: when nat_type == kSymmetric and
    // prediction_offset > 0, generate predicted candidates at peer port
    // ±1..±offset and add them to the punch list as predictive (low
    // confidence). A successful punch upgrades a predictive candidate to
    // confirmed. 0 disables prediction.
    int prediction_offset = 0;
    // Extra backoff (ms) applied before trying each predictive candidate,
    // so confirmed (STUN-derived) candidates are tried first.
    int prediction_backoff_ms = 500;
    // Peer candidates (primary first). Tests set this directly; production
    // fills it from signaling. Symmetric-NAT prediction adds predicted ports
    // ±offset around the primary port.
    std::vector<SignalingCandidate> peer_candidates;
};

// PunchTurn coordinates two P2PSession endpoints through gathering, signaling,
// punching, and (on failure or symmetric NAT) TURN relay fallback. Punching and
// relay are attempted in parallel; whichever path connects first wins. All seams
// (sockets, signal transport, clock, relay factory) are injectable so the timing
// state machine is fully testable without real sockets, threads, or network.
//
// Two endpoints (local and peer) each publish a STUN-mapped candidate, exchange
// candidates via their SignalTransport, then run HolePunch simultaneously. If
// punching exhausts (or nat_type == kSymmetric), the coordinator falls back to
// opening a relay transport via OpenRelayTransport.
//
// Socket ownership: PunchTurn owns both PunchSockets and exposes them (non-
// owning) via local_socket()/peer_socket() so the test can cross-deliver punch
// frames between the two endpoints externally, modeling simultaneous NAT
// traversal without real sockets or threads.
class PunchTurn {
public:
    PunchTurn(std::unique_ptr<PunchSocket> local_socket,
              std::unique_ptr<PunchSocket> peer_socket,
              SignalTransport* local_signal, SignalTransport* peer_signal,
              RelayTransportFactory* relay_factory,
              std::function<uint64_t()> now,
              const PunchTurnConfig& config);

    ~PunchTurn();

    PunchTurn(const PunchTurn&) = delete;
    PunchTurn& operator=(const PunchTurn&) = delete;

    // One bounded unit of work. Call repeatedly until IsDone(). Each call
    // advances at most one phase on one side.
    void Step();

    bool IsDone() const {
        return status_ == PunchTurnStatus::kConnected ||
               status_ == PunchTurnStatus::kFailed ||
               (status_ == PunchTurnStatus::kRelaying && relay_transport_);
    }

    PunchTurnStatus status() const { return status_; }
    const std::string& error() const { return error_; }

    // The connected transport once IsDone() and status() == kConnected.
    // Returns nullptr when the path is punch-based (no byte transport) or on
    // failure. For relay-based connections this is the OpenRelayTransport
    // result; callers can then layer UdpTransport on top for reliable byte
    // streaming.
    std::unique_ptr<net::Transport> TakeConnectedTransport();

    // Introspection.
    const std::vector<SignalingCandidate>& local_candidates() const {
        return local_candidates_;
    }
    const std::vector<SignalingCandidate>& peer_candidates() const {
        return peer_candidates_;
    }
    const PunchAttempt* local_current_attempt() const;
    const PunchAttempt* peer_current_attempt() const;

    // The owned punch sockets (non-owning access). The test may cross-deliver
    // datagrams between them between Step() calls to simulate simultaneous NAT
    // traversal.
    PunchSocket* local_socket() const { return local_socket_.get(); }
    PunchSocket* peer_socket() const { return peer_socket_.get(); }

    // The local peer's STUN-mapped candidate (published to signaling).
    void set_local_candidate(const SignalingCandidate& c) { local_cand_ = c; }
    void set_peer_candidate(const SignalingCandidate& c) { peer_cand_ = c; }

private:
    void Mark(PunchTurnStatus s);

    std::unique_ptr<PunchSocket> local_socket_;
    std::unique_ptr<PunchSocket> peer_socket_;
    SignalTransport* local_signal_;
    SignalTransport* peer_signal_;
    RelayTransportFactory* relay_factory_;
    std::function<uint64_t()> now_;
    PunchTurnConfig config_;

    PunchTurnStatus status_ = PunchTurnStatus::kIdle;
    std::string error_;

    SignalingCandidate local_cand_;
    SignalingCandidate peer_cand_;
    std::vector<SignalingCandidate> local_candidates_;
    std::vector<SignalingCandidate> peer_candidates_;
    bool local_submitted_ = false;
    bool peer_pulled_ = false;

    // One punch engine per side, each punching the other's candidate.
    std::unique_ptr<HolePunch> local_punch_;
    std::unique_ptr<HolePunch> peer_punch_;

    // Relay fallback.
    std::unique_ptr<net::Transport> relay_transport_;
    bool relay_started_ = false;
    bool relay_opened_ = false;

    uint64_t last_step_ms_ = 0;
};

// Builds the symmetric-NAT port-prediction candidate list: primary first,
// then predicted ports ±1..±offset (clamped to 1..65535). Used by tests to
// inspect prediction output without constructing a PunchTurn.
std::vector<SignalingCandidate> BuildPredictionCandidates(
    const SignalingCandidate& peer, int offset);

}  // namespace rtsc::p2p
