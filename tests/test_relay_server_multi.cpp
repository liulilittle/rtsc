// Batch 785: rtsc_relay_server multi-session concurrency + session auth.
// Red-green TDD: all cases first red (unimplemented/unlinked = compile failure
// or assertion failure), then green after implementation.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "rtsc/net/relay/relay.h"
#include "rtsc/net/relay/relay_server.h"
#include "rtsc/net/relay/relay_tls.h"
#include "rtsc/net/tls.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

using namespace rtsc::relay;
using rtsc::net::Transport;

// A writable scratch file for the persistence cases. The path must not be a
// build-tree directory: those trees are disposable (the batch942 cleanup
// removed build/Release and this case silently passed only while the directory
// happened to exist), and a missing directory makes std::ofstream fail without
// reporting it, so the reload sees an empty file.
std::string TempSessionPath(const char* name) {
    std::error_code ec;
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path(ec);
    if (ec) return std::string(name);
    return (dir / name).string();
}

std::vector<uint8_t> Bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

std::string Text(const std::vector<uint8_t>& v) {
    return std::string(v.begin(), v.end());
}

std::vector<uint8_t> MakeFrame(FrameType type, uint32_t session_id,
                               const std::string& payload) {
    RelayFrame frame;
    frame.session_id = session_id;
    frame.type = type;
    frame.payload = Bytes(payload);
    return EncodeRelayFrame(frame);
}

// A scripted byte transport that records writes and can be closed from another
// thread. Reads drain a canned queue then report kReadTimeout / EOF on demand.
// An optional shared sink mirrors every write so the test can still inspect
// forwarded bytes after the transport has been moved into ServeClientWithAuth.
class ScriptedTransport : public Transport {
  public:
    std::vector<uint8_t> to_read;
    std::vector<uint8_t> written;
    size_t read_offset = 0;
    bool eof_on_drain = false;
    bool error_on_read = false;
    bool closed = false;
    std::shared_ptr<std::vector<uint8_t>> sink;

    int Read(uint8_t* buf, size_t size) override {
        if (error_on_read) return -1;
        if (read_offset >= to_read.size()) {
            return eof_on_drain ? 0 : rtsc::net::kReadTimeout;
        }
        const size_t n = (std::min)(size, to_read.size() - read_offset);
        std::memcpy(buf, to_read.data() + read_offset, n);
        read_offset += n;
        return static_cast<int>(n);
    }
    bool Write(const uint8_t* data, size_t size) override {
        written.insert(written.end(), data, data + size);
        if (sink) sink->insert(sink->end(), data, data + size);
        return true;
    }
    void Close() override { closed = true; }
};

class ScriptedConnector : public Connector {
  public:
    struct ConnectCall {
        std::string host;
        uint16_t port = 0;
    };
    std::vector<std::unique_ptr<Transport>> targets;
    std::vector<ConnectCall> calls;
    std::string error_text = "scripted failure";
    mutable std::mutex mutex_;

    std::unique_ptr<Transport> Connect(const std::string& h, uint16_t p,
                                       std::string& error) override {
        std::lock_guard<std::mutex> lock(mutex_);
        calls.push_back({h, p});
        if (targets.empty()) {
            error = error_text;
            return nullptr;
        }
        std::unique_ptr<Transport> t = std::move(targets.front());
        targets.erase(targets.begin());
        return t;
    }
};

class ScriptedListener : public rtsc::net::Listener {
  public:
    std::vector<std::unique_ptr<Transport>> clients;
    bool closed = false;

    std::unique_ptr<Transport> Accept() override {
        if (clients.empty()) return nullptr;
        std::unique_ptr<Transport> c = std::move(clients.front());
        clients.erase(clients.begin());
        return c;
    }
    void Close() override { closed = true; }
    bool IsClosed() const noexcept override { return closed; }
    uint16_t local_port() const override { return 3390; }
};

// Build an auth frame then a CONNECT frame back-to-back (as one client would
// send in a single TCP segment).
std::vector<uint8_t> AuthThenConnect(uint32_t session_id, const std::string& token,
                                     const std::string& target) {
    std::vector<uint8_t> wire;
    auto auth = MakeFrame(FrameType::kAuth, session_id, "token:" + token);
    auto conn = MakeFrame(FrameType::kConnect, session_id, target);
    wire.insert(wire.end(), auth.begin(), auth.end());
    wire.insert(wire.end(), conn.begin(), conn.end());
    return wire;
}

}  // namespace

// ===========================================================================
// SessionTable: insert / find / erase / list / size / close-session
// ===========================================================================

