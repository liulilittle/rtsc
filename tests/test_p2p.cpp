// P2P direct-connect foundation tests (batch 779).
// Covers STUN Binding encode/decode (RFC 5389), NAT type classification,
// P2P session state machine, STUN client with injected callbacks, and the
// multi-target UDP socket seam.

#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "rtsc/net/p2p/session.h"
#include "rtsc/net/p2p/stun.h"
#include "rtsc/net/p2p/stun_client.h"
#include "rtsc/net/p2p/udp_wrapper.h"
#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::p2p;

namespace {

uint16_t Rd16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t Rd32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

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

StunProbeResult Probe(const StunEndpoint& mapped) {
    StunProbeResult r;
    r.responded = true;
    r.mapped = mapped;
    return r;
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

class MockMultiUdp : public MultiUdpSocket {
  public:
    bool SendTo(const UdpEndpoint& to, const uint8_t* data,
                size_t size) override {
        sent.push_back({to, std::vector<uint8_t>(data, data + size)});
        return send_ok;
    }
    int ReceiveFrom(uint8_t* buf, size_t size, UdpEndpoint& from) override {
        if (queue.empty()) return 0;
        auto item = queue.front();
        queue.pop_front();
        from = item.first;
        const size_t n = (std::min)(size, item.second.size());
        std::memcpy(buf, item.second.data(), n);
        return static_cast<int>(n);
    }
    void Close() override { closed = true; }
    UdpEndpoint local_endpoint() const override { return local; }

    UdpEndpoint local{"0.0.0.0", 0};
    bool send_ok = true;
    bool closed = false;
    struct Sent {
        UdpEndpoint to;
        std::vector<uint8_t> data;
    };
    std::vector<Sent> sent;
    std::deque<std::pair<UdpEndpoint, std::vector<uint8_t>>> queue;
};

}  // namespace

RTSC_TEST(stun_binding_request_header_and_magic_cookie) {
    StunMessage m = StunMessage::MakeBindingRequest(Tx());
    std::vector<uint8_t> wire;
    CHECK(m.Serialize(wire));
    CHECK_EQ(wire.size(), kStunHeaderSize);
    CHECK_EQ(Rd16(wire.data()),
             static_cast<uint16_t>(StunMessageType::kBindingRequest));
    CHECK_EQ(Rd16(wire.data() + 2), 0);
    CHECK_EQ(Rd32(wire.data() + 4), kStunMagicCookie);
    CHECK(std::memcmp(wire.data() + 8, Tx().data(), 12) == 0);
}

RTSC_TEST(stun_xor_mapped_address_roundtrip) {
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
    CHECK(out.address_string() == "203.0.113.7");

    const uint16_t xored_port = static_cast<uint16_t>(
        54321 ^ static_cast<uint16_t>(kStunMagicCookie >> 16));
    CHECK_EQ(Rd16(wire.data() + kStunHeaderSize + 4 + 2), xored_port);
}

RTSC_TEST(stun_mapped_address_roundtrip) {
    const StunEndpoint ep = Ipv4("198.51.100.9", 12345);
    StunMessage m;
    m.set_type(StunMessageType::kBindingSuccessResponse);
    m.set_transaction_id(Tx());
    m.AddMappedAddress(ep);
    std::vector<uint8_t> wire;
    CHECK(m.Serialize(wire));
    StunMessage parsed;
    CHECK(parsed.Parse(wire.data(), wire.size()));
    StunEndpoint out;
    CHECK(parsed.GetMappedAddress(out));
    CHECK(EndpointsEqual(out, ep));
    CHECK_EQ(Rd16(wire.data() + kStunHeaderSize + 4 + 2),
             static_cast<uint16_t>(12345));
}

RTSC_TEST(stun_malformed_length_rejected) {
    StunMessage m = MakeResponse(Tx(), Ipv4("1.2.3.4", 1000));
    std::vector<uint8_t> wire;
    CHECK(m.Serialize(wire));
    StunMessage bad;
    CHECK(!bad.Parse(wire.data(), kStunHeaderSize - 1));
    wire[2] = 0;
    wire[3] = 3;
    StunMessage bad2;
    CHECK(!bad2.Parse(wire.data(), wire.size()));
    uint8_t tiny[2] = {0, 0};
    CHECK(!bad2.Parse(tiny, sizeof(tiny)));
    CHECK(!bad2.Parse(nullptr, 0));
}

RTSC_TEST(stun_bad_magic_cookie_rejected) {
    StunMessage m = MakeResponse(Tx(), Ipv4("1.2.3.4", 1000));
    std::vector<uint8_t> wire;
    CHECK(m.Serialize(wire));
    wire[4] = 0;
    StunMessage parsed;
    CHECK(!parsed.Parse(wire.data(), wire.size()));
}

RTSC_TEST(stun_truncated_attribute_rejected) {
    StunMessage m = MakeResponse(Tx(), Ipv4("1.2.3.4", 1000));
    std::vector<uint8_t> wire;
    CHECK(m.Serialize(wire));
    const size_t full = wire.size();
    StunMessage parsed;
    CHECK(!parsed.Parse(wire.data(), full - 2));
}

RTSC_TEST(stun_ipv6_xor_mapped_address_roundtrip) {
    StunEndpoint ep;
    ep.port = 40000;
    ep.is_ipv6 = true;
    ep.address_size = 16;
    const uint8_t raw[16] = {0x20,0x01,0x0d,0xb8,0,0,0,0,0,0,0,0,0,0,0,1};
    std::memcpy(ep.address_bytes.data(), raw, 16);
    StunMessage resp = MakeResponse(Tx(), ep);
    std::vector<uint8_t> wire;
    CHECK(resp.Serialize(wire));
    StunMessage parsed;
    CHECK(parsed.Parse(wire.data(), wire.size()));
    StunEndpoint out;
    CHECK(parsed.GetXorMappedAddress(out));
    CHECK(EndpointsEqual(out, ep));
}

RTSC_TEST(generate_transaction_id_is_12_bytes_and_varies) {
    auto a = GenerateTransactionId();
    auto b = GenerateTransactionId();
    size_t n = a.size();
    CHECK_EQ(n, static_cast<size_t>(12));
    CHECK(!(a == b));
}

RTSC_TEST(nat_type_blocked_when_no_primary) {
    NatProbes p;
    CHECK(ClassifyNat(p) == NatType::kBlocked);
}

RTSC_TEST(nat_type_endpoint_independent) {
    NatProbes p;
    p.primary = Probe(Ipv4("1.2.3.4", 1000));
    p.repeat = Probe(Ipv4("1.2.3.4", 1000));
    p.same_ip_diff_port = Probe(Ipv4("1.2.3.4", 1000));
    p.diff_ip_same_port = Probe(Ipv4("1.2.3.4", 1000));
    CHECK(ClassifyNat(p) == NatType::kEndpointIndependent);
}

RTSC_TEST(nat_type_address_dependent) {
    NatProbes p;
    p.primary = Probe(Ipv4("1.2.3.4", 1000));
    p.repeat = Probe(Ipv4("1.2.3.4", 1000));
    p.same_ip_diff_port = Probe(Ipv4("1.2.3.4", 1000));
    p.diff_ip_same_port = Probe(Ipv4("1.2.3.4", 2000));
    CHECK(ClassifyNat(p) == NatType::kAddressDependent);
}

RTSC_TEST(nat_type_address_and_port_dependent) {
    NatProbes p;
    p.primary = Probe(Ipv4("1.2.3.4", 1000));
    p.repeat = Probe(Ipv4("1.2.3.4", 1000));
    p.same_ip_diff_port = Probe(Ipv4("1.2.3.4", 2000));
    p.diff_ip_same_port = Probe(Ipv4("1.2.3.4", 1000));
    CHECK(ClassifyNat(p) == NatType::kAddressAndPortDependent);
}

RTSC_TEST(nat_type_symmetric) {
    NatProbes p;
    p.primary = Probe(Ipv4("1.2.3.4", 1000));
    p.repeat = Probe(Ipv4("1.2.3.4", 5000));
    p.same_ip_diff_port = Probe(Ipv4("1.2.3.4", 6000));
    p.diff_ip_same_port = Probe(Ipv4("1.2.3.4", 7000));
    CHECK(ClassifyNat(p) == NatType::kSymmetric);
}

RTSC_TEST(session_happy_path_through_all_states) {
    P2PSession s;
    CHECK(s.state() == SessionState::kIdle);
    CHECK(s.Transition(SessionEvent::kStart));
    CHECK(s.state() == SessionState::kGathering);
    CHECK(s.Transition(SessionEvent::kGatheringComplete));
    CHECK(s.state() == SessionState::kSignaling);
    CHECK(s.Transition(SessionEvent::kSignalingComplete));
    CHECK(s.state() == SessionState::kPunching);
    CHECK(s.Transition(SessionEvent::kPunchSucceeded));
    CHECK(s.state() == SessionState::kConnected);
    CHECK_EQ(s.transition_count(), 4u);
}

RTSC_TEST(session_never_skips_punching) {
    P2PSession s;
    CHECK(s.Transition(SessionEvent::kStart));
    CHECK(s.Transition(SessionEvent::kGatheringComplete));
    CHECK(s.state() == SessionState::kSignaling);
    CHECK(!s.CanTransition(SessionEvent::kPunchSucceeded));
    CHECK(!s.Transition(SessionEvent::kPunchSucceeded));
    CHECK(s.state() == SessionState::kSignaling);
}

RTSC_TEST(session_timeout_and_cancel_lead_to_failed) {
    P2PSession a;
    a.Transition(SessionEvent::kStart);
    CHECK(a.Transition(SessionEvent::kTimeout, "gather timeout"));
    CHECK(a.state() == SessionState::kFailed);
    CHECK(a.reason() == "gather timeout");

    P2PSession b;
    b.Transition(SessionEvent::kStart);
    b.Transition(SessionEvent::kGatheringComplete);
    CHECK(b.Transition(SessionEvent::kCancelled, "user cancel"));
    CHECK(b.state() == SessionState::kFailed);
}

RTSC_TEST(session_punch_failed_and_error_lead_to_failed) {
    P2PSession s;
    s.Transition(SessionEvent::kStart);
    s.Transition(SessionEvent::kGatheringComplete);
    s.Transition(SessionEvent::kSignalingComplete);
    CHECK(s.state() == SessionState::kPunching);
    CHECK(s.Transition(SessionEvent::kPunchFailed));
    CHECK(s.state() == SessionState::kFailed);
}

RTSC_TEST(session_reset_from_terminal_states) {
    P2PSession s;
    s.Transition(SessionEvent::kStart);
    s.Transition(SessionEvent::kGatheringComplete);
    s.Transition(SessionEvent::kSignalingComplete);
    s.Transition(SessionEvent::kPunchSucceeded);
    CHECK(s.state() == SessionState::kConnected);
    CHECK(!s.Transition(SessionEvent::kStart));
    CHECK(s.Transition(SessionEvent::kReset));
    CHECK(s.state() == SessionState::kIdle);
    CHECK_EQ(s.history().size(), static_cast<size_t>(6));
}

struct MockNet {
    std::deque<std::vector<uint8_t>> inbound;
    bool send_ok = true;
    bool send_called = false;

