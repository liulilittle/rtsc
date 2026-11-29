// P2P two-ended hole punching + TURN relay fallback (批786).
//
// Red tests first: this file must compile against
// include/rtsc/net/p2p/punch_turn.h + src/net/p2p/punch_turn.cpp. All seams are
// injected (scripted PunchSocket, SignalTransport, RelayTransportFactory, clock)
// so no real sockets, threads, or network are needed.
//
// Mutation gates: M1 skip port validation; M2 punch timing skips Punching;
// M3 TURN fallback never triggers.
//
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "rtsc/net/p2p/hole_punch.h"
#include "rtsc/net/p2p/punch_turn.h"
#include "rtsc/net/p2p/signaling.h"
#include "rtsc/net/p2p/stun.h"
#include "rtsc/net/p2p/udp_wrapper.h"
#include "rtsc/net/relay/relay.h"
#include "rtsc/net/transport.h"
#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::p2p;
using namespace rtsc::relay;
using rtsc::net::Transport;

namespace {

class RecordingTransport : public Transport {
 public:
    std::vector<uint8_t> written;
    std::vector<uint8_t> read_data;
    size_t read_offset = 0;
    bool write_ok = true;
    bool closed = false;

    int Read(uint8_t* buf, size_t size) override {
        if (read_offset >= read_data.size()) return 0;
        const size_t n = (std::min)(size, read_data.size() - read_offset);
        std::memcpy(buf, read_data.data() + read_offset, n);
        read_offset += n;
        return static_cast<int>(n);
    }
    bool Write(const uint8_t* data, size_t size) override {
        if (!write_ok) return false;
        written.insert(written.end(), data, data + size);
        return true;
    }
    void Close() override { closed = true; }
};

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

class ScriptedRelayFactory : public RelayTransportFactory {
 public:
    bool open_ok = true;
    std::string open_error;
    std::vector<std::string> opened_relays;

    std::unique_ptr<Transport> Open(const std::string& relay_host,
                                    uint16_t relay_port,
                                    const std::string& target_host,
                                    uint16_t target_port, uint32_t session_id,
                                    std::string& error) override {
        (void)target_host;
        (void)target_port;
        (void)session_id;
        opened_relays.push_back(relay_host + ":" + std::to_string(relay_port));
        if (!open_ok) {
            error = open_error.empty() ? "relay open failed" : open_error;
            return nullptr;
        }
        return std::make_unique<RecordingTransport>();
    }
};

uint64_t g_now = 1000;
uint64_t Now() { return g_now; }

}  // namespace

// ==== PunchTurn: happy path - two endpoints punch simultaneously ====

RTSC_TEST(punch_turn_two_ends_connected_via_punch) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 4;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 5000;
    cfg.punch.heartbeat_interval_ms = 1000;
    cfg.punch.nat_type = NatType::kEndpointIndependent;
    cfg.session_id = 7;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        auto* ls = static_cast<ScriptedPunchSocket*>(pt.local_socket());
        auto* ps = static_cast<ScriptedPunchSocket*>(pt.peer_socket());
        while (!ls->sent.empty()) {
            auto s = ls->sent.back();
            ls->sent.pop_back();
            ps->inbound.push_back({std::move(s.to), std::move(s.data)});
        }
        while (!ps->sent.empty()) {
            auto s = ps->sent.back();
            ps->sent.pop_back();
            ls->inbound.push_back({std::move(s.to), std::move(s.data)});
        }
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kConnected));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(0));
}

// ==== PunchTurn: punch exhausts -> TURN relay fallback ====

RTSC_TEST(punch_turn_punch_failed_then_relay_connected) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 1;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 100;
    cfg.punch.heartbeat_interval_ms = 1000;
    cfg.punch.nat_type = NatType::kEndpointIndependent;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;
    cfg.session_id = 9;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        try {
            g_now += 10;
            pt.Step();
        } catch (const std::exception& e) {
            std::printf("THROW at step %d: %s\n", i, e.what());
            throw;
        }
    }

    std::printf("  relay-test loop done status=%d relays=%zu\n",
                (int)pt.status(), relay.opened_relays.size());

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kRelaying));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(1));
    CHECK(relay.opened_relays[0] == "relay.example.com:3478");

    auto tr = pt.TakeConnectedTransport();
    CHECK(tr != nullptr);
}

