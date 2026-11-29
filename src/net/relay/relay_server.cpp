// rtsc_relay_server (批782): implementation of the CONNECT-target parser and
// the injectable accept/serve loop. All platform I/O goes through net::Transport
// / net::Listener / Connector seams; this translation unit opens no socket and
// starts no thread, so it is fully unit-testable off-line.
//
// Batch 788 additions: TLS transport adapter (TlsTransportAdapter wraps an
// rtsc_tls::TlsTransport on top of a net::Transport), multi-token auth with
// expiry, and session-table persistence to disk.

#include "rtsc/net/relay/relay_server.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "rtsc/net/relay/relay.h"

namespace rtsc::relay {

// ===========================================================================
// Auth token parsing
// ===========================================================================

bool ParseAuthTokens(const std::string& spec,
                     std::vector<AuthToken>& out,
                     std::string& error) {
    error.clear();
    out.clear();
    if (spec.empty()) return true;

    size_t start = 0;
    while (start <= spec.size()) {
        size_t comma = spec.find(',', start);
        if (comma == std::string::npos) comma = spec.size();
        std::string entry = spec.substr(start, comma - start);

        // Split "token:ttl".
        size_t colon = entry.find(':');
        if (colon == std::string::npos || colon == 0 ||
            colon + 1 >= entry.size()) {
            error = "malformed token entry: '" + entry + "'";
            return false;
        }
        std::string token = entry.substr(0, colon);
        std::string ttl_text = entry.substr(colon + 1);
        if (token.empty() || ttl_text.empty()) {
            error = "malformed token entry: '" + entry + "'";
            return false;
        }

        unsigned long ttl = 0;
        for (char c : ttl_text) {
            if (c < '0' || c > '9') {
                error = "invalid ttl in entry: '" + entry + "'";
                return false;
            }
            ttl = ttl * 10UL + static_cast<unsigned long>(c - '0');
        }

        AuthToken at;
        at.token = token;
        at.ttl_seconds = static_cast<uint64_t>(ttl);
        out.push_back(std::move(at));

        if (comma == spec.size()) break;
        start = comma + 1;
    }
    return true;
}

// ===========================================================================
// TLS transport adapter
// ===========================================================================

TlsTransportAdapter::TlsTransportAdapter(
    std::unique_ptr<net::Transport> underlying,
    std::unique_ptr<rtsc::tls::TlsTransport> tls,
    const rtsc::tls::Config& config)
    : underlying_(std::move(underlying)),
      tls_(std::move(tls)),
      config_(config) {}

TlsTransportAdapter::~TlsTransportAdapter() {
    try {
        Close();
    } catch (...) {
        // Destructor must not throw.
    }
}

bool TlsTransportAdapter::EnsureHandshake() {
    if (terminal_ || closed_) return false;
    if (handshake_done_) return true;

    if (!handshake_started_) {
        handshake_started_ = true;
    }

    std::vector<uint8_t> out;
    size_t consumed = 0;
    rtsc::tls::Error err = tls_->Handshake(nullptr, 0, consumed, out);
    if (!err.ok()) {
        last_error_ = err;
        terminal_ = true;
        return false;
    }
    if (!out.empty() && !underlying_->Write(out.data(), out.size())) {
        last_error_ = {rtsc::tls::Status::kInternal, 0,
                       "cannot send TLS handshake bytes"};
        terminal_ = true;
        return false;
    }
    if (tls_->handshake_complete()) {
        handshake_done_ = true;
        return true;
    }
    return false;
}

bool TlsTransportAdapter::Handshake() {
    return EnsureHandshake();
}

int TlsTransportAdapter::Read(uint8_t* buf, size_t size) {
    if (terminal_) return -1;
    if (closed_) return 0;

    // Perform the handshake on first use.
    if (!handshake_done_) {
        if (!EnsureHandshake()) return -1;
    }

    // Drain any decrypted plaintext we already have.
    if (plaintext_offset_ < pending_plaintext_.size()) {
        const size_t avail = pending_plaintext_.size() - plaintext_offset_;
        const size_t n = (std::min)(size, avail);
        std::memcpy(buf, pending_plaintext_.data() + plaintext_offset_, n);
        plaintext_offset_ += n;
        if (plaintext_offset_ == pending_plaintext_.size()) {
            pending_plaintext_.clear();
            plaintext_offset_ = 0;
        }
        return static_cast<int>(n);
    }

    // Read more ciphertext from the underlying transport.
    for (;;) {
        uint8_t chunk[4096];
        const int n = underlying_->Read(chunk, sizeof(chunk));
        if (n == net::kReadTimeout) {
            return net::kReadTimeout;
        }
        if (n < 0) {
            last_error_ = {rtsc::tls::Status::kInternal, 0,
                           "underlying transport read error"};
            terminal_ = true;
            return -1;
        }
        if (n == 0) {
            // Orderly EOF from the peer.
            std::vector<uint8_t> out;
            const rtsc::tls::Error err = tls_->Shutdown(out);
            if (!err.ok() && err.status != rtsc::tls::Status::kClosed) {
                last_error_ = err;
                terminal_ = true;
                return -1;
            }
            closed_ = true;
            return 0;
        }

        std::vector<uint8_t> plaintext;
        const rtsc::tls::Error err =
            tls_->Receive(chunk, static_cast<size_t>(n), plaintext, 0);
        if (!err.ok()) {
            if (err.status == rtsc::tls::Status::kClosed) {
                closed_ = true;
                if (!plaintext.empty()) {
                    pending_plaintext_ = std::move(plaintext);
                    plaintext_offset_ = 0;
                    const size_t avail = (std::min)(size, pending_plaintext_.size());
                    std::memcpy(buf, pending_plaintext_.data(), avail);
                    plaintext_offset_ = avail;
                    return static_cast<int>(avail);
                }
                return 0;
            }
            last_error_ = err;
            terminal_ = true;
            return -1;
        }
        if (!plaintext.empty()) {
            pending_plaintext_ = std::move(plaintext);
            plaintext_offset_ = 0;
            const size_t avail = (std::min)(size, pending_plaintext_.size());
            std::memcpy(buf, pending_plaintext_.data(), avail);
            plaintext_offset_ = avail;
            return static_cast<int>(avail);
        }
        // No plaintext yet; loop to read more ciphertext.
    }
}

bool TlsTransportAdapter::Write(const uint8_t* data, size_t size) {
    if (terminal_) return false;
    if (closed_) return false;

    if (!handshake_done_) {
        if (!EnsureHandshake()) return false;
    }

    std::vector<uint8_t> out;
    size_t consumed = 0;
    const rtsc::tls::Error err =
        tls_->Send(data, size, consumed, out);
    if (!err.ok()) {
        last_error_ = err;
        terminal_ = true;
        return false;
    }
    if (!out.empty() && !underlying_->Write(out.data(), out.size())) {
        last_error_ = {rtsc::tls::Status::kInternal, 0,
                       "cannot send TLS ciphertext"};
        terminal_ = true;
        return false;
    }
    return true;
}

void TlsTransportAdapter::Close() {
    if (closed_) return;
    closed_ = true;
    if (tls_) {
        std::vector<uint8_t> out;
        (void)tls_->Shutdown(out);
    }
    if (underlying_) underlying_->Close();
}

rtsc::tls::Config MakeClientTlsConfig(const std::string& peer_host,
                                      bool insecure, const std::string& trust,
                                      const std::array<uint8_t, 32>& pinned_spki) {
    rtsc::tls::Config c;
    c.peer_host = peer_host;
    c.send_sni = true;
    c.role = rtsc::tls::Role::kClient;
    if (insecure) {
        c.cert_policy = rtsc::tls::CertPolicy::kInsecure;
    } else if (trust == "pinned") {
        c.cert_policy = rtsc::tls::CertPolicy::kStrict;
        c.pinned_spki_sha256 = pinned_spki;
        c.pin_is_set = true;
    } else if (trust == "strict") {
        c.cert_policy = rtsc::tls::CertPolicy::kStrict;
        c.pin_is_set = false;
    } else {
        c.cert_policy = rtsc::tls::CertPolicy::kTofu;
    }
    return c;
}

rtsc::tls::Config MakeServerTlsConfig(const std::string& peer_host,
                                      bool insecure, const std::string& trust,
                                      const std::array<uint8_t, 32>& pinned_spki) {
    rtsc::tls::Config c = MakeClientTlsConfig(peer_host, insecure, trust, pinned_spki);
    c.role = rtsc::tls::Role::kServer;
    return c;
}

// ===========================================================================
// Frame reading helpers
// ===========================================================================

namespace {

struct FrameReadResult {
    enum class Status { kOk, kTimeout, kEof, kError } status = Status::kError;
    std::vector<uint8_t> frame_bytes;
    std::vector<uint8_t> leftover;
    bool had_partial = false;
};

FrameReadResult ReadConnectFrame(net::Transport& client) {
    FrameReadResult result;
    std::vector<uint8_t> buffer;
    buffer.reserve(kRelayHeaderSize + 64);

    while (true) {
        uint8_t chunk[512];
        const int n = client.Read(chunk, sizeof(chunk));
        if (n == net::kReadTimeout) {
            result.status = FrameReadResult::Status::kTimeout;
            result.had_partial = !buffer.empty();
            return result;
        }
        if (n < 0) {
            result.status = FrameReadResult::Status::kError;
            return result;
        }
        if (n == 0) {
            result.status = FrameReadResult::Status::kEof;
            result.had_partial = !buffer.empty();
            return result;
        }

        buffer.insert(buffer.end(), chunk, chunk + n);

        RelayFrame frame;
        size_t consumed = 0;
        if (!DecodeRelayFrame(buffer.data(), buffer.size(), frame, consumed)) {
            if (buffer.size() >= kRelayHeaderSize + kMaxRelayPayloadBytes) {
                result.status = FrameReadResult::Status::kError;
                return result;
            }
            continue;
        }
        result.status = FrameReadResult::Status::kOk;
        result.frame_bytes.assign(buffer.begin(), buffer.begin() + consumed);
        result.leftover.assign(buffer.begin() + consumed, buffer.end());
        return result;
    }
}

// Wraps the accepted client socket so bytes already buffered while reading the
// leading CONNECT frame (trailing payload) are delivered before fresh socket
// bytes. Without this, a single Read() that returned frame+data would silently
// drop the data that followed the frame.
class PrefixTransport final : public net::Transport {
 public:
    PrefixTransport(net::Transport& inner, std::vector<uint8_t> prefix)
        : inner_(inner), prefix_(std::move(prefix)) {}

