// P2P two-ended hole punching + TURN relay fallback (批787).
//
// Coordinates two P2PSession endpoints through gathering, signaling,
// simultaneous hole punching, and (on punch failure or symmetric NAT) TURN
// relay fallback. Punching and relay are attempted in parallel; whichever path
// connects first wins. All seams (sockets, signal transport, clock, relay
// factory) are injectable so the timing state machine is fully testable without
// real sockets, threads, or network.
//
// Symmetric NAT port prediction: when nat_type == kSymmetric and
// prediction_offset > 0, predicted candidates at peer_port ±1..±offset are
// added to the punch list as predictive (low confidence). A successful punch
// upgrades a predictive candidate to confirmed. Predicted ports are clamped to
// 1..65535; out-of-range offsets are skipped.

#include "rtsc/net/p2p/punch_turn.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace rtsc::p2p {

namespace {

std::string SessionIdString(uint32_t session_id) {
    if (session_id != 0) return std::to_string(session_id);
    return "p2p-session";
}

}  // namespace

// Builds the symmetric-NAT port-prediction candidate list: primary first,
// then predicted ports ±1..±offset (clamped to 1..65535). Used by tests to
// inspect prediction output without constructing a PunchTurn.
std::vector<SignalingCandidate> BuildPredictionCandidates(
    const SignalingCandidate& peer, int offset) {
    std::vector<SignalingCandidate> out;
    out.push_back(peer);  // primary, confirmed
    if (offset <= 0) return out;
    for (int d = 1; d <= offset; ++d) {
        for (int sign : {-1, 1}) {
            int p = static_cast<int>(peer.port) + sign * d;
            if (p < 1 || p > 65535) continue;
            SignalingCandidate c = peer;
            c.port = static_cast<uint16_t>(p);
            c.kind = SignalingCandidate::Kind::kStun;
            out.push_back(c);
        }
    }
    return out;
}

// Returns the full punch candidate list for `primary`: just the primary
// unless symmetric-NAT prediction is enabled, in which case predicted ports
// ±offset are appended after the primary.
std::vector<SignalingCandidate> BuildCandidateList(
    const SignalingCandidate& primary, const PunchTurnConfig& cfg) {
    std::vector<SignalingCandidate> out;
    out.push_back(primary);
    if (cfg.nat_type == NatType::kSymmetric && cfg.prediction_offset > 0) {
        auto preds = BuildPredictionCandidates(primary, cfg.prediction_offset);
        for (size_t i = 1; i < preds.size(); ++i) out.push_back(preds[i]);
    }
    return out;
}

// A non-owning bridge socket that wraps a real PunchSocket for HolePunch.
// PunchTurn retains ownership of the real sockets; the bridge merely forwards
// SendTo/ReceiveFrom/local_endpoint to them. Tests cross-deliver frames between
// the two real sockets externally between Step() calls.
class BridgeSocket : public PunchSocket {
 public:
    explicit BridgeSocket(PunchSocket& real) : real_(real) {}

    bool SendTo(const UdpEndpoint& to, const uint8_t* data,
                size_t size) override {
        return real_.SendTo(to, data, size);
    }
    int ReceiveFrom(uint8_t* buf, size_t size, UdpEndpoint& from) override {
        return real_.ReceiveFrom(buf, size, from);
    }
    void Close() override { real_.Close(); }
    UdpEndpoint local_endpoint() const override { return real_.local_endpoint(); }

 private:
    PunchSocket& real_;
};

PunchTurn::PunchTurn(std::unique_ptr<PunchSocket> local_socket,
                     std::unique_ptr<PunchSocket> peer_socket,
                     SignalTransport* local_signal,
                     SignalTransport* peer_signal,
                     RelayTransportFactory* relay_factory,
                     std::function<uint64_t()> now,
                     const PunchTurnConfig& config)
    : local_socket_(std::move(local_socket)),
      peer_socket_(std::move(peer_socket)),
      local_signal_(local_signal),
      peer_signal_(peer_signal),
      relay_factory_(relay_factory),
      now_(std::move(now)),
      config_(config) {
    if (config_.punch.max_attempts <= 0) config_.punch.max_attempts = 1;
    if (config_.punch.min_gap_ms < 0) config_.punch.min_gap_ms = 0;
    if (config_.punch.response_window_ms <= 0)
        config_.punch.response_window_ms = 1000;
    if (config_.punch.heartbeat_interval_ms <= 0)
        config_.punch.heartbeat_interval_ms = 1000;
}

PunchTurn::~PunchTurn() = default;

void PunchTurn::Mark(PunchTurnStatus s) {
    status_ = s;
    last_step_ms_ = now_();
}