    StunSendFn send() {
        return [this](const uint8_t*, size_t) {
            send_called = true;
            return send_ok;
        };
    }
    StunRecvFn recv() {
        return [this](uint8_t* buf, size_t size) {
            if (inbound.empty()) return 0;
            auto v = inbound.front();
            inbound.pop_front();
            const size_t n = (std::min)(size, v.size());
            std::memcpy(buf, v.data(), n);
            return static_cast<int>(n);
        };
    }
};

std::vector<uint8_t> Wire(const StunMessage& m) {
    std::vector<uint8_t> w;
    m.Serialize(w);
    return w;
}

RTSC_TEST(stun_client_success_roundtrip) {
    MockNet net;
    StunEndpoint mapped;
    bool send_called = false;
    StunClient client(
        [&](const uint8_t* data, size_t) {
            send_called = true;
            std::array<uint8_t, 12> req_tx{};
            std::memcpy(req_tx.data(), data + 8, 12);
            net.inbound.push_back(
                Wire(MakeResponse(req_tx, Ipv4("8.8.8.8", 4444))));
            return true;
        },
        net.recv());
    CHECK(client.BindingRequest(mapped) == StunClientResult::kOk);
    CHECK(send_called);
    CHECK_EQ(mapped.port, static_cast<uint16_t>(4444));
    CHECK(mapped.address_string() == "8.8.8.8");
    CHECK_EQ(client.recv_attempts(), static_cast<size_t>(1));
}

RTSC_TEST(stun_client_wrong_transaction_id_rejected) {
    MockNet net;
    StunClient client(net.send(), net.recv());
    auto wrong = Tx();
    wrong[0] = 0xFF;
    net.inbound.push_back(Wire(MakeResponse(wrong, Ipv4("8.8.8.8", 4444))));
    StunEndpoint mapped;
    CHECK(client.BindingRequest(mapped) == StunClientResult::kWrongTransactionId);
}

RTSC_TEST(stun_client_malformed_response_rejected) {
    MockNet net;
    StunClient client(net.send(), net.recv());
    net.inbound.push_back({0, 1, 2});
    StunEndpoint mapped;
    CHECK(client.BindingRequest(mapped) == StunClientResult::kMalformedResponse);
}

RTSC_TEST(stun_client_timeout_on_no_response) {
    MockNet net;
    StunClient client(net.send(), net.recv());
    StunEndpoint mapped;
    CHECK(client.BindingRequest(mapped) == StunClientResult::kTimeout);
}

RTSC_TEST(stun_client_send_failure) {
    MockNet net;
    net.send_ok = false;
    StunClient client(net.send(), net.recv());
    StunEndpoint mapped;
    CHECK(client.BindingRequest(mapped) == StunClientResult::kSendFailed);
}

RTSC_TEST(multi_udp_socket_seam_sendto_recvfrom) {
    MockMultiUdp sock;
    sock.local = UdpEndpoint{"192.168.1.10", 50000};
    CHECK(sock.SendTo(UdpEndpoint{"1.1.1.1", 3478},
                      reinterpret_cast<const uint8_t*>("abc"), 3));
    CHECK_EQ(sock.sent.size(), static_cast<size_t>(1));
    CHECK(sock.sent[0].to.str() == "1.1.1.1:3478");
    CHECK_EQ(sock.sent[0].data.size(), static_cast<size_t>(3));

    sock.queue.push_back({UdpEndpoint{"203.0.113.1", 9999},
                          std::vector<uint8_t>{1, 2, 3, 4}});
    uint8_t buf[16];
    UdpEndpoint from;
    int n = sock.ReceiveFrom(buf, sizeof(buf), from);
    CHECK_EQ(n, 4);
    CHECK(from.str() == "203.0.113.1:9999");
    CHECK(sock.local_endpoint().str() == "192.168.1.10:50000");
    sock.Close();
    CHECK(sock.closed);
}

int main() { return ::rtsc::test::run_all("rtsc_p2p_tests"); }