    int Read(uint8_t* buf, size_t size) override {
        if (read_offset_ < prefix_.size()) {
            const size_t n = (std::min)(size, prefix_.size() - read_offset_);
            std::copy_n(prefix_.begin() + static_cast<std::ptrdiff_t>(read_offset_),
                        n, buf);
            read_offset_ += n;
            return static_cast<int>(n);
        }
        return inner_.Read(buf, size);
    }
    bool Write(const uint8_t* data, size_t size) override {
        return inner_.Write(data, size);
    }
    void Close() override { inner_.Close(); }

 private:
    net::Transport& inner_;
    std::vector<uint8_t> prefix_;
    size_t read_offset_ = 0;
};

class TcpConnector final : public Connector {
 public:
    std::unique_ptr<net::Transport> Connect(const std::string& host,
                                            uint16_t port,
                                            std::string& error) override {
        return net::ConnectTcp(host, port, error);
    }
};

// Writes a kDisconnect RelayFrame to `transport`. Returns false on write
// failure (the caller should still close the connection).
bool WriteDisconnect(net::Transport& transport) {
    RelayFrame frame;
    frame.type = FrameType::kDisconnect;
    const std::vector<uint8_t> wire = EncodeRelayFrame(frame);
    if (wire.empty()) return false;
    return transport.Write(wire.data(), wire.size());
}

// Reads exactly one complete RelayFrame from `transport` into `out`, consuming
// the frame bytes (leftovers are discarded since this is used only for the
// leading auth frame). Returns the read status.
FrameReadResult ReadOneFrame(net::Transport& transport) {
    FrameReadResult result;
    std::vector<uint8_t> buffer;
    buffer.reserve(kRelayHeaderSize + 64);

    while (true) {
        uint8_t chunk[512];
        const int n = transport.Read(chunk, sizeof(chunk));
        if (n == net::kReadTimeout) {
            result.status = FrameReadResult::Status::kTimeout;
            result.had_partial = !buffer.empty();
            return result;
        }
        if (n < 0) {
            result.status = FrameReadResult::Status::kError;
            return result;
        }
        if (n == 0) {
            result.status = FrameReadResult::Status::kEof;
            result.had_partial = !buffer.empty();
            return result;
        }

        buffer.insert(buffer.end(), chunk, chunk + n);

        RelayFrame frame;
        size_t consumed = 0;
        if (!DecodeRelayFrame(buffer.data(), buffer.size(), frame, consumed)) {
            if (buffer.size() >= kRelayHeaderSize + kMaxRelayPayloadBytes) {
                result.status = FrameReadResult::Status::kError;
                return result;
            }
            continue;
        }
        result.status = FrameReadResult::Status::kOk;
        result.frame_bytes.assign(buffer.begin(), buffer.begin() + consumed);
        return result;
    }
}

// Buffered frame reader that retains unconsumed bytes across reads, so the
// leading auth frame and the following CONNECT frame can be extracted from a
// single stream without losing bytes that arrived in the same TCP segment.
class BufferedFrameReader {
 public:
    explicit BufferedFrameReader(net::Transport& transport)
        : transport_(transport) {
        buffer_.reserve(kRelayHeaderSize + 64);
    }

