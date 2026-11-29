#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rtsc::p2p {

// One exchangeable candidate: either a local STUN-mapped public endpoint
// (from DiscoverPublicEndpoint) or a relay endpoint (host:port) offered by
// the public signaling server. Pure data, no behavior.
struct SignalingCandidate {
    enum class Kind : uint8_t { kStun, kRelay };

    Kind kind = Kind::kStun;
    std::string host;   // dotted IPv4 / hostname for relay candidates
    uint16_t port = 0;
    std::string session_id;   // will be set by SignalExchange from context
    std::string peer_id;      // the peer this candidate is for (opaque)

    bool operator==(const SignalingCandidate& o) const {
        return kind == o.kind && host == o.host && port == o.port &&
               session_id == o.session_id && peer_id == o.peer_id;
    }
    bool operator!=(const SignalingCandidate& o) const {
        return !(*this == o);
    }
};

// Injection seam: the public signaling server transport. Tests substitute a
// mock; production wires a real HTTP/UDP client. All operations are blocking
// and bounded; the seam never blocks forever.
struct SignalTransport {
    virtual ~SignalTransport() = default;

    // Publish this endpoint's candidate under `session_id`. Returns false with
    // `error` set when the server rejects it (duplicate session, malformed
    // candidate, length limit exceeded).
    virtual bool SubmitCandidate(const SignalingCandidate& cand,
                                 std::string& error) = 0;

    // Pull all candidates published by the peer under `session_id`. Returns
    // false with `error` set when unavailable; fills `out` (may be empty when
    // the peer has not published yet).
    virtual bool PullPeerCandidates(const std::string& session_id,
                                    std::vector<SignalingCandidate>& out,
                                    std::string& error) = 0;
};

// The signaling exchange: submit our candidate and pull the peer's. Stateless
// apart from the injected transport; every method takes the session id so a
// single transport can multiplex many concurrent exchanges.
class SignalExchange {
  public:
    explicit SignalExchange(SignalTransport* transport)
        : transport_(transport) {}

    SignalExchange(const SignalExchange&) = delete;
    SignalExchange& operator=(const SignalExchange&) = delete;

    // Publish our local STUN-mapped candidate (kind == kStun). Validates the
    // candidate (non-empty session id, non-empty host, port in 1..65535,
    // candidate text under kMaxCandidateTextBytes) before touching the wire.
    bool SubmitOurCandidate(const std::string& session_id,
                            const std::string& our_host,
                            uint16_t our_port,
                            std::string& error);

    // Pull candidates the peer published under `session_id`. Fills `out`.
    bool PullPeerCandidates(const std::string& session_id,
                            std::vector<SignalingCandidate>& out,
                            std::string& error);

    // Pull and return the single best (first) peer candidate, or false when
    // none is available yet.
    bool PullBestPeerCandidate(const std::string& session_id,
                               SignalingCandidate& out,
                               std::string& error);

    SignalTransport* transport() const { return transport_; }

  private:
    bool ValidateCandidate(const SignalingCandidate& c,
                           std::string& error) const;

    static constexpr size_t kMaxCandidateTextBytes = 256;

    SignalTransport* transport_;
};

}  // namespace rtsc::p2p