void PunchTurn::Step() {
    if (IsDone()) return;

    switch (status_) {
        case PunchTurnStatus::kIdle:
            Mark(PunchTurnStatus::kGathering);
            break;

        case PunchTurnStatus::kGathering: {
            // Publish our local STUN-mapped candidate via the local signal
            // exchange. One shot; move to signaling once accepted.
            if (!local_submitted_) {
                std::string error;
                SignalExchange ex(local_signal_);
                (void)ex.SubmitOurCandidate(
                    SessionIdString(config_.session_id),
                    local_cand_.host, local_cand_.port, error);
                local_submitted_ = true;
            }
            Mark(PunchTurnStatus::kSignaling);
            break;
        }

        case PunchTurnStatus::kSignaling: {
            // Pull the peer's candidate(s) via the peer signal exchange.
            if (!peer_pulled_) {
                std::string error;
                SignalExchange ex(peer_signal_);
                std::vector<SignalingCandidate> cands;
                (void)ex.PullPeerCandidates(
                    SessionIdString(config_.session_id), cands, error);
                for (const auto& c : cands) peer_candidates_.push_back(c);
                if (peer_cand_.host.empty() && !cands.empty()) {
                    peer_cand_ = cands.front();
                }
                peer_pulled_ = true;
            }
            Mark(PunchTurnStatus::kPunching);
            break;
        }

        case PunchTurnStatus::kPunching: {
            // prefer_relay: skip punching entirely, go to relay fallback.
            // Symmetric NAT still punches (with port predictions) while opening
            // the relay in parallel; whichever path connects first wins.
            if (config_.prefer_relay) {
                Mark(PunchTurnStatus::kRelaying);
                break;
            }

            // Start the punch engines on first entry. Each engine punches the
            // other side's candidate(s) via a non-owning bridge socket;
            // PunchTurn retains socket ownership so tests can cross-deliver
            // externally. Symmetric-NAT prediction appends ±offset ports as
            // predictive (low-confidence) candidates after the primary.
            if (!local_punch_ && !peer_cand_.host.empty()) {
                auto lp = std::make_unique<HolePunch>(
                    std::make_unique<BridgeSocket>(*local_socket_),
                    now_, nullptr, config_.punch);
                for (auto& c : BuildCandidateList(peer_cand_, config_)) {
                    c.session_id = SessionIdString(config_.session_id);
                    bool predictive = (c.port != peer_cand_.port);
                    lp->AddPeerCandidate(c, predictive);
                }
                local_punch_ = std::move(lp);
            }
            if (!peer_punch_ && !local_cand_.host.empty()) {
                auto pp = std::make_unique<HolePunch>(
                    std::make_unique<BridgeSocket>(*peer_socket_),
                    now_, nullptr, config_.punch);
                for (auto& c : BuildCandidateList(local_cand_, config_)) {
                    c.session_id = SessionIdString(config_.session_id);
                    bool predictive = (c.port != local_cand_.port);
                    pp->AddPeerCandidate(c, predictive);
                }
                peer_punch_ = std::move(pp);
            }

            if (config_.nat_type == NatType::kSymmetric &&
                !relay_started_ && !relay_transport_) {
                relay_started_ = true;
                std::string error;
                relay_transport_ = relay_factory_->Open(
                    config_.relay_host, config_.relay_port,
                    config_.target_host, config_.target_port,
                    config_.session_id, error);
                if (relay_transport_) {
                    Mark(PunchTurnStatus::kRelaying);
                    break;
                }
                // Relay failed to open; continue punching predictions.
            }

            // Step both punch engines (at most one packet + one datagram each).
            bool punch_connected = false;
            if (local_punch_) {
                local_punch_->Step();
                if (local_punch_->result() == PunchResult::kConnected)
                    punch_connected = true;
            }
            if (peer_punch_) {
                peer_punch_->Step();
                if (peer_punch_->result() == PunchResult::kConnected)
                    punch_connected = true;
            }

            // Either side connected => punch path established.
            if (punch_connected) {
                Mark(PunchTurnStatus::kConnected);
                break;
            }

            // Both punch engines exhausted without success.
            bool local_done = !local_punch_ || local_punch_->IsDone();
            bool peer_done = !peer_punch_ || peer_punch_->IsDone();
            if (local_done && peer_done) {
                if (config_.nat_type == NatType::kSymmetric) {
                    // Relay was attempted in parallel above.
                    if (relay_transport_) {
                        Mark(PunchTurnStatus::kRelaying);
                    } else {
                        error_ = "punch and relay both exhausted";
                        Mark(PunchTurnStatus::kFailed);
                    }
                } else {
                    // Non-symmetric NAT: sequential TURN relay fallback.
                    Mark(PunchTurnStatus::kRelaying);
                }
            }
            break;
        }

        case PunchTurnStatus::kRelaying: {
            if (!relay_started_) {
                relay_started_ = true;
                std::string error;
                relay_transport_ = relay_factory_->Open(
                    config_.relay_host, config_.relay_port,
                    config_.target_host, config_.target_port,
                    config_.session_id, error);
                if (relay_transport_) {
                    Mark(PunchTurnStatus::kRelaying);
                } else {
                    error_ = std::move(error);
                    Mark(PunchTurnStatus::kFailed);
                }
            }
            break;
        }

        case PunchTurnStatus::kConnected:
        case PunchTurnStatus::kFailed:
            break;
    }
}

const PunchAttempt* PunchTurn::local_current_attempt() const {
    return local_punch_ ? local_punch_->current_attempt() : nullptr;
}

const PunchAttempt* PunchTurn::peer_current_attempt() const {
    return peer_punch_ ? peer_punch_->current_attempt() : nullptr;
}

std::unique_ptr<net::Transport> PunchTurn::TakeConnectedTransport() {
    return std::move(relay_transport_);
}

}  // namespace rtsc::p2p
