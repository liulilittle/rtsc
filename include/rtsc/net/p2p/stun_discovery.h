#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace rtsc::p2p {

// Upper bound for exponential retransmit backoff (milliseconds).
inline constexpr int kStunMaxBackoffMs = 1600;

// Public STUN server used by the live discovery path.
inline constexpr const char* kDefaultStunHost = "stun.l.google.com";
inline constexpr uint16_t kDefaultStunPort = 19302;

// Injection seam for the STUN Binding exchange. The default entry point wires
// these to a real connected UDP socket; tests can substitute scripted I/O.
// send_fn returns true when the datagram was handed to the transport.
// recv_fn returns >0 bytes read, 0 on bounded no-data, <0 on socket error.
struct StunDiscoveryIo {
    std::function<bool(const uint8_t*, size_t)> send_fn;
    std::function<int(uint8_t*, size_t)> recv_fn;
};

struct StunDiscoveryConfig {
    std::string host = kDefaultStunHost;
    uint16_t port = kDefaultStunPort;
    uint16_t local_port = 0;
    int timeout_ms = 500;
    int max_retransmits = 2;
    int backoff_base_ms = 100;
};

// Pure validation: returns false and fills `error` for invalid settings.
// Rejects empty host, zero port, timeout<=0, negative retransmit count or a
// retransmit count above 8, and non-positive backoff base.
bool ValidateStunDiscoveryConfig(const StunDiscoveryConfig& config,
                                 std::string& error);

// Exponential backoff for attempt `attempt` (0-based): base * 2^attempt,
// clamped to kStunMaxBackoffMs. Non-positive inputs yield 0.
int StunRetransmitDelayMs(int backoff_base_ms, int attempt);

// XOR-decode the mapped port from the wire value (RFC 5389: port ^ (cookie>>16)).
bool DecodeXorMappedPort(uint16_t wire_port, uint16_t& out_port);

// Real entry point: opens a UDP socket to config.host:config.port, performs a
// Binding request with bounded retransmits, and returns the public mapping in
// `ip` (dotted IPv4/IPv6 string) and `port`. On failure returns false with a
// non-empty `error`; never throws and never leaves ip/port partially set.
bool DiscoverPublicEndpointWithConfig(const StunDiscoveryConfig& config,
                                      const StunDiscoveryIo& io,
                                      std::string& ip, uint16_t& port,
                                      std::string& error);

// Convenience wrapper using a real UDP socket to the default public STUN.
bool DiscoverPublicEndpoint(std::string& ip, uint16_t& port,
                            std::string& error);

}  // namespace rtsc::p2p
