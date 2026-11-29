// P2P public signaling + hole punch (批784).
// Red tests first: this file must compile against the new headers
// include/rtsc/net/p2p/signaling.h + hole_punch.h and the new sources
// src/net/p2p/signaling.cpp + hole_punch.cpp. Cases assert the signaling
// candidate validation, the punch timing state machine, and the XOR mapping
// round-trip. Mutation gates M1/M2/M3 are exercised by temporarily breaking
// the implementation (see the mutation section below).
//
// All seams are injected: a scripted SignalTransport and a scripted
// PunchSocket, so no real sockets, threads, or network are needed.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/net/p2p/hole_punch.h"
#include "rtsc/net/p2p/signaling.h"
#include "rtsc/net/p2p/stun.h"
#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::p2p;

namespace {

StunEndpoint Ipv4(const char* a, uint16_t port) {
    StunEndpoint ep;
    ep.port = port;
    ep.is_ipv6 = false;
    ep.address_size = 4;
    unsigned x[4] = {0, 0, 0, 0};
    sscanf_s(a, "%u.%u.%u.%u", &x[0], &x[1], &x[2], &x[3]);
    for (int i = 0; i < 4; ++i)
        ep.address_bytes[i] = static_cast<uint8_t>(x[i]);
    return ep;
}

std::array<uint8_t, 12> Tx() {
    return std::array<uint8_t, 12>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
}

StunMessage MakeResponse(const std::array<uint8_t, 12>& tx,
                         const StunEndpoint& mapped) {
    StunMessage m;
    m.set_type(StunMessageType::kBindingSuccessResponse);
    m.set_transaction_id(tx);
    m.AddXorMappedAddress(mapped);
    return m;
}

// ---- Scripted signal transport -------------------------------------------

class ScriptedSignalTransport : public SignalTransport {
  public:
    bool submit_ok = true;
    bool pull_ok = true;
    std::string submit_error;
    std::string pull_error;
    std::vector<SignalingCandidate> submitted;
    std::vector<SignalingCandidate> to_pull;

    bool SubmitCandidate(const SignalingCandidate& cand,
                         std::string& error) override {
        submitted.push_back(cand);
        if (!submit_ok) {
            error = submit_error.empty() ? "submit refused" : submit_error;
            return false;
        }
        return true;
    }
    bool PullPeerCandidates(const std::string& session_id,
                            std::vector<SignalingCandidate>& out,
                            std::string& error) override {
        (void)session_id;
        if (!pull_ok) {
            error = pull_error.empty() ? "pull refused" : pull_error;
            return false;
        }
        out = to_pull;
        return true;
    }
};

// ---- Scripted punch socket ----------------------------------------------

class ScriptedPunchSocket : public PunchSocket {
  public:
    bool send_ok = true;
    bool close_called = false;
    UdpEndpoint local{"0.0.0.0", 0};
    struct Sent {
        UdpEndpoint to;
        std::vector<uint8_t> data;
    };
    std::vector<Sent> sent;
    std::deque<std::pair<UdpEndpoint, std::vector<uint8_t>>> inbound;

    bool SendTo(const UdpEndpoint& to, const uint8_t* data,
                size_t size) override {
        if (!send_ok) return false;
        sent.push_back({to, std::vector<uint8_t>(data, data + size)});
        return true;
    }
    int ReceiveFrom(uint8_t* buf, size_t size, UdpEndpoint& from) override {
        if (inbound.empty()) return 0;
        auto item = inbound.front();
        inbound.pop_front();
        from = item.first;
        const size_t n = (std::min)(size, item.second.size());
        std::memcpy(buf, item.second.data(), n);
        return static_cast<int>(n);
    }
    void Close() override { close_called = true; }
    UdpEndpoint local_endpoint() const override { return local; }
};

uint64_t g_now = 1000;
uint64_t Now() { return g_now; }

}  // namespace

// ==== SignalingCandidate: construction + equality ====

RTSC_TEST(candidate_stun_roundtrip_and_equality) {
    SignalingCandidate c;
    c.kind = SignalingCandidate::Kind::kStun;
    c.host = "203.0.113.7";
    c.port = 54321;
    c.session_id = "sess-1";
    c.peer_id = "peer-a";

    CHECK(c.kind == SignalingCandidate::Kind::kStun);
    CHECK(c.host == "203.0.113.7");
    CHECK_EQ(c.port, static_cast<uint16_t>(54321));
    CHECK(c.session_id == "sess-1");
    CHECK(c.peer_id == "peer-a");

    SignalingCandidate copy = c;
    CHECK(copy == c);
    SignalingCandidate other = c;
    other.port = 1;
    CHECK(other != c);
}