    FrameReadResult::Status ReadOne(RelayFrame& out) {
        while (true) {
            size_t consumed = 0;
            if (DecodeRelayFrame(buffer_.data(), buffer_.size(), out, consumed)) {
                buffer_.erase(buffer_.begin(),
                              buffer_.begin() + static_cast<ptrdiff_t>(consumed));
                return FrameReadResult::Status::kOk;
            }
            if (buffer_.size() >= kRelayHeaderSize) {
                RelayFrame probe;
                size_t probe_consumed = 0;
                if (!DecodeRelayFrame(buffer_.data(), buffer_.size(), probe,
                                      probe_consumed) &&
                    buffer_.size() >=
                        kRelayHeaderSize + kMaxRelayPayloadBytes) {
                    return FrameReadResult::Status::kError;
                }
            }

            uint8_t chunk[512];
            const int n = transport_.Read(chunk, sizeof(chunk));
            if (n == net::kReadTimeout) {
                return FrameReadResult::Status::kTimeout;
            }
            if (n < 0) return FrameReadResult::Status::kError;
            if (n == 0) return FrameReadResult::Status::kEof;
            buffer_.insert(buffer_.end(), chunk, chunk + n);
        }
    }

    const std::vector<uint8_t>& leftover() const noexcept { return buffer_; }