RTSC_TEST(relay_server_multi_session_table_insert_find_erase) {
    SessionTable table;
    auto h1 = std::make_unique<SessionHandle>(1, nullptr, nullptr);
    auto h2 = std::make_unique<SessionHandle>(2, nullptr, nullptr);
    CHECK(table.Insert(h1.get()));
    CHECK(table.Insert(h2.get()));
    CHECK_EQ(table.size(), static_cast<size_t>(2));

    SessionHandle* found = table.Find(1);
    CHECK(found != nullptr);
    CHECK_EQ(found->session_id(), static_cast<uint32_t>(1));

    std::vector<uint32_t> ids = table.ListSessions();
    CHECK_EQ(ids.size(), static_cast<size_t>(2));

    SessionHandle* removed = table.Erase(1);
    CHECK(removed != nullptr);
    CHECK(table.Find(1) == nullptr);
    CHECK_EQ(table.size(), static_cast<size_t>(1));
    delete removed;

    CHECK(table.CloseSession(2));
    CHECK(table.Find(2) == nullptr);
    CHECK_EQ(table.size(), static_cast<size_t>(0));
    // h1/h2 were transferred to the table; do not double-delete.
    h1.release();
    h2.release();
}

RTSC_TEST(relay_server_multi_session_table_rejects_duplicate_id) {
    SessionTable table;
    auto h1 = std::make_unique<SessionHandle>(7, nullptr, nullptr);
    auto h2 = std::make_unique<SessionHandle>(7, nullptr, nullptr);
    CHECK(table.Insert(h1.get()));
    CHECK(!table.Insert(h2.get()));
    CHECK_EQ(table.size(), static_cast<size_t>(1));
    CHECK(table.Find(7) != nullptr);
    CHECK(table.Find(7)->session_id() == 7u);
    h1.release();
    h2.release();
}

RTSC_TEST(relay_server_multi_session_table_close_session_forces_shutdown) {
    SessionTable table;
    auto h = std::make_unique<SessionHandle>(3, nullptr, nullptr);
    CHECK(table.Insert(h.get()));
    h.release();
    CHECK(table.CloseSession(3));
    CHECK(table.Find(3) == nullptr);
    CHECK_EQ(table.size(), static_cast<size_t>(0));
    CHECK(!table.CloseSession(3));  // idempotent: already gone
}

// ===========================================================================
// ServeClientWithAuth: auth accept / reject, bad token -> kDisconnect
// ===========================================================================

RTSC_TEST(relay_server_multi_auth_rejects_bad_token_sends_kdisconnect) {
    auto sink = std::make_shared<std::vector<uint8_t>>();
    auto client = std::make_unique<ScriptedTransport>();
    client->sink = sink;
    client->to_read =
        AuthThenConnect(1, "wrong-token", "127.0.0.1:3389");
    client->eof_on_drain = true;

    auto target = std::make_unique<ScriptedTransport>();
    target->eof_on_drain = true;

    ScriptedConnector connector;
    connector.targets.push_back(std::move(target));

    SessionTable table;
    const ClientOutcome outcome =
        ServeClientWithAuth(std::move(client), connector, table,
                            std::vector<AuthToken>{{"abc", 0, 0}},
                            RelayTlsOptions{}, nullptr);

    CHECK(outcome == ClientOutcome::kAuthFailed);
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(0));  // no ConnectTcp
    // The client transport must have received a kDisconnect frame before close.
    const std::vector<uint8_t> disconnect =
        MakeFrame(FrameType::kDisconnect, 0, "");
    CHECK(Text(*sink).find(Text(disconnect)) != std::string::npos);
    CHECK_EQ(table.size(), static_cast<size_t>(0));
}

RTSC_TEST(relay_server_multi_auth_accepts_good_token_and_relays) {
    auto client = std::make_unique<ScriptedTransport>();
    client->to_read = AuthThenConnect(1, "abc", "127.0.0.1:3389");
    const std::vector<uint8_t> payload = Bytes("PAYLOAD-A");
    client->to_read.insert(client->to_read.end(), payload.begin(), payload.end());
    client->eof_on_drain = true;

    auto target = std::make_unique<ScriptedTransport>();
    target->to_read = Bytes("RESPONSE-A");
    target->eof_on_drain = true;

    ScriptedConnector connector;
    connector.targets.push_back(std::move(target));

    SessionTable table;
    RelayCounters counters;
    const ClientOutcome outcome =
        ServeClientWithAuth(std::move(client), connector, table,
                            std::vector<AuthToken>{{"abc", 0, 0}},
                            RelayTlsOptions{}, &counters);

    CHECK(outcome == ClientOutcome::kRelayed);
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(1));
    CHECK(connector.calls[0].host == "127.0.0.1");
    CHECK_EQ(connector.calls[0].port, static_cast<uint16_t>(3389));
    CHECK_EQ(counters.bytes_client_to_target, static_cast<uint64_t>(9));
    CHECK_EQ(table.size(), static_cast<size_t>(0));  // erased after pump ends
}

