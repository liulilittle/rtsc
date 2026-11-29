// TLS transport adapter for the relay (批788).
//
// Wraps an rtsc_tls::TlsTransport on top of a net::Transport so the relay
// server and client can speak TLS over TCP without knowing about SChannel or
// OpenSSL. The adapter performs the TLS handshake lazily on the first
// Read/Write, then presents the decrypted byte stream as a plain net::Transport.
// Implementation lives in src/net/relay/relay_server.cpp (same rtsc_relay
// library as the client side, so no separate translation unit is needed).

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/net/transport.h"
#include "rtsc/net/tls.h"

namespace rtsc::relay {

// Adapts a rtsc_tls::TlsTransport (handshake + record layer) on top of an
// underlying net::Transport, presenting the combined stream as a single
// net::Transport. A failed handshake latches a terminal error: every later
// Read/Write returns the same error and the connection should be closed.
class TlsTransportAdapter final : public net::Transport {
 public:
    TlsTransportAdapter(std::unique_ptr<net::Transport> underlying,
                        std::unique_ptr<rtsc::tls::TlsTransport> tls,
                        const rtsc::tls::Config& config);
    ~TlsTransportAdapter() override;

    TlsTransportAdapter(const TlsTransportAdapter&) = delete;
    TlsTransportAdapter& operator=(const TlsTransportAdapter&) = delete;
    TlsTransportAdapter(TlsTransportAdapter&&) = delete;
    TlsTransportAdapter& operator=(TlsTransportAdapter&&) = delete;

    int Read(uint8_t* buf, size_t size) override;
    bool Write(const uint8_t* data, size_t size) override;
    void Close() override;

    // Drives the TLS handshake eagerly (used before the first application
    // frame is read). Returns true on success, false on a terminal handshake
    // error (last_error() is populated). Safe to call multiple times.
    bool Handshake();

    const rtsc::tls::Error& last_error() const noexcept { return last_error_; }
    bool handshake_complete() const noexcept { return handshake_done_; }
    bool closed() const noexcept { return closed_; }

 private:
    bool EnsureHandshake();

    std::unique_ptr<net::Transport> underlying_;
    std::unique_ptr<rtsc::tls::TlsTransport> tls_;
    rtsc::tls::Config config_;
    rtsc::tls::Error last_error_{};
    bool handshake_started_ = false;
    bool handshake_done_ = false;
    bool terminal_ = false;
    bool closed_ = false;

    std::vector<uint8_t> pending_plaintext_;
    size_t plaintext_offset_ = 0;
};

// Builds a client-role TLS config from the relay's TLS options:
//   --tls-insecure => CertPolicy::kInsecure
//   --tls-trust tofu   => CertPolicy::kTofu (chain only, no hostname)
//   --tls-trust pinned => CertPolicy::kStrict with pinned_spki
rtsc::tls::Config MakeClientTlsConfig(const std::string& peer_host,
                                      bool insecure, const std::string& trust,
                                      const std::array<uint8_t, 32>& pinned_spki);

// Builds a server-role TLS config from the relay's TLS options.
rtsc::tls::Config MakeServerTlsConfig(const std::string& peer_host,
                                      bool insecure, const std::string& trust,
                                      const std::array<uint8_t, 32>& pinned_spki);

}  // namespace rtsc::relay