 private:
    net::Transport& transport_;
    std::vector<uint8_t> buffer_;
};

}  // namespace

bool ParseConnectTarget(const std::string& text, ConnectTarget& out) {
    if (text.empty() || text.size() > kMaxConnectTargetBytes) return false;

    const size_t colon = text.find(':');
    if (colon == std::string::npos || colon == 0 ||
        colon + 1 >= text.size()) {
        return false;
    }
    if (text.find(':', colon + 1) != std::string::npos) return false;

    const std::string host = text.substr(0, colon);
    for (const char c : host) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isspace(uc) || std::iscntrl(uc)) return false;
    }

    const std::string port_text = text.substr(colon + 1);
    unsigned long value = 0;
    for (const char c : port_text) {
        if (c < '0' || c > '9') return false;
        value = value * 10UL + static_cast<unsigned long>(c - '0');
        if (value > 65535UL) return false;
    }
    if (value == 0) return false;

    out.host = host;
    out.port = static_cast<uint16_t>(value);
    return true;
}

ClientOutcome ServeClient(net::Transport& client, Connector& connector,
                          RelayCounters* counters) {
    const FrameReadResult read = ReadConnectFrame(client);
    if (read.status != FrameReadResult::Status::kOk) {
        if ((read.status == FrameReadResult::Status::kEof ||
             read.status == FrameReadResult::Status::kTimeout) &&
            read.had_partial) {
            return ClientOutcome::kBadConnectFrame;
        }
        return ClientOutcome::kClientReadError;
    }

    RelayFrame frame;
    size_t consumed = 0;
    if (!DecodeRelayFrame(read.frame_bytes.data(), read.frame_bytes.size(),
                          frame, consumed) ||
        frame.type != FrameType::kConnect || consumed != read.frame_bytes.size()) {
        return ClientOutcome::kBadConnectFrame;
    }

    ConnectTarget target;
    if (!ParseConnectTarget(std::string(frame.payload.begin(),
                                        frame.payload.end()),
                            target)) {
        return ClientOutcome::kBadConnectFrame;
    }

    std::string error;
    std::unique_ptr<net::Transport> target_transport =
        connector.Connect(target.host, target.port, error);
    if (!target_transport) {
        return ClientOutcome::kTargetConnectFailed;
    }

    PrefixTransport buffered_client(client, std::move(read.leftover));
    RelaySession session(buffered_client, *target_transport);
    session.Drain();

    if (counters != nullptr) *counters = session.counters();
    return ClientOutcome::kRelayed;
}