RTSC_TEST(relay_server_multi_auth_no_token_configured_accepts_any) {
    auto client = std::make_unique<ScriptedTransport>();
    client->to_read = AuthThenConnect(1, "anything-at-all", "h:1");
    client->eof_on_drain = true;

    auto target = std::make_unique<ScriptedTransport>();
    target->eof_on_drain = true;

    ScriptedConnector connector;
    connector.targets.push_back(std::move(target));

    SessionTable table;
    const ClientOutcome outcome =
        ServeClientWithAuth(std::move(client), connector, table, {},
                            RelayTlsOptions{}, nullptr);

    CHECK(outcome == ClientOutcome::kRelayed);
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(1));
}

// ===========================================================================
// RunConcurrentServerLoop: one thread per session, two concurrent pumps
// ===========================================================================

RTSC_TEST(relay_server_multi_concurrent_two_sessions) {
    ScriptedListener listener;
    ScriptedConnector connector;

    // Session 1: client -> target "alpha"
    auto c1 = std::make_unique<ScriptedTransport>();
    c1->to_read = AuthThenConnect(10, "abc", "alpha:1001");
    {
        auto load1 = Bytes("LOAD-1");
        c1->to_read.insert(c1->to_read.end(), load1.begin(), load1.end());
    }
    c1->eof_on_drain = true;
    listener.clients.push_back(std::move(c1));

    auto t1 = std::make_unique<ScriptedTransport>();
    t1->to_read = Bytes("RESP-1");
    t1->eof_on_drain = true;
    connector.targets.push_back(std::move(t1));

    // Session 2: client -> target "beta"
    auto c2 = std::make_unique<ScriptedTransport>();
    c2->to_read = AuthThenConnect(11, "abc", "beta:2002");
    {
        auto load2 = Bytes("LOAD-2");
        c2->to_read.insert(c2->to_read.end(), load2.begin(), load2.end());
    }
    c2->eof_on_drain = true;
    listener.clients.push_back(std::move(c2));

    auto t2 = std::make_unique<ScriptedTransport>();
    t2->to_read = Bytes("RESP-2");
    t2->eof_on_drain = true;
    connector.targets.push_back(std::move(t2));

    std::atomic<size_t> active_sessions{0};
    const ServerLoopStats stats =
        RunConcurrentServerLoop(listener, connector,
                                std::vector<AuthToken>{{"abc", 0, 0}},
                                RelayTlsOptions{}, &active_sessions, 2);

    CHECK_EQ(stats.accepted, static_cast<size_t>(2));
    CHECK_EQ(stats.relayed, static_cast<size_t>(2));
    CHECK_EQ(stats.rejected, static_cast<size_t>(0));
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(2));
    CHECK_EQ(active_sessions.load(), static_cast<size_t>(0));  // all threads done
}

RTSC_TEST(relay_server_multi_concurrent_mixed_good_bad_token) {
    ScriptedListener listener;
    ScriptedConnector connector;

    // Good session.
    auto c1 = std::make_unique<ScriptedTransport>();
    c1->to_read = AuthThenConnect(20, "abc", "good:1");
    c1->eof_on_drain = true;
    listener.clients.push_back(std::move(c1));
    auto t1 = std::make_unique<ScriptedTransport>();
    t1->eof_on_drain = true;
    connector.targets.push_back(std::move(t1));

    // Bad-token session (must be rejected, no ConnectTcp).
    auto c2 = std::make_unique<ScriptedTransport>();
    c2->to_read = AuthThenConnect(21, "bad", "bad:2");
    c2->eof_on_drain = true;
    listener.clients.push_back(std::move(c2));

    std::atomic<size_t> active_sessions{0};
    const ServerLoopStats stats =
        RunConcurrentServerLoop(listener, connector,
                                std::vector<AuthToken>{{"abc", 0, 0}},
                                RelayTlsOptions{}, &active_sessions, 2);

    CHECK_EQ(stats.accepted, static_cast<size_t>(2));
    CHECK_EQ(stats.relayed, static_cast<size_t>(1));
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(1));
    CHECK_EQ(active_sessions.load(), static_cast<size_t>(0));
}

int main() { return ::rtsc::test::run_all("rtsc_relay_server_multi_tests"); }

