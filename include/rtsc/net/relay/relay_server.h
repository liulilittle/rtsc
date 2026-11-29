// rtsc_relay_server (批782). The standalone relay executable accepts a TCP
// client, reads one CONNECT frame naming the remote host:port, opens a TCP
// connection to that target, then pumps bytes between the two in both
// directions. The target-parser and the accept/serve loop are pure/injectable
// so they are tested without real sockets (the header stays free of platform
// types beyond the net::Transport / net::Listener seams).
//
// Wire protocol for the initial CONNECT (built on the batch780 RelayFrame):
//   RelayFrame.type  = FrameType::kConnect
//   RelayFrame.payload = ASCII "host:port"  (host has no ':' or whitespace)
// After the leading CONNECT frame, the client's byte stream is forwarded raw.

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <functional>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "rtsc/net/transport.h"
#include "rtsc/net/tls.h"
#include "rtsc/net/relay/relay_tls.h"

namespace rtsc::relay {

// Largest accepted CONNECT target text (bytes, excluding any NUL). Longer
// payloads are rejected before parsing.
constexpr size_t kMaxConnectTargetBytes = 257;

// Largest accepted auth token text (bytes, excluding any NUL).
constexpr size_t kMaxAuthTokenBytes = 256;

// One token entry with an absolute expiry time (steady_clock point converted
// to milliseconds since epoch for persistence). ttl_seconds == 0 means the
// token never expires.
struct AuthToken {
    std::string token;
    uint64_t ttl_seconds = 0;   // 0 = never expires
    uint64_t expiry_ms = 0;     // absolute expiry, 0 = never expires

    bool valid_at(uint64_t now_ms) const noexcept {
        return expiry_ms == 0 || now_ms < expiry_ms;
    }
};

// Parses "token1:ttl1,token2:ttl2" into a token vector. Returns false and
// fills `error` on any malformed entry (empty token, non-numeric/negative ttl,
// missing ':' separator, empty entry).
bool ParseAuthTokens(const std::string& spec,
                     std::vector<AuthToken>& out,
                     std::string& error);

// TLS configuration for the relay. `--tls-insecure` sets insecure=true.
// `--tls-trust tofu` => CertPolicy::kTofu; `--tls-trust pinned` => kStrict with
// `pinned_spki`; `--tls-trust strict` => kStrict without a pin (chain + hostname).
struct RelayTlsOptions {
    bool tls_enabled = false;
    bool tls_insecure = false;
    // "tofu" | "pinned" | "strict"
    std::string tls_trust = "tofu";
    std::array<uint8_t, 32> pinned_spki_sha256{};
    bool pin_is_set = false;
};

// Connect target parsing stays the same.

struct ConnectTarget {
    std::string host;
    uint16_t port = 0;
};

// Parses an ASCII "host:port" CONNECT payload. Rejects empty/whitespace hosts,
// missing or duplicated ':', empty/non-numeric/out-of-range ports (valid range
// 1..65535), and payloads of kMaxConnectTargetBytes or more bytes. `out` is
// only modified on success. Pure: no sockets, no allocation beyond `out`.
bool ParseConnectTarget(const std::string& text, ConnectTarget& out);

// Injectable target connector. The production implementation calls ConnectTcp;
// tests substitute a scripted transport. On failure returns nullptr and fills
// `error`.
class Connector {
  public:
    virtual ~Connector() = default;
    virtual std::unique_ptr<net::Transport> Connect(const std::string& host,
                                                    uint16_t port,
                                                    std::string& error) = 0;
};

enum class ClientOutcome {
    kRelayed,            // CONNECT parsed, target connected, pump ran to EOF
    kAuthFailed,         // auth frame rejected (kDisconnect sent, closed)
    kBadConnectFrame,    // first frame malformed / not CONNECT / bad target
    kTargetConnectFailed,  // CONNECT valid but Connect() failed
    kClientReadError,    // the client stream failed before a full CONNECT
};

struct RelayCounters;

// Serves one accepted client: read one CONNECT frame, parse it, connect to the
// target, then run a RelaySession pump until both directions end. Does not
// own `client` (the caller keeps it alive for the duration). `counters`, when
// non-null, receives the byte counts from the pump.
ClientOutcome ServeClient(net::Transport& client, Connector& connector,
                          RelayCounters* counters = nullptr);

struct ServerLoopStats {
    size_t accepted = 0;
    size_t relayed = 0;
    size_t rejected = 0;
    size_t connect_failed = 0;
};

// Accepts up to `max_clients` connections from `listener` (0 = no cap) and
// serves each with `connector`. A null from Accept() ends the loop. The loop
// is single-threaded; concurrency (one thread per session) is the caller's
// responsibility.
ServerLoopStats RunServerLoop(net::Listener& listener, Connector& connector,
                              size_t max_clients = 0);

// Production connector: opens a real TCP connection via net::ConnectTcp.
std::unique_ptr<Connector> MakeTcpConnector();

// ---------------------------------------------------------------------------
// Batch 785: session auth and multi-session concurrency.
//
// Auth: the client sends one kAuth frame before CONNECT, with payload
// "token:<token>" (max 256 bytes, excluding NUL). The server validates the
// token before allowing ConnectTcp; when --auth-token is unset all tokens are
// accepted (backward compatible). Auth failure returns RelayFrame(type =
// kDisconnect) and closes the connection.
//
// Session table: the server maintains session_id -> session handle, supporting
// query/list of active sessions by session_id and forced disconnect by session.
// All resources are Close()d and nulled in destructors; no leaks.
//
// Concurrency: the listen loop Accepts and spawns one std::thread per
// connection running ServeClientWithAuth. An atomic counter tracks active
// sessions.
// ---------------------------------------------------------------------------

// Auth outcome for a single client connection.
enum class AuthOutcome {
    kAuthenticated,  // token validated (or no auth configured)
    kAuthFailed,     // bad / missing token; kDisconnect sent, connection closed
    kClientReadError,  // the client stream failed before a full auth frame
};

// Reads and validates the leading auth frame from `client`. Writes a
// kDisconnect frame back on failure before returning kAuthFailed. Returns
// kAuthenticated when no auth tokens are configured or the presented token
// matches (and is not expired). `auth_tokens` empty means "no auth required".
AuthOutcome AuthenticateClient(net::Transport& client,
                               const std::vector<AuthToken>& auth_tokens);

// Session handle: an in-flight relay session plus its bookkeeping. Owned by
// the session table; the server loop holds a weak reference only while the
// thread runs.
class SessionHandle {
  public:
    SessionHandle(uint32_t session_id,
                  std::unique_ptr<net::Transport> client,
                  std::unique_ptr<net::Transport> target);
    ~SessionHandle();