// ==== PunchTurn: symmetric NAT uses more attempts / longer backoff ====

RTSC_TEST(punch_turn_symmetric_nat_more_attempts) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 12;
    cfg.punch.min_gap_ms = 100;
    cfg.punch.response_window_ms = 3000;
    cfg.punch.heartbeat_interval_ms = 1000;
    cfg.punch.nat_type = NatType::kSymmetric;
    cfg.session_id = 3;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 800 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kRelaying));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(1));
}

// ==== PunchTurn: prefer_relay skips punching entirely ====

RTSC_TEST(punch_turn_prefer_relay_goes_straight_to_relay) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 4;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 5000;
    cfg.punch.nat_type = NatType::kEndpointIndependent;
    cfg.prefer_relay = true;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;
    cfg.session_id = 5;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 200 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kRelaying));
    CHECK(pt.local_current_attempt() == nullptr);
}

// ==== PunchTurn: both punch and relay fail ====

RTSC_TEST(punch_turn_both_punch_and_relay_fail) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;
    relay.open_ok = false;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 1;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 100;
    cfg.punch.nat_type = NatType::kEndpointIndependent;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;
    cfg.session_id = 11;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kFailed));
    CHECK(!pt.error().empty());
    CHECK(pt.TakeConnectedTransport() == nullptr);
}

// ==== Mutation gates ====

// M1: skip port validation in ValidateCandidate => zero port accepted.
RTSC_TEST(m1_port_validation_rejects_zero_port) {
    ScriptedSignalTransport transport;
    SignalExchange ex(&transport);
    std::string err;
    CHECK(!ex.SubmitOurCandidate("sess-1", "203.0.113.7", 0, err));
    CHECK(!err.empty());
}

// M2: punch state machine never skips Punching -> Connected.
RTSC_TEST(m2_punching_cannot_be_skipped) {
    P2PSession s;
    CHECK(s.Transition(SessionEvent::kStart));
    CHECK(s.Transition(SessionEvent::kGatheringComplete));
    CHECK(s.state() == SessionState::kSignaling);
    CHECK(!s.CanTransition(SessionEvent::kPunchSucceeded));
    CHECK(s.Transition(SessionEvent::kSignalingComplete));
    CHECK(s.state() == SessionState::kPunching);
}

// M3: TURN fallback triggers when punch fails.
RTSC_TEST(m3_turn_fallback_attempted_on_punch_failure) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;
    relay.open_ok = false;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 1;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 100;
    cfg.punch.nat_type = NatType::kEndpointIndependent;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;
    cfg.session_id = 13;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kFailed));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(1));
}

// ==== Symmetric NAT port prediction (批787) ====

RTSC_TEST(symmetric_prediction_candidates_confirmed_first) {
    SignalingCandidate peer;
    peer.kind = SignalingCandidate::Kind::kStun;
    peer.host = "203.0.113.8";
    peer.port = 60000;

    auto list = BuildPredictionCandidates(peer, 3);
    CHECK_EQ(list.size(), static_cast<size_t>(7));  // 1 primary + 6 predicted
    CHECK_EQ(list[0].port, static_cast<uint16_t>(60000));
    std::vector<uint16_t> expected = {59999, 60001, 59998, 60002, 59997, 60003};
    for (size_t i = 0; i < expected.size(); ++i) {
        CHECK_EQ(list[i + 1].port, expected[i]);
    }
}