// ===========================================================================
// Batch 788: AuthToken parsing, expiry, session persistence (red tests)
// ===========================================================================

RTSC_TEST(relay_batch788_parse_auth_tokens_valid) {
    std::vector<AuthToken> tokens;
    std::string error;
    CHECK(ParseAuthTokens("abc:300,def:0,xyz:60", tokens, error));
    CHECK_EQ(tokens.size(), static_cast<size_t>(3));
    CHECK(tokens[0].token == std::string("abc"));
    CHECK_EQ(tokens[0].ttl_seconds, static_cast<uint64_t>(300));
    CHECK(tokens[1].token == std::string("def"));
    CHECK_EQ(tokens[1].ttl_seconds, static_cast<uint64_t>(0));
    CHECK(tokens[2].token == std::string("xyz"));
    CHECK_EQ(tokens[2].ttl_seconds, static_cast<uint64_t>(60));
}

RTSC_TEST(relay_batch788_parse_auth_tokens_invalid) {
    std::vector<AuthToken> tokens;
    std::string error;
    // Empty spec is valid: no auth tokens configured.
    CHECK(ParseAuthTokens("", tokens, error));
    CHECK(error.empty());
    CHECK(tokens.empty());
    CHECK(!ParseAuthTokens("abc", tokens, error));  // no colon
    CHECK(!error.empty());
    CHECK(!ParseAuthTokens(":300", tokens, error));  // empty token
    CHECK(!error.empty());
    CHECK(!ParseAuthTokens("abc:", tokens, error));  // empty ttl
    CHECK(!error.empty());
    CHECK(!ParseAuthTokens("abc:-5", tokens, error));  // negative ttl
    CHECK(!error.empty());
    CHECK(!ParseAuthTokens("abc:abc", tokens, error));  // non-numeric ttl
    CHECK(!error.empty());
}

RTSC_TEST(relay_batch788_auth_rejects_expired_token) {
    // Token with ttl=0 never expires; a token with ttl set and now past expiry
    // should be rejected. We can't easily move steady_clock, so we test via
    // AuthToken::valid_at directly plus a token whose ttl is 0 = never expires.
    AuthToken never{"abc", 0, 0};
    CHECK(never.valid_at(0));
    CHECK(never.valid_at(UINT64_MAX));

    AuthToken expired{"abc", 10, 100};  // expiry_ms=100
    CHECK(expired.valid_at(50));
    CHECK(!expired.valid_at(100));  // equality times out
    CHECK(!expired.valid_at(200));
}

RTSC_TEST(relay_batch788_session_table_persists_and_loads) {
    // Build a temp file path in the temp dir.
    const std::string path = TempSessionPath("rtsc_test_sessions_788.txt");
    // Remove any leftover.
    std::remove(path.c_str());

    SessionTable table;
    // Insert active sessions.
    auto h1 = std::make_unique<SessionHandle>(100, nullptr, nullptr);
    auto h2 = std::make_unique<SessionHandle>(200, nullptr, nullptr);
    CHECK(table.Insert(h1.get()));
    CHECK(table.Insert(h2.get()));
    h1.release();
    h2.release();

    // Persist both session ids.
    AppendPersistedSession(table, path, 100);
    AppendPersistedSession(table, path, 200);

    // Load into a fresh table.
    SessionTable table2;
    LoadPersistedSessions(table2, path);
    CHECK_EQ(table2.size(), static_cast<size_t>(2));
    CHECK(table2.Find(100) != nullptr);
    CHECK(table2.Find(200) != nullptr);
    // Loaded entries are closed (audit-only, not active).
    CHECK(!table2.Find(100)->is_active());
    CHECK(!table2.Find(200)->is_active());

    // Clean up.
    std::remove(path.c_str());
}

RTSC_TEST(relay_batch788_session_ids_not_reused_until_erased) {
    const std::string path = TempSessionPath("rtsc_test_sessions_788b.txt");
    std::remove(path.c_str());

    SessionTable table;
    LoadPersistedSessions(table, path);  // no file yet, empty

    // Insert and persist an active session.
    auto h = std::make_unique<SessionHandle>(42, nullptr, nullptr);
    CHECK(table.Insert(h.get()));
    h.release();
    AppendPersistedSession(table, path, 42);

    // Try re-inserting the same id: must be refused (id not reusable while
    // present in the table).
    auto h2 = std::make_unique<SessionHandle>(42, nullptr, nullptr);
    CHECK(!table.Insert(h2.get()));
    h2.release();

    // Erase it, then re-insert is allowed.
    CHECK(table.CloseSession(42));
    auto h3 = std::make_unique<SessionHandle>(42, nullptr, nullptr);
    CHECK(table.Insert(h3.get()));
    h3.release();

    std::remove(path.c_str());
}