ServerLoopStats RunServerLoop(net::Listener& listener, Connector& connector,
                              size_t max_clients) {
    ServerLoopStats stats;
    while (max_clients == 0 || stats.accepted < max_clients) {
        std::unique_ptr<net::Transport> client = listener.Accept();
        if (!client) break;
        ++stats.accepted;

        const ClientOutcome outcome = ServeClient(*client, connector);
        switch (outcome) {
            case ClientOutcome::kRelayed:
                ++stats.relayed;
                break;
            case ClientOutcome::kBadConnectFrame:
                ++stats.rejected;
                break;
            case ClientOutcome::kTargetConnectFailed:
            case ClientOutcome::kClientReadError:
                ++stats.connect_failed;
                break;
        }
        client->Close();
    }
    return stats;
}

std::unique_ptr<Connector> MakeTcpConnector() {
    return std::make_unique<TcpConnector>();
}

// ---------------------------------------------------------------------------
// 批785: 会话鉴权与多会话并发。
// ---------------------------------------------------------------------------

AuthOutcome AuthenticateClient(BufferedFrameReader& reader,
                               net::Transport& client,
                               const std::vector<AuthToken>& auth_tokens) {
    RelayFrame frame;
    if (reader.ReadOne(frame) != FrameReadResult::Status::kOk) {
        return AuthOutcome::kAuthFailed;
    }

    if (frame.type != FrameType::kAuth) {
        WriteDisconnect(client);
        return AuthOutcome::kAuthFailed;
    }

    // No auth configured => accept any presented token (backward compatible).
    if (auth_tokens.empty()) return AuthOutcome::kAuthenticated;

    const std::string payload(frame.payload.begin(), frame.payload.end());
    const std::string prefix = "token:";
    if (payload.size() < prefix.size() ||
        payload.compare(0, prefix.size(), prefix) != 0) {
        WriteDisconnect(client);
        return AuthOutcome::kAuthFailed;
    }
    const std::string token = payload.substr(prefix.size());
    if (token.size() > kMaxAuthTokenBytes) {
        WriteDisconnect(client);
        return AuthOutcome::kAuthFailed;
    }

    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
    bool matched = false;
    bool expired = false;
    for (const auto& at : auth_tokens) {
        if (at.token != token) continue;
        matched = true;
        if (!at.valid_at(static_cast<uint64_t>(now_ms))) {
            expired = true;
        }
        break;
    }
    if (!matched) {
        WriteDisconnect(client);
        return AuthOutcome::kAuthFailed;
    }
    if (expired) {
        WriteDisconnect(client);
        return AuthOutcome::kAuthFailed;
    }
    return AuthOutcome::kAuthenticated;
}

