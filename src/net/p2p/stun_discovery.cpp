// Real public STUN Binding discovery over a connected UDP socket (批781).
// Only the I/O plumbing is platform-dependent (via net::ConnectUdp); the
// exchange/parse logic is fully injectable and covered by offline tests.

#include "rtsc/net/p2p/stun_discovery.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

#include "rtsc/net/gateway_transport.h"
#include "rtsc/net/p2p/stun.h"

namespace rtsc::p2p {
namespace {

uint16_t ReadU16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

void XorAddressBytes(uint8_t* out, const uint8_t* in, size_t n,
                     const std::array<uint8_t, 12>& txid) {
    const uint8_t key[16] = {
        static_cast<uint8_t>(kStunMagicCookie >> 24),
        static_cast<uint8_t>(kStunMagicCookie >> 16),
        static_cast<uint8_t>(kStunMagicCookie >> 8),
        static_cast<uint8_t>(kStunMagicCookie),
        txid[0], txid[1], txid[2], txid[3], txid[4], txid[5],
        txid[6], txid[7], txid[8], txid[9], txid[10], txid[11],
    };
    for (size_t i = 0; i < n; ++i) out[i] = in[i] ^ key[i];
}

bool ParseXorMappedEndpoint(const StunMessage& msg, std::string& ip,
                            uint16_t& port) {
    for (const auto& attr : msg.attributes()) {
        if (attr.type != kStunAttrXorMappedAddress) continue;
        if (attr.value.size() < 8) return false;
        const uint8_t family = attr.value[1];
        const size_t addr_len = (family == 0x01)   ? 4
                                : (family == 0x02) ? 16
                                                   : 0;
        if (addr_len == 0 || attr.value.size() < 4 + addr_len) return false;

        uint16_t decoded_port = 0;
        if (!DecodeXorMappedPort(ReadU16(attr.value.data() + 2),
                                 decoded_port))
            return false;

        uint8_t addr[16]{};
        XorAddressBytes(addr, attr.value.data() + 4, addr_len,
                        msg.transaction_id());

        StunEndpoint ep;
        ep.port = decoded_port;
        ep.is_ipv6 = (family == 0x02);
        ep.address_size = addr_len;
        std::memcpy(ep.address_bytes.data(), addr, addr_len);
        ip = ep.address_string();
        port = ep.port;
        return true;
    }
    return false;
}

}  // namespace

bool ValidateStunDiscoveryConfig(const StunDiscoveryConfig& config,
                                 std::string& error) {
    error.clear();
    if (config.host.empty()) {
        error = "STUN host is empty";
        return false;
    }
    if (config.port == 0) {
        error = "STUN port is zero";
        return false;
    }
    if (config.timeout_ms <= 0) {
        error = "STUN timeout must be positive";
        return false;
    }
    if (config.max_retransmits < 0 || config.max_retransmits > 8) {
        error = "STUN retransmit count out of range";
        return false;
    }
    if (config.backoff_base_ms <= 0) {
        error = "STUN backoff base must be positive";
        return false;
    }
    return true;
}

int StunRetransmitDelayMs(int backoff_base_ms, int attempt) {
    if (backoff_base_ms <= 0 || attempt < 0) return 0;
    int delay = backoff_base_ms;
    for (int i = 0; i < attempt; ++i) {
        if (delay > kStunMaxBackoffMs / 2) return kStunMaxBackoffMs;
        delay *= 2;
    }
    return (std::min)(delay, kStunMaxBackoffMs);
}

bool DecodeXorMappedPort(uint16_t wire_port, uint16_t& out_port) {
    out_port = static_cast<uint16_t>(wire_port ^
                                     static_cast<uint16_t>(kStunMagicCookie >> 16));
    return true;
}

bool DiscoverPublicEndpointWithConfig(const StunDiscoveryConfig& config,
                                      const StunDiscoveryIo& io,
                                      std::string& ip, uint16_t& port,
                                      std::string& error) {
    ip.clear();
    port = 0;
    error.clear();

    if (!ValidateStunDiscoveryConfig(config, error)) return false;
    if (!io.send_fn || !io.recv_fn) {
        error = "STUN I/O seam is incomplete";
        return false;
    }

    const std::array<uint8_t, 12> txid = GenerateTransactionId();
    StunMessage request = StunMessage::MakeBindingRequest(txid);
    std::vector<uint8_t> wire;
    if (!request.Serialize(wire)) {
        error = "cannot serialize STUN Binding request";
        return false;
    }

    const int total_attempts = config.max_retransmits + 1;
    std::string last_error = "no STUN response (timeout)";
    for (int attempt = 0; attempt < total_attempts; ++attempt) {
        if (!io.send_fn(wire.data(), wire.size())) {
            last_error = "STUN send failed";
            break;
        }

        const size_t max_polls =
            static_cast<size_t>(config.timeout_ms / 100 + 2) + 2;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(config.timeout_ms);
        for (size_t poll = 0; poll < max_polls; ++poll) {
            uint8_t buf[1500];
            const int n = io.recv_fn(buf, sizeof(buf));
            if (n > 0) {
                StunMessage response;
                if (!response.Parse(buf, static_cast<size_t>(n))) {
                    last_error = "malformed STUN response";
                    break;
                }
                if (response.transaction_id() != txid) {
                    last_error = "STUN transaction id mismatch";
                    break;
                }
                if (response.type() != StunMessageType::kBindingSuccessResponse) {
                    last_error = "unexpected STUN message type";
                    break;
                }
                std::string mapped_ip;
                uint16_t mapped_port = 0;
                if (!ParseXorMappedEndpoint(response, mapped_ip, mapped_port)) {
                    last_error = "STUN response has no XOR-MAPPED-ADDRESS";
                    break;
                }
                ip = std::move(mapped_ip);
                port = mapped_port;
                error.clear();
                return true;
            }
            if (n < 0) {
                last_error = "STUN receive socket error";
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) break;
        }

        if (attempt + 1 < total_attempts) {
            const int delay = StunRetransmitDelayMs(config.backoff_base_ms,
                                                     attempt);
            if (delay > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        }
    }

    error = std::move(last_error);
    return false;
}

bool DiscoverPublicEndpoint(std::string& ip, uint16_t& port,
                            std::string& error) {
    StunDiscoveryConfig config;
    StunDiscoveryIo io;

    auto socket = net::ConnectUdp(config.host, config.local_port, config.port,
                                  error);
    if (!socket) {
        if (error.empty()) error = "cannot open UDP socket for STUN";
        ip.clear();
        port = 0;
        return false;
    }

    io.send_fn = [socket_ptr = socket.get()](const uint8_t* data, size_t size) {
        return socket_ptr->Send(data, size);
    };
    io.recv_fn = [socket_ptr = socket.get()](uint8_t* buf, size_t size) {
        return socket_ptr->Receive(buf, size);
    };

    const bool ok = DiscoverPublicEndpointWithConfig(config, io, ip, port,
                                                     error);
    socket->Close();
    return ok;
}

}  // namespace rtsc::p2p
