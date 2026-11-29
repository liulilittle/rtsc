// Relay client transport helper (批783). The client-side half of the
// rtsc_relay_server protocol: connect to the relay over TCP, send one CONNECT
// frame naming the final target, then use the remaining stream as raw bytes.
//
// The handshake is a pure function over an injected Transport so it is testable
// without sockets; OpenRelayTransport is the production wrapper that opens the
// real TCP connection via net::ConnectTcp.

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include "rtsc/net/transport.h"
#include "rtsc/net/tls.h"
#include "rtsc/net/relay/relay_server.h"

namespace rtsc::relay {

// Writes one CONNECT frame (session_id, FrameType::kConnect, ASCII "host:port")
// to `tcp`. Validates the target first with the same rules the server applies:
// host must be non-empty, contain neither ':' nor whitespace, and the encoded
// "host:port" text must be shorter than kMaxConnectTargetBytes; port must be
// 1..65535. Returns false with a non-empty `error` on invalid input or a failed
// write; writes nothing when validation fails.
bool SendRelayConnect(net::Transport& tcp, const std::string& host,
                      uint16_t port, uint32_t session_id, std::string& error);

// Production entry point: connects to `relay_host:relay_port` with
// net::ConnectTcp, sends the CONNECT frame naming `target_host:target_port`,
// and returns the transport positioned at the start of the relayed byte
// stream. Returns nullptr with a non-empty `error` on any failure; the
// underlying socket is closed on the error path.
std::unique_ptr<net::Transport> OpenRelayTransport(
    const std::string& relay_host, uint16_t relay_port,
    const std::string& target_host, uint16_t target_port, uint32_t session_id,
    std::string& error);

// TLS-enabled production entry point: connects to `relay_host:relay_port` with
// net::ConnectTcp, performs a TLS handshake (client role, peer_host = relay
// host, cert policy controlled by `tls_options`), then sends the CONNECT frame
// naming `target_host:target_port`. Returns the TlsTransportAdapter positioned
// at the start of the relayed byte stream. Returns nullptr with a non-empty
// `error` on any failure (including a failed TLS handshake); the underlying
// socket is closed on the error path.
std::unique_ptr<net::Transport> OpenRelayTransportTls(
    const std::string& relay_host, uint16_t relay_port,
    const std::string& target_host, uint16_t target_port, uint32_t session_id,
    const RelayTlsOptions& tls_options, std::string& error);

}  // namespace rtsc::relay