// ---- SessionHandle ---------------------------------------------------------

SessionHandle::SessionHandle(uint32_t session_id,
                             std::unique_ptr<net::Transport> client,
                             std::unique_ptr<net::Transport> target)
    : session_id_(session_id),
      client_(std::move(client)),
      target_(std::move(target)),
      active_(true) {}

SessionHandle::~SessionHandle() {
    MarkClosed();
}

void SessionHandle::MarkClosed() {
    if (!active_) return;
    active_ = false;
    if (client_) {
        client_->Close();
        client_.reset();
    }
    if (target_) {
        target_->Close();
        target_.reset();
    }
}

// ---- SessionTable ----------------------------------------------------------

SessionTable::SessionTable() = default;

SessionTable::~SessionTable() {
    std::vector<SessionHandle*> to_close;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        to_close.reserve(by_id_.size());
        for (auto& kv : by_id_) to_close.push_back(kv.second);
        by_id_.clear();
    }
    for (auto* h : to_close) delete h;
}

bool SessionTable::Insert(SessionHandle* handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint32_t id = handle->session_id();
    if (by_id_.find(id) != by_id_.end()) return false;
    by_id_.emplace(id, handle);
    return true;
}

SessionHandle* SessionTable::Erase(uint32_t session_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = by_id_.find(session_id);
    if (it == by_id_.end()) return nullptr;
    SessionHandle* handle = it->second;
    by_id_.erase(it);
    return handle;
}

SessionHandle* SessionTable::Find(uint32_t session_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = by_id_.find(session_id);
    if (it == by_id_.end()) return nullptr;
    return it->second;
}

bool SessionTable::CloseSession(uint32_t session_id) {
    SessionHandle* handle = Erase(session_id);
    if (handle == nullptr) return false;
    handle->MarkClosed();
    delete handle;
    return true;
}

std::vector<uint32_t> SessionTable::ListSessions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<uint32_t> ids;
    ids.reserve(by_id_.size());
    for (const auto& kv : by_id_) ids.push_back(kv.first);
    return ids;
}

size_t SessionTable::size() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return by_id_.size();
}

// ---- Persistence -----------------------------------------------------------

// Appends one closed-session record to `path`. Format: one line,
// "session_id\n". Not thread-safe itself; callers hold the table lock.
static void AppendSessionRecord(const std::string& path, uint32_t session_id) {
    std::ofstream out(path, std::ios::app | std::ios::binary);
    if (!out) return;
    out << session_id << "\n";
}

void LoadPersistedSessions(SessionTable& table, const std::string& path) {
    std::ifstream in(path, std::ios::in | std::ios::binary);
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        uint32_t id = 0;
        try {
            id = static_cast<uint32_t>(std::stoul(line));
        } catch (...) {
            continue;
        }
        // Insert a closed handle with null transports: audit-only entry,
        // never active, never relayed. Session IDs are not reused until
        // erased, so a persisted id blocks reuse just like an active one.
        auto handle = std::make_unique<SessionHandle>(id, nullptr, nullptr);
        handle->MarkClosed();
        table.Insert(handle.get());
        handle.release();
    }
}

