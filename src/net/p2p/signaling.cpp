#include "rtsc/net/p2p/signaling.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace rtsc::p2p {

namespace {

// Printable ASCII range used for the textual candidate encoding. Anything
// outside [0x20, 0x7E] is rejected so the candidate can safely ride JSON/HTTP
// without escaping ambiguities.
bool IsPrintableAscii(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

std::string CandidateText(const SignalingCandidate& c) {
    // Encoding: "kind:host:port" where kind is "stun" or "relay".
    std::string t = c.kind == SignalingCandidate::Kind::kStun ? "stun:" : "relay:";
    t += c.host;
    t += ":";
    t += std::to_string(c.port);
    return t;
}

}  // namespace

bool SignalExchange::ValidateCandidate(const SignalingCandidate& c,
                                       std::string& error) const {
    error.clear();
    if (c.session_id.empty()) {
        error = "candidate session id is empty";
        return false;
    }
    if (c.host.empty()) {
        error = "candidate host is empty";
        return false;
    }
    // 端口守卫：0 或超 65535 均拒绝，防止无效候选进入信令。
    if (c.port == 0 || c.port > 65535) {
        error = "candidate port out of range";
        return false;
    }
    if (!IsPrintableAscii(c.host)) {
        error = "candidate host is not printable ASCII";
        return false;
    }
    const std::string text = CandidateText(c);
    if (text.size() > kMaxCandidateTextBytes) {
        error = "candidate text exceeds " +
                std::to_string(kMaxCandidateTextBytes) + " bytes";
        return false;
    }
    return true;
}

bool SignalExchange::SubmitOurCandidate(const std::string& session_id,
                                        const std::string& our_host,
                                        uint16_t our_port,
                                        std::string& error) {
    SignalingCandidate c;
    c.kind = SignalingCandidate::Kind::kStun;
    c.host = our_host;
    c.port = our_port;
    c.session_id = session_id;
    if (!ValidateCandidate(c, error)) return false;
    return transport_->SubmitCandidate(c, error);
}

bool SignalExchange::PullPeerCandidates(const std::string& session_id,
                                        std::vector<SignalingCandidate>& out,
                                        std::string& error) {
    out.clear();
    return transport_->PullPeerCandidates(session_id, out, error);
}

bool SignalExchange::PullBestPeerCandidate(const std::string& session_id,
                                           SignalingCandidate& out,
                                           std::string& error) {
    std::vector<SignalingCandidate> cands;
    if (!PullPeerCandidates(session_id, cands, error)) return false;
    if (cands.empty()) {
        error = "no peer candidate published yet";
        return false;
    }
    out = cands.front();
    return true;
}

}  // namespace rtsc::p2p