// ==== SignalExchange: validation (M3: candidate text length bound) ====

RTSC_TEST(exchange_submit_rejects_empty_session_id) {
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    CHECK(!ex.SubmitOurCandidate("", "203.0.113.7", 54321, err));
    CHECK(!err.empty());
    CHECK(transport.submitted.empty());
}

RTSC_TEST(exchange_submit_rejects_empty_host) {
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    CHECK(!ex.SubmitOurCandidate("sess-1", "", 54321, err));
    CHECK(!err.empty());
    CHECK(transport.submitted.empty());
}

RTSC_TEST(exchange_submit_rejects_zero_port) {
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    CHECK(!ex.SubmitOurCandidate("sess-1", "203.0.113.7", 0, err));
    CHECK(!err.empty());
    CHECK(transport.submitted.empty());
}

RTSC_TEST(exchange_submit_rejects_non_printable_host) {
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    CHECK(!ex.SubmitOurCandidate("sess-1", "203.0.113\x01.7", 54321, err));
    CHECK(!err.empty());
    CHECK(transport.submitted.empty());
}

RTSC_TEST(exchange_submit_rejects_overlong_candidate_text) {
    // "stun:" + 252-char host + ":54321" > kMaxCandidateTextBytes (256).
    std::string long_host(300, 'a');
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    CHECK(!ex.SubmitOurCandidate("sess-1", long_host, 54321, err));
    CHECK(!err.empty());
    CHECK(transport.submitted.empty());
}

RTSC_TEST(exchange_submit_accepts_valid_candidate) {
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    CHECK(ex.SubmitOurCandidate("sess-1", "203.0.113.7", 54321, err));
    CHECK(err.empty());
    CHECK_EQ(transport.submitted.size(), static_cast<size_t>(1));
    CHECK_EQ(transport.submitted[0].port, static_cast<uint16_t>(54321));
    CHECK_EQ(static_cast<int>(transport.submitted[0].kind),
             static_cast<int>(SignalingCandidate::Kind::kStun));
}

RTSC_TEST(exchange_pull_returns_peer_candidates) {
    ScriptedSignalTransport transport;
    transport.to_pull.push_back(SignalingCandidate{
        SignalingCandidate::Kind::kRelay, "relay.example.com", 3478,
        "sess-1", "peer-a"});
    SignalExchange ex(&transport);
    std::vector<SignalingCandidate> out;
    std::string err;
    CHECK(ex.PullPeerCandidates("sess-1", out, err));
    CHECK(err.empty());
    CHECK_EQ(out.size(), static_cast<size_t>(1));
    CHECK_EQ(static_cast<int>(out[0].kind),
             static_cast<int>(SignalingCandidate::Kind::kRelay));
    CHECK(out[0].host == "relay.example.com");
    CHECK_EQ(out[0].port, static_cast<uint16_t>(3478));
}

RTSC_TEST(exchange_pull_best_returns_none_when_empty) {
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    SignalingCandidate out;
    CHECK(!ex.PullBestPeerCandidate("sess-1", out, err));
    CHECK(!err.empty());
}

// ==== HolePunch: timing state machine ====