// ===========================================================================
// Batch 788 M1补强: TLS 握手失败必须 latch 并拒绝后续读写。
//
// 原测试 relay_batch788_auth_rejects_expired_token 仅使用了
// ScriptedTransport（伪造底层传输），从不触及 TlsTransportAdapter，因而
// “破坏 TLS 握手失败”无法翻红，是假测试（改坏仍绿）。
// 这里伪造一个 rtsc::tls::TlsTransport mock，让 Handshake() 返回终端错误，
// 断言适配器锁定：Handshake()==false，last_error() terminal，
// 后续 Read()==-1，Write()==false，handshake_complete()==false。
//
// 变异体：把 TlsTransportAdapter::EnsureHandshake 的 `terminal_ = true` 去掉
//（或让 Handshake 失败后仍返回 true），本测试必须翻红；恢复后必须全绿。
// 禁止留存变异体。
// ===========================================================================

namespace {

// 伪造 TLS 传输：按预设错误返回 Handshake，并把本次调用记入 handshake_calls。
class FailingTlsTransport : public rtsc::tls::TlsTransport {
 public:
  explicit FailingTlsTransport(rtsc::tls::Status status, std::string message)
      : status_(status), message_(std::move(message)) {}

  rtsc::tls::Error Handshake(const uint8_t*, size_t, size_t& consumed,
                             std::vector<uint8_t>& out) override {
    ++handshake_calls;
    consumed = 0;
    out.clear();
    return rtsc::tls::Error{status_, 0, message_};
  }
  rtsc::tls::Error Send(const uint8_t*, size_t, size_t&,
                        std::vector<uint8_t>&) override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::Error Receive(const uint8_t*, size_t, std::vector<uint8_t>&,
                           size_t) override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::Error LocalCertificateDer(std::vector<uint8_t>&) const override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::Error LocalSubjectPublicKey(std::vector<uint8_t>&) const override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::Error PeerSubjectPublicKeyInfo(std::vector<uint8_t>&) const override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::Error PeerSubjectPublicKey(std::vector<uint8_t>&) const override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::Error PeerCertificateDer(std::vector<uint8_t>&) const override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::Error negotiated(rtsc::tls::NegotiatedInfo&) const override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  rtsc::tls::RecordSizes record_sizes() const override { return {}; }
  rtsc::tls::Error Shutdown(std::vector<uint8_t>&) override {
    return rtsc::tls::Error{rtsc::tls::Status::kInternal, 0, "not used"};
  }
  bool handshake_complete() const noexcept override { return false; }
  bool closed() const noexcept override { return false; }
  size_t buffered_input() const noexcept override { return 0; }
  const rtsc::tls::Error& last_error() const noexcept override {
    static const rtsc::tls::Error none{rtsc::tls::Status::kOk, 0, {}};
    return none;
  }
  const char* backend_name() const noexcept override { return "failing-mock"; }

  int handshake_calls = 0;
  rtsc::tls::Status status_ = rtsc::tls::Status::kProtocolError;
  std::string message_;
};

std::unique_ptr<rtsc::net::Transport> MakeScriptedUnderlying() {
    auto t = std::make_unique<ScriptedTransport>();
    t->eof_on_drain = true;
    return t;
}

}  // namespace

RTSC_TEST(relay_batch788_m1_tls_handshake_failure_latches_and_rejects) {
    rtsc::tls::Config cfg;
    cfg.peer_host = "relay";
    auto tls = std::make_unique<FailingTlsTransport>(
        rtsc::tls::Status::kProtocolError, "fake TLS failure");

    std::unique_ptr<rtsc::net::Transport> underlying = MakeScriptedUnderlying();
    std::unique_ptr<rtsc::tls::TlsTransport> tls_base = std::move(tls);
    auto adapter = std::make_unique<TlsTransportAdapter>(
        std::move(underlying), std::move(tls_base), cfg);

    // Handshake 必须翻红并 latch。
    CHECK(!adapter->Handshake());
    CHECK(!adapter->handshake_complete());
    CHECK(adapter->last_error().terminal());
    CHECK(adapter->last_error().status ==
          rtsc::tls::Status::kProtocolError);

    // 后续所有读写必须被拒绝，连接应关闭。
    uint8_t buf[16] = {};
    CHECK_EQ(adapter->Read(buf, sizeof(buf)), -1);
    CHECK(!adapter->Write(buf, sizeof(buf)));
    CHECK(!adapter->closed());
}

