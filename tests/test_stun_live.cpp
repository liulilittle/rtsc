// Real public STUN client: offline contract tests + env-gated live probe (批781).
//
// Offline cases (always run) cover configuration validation, retransmit
// backoff, XOR port decoding, the error path of the real entry point, and a
// full Binding round-trip against an injected transport (no network).
//
// The live probe is NOT part of the offline registry. It runs only when
// RTSC_STUN_LIVE=1 is set, so it never enters default ctest (no network needed
// for the normal suite). On success it prints the real public mapping as
// "PUBLIC_ENDPOINT ip:port"; on failure it prints the exact reason.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "rtsc/net/p2p/stun.h"
#include "rtsc/net/p2p/stun_discovery.h"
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
#if defined(_MSC_VER)
    sscanf_s(a, "%u.%u.%u.%u", &x[0], &x[1], &x[2], &x[3]);
#else
    std::sscanf(a, "%u.%u.%u.%u", &x[0], &x[1], &x[2], &x[3]);
#endif
    for (int i = 0; i < 4; ++i)
        ep.address_bytes[i] = static_cast<uint8_t>(x[i]);
    return ep;
}

StunMessage MakeBindingResponse(const std::array<uint8_t, 12>& tx,
                                const StunEndpoint& mapped) {
    StunMessage m;
    m.set_type(StunMessageType::kBindingSuccessResponse);
    m.set_transaction_id(tx);
    m.AddXorMappedAddress(mapped);
    return m;
}

struct InjectedIo {
    int send_count = 0;
    bool send_ok = true;
    std::deque<std::vector<uint8_t>> inbound;

    StunDiscoveryIo io() {
        return StunDiscoveryIo{
            [this](const uint8_t* data, size_t size) {
                ++send_count;
                if (!send_ok) return false;
                if (!queue_response) return true;
                std::array<uint8_t, 12> tx{};
                if (size >= kStunHeaderSize)
                    std::memcpy(tx.data(), data + 8, 12);
                inbound.push_back(MakeBindingResponseWire(tx, mapped));
                return true;
            },
            [this](uint8_t* buf, size_t size) {
                if (inbound.empty()) return 0;
                auto v = inbound.front();
                inbound.pop_front();
                const size_t n = (std::min)(size, v.size());
                std::memcpy(buf, v.data(), n);
                return static_cast<int>(n);
            }};
    }

    bool queue_response = false;
    StunEndpoint mapped = Ipv4("203.0.113.7", 54321);

    static std::vector<uint8_t> MakeBindingResponseWire(
        const std::array<uint8_t, 12>& tx, const StunEndpoint& mapped) {
        auto m = MakeBindingResponse(tx, mapped);
        std::vector<uint8_t> w;
        m.Serialize(w);
        return w;
    }
};

StunDiscoveryConfig FastConfig() {
    StunDiscoveryConfig c;
    c.host = "stun.l.google.com";
    c.port = 19302;
    c.timeout_ms = 1;
    c.max_retransmits = 2;
    c.backoff_base_ms = 1;
    return c;
}

}  // namespace

RTSC_TEST(stun_discovery_config_validation_rejects_bad_params) {
    std::string err;

    StunDiscoveryConfig c = FastConfig();
    c.host.clear();
    err.clear();
    CHECK(!ValidateStunDiscoveryConfig(c, err));
    CHECK(!err.empty());

    c = FastConfig();
    c.port = 0;
    err.clear();
    CHECK(!ValidateStunDiscoveryConfig(c, err));
    CHECK(!err.empty());

    c = FastConfig();
    c.timeout_ms = 0;
    err.clear();
    CHECK(!ValidateStunDiscoveryConfig(c, err));
    CHECK(!err.empty());

    c = FastConfig();
    c.timeout_ms = -5;
    err.clear();
    CHECK(!ValidateStunDiscoveryConfig(c, err));
    CHECK(!err.empty());

    c = FastConfig();
    c.max_retransmits = 99;
    err.clear();
    CHECK(!ValidateStunDiscoveryConfig(c, err));
    CHECK(!err.empty());

    c = FastConfig();
    err.clear();
    CHECK(ValidateStunDiscoveryConfig(c, err));
    CHECK(err.empty());
}