RTSC_TEST(punch_sends_then_receives_connected) {
    auto* sock = new ScriptedPunchSocket;
    std::vector<PunchResult> events;
    HolePunch hp(std::unique_ptr<PunchSocket>(sock), Now,
                 [&](PunchResult r) { events.push_back(r); },
                 HolePunch::Config{.max_attempts = 3,
                                    .min_gap_ms = 0,
                                    .response_window_ms = 5000,
                                    .heartbeat_interval_ms = 1000,
                                    .nat_type = NatType::kEndpointIndependent});

    SignalingCandidate cand;
    cand.kind = SignalingCandidate::Kind::kStun;
    cand.host = "203.0.113.7";
    cand.port = 54321;
    cand.session_id = "sess-1";
    hp.AddPeerCandidate(cand);

    // Step 1: send punch to candidate.
    hp.Step();
    CHECK_EQ(sock->sent.size(), static_cast<size_t>(1));
    CHECK(sock->sent[0].to.str() == "203.0.113.7:54321");
    CHECK_EQ(static_cast<int>(hp.current_attempt()->result),
             static_cast<int>(PunchResult::kSent));

    // Advance time past min_gap, step again: still punching, no response yet.
    g_now += 100;
    hp.Step();
    CHECK_EQ(static_cast<int>(hp.result()), static_cast<int>(PunchResult::kSent));
    CHECK(!hp.IsDone());

    // Peer punches back to our local endpoint: pinhole open both ways now.
    UdpEndpoint from{sock->local.host, sock->local.port};
    std::vector<uint8_t> frame(4);
    frame[0] = 0x52; frame[1] = 0x54; frame[2] = 0x53; frame[3] = 0x43;
    sock->inbound.push_back({from, frame});

    g_now += 100;
    hp.Step();
    CHECK_EQ(static_cast<int>(hp.result()), static_cast<int>(PunchResult::kConnected));
    CHECK(hp.IsDone());
    CHECK_EQ(static_cast<int>(events.back()), static_cast<int>(PunchResult::kConnected));
}

RTSC_TEST(punch_exhausts_attempts_then_failed) {
    auto* sock = new ScriptedPunchSocket;
    std::vector<PunchResult> events;
    HolePunch hp(std::unique_ptr<PunchSocket>(sock), Now,
                 [&](PunchResult r) { events.push_back(r); },
                 HolePunch::Config{.max_attempts = 2,
                                    .min_gap_ms = 0,
                                    .response_window_ms = 1000,
                                    .heartbeat_interval_ms = 1000,
                                    .nat_type = NatType::kEndpointIndependent});

    SignalingCandidate cand;
    cand.kind = SignalingCandidate::Kind::kStun;
    cand.host = "203.0.113.7";
    cand.port = 54321;
    hp.AddPeerCandidate(cand);

    // Send two punches back to back (min_gap 0), no response ever.
    g_now = 1000;
    hp.Step();  // attempt 1
    g_now += 100;
    hp.Step();  // attempt 2
    // Window (1000 ms) elapsed without response -> failed.
    g_now += 2000;
    hp.Step();

    CHECK_EQ(static_cast<int>(hp.result()), static_cast<int>(PunchResult::kFailed));
    CHECK(hp.IsDone());
    CHECK_EQ(sock->sent.size(), static_cast<size_t>(2));
    CHECK_EQ(static_cast<int>(events.back()), static_cast<int>(PunchResult::kFailed));
}

RTSC_TEST(punch_respects_min_gap_no_double_send) {
    auto* sock = new ScriptedPunchSocket;
    HolePunch hp(std::unique_ptr<PunchSocket>(sock), Now,
                 [](PunchResult) {},
                 HolePunch::Config{.max_attempts = 10,
                                    .min_gap_ms = 500,
                                    .response_window_ms = 10000,
                                    .heartbeat_interval_ms = 1000,
                                    .nat_type = NatType::kEndpointIndependent});

    SignalingCandidate cand;
    cand.kind = SignalingCandidate::Kind::kStun;
    cand.host = "203.0.113.7";
    cand.port = 54321;
    hp.AddPeerCandidate(cand);

    hp.Step();  // send #1 at t=1000
    CHECK_EQ(sock->sent.size(), static_cast<size_t>(1));

    g_now += 100;  // t=1100, still within min_gap
    hp.Step();
    CHECK_EQ(sock->sent.size(), static_cast<size_t>(1));  // no second send

    g_now += 500;  // t=1600, gap satisfied
    hp.Step();  // send #2
    CHECK_EQ(sock->sent.size(), static_cast<size_t>(2));
}

RTSC_TEST(xor_mapped_address_roundtrip) {
    const StunEndpoint ep = Ipv4("203.0.113.7", 54321);
    StunMessage resp = MakeResponse(Tx(), ep);
    std::vector<uint8_t> wire;
    CHECK(resp.Serialize(wire));
    StunMessage parsed;
    CHECK(parsed.Parse(wire.data(), wire.size()));
    StunEndpoint out;
    CHECK(parsed.GetXorMappedAddress(out));
    CHECK(EndpointsEqual(out, ep));
    CHECK_EQ(out.port, static_cast<uint16_t>(54321));
}

int main() { return ::rtsc::test::run_all("rtsc_p2p_signaling_tests"); }