void AppendPersistedSession(SessionTable& /*table*/, const std::string& path,
                            uint32_t session_id) {
    AppendSessionRecord(path, session_id);
}

// ---- ServeClientWithAuth ---------------------------------------------------

ClientOutcome ServeClientWithAuth(std::unique_ptr<net::Transport> client,
                                  Connector& connector,
                                  SessionTable& table,
                                  const std::vector<AuthToken>& auth_tokens,
                                  const RelayTlsOptions& tls_options,
                                  RelayCounters* counters,
                                  const std::string& sessions_file,
                                  TlsFactory tls_factory) {
    // TLS handshake before auth when TLS is enabled.
    std::unique_ptr<net::Transport> stream = std::move(client);
    if (tls_options.tls_enabled) {
        std::string why;
        std::unique_ptr<rtsc::tls::TlsTransport> tls;
        if (tls_factory) {
            tls = tls_factory(MakeServerTlsConfig("relay", tls_options.tls_insecure,
                                                  tls_options.tls_trust,
                                                  tls_options.pinned_spki_sha256),
                              why);
        } else {
            tls = rtsc::tls::CreateTlsTransport(
                std::string_view{}, MakeServerTlsConfig("relay", tls_options.tls_insecure,
                                                        tls_options.tls_trust,
                                                        tls_options.pinned_spki_sha256),
                why);
        }
        if (!tls) {
            return ClientOutcome::kAuthFailed;
        }
        std::unique_ptr<TlsTransportAdapter> adapter =
            std::make_unique<TlsTransportAdapter>(
                std::move(stream), std::move(tls),
                MakeServerTlsConfig("relay", tls_options.tls_insecure,
                                    tls_options.tls_trust,
                                    tls_options.pinned_spki_sha256));
        if (!adapter->Handshake()) {
            adapter->Close();
            return ClientOutcome::kAuthFailed;
        }
        stream = std::move(adapter);
    }

    BufferedFrameReader reader(*stream);
    const AuthOutcome auth =
        AuthenticateClient(reader, *stream, auth_tokens);
    if (auth != AuthOutcome::kAuthenticated) {
        stream->Close();
        return ClientOutcome::kAuthFailed;
    }

    // CONNECT frame (retains any trailing bytes already buffered by `reader`).
    RelayFrame connect_frame;
    if (reader.ReadOne(connect_frame) != FrameReadResult::Status::kOk ||
        connect_frame.type != FrameType::kConnect) {
        stream->Close();
        return ClientOutcome::kBadConnectFrame;
    }

    ConnectTarget target;
    if (!ParseConnectTarget(std::string(connect_frame.payload.begin(),
                                        connect_frame.payload.end()),
                            target)) {
        stream->Close();
        return ClientOutcome::kBadConnectFrame;
    }

    std::string error;
    std::unique_ptr<net::Transport> target_transport =
        connector.Connect(target.host, target.port, error);
    if (!target_transport) {
        stream->Close();
        return ClientOutcome::kTargetConnectFailed;
    }

    // Register the session in the table (session_id comes from the CONNECT
    // frame header). The handle owns both transports and closes them on
    // destruction; it is erased from the table when the pump ends.
    auto handle = MakeSessionHandle(connect_frame.session_id, std::move(stream),
                                    std::move(target_transport));
    if (!table.Insert(handle.get())) {
        // Duplicate session id: refuse the new connection.
        return ClientOutcome::kBadConnectFrame;
    }
    SessionHandle* handle_ref = handle.get();
    handle.release();

    // Persist the session id to disk immediately (closed-state audit entry).
    if (!sessions_file.empty()) {
        AppendPersistedSession(table, sessions_file, connect_frame.session_id);
    }

    PrefixTransport buffered_client(handle_ref->client_transport(),
                                    reader.leftover());
    RelaySession session(buffered_client, handle_ref->target_transport());
    session.Drain();

    // Erase returns the handle (ownership back to us): destroy it, which
    // closes both transports via SessionHandle::~SessionHandle.
    SessionHandle* reaped = table.Erase(connect_frame.session_id);
    delete reaped;

    if (counters != nullptr) *counters = session.counters();
    return ClientOutcome::kRelayed;
}