RTSC_TEST(symmetric_prediction_clamps_port_range) {
    SignalingCandidate peer;
    peer.kind = SignalingCandidate::Kind::kStun;
    peer.host = "203.0.113.8";
    peer.port = 1;
    auto list = BuildPredictionCandidates(peer, 5);
    // Port 1 + 1..5 are all valid (2..6), lower side (0..-4) skipped.
    CHECK_EQ(list.size(), static_cast<size_t>(6));
    CHECK_EQ(list[0].port, static_cast<uint16_t>(1));

    peer.port = 65535;
    list = BuildPredictionCandidates(peer, 5);
    // Port 65535 - 1..5 are all valid (65530..65534), upper side skipped.
    CHECK_EQ(list.size(), static_cast<size_t>(6));
    CHECK_EQ(list[0].port, static_cast<uint16_t>(65535));

    // Mid-range near upper bound with offset 2: 65533, 65535, 65532 valid;
    // 65536 invalid → skipped.
    peer.port = 65534;
    list = BuildPredictionCandidates(peer, 2);
    CHECK_EQ(list.size(), static_cast<size_t>(4));
}

// ==== Punch failure → TURN relay fallback with byte pass-through ====

RTSC_TEST(punch_failed_then_relay_connected_pass_through) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 1;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 100;
    cfg.punch.nat_type = NatType::kEndpointIndependent;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;
    cfg.session_id = 9;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kRelaying));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(1));
    CHECK(relay.opened_relays[0] == "relay.example.com:3478");

    auto tr = pt.TakeConnectedTransport();
    CHECK(tr != nullptr);

    auto* rt = static_cast<RecordingTransport*>(tr.get());
    const uint8_t msg[] = {1, 2, 3, 4};
    CHECK(tr->Write(msg, sizeof(msg)));
    rt->read_data = {9, 9, 9};
    uint8_t buf[16];
    int n = tr->Read(buf, sizeof(buf));
    CHECK_EQ(n, 3);
    CHECK(buf[0] == 9 && buf[1] == 9 && buf[2] == 9);
}

// ==== Symmetric NAT: prediction success → connected (no relay) ====

RTSC_TEST(symmetric_nat_prediction_connected_no_relay) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 4;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 5000;
    cfg.punch.nat_type = NatType::kSymmetric;
    cfg.prediction_offset = 2;
    cfg.prediction_backoff_ms = 500;
    cfg.session_id = 3;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 800 && !pt.IsDone(); ++i) {
        auto* ls = static_cast<ScriptedPunchSocket*>(pt.local_socket());
        auto* ps = static_cast<ScriptedPunchSocket*>(pt.peer_socket());
        while (!ls->sent.empty()) {
            auto s = ls->sent.back();
            ls->sent.pop_back();
            ps->inbound.push_back({std::move(s.to), std::move(s.data)});
        }
        while (!ps->sent.empty()) {
            auto s = ps->sent.back();
            ps->sent.pop_back();
            ls->inbound.push_back({std::move(s.to), std::move(s.data)});
        }
        g_now += 10;
        pt.Step();
    }

    // Punch connects → kConnected, no relay opened.
    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kConnected));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(0));
}

// ==== Symmetric NAT: all predictions fail → relay fallback ====

RTSC_TEST(symmetric_nat_all_predictions_fail_relay) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 1;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 100;
    cfg.punch.nat_type = NatType::kSymmetric;
    cfg.prediction_offset = 2;
    cfg.prediction_backoff_ms = 500;
    cfg.session_id = 7;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kRelaying));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(1));
}

// ==== Out-of-range prediction ports are rejected ====

RTSC_TEST(prediction_rejects_out_of_range_ports) {
    SignalingCandidate peer;
    peer.kind = SignalingCandidate::Kind::kStun;
    peer.host = "203.0.113.8";
    peer.port = 1;
    auto list = BuildPredictionCandidates(peer, 100);
    // Only valid ports 2..101 survive (upper side of port 1).
    CHECK(list.size() > 1);
    CHECK_EQ(list[0].port, static_cast<uint16_t>(1));

    peer.port = 65535;
    list = BuildPredictionCandidates(peer, 100);
    // Only valid ports 65435..65534 survive (lower side of port 65535).
    CHECK(list.size() > 1);
    CHECK_EQ(list[0].port, static_cast<uint16_t>(65535));

    // Zero offset: no predicted candidates at all.
    peer.port = 60000;
    list = BuildPredictionCandidates(peer, 0);
    CHECK_EQ(list.size(), static_cast<size_t>(1));
}