RTSC_TEST(stun_retransmit_delay_backoff_and_cap) {
    CHECK_EQ(StunRetransmitDelayMs(100, 0), 100);
    CHECK_EQ(StunRetransmitDelayMs(100, 1), 200);
    CHECK_EQ(StunRetransmitDelayMs(100, 2), 400);
    CHECK_EQ(StunRetransmitDelayMs(100, 20), kStunMaxBackoffMs);
    CHECK_EQ(StunRetransmitDelayMs(0, 0), 0);
    CHECK_EQ(StunRetransmitDelayMs(100, -1), 0);
}

RTSC_TEST(stun_xor_mapped_port_decode) {
    const uint16_t real_port = 54321;
    const uint16_t wire_port = static_cast<uint16_t>(
        real_port ^ static_cast<uint16_t>(kStunMagicCookie >> 16));
    uint16_t out = 0;
    CHECK(DecodeXorMappedPort(wire_port, out));
    CHECK_EQ(out, real_port);
}

RTSC_TEST(stun_discovery_invalid_config_returns_error_without_network) {
    StunDiscoveryConfig c = FastConfig();
    c.timeout_ms = 0;
    std::string ip, err;
    uint16_t port = 0;
    CHECK(!DiscoverPublicEndpointWithConfig(c, StunDiscoveryIo{}, ip, port, err));
    CHECK(!err.empty());
    CHECK(ip.empty());
    CHECK_EQ(port, static_cast<uint16_t>(0));
}

RTSC_TEST(stun_discovery_retransmit_count_and_timeout) {
    InjectedIo mock;
    mock.send_ok = true;
    std::string ip, err;
    uint16_t port = 0;
    const bool ok = DiscoverPublicEndpointWithConfig(
        FastConfig(), mock.io(), ip, port, err);
    CHECK(!ok);
    CHECK(!err.empty());
    CHECK_EQ(mock.send_count, static_cast<int>(FastConfig().max_retransmits + 1));
    CHECK(ip.empty());
}

RTSC_TEST(stun_discovery_success_with_injected_io) {
    InjectedIo mock;
    mock.queue_response = true;
    std::string ip, err;
    uint16_t port = 0;
    const bool ok = DiscoverPublicEndpointWithConfig(
        FastConfig(), mock.io(), ip, port, err);
    CHECK(ok);
    CHECK(err.empty());
    CHECK(ip == "203.0.113.7");
    CHECK_EQ(port, static_cast<uint16_t>(54321));
    CHECK_EQ(mock.send_count, static_cast<int>(1));
}

#if defined(_MSC_VER)
static bool LiveEnvEnabled() {
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, "RTSC_STUN_LIVE") != 0 || buf == nullptr)
        return false;
    const bool on = std::strcmp(buf, "1") == 0;
    std::free(buf);
    return on;
}
#else
static bool LiveEnvEnabled() {
    const char* v = std::getenv("RTSC_STUN_LIVE");
    return v != nullptr && std::strcmp(v, "1") == 0;
}
#endif

int main() {
    if (LiveEnvEnabled()) {
        std::printf("[LIVE] querying stun.l.google.com:19302 via real UDP socket...\n");
        std::string ip, err;
        uint16_t port = 0;
        const bool ok = DiscoverPublicEndpoint(ip, port, err);
        if (ok) {
            std::printf("[LIVE] PUBLIC_ENDPOINT %s:%u\n", ip.c_str(),
                        static_cast<unsigned>(port));
            return 0;
        }
        std::printf("[LIVE] FAILED: %s\n", err.c_str());
        return 3;
    }
    return ::rtsc::test::run_all("rtsc_stun_live_tests");
}
