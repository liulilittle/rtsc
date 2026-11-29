#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rtsc::p2p {

struct UdpEndpoint {
    std::string host;
    uint16_t port = 0;

    std::string str() const;
};

bool UdpEndpointEqual(const UdpEndpoint& a, const UdpEndpoint& b);

// Abstracts a multi-target UDP datagram socket needed for P2P hole punching.
// The public UdpSocket (include/rtsc/net/gateway_transport.h:37-44) only exposes
// Send() to a single connected peer and has no SendTo/RecvFrom/local endpoint
// query. This seam is deliberately separate so the gateway transport header is
// untouched.
class MultiUdpSocket {
  public:
    virtual ~MultiUdpSocket() = default;

    virtual bool SendTo(const UdpEndpoint& to, const uint8_t* data,
                        size_t size) = 0;

    virtual int ReceiveFrom(uint8_t* buf, size_t size, UdpEndpoint& from) = 0;

    virtual void Close() = 0;

    virtual UdpEndpoint local_endpoint() const = 0;
};

}  // namespace rtsc::p2p
