// Relay client transport helper implementation (批783).

#include "rtsc/net/relay/relay_client.h"

#include <cctype>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/net/relay/relay.h"
#include "rtsc/net/relay/relay_server.h"

namespace rtsc::relay {
namespace {

bool ValidateTarget(const std::string& host, uint16_t port,
                    std::string& error) {
    if (host.empty()) {
        error = "relay target host is empty";
        return false;
    }
    for (const char c : host) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (c == ':' || std::isspace(uc) || std::iscntrl(uc)) {
            error = "relay target host contains a forbidden character";
            return false;
        }
    }
    if (port == 0) {
        error = "relay target port is zero";
        return false;
    }
    char port_text[8] = {};
    const int n = std::snprintf(port_text, sizeof(port_text), ":%u",
                                static_cast<unsigned>(port));
    if (n <= 0) {
        error = "cannot format relay target port";
        return false;
    }
    if (host.size() + static_cast<size_t>(n) >= kMaxConnectTargetBytes) {
        error = "relay target address is too long";
        return false;
    }
    return true;
}

}  // namespace

bool SendRelayConnect(net::Transport& tcp, const std::string& host,
                      uint16_t port, uint32_t session_id, std::string& error) {
    error.clear();
    if (!ValidateTarget(host, port, error)) return false;

    RelayFrame frame;
    frame.session_id = session_id;
    frame.type = FrameType::kConnect;
    const std::string text = host + ":" + std::to_string(port);
    frame.payload.assign(text.begin(), text.end());

    const std::vector<uint8_t> wire = EncodeRelayFrame(frame);
    if (wire.empty()) {
        error = "cannot encode relay CONNECT frame";
        return false;
    }
    if (!tcp.Write(wire.data(), wire.size())) {
        error = "cannot send relay CONNECT frame";
        return false;
    }
    return true;
}

std::unique_ptr<net::Transport> OpenRelayTransport(
    const std::string& relay_host, uint16_t relay_port,
    const std::string& target_host, uint16_t target_port, uint32_t session_id,
    std::string& error) {
    error.clear();
    if (target_host.empty() || target_port == 0) {
        error = "relay target must be host:port";
        return nullptr;
    }

    std::unique_ptr<net::Transport> tcp =
        net::ConnectTcp(relay_host, relay_port, error);
    if (!tcp) {
        if (error.empty()) error = "cannot connect to relay server";
        return nullptr;
    }
    if (!SendRelayConnect(*tcp, target_host, target_port, session_id, error)) {
        tcp->Close();
        return nullptr;
    }
    return tcp;
}

std::unique_ptr<net::Transport> OpenRelayTransportTls(
    const std::string& relay_host, uint16_t relay_port,
    const std::string& target_host, uint16_t target_port, uint32_t session_id,
    const RelayTlsOptions& tls_options, std::string& error) {
    error.clear();
    if (target_host.empty() || target_port == 0) {
        error = "relay target must be host:port";
        return nullptr;
    }

    std::unique_ptr<net::Transport> tcp =
        net::ConnectTcp(relay_host, relay_port, error);
    if (!tcp) {
        if (error.empty()) error = "cannot connect to relay server";
        return nullptr;
    }

    std::string why;
    auto tls = rtsc::tls::CreateTlsTransport(
        std::string_view{}, MakeClientTlsConfig(relay_host, tls_options.tls_insecure,
                                                tls_options.tls_trust,
                                                tls_options.pinned_spki_sha256),
        why);
    if (!tls) {
        error = "cannot create TLS transport: " + why;
        tcp->Close();
        return nullptr;
    }

    auto adapter = std::make_unique<TlsTransportAdapter>(
        std::move(tcp), std::move(tls),
        MakeClientTlsConfig(relay_host, tls_options.tls_insecure,
                            tls_options.tls_trust,
                            tls_options.pinned_spki_sha256));
    if (!adapter->Handshake()) {
        error = "TLS handshake failed: " + adapter->last_error().message;
        adapter->Close();
        return nullptr;
    }

    if (!SendRelayConnect(*adapter, target_host, target_port, session_id, error)) {
        adapter->Close();
        return nullptr;
    }
    return adapter;
}

}  // namespace rtsc::relay