// ==== Mutation gates (批787) ====

// M1: symmetric NAT prediction failure still falls back to relay.
RTSC_TEST(m1_symmetric_prediction_failure_falls_back_to_relay) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 1;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 100;
    cfg.punch.nat_type = NatType::kSymmetric;
    cfg.prediction_offset = 1;
    cfg.prediction_backoff_ms = 500;
    cfg.session_id = 11;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kRelaying));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(1));
}

// M2: TURN fallback triggers when punch fails (not skipped).
RTSC_TEST(m2_turn_fallback_triggered_on_punch_failure) {
    g_now = 1000;
    auto local_sock = std::make_unique<ScriptedPunchSocket>();
    auto peer_sock = std::make_unique<ScriptedPunchSocket>();
    ScriptedSignalTransport local_sig, peer_sig;
    ScriptedRelayFactory relay;

    PunchTurnConfig cfg;
    cfg.punch.max_attempts = 1;
    cfg.punch.min_gap_ms = 0;
    cfg.punch.response_window_ms = 100;
    cfg.punch.nat_type = NatType::kEndpointIndependent;
    cfg.session_id = 13;
    cfg.relay_host = "relay.example.com";
    cfg.relay_port = 3478;
    cfg.target_host = "10.0.0.2";
    cfg.target_port = 3389;

    PunchTurn pt(std::move(local_sock), std::move(peer_sock), &local_sig,
                 &peer_sig, &relay, Now, cfg);

    SignalingCandidate local_cand;
    local_cand.kind = SignalingCandidate::Kind::kStun;
    local_cand.host = "203.0.113.7";
    local_cand.port = 54321;
    local_cand.session_id = "sess-1";
    pt.set_local_candidate(local_cand);

    SignalingCandidate peer_cand;
    peer_cand.kind = SignalingCandidate::Kind::kStun;
    peer_cand.host = "203.0.113.8";
    peer_cand.port = 60000;
    peer_cand.session_id = "sess-1";
    pt.set_peer_candidate(peer_cand);

    for (int i = 0; i < 400 && !pt.IsDone(); ++i) {
        g_now += 10;
        pt.Step();
    }

    CHECK_EQ(static_cast<int>(pt.status()),
             static_cast<int>(PunchTurnStatus::kRelaying));
    CHECK_EQ(relay.opened_relays.size(), static_cast<size_t>(1));
}

// M3: out-of-range prediction ports are NOT accepted (clamped away).
RTSC_TEST(m3_out_of_range_prediction_ports_rejected) {
    SignalingCandidate peer;
    peer.kind = SignalingCandidate::Kind::kStun;
    peer.host = "203.0.113.8";
    peer.port = 1;
    auto list = BuildPredictionCandidates(peer, 100);
    // Port 1 + valid predicted ports 2..101 (upper side); lower side (0..-99)
    // clamped away. Every predicted port is in [1, 65535].
    CHECK(list.size() > 1);
    CHECK_EQ(list[0].port, static_cast<uint16_t>(1));
    for (size_t i = 1; i < list.size(); ++i) {
        CHECK(list[i].port >= 1 && list[i].port <= 65535);
    }

    peer.port = 65535;
    list = BuildPredictionCandidates(peer, 100);
    CHECK(list.size() > 1);
    CHECK_EQ(list[0].port, static_cast<uint16_t>(65535));
    for (size_t i = 1; i < list.size(); ++i) {
        CHECK(list[i].port >= 1 && list[i].port <= 65535);
    }

    // Zero offset: no predicted candidates at all.
    peer.port = 60000;
    list = BuildPredictionCandidates(peer, 0);
    CHECK_EQ(list.size(), static_cast<size_t>(1));
    CHECK_EQ(list[0].port, static_cast<uint16_t>(60000));
}

int main() {
    try {
        return ::rtsc::test::run_all("rtsc_p2p_punch_turn_tests");
    } catch (const std::exception& e) {
        std::printf("EXCEPTION: %s\n", e.what());
        return 99;
    } catch (...) {
        std::printf("UNKNOWN EXCEPTION\n");
        return 98;
    }
}