    SessionHandle(const SessionHandle&) = delete;
    SessionHandle& operator=(const SessionHandle&) = delete;
    SessionHandle(SessionHandle&&) = delete;
    SessionHandle& operator=(SessionHandle&&) = delete;

    uint32_t session_id() const noexcept { return session_id_; }
    bool is_active() const noexcept { return active_; }
    void MarkClosed();

    // Non-owning access to the two transports for the pump driver.
    net::Transport& client_transport() noexcept { return *client_; }
    net::Transport& target_transport() noexcept { return *target_; }

  private:
    uint32_t session_id_;
    std::unique_ptr<net::Transport> client_;
    std::unique_ptr<net::Transport> target_;
    bool active_;
};

// Thread-safe session table: session_id <-> SessionHandle. SessionHandle
// objects are owned here; callers receive a raw pointer valid while the
// session remains in the table (the table holds the sole strong reference).
class SessionTable {
  public:
    SessionTable();
    ~SessionTable();

    SessionTable(const SessionTable&) = delete;
    SessionTable& operator=(const SessionTable&) = delete;

    // Inserts `handle` keyed by its session id. Returns false if the id is
    // already present (the caller retains ownership and must destroy `handle`).
    bool Insert(SessionHandle* handle);
    // Removes and returns the handle for `session_id`, or nullptr if absent.
    // The caller takes ownership and must destroy the returned handle.
    SessionHandle* Erase(uint32_t session_id);
    // Returns the handle for `session_id`, or nullptr if absent (no ownership
    // transfer).
    SessionHandle* Find(uint32_t session_id) const;
    // Forcibly closes and removes the session for `session_id`. Returns true
    // if a session was removed.
    bool CloseSession(uint32_t session_id);
    // Lists the session ids of all active sessions (snapshot under lock).
    std::vector<uint32_t> ListSessions() const;
    size_t size() const noexcept;

  private:
    mutable std::mutex mutex_;
    std::unordered_map<uint32_t, SessionHandle*> by_id_;
};

// Test-only hook: inject a scripted TLS transport factory. When non-null, the
// concurrent loop and ServeClientWithAuth use it instead of the platform TLS
// backend, so TLS handshake success/failure can be driven off-line.
using TlsFactory = std::function<std::unique_ptr<rtsc::tls::TlsTransport>(
    const rtsc::tls::Config&, std::string&)>;

ClientOutcome ServeClientWithAuth(std::unique_ptr<net::Transport> client,
                                  Connector& connector,
                                  SessionTable& table,
                                  const std::vector<AuthToken>& auth_tokens,
                                  const RelayTlsOptions& tls_options,
                                  RelayCounters* counters = nullptr,
                                  const std::string& sessions_file = {},
                                  TlsFactory tls_factory = nullptr);

// Session handle factory used by the concurrent loop: builds a SessionHandle
// from a session id and two owned transports.
std::unique_ptr<SessionHandle> MakeSessionHandle(
    uint32_t session_id, std::unique_ptr<net::Transport> client,
    std::unique_ptr<net::Transport> target);

// Concurrent accept loop: accepts from `listener` and spawns one
// std::thread per connection running ServeClientWithAuth. `active_sessions`
// (when non-null) is incremented on auth success and decremented when the
// thread exits. `max_clients` (0 = no cap) bounds accepted connections. The
// loop ends when Accept() returns nullptr. Returns aggregate stats across all
// sessions. `sessions_file` (non-empty) persists the session table to disk:
// every insert/erase is written immediately, and on startup existing entries
// are loaded as closed sessions for audit queries.
ServerLoopStats RunConcurrentServerLoop(
    net::Listener& listener, Connector& connector,
    const std::vector<AuthToken>& auth_tokens,
    const RelayTlsOptions& tls_options,
    std::atomic<size_t>* active_sessions = nullptr, size_t max_clients = 0,
    const std::string& sessions_file = {}, TlsFactory tls_factory = nullptr);

// Persistence helpers for the session table: load closed sessions from disk
// into `table` (audit-only, not active) and append a single closed-session
// record. Used by RunConcurrentServerLoop when `sessions_file` is set.
void LoadPersistedSessions(SessionTable& table, const std::string& path);
void AppendPersistedSession(SessionTable& table, const std::string& path,
                            uint32_t session_id);

}  // namespace rtsc::relay