std::unique_ptr<SessionHandle> MakeSessionHandle(
    uint32_t session_id, std::unique_ptr<net::Transport> client,
    std::unique_ptr<net::Transport> target) {
    return std::make_unique<SessionHandle>(session_id, std::move(client),
                                           std::move(target));
}

// ---- RunConcurrentServerLoop -----------------------------------------------

struct ConcurrentSessionContext {
    std::unique_ptr<net::Transport> client;
    Connector* connector;
    SessionTable* table;
    std::vector<AuthToken> auth_tokens;
    RelayTlsOptions tls_options;
    std::atomic<size_t>* active_sessions;
    RelayCounters* counters;
    std::atomic<size_t>* relayed;
    std::atomic<size_t>* rejected;
    std::atomic<size_t>* connect_failed;
    std::string sessions_file;
    TlsFactory tls_factory;
};

static void ServeThread(ConcurrentSessionContext* ctx) {
    const ClientOutcome outcome =
        ServeClientWithAuth(std::move(ctx->client), *ctx->connector, *ctx->table,
                            ctx->auth_tokens, ctx->tls_options, ctx->counters,
                            ctx->sessions_file, ctx->tls_factory);
    switch (outcome) {
        case ClientOutcome::kRelayed:
            if (ctx->relayed != nullptr) ctx->relayed->fetch_add(1, std::memory_order_relaxed);
            break;
        case ClientOutcome::kAuthFailed:
        case ClientOutcome::kBadConnectFrame:
            if (ctx->rejected != nullptr) ctx->rejected->fetch_add(1, std::memory_order_relaxed);
            break;
        case ClientOutcome::kTargetConnectFailed:
        case ClientOutcome::kClientReadError:
            if (ctx->connect_failed != nullptr) ctx->connect_failed->fetch_add(1, std::memory_order_relaxed);
            break;
    }
    std::atomic<size_t>* active_sessions = ctx->active_sessions;
    std::string sessions_file = std::move(ctx->sessions_file);
    delete ctx;
    if (active_sessions != nullptr) {
        active_sessions->fetch_sub(1, std::memory_order_relaxed);
    }
}

ServerLoopStats RunConcurrentServerLoop(
    net::Listener& listener, Connector& connector,
    const std::vector<AuthToken>& auth_tokens,
    const RelayTlsOptions& tls_options,
    std::atomic<size_t>* active_sessions, size_t max_clients,
    const std::string& sessions_file, TlsFactory tls_factory) {
    ServerLoopStats stats;
    SessionTable table;

    // Load any previously persisted (closed) sessions for audit queries.
    if (!sessions_file.empty()) {
        LoadPersistedSessions(table, sessions_file);
    }

    std::vector<std::thread> threads;
    std::atomic<size_t> relayed{0}, rejected{0}, connect_failed{0};

    while (max_clients == 0 || stats.accepted < max_clients) {
        std::unique_ptr<net::Transport> client = listener.Accept();
        if (!client) break;
        ++stats.accepted;

        ConcurrentSessionContext* ctx = new ConcurrentSessionContext{
            std::move(client), &connector, &table, auth_tokens, tls_options,
            active_sessions, nullptr, &relayed, &rejected, &connect_failed,
            sessions_file, tls_factory};
        if (active_sessions != nullptr) {
            active_sessions->fetch_add(1, std::memory_order_relaxed);
        }
        threads.emplace_back(ServeThread, ctx);
    }

    // Join all session threads before returning (graceful shutdown).
    for (auto& t : threads) {
        if (t.joinable()) t.join();
    }
    stats.relayed = relayed.load();
    stats.rejected = rejected.load();
    stats.connect_failed = connect_failed.load();
    return stats;
}

}  // namespace rtsc::relay
