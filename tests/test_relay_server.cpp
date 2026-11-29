// rtsc_relay_server (批782): standalone TCP relay executable. These cases pin
// the pure CONNECT-target parser and the injectable accept/serve loop; no real
// socket is opened here.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "rtsc/net/relay/relay.h"
#include "rtsc/net/relay/relay_server.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

using namespace rtsc::relay;
using rtsc::net::Transport;

std::vector<uint8_t> Bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

std::string Text(const std::vector<uint8_t>& v) {
    return std::string(v.begin(), v.end());
}

std::vector<uint8_t> MakeConnectFrame(const std::string& target,
                                      uint32_t session_id = 1) {
    RelayFrame frame;
    frame.session_id = session_id;
    frame.type = FrameType::kConnect;
    frame.payload = Bytes(target);
    return EncodeRelayFrame(frame);
}

// Bytes written to a transport are also mirrored into a shared sink that
// outlives the transport itself, so a scripted target can be destroyed inside
// ServeClient while the test still inspects what was forwarded to it.
struct ByteSink {
    std::vector<uint8_t> bytes;
    int write_calls = 0;
    bool closed = false;
};

class ScriptedTransport : public Transport {
  public:
    explicit ScriptedTransport(std::shared_ptr<ByteSink> sink = nullptr)
        : sink_(std::move(sink)) {}

    std::vector<uint8_t> to_read;
    bool eof_on_drain = false;
    bool closed = false;
    int read_calls = 0;

    int Read(uint8_t* buf, size_t size) override {
        ++read_calls;
        if (read_offset_ >= to_read.size()) {
            return eof_on_drain ? 0 : rtsc::net::kReadTimeout;
        }
        const size_t n = (std::min)(size, to_read.size() - read_offset_);
        std::memcpy(buf, to_read.data() + read_offset_, n);
        read_offset_ += n;
        return static_cast<int>(n);
    }
    bool Write(const uint8_t* data, size_t size) override {
        written_.insert(written_.end(), data, data + size);
        if (sink_) {
            sink_->bytes.insert(sink_->bytes.end(), data, data + size);
            ++sink_->write_calls;
        }
        return true;
    }
    void Close() override {
        closed = true;
        if (sink_) sink_->closed = true;
    }

    const std::vector<uint8_t>& written() const { return written_; }

  private:
    std::shared_ptr<ByteSink> sink_;
    std::vector<uint8_t> written_;
    size_t read_offset_ = 0;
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

    std::unique_ptr<Transport> Connect(const std::string& h, uint16_t p,
                                       std::string& error) override {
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

}  // namespace

// ---- CONNECT payload parser (pure) -----------------------------------------

RTSC_TEST(relay_server_parse_connect_target_valid) {
    ConnectTarget t;
    CHECK(ParseConnectTarget("127.0.0.1:3389", t));
    CHECK(t.host == "127.0.0.1");
    CHECK_EQ(t.port, static_cast<uint16_t>(3389));

    CHECK(ParseConnectTarget("localhost:1", t));
    CHECK(t.host == "localhost");
    CHECK_EQ(t.port, static_cast<uint16_t>(1));

    CHECK(ParseConnectTarget("example.com:65535", t));
    CHECK(t.host == "example.com");
    CHECK_EQ(t.port, static_cast<uint16_t>(65535));
}

RTSC_TEST(relay_server_parse_connect_target_rejects_bad_port) {
    ConnectTarget t;
    CHECK(!ParseConnectTarget("host:0", t));
    CHECK(!ParseConnectTarget("host:65536", t));
    CHECK(!ParseConnectTarget("host:99999", t));
    CHECK(!ParseConnectTarget("host:-1", t));
    CHECK(!ParseConnectTarget("host:12ab", t));
    CHECK(!ParseConnectTarget("host:", t));
    CHECK(!ParseConnectTarget("host:abc", t));
    CHECK(!ParseConnectTarget("host:4294967296", t));
}

RTSC_TEST(relay_server_parse_connect_target_rejects_malformed) {
    ConnectTarget t;
    CHECK(!ParseConnectTarget("", t));
    CHECK(!ParseConnectTarget("no-colon", t));
    CHECK(!ParseConnectTarget(":3389", t));
    CHECK(!ParseConnectTarget("a:b:3389", t));
    CHECK(!ParseConnectTarget("host: 3389", t));
    CHECK(!ParseConnectTarget("host :3389", t));
    CHECK(!ParseConnectTarget("host:3389 ", t));
}

RTSC_TEST(relay_server_parse_connect_target_length_boundary) {
    const std::string host(kMaxConnectTargetBytes - 2, 'a');
    ConnectTarget t;
    CHECK(ParseConnectTarget(host + ":1", t));
    CHECK(t.host.size() == kMaxConnectTargetBytes - 2);
    CHECK_EQ(t.port, static_cast<uint16_t>(1));

    const std::string too_long(kMaxConnectTargetBytes - 1, 'a');
    CHECK(!ParseConnectTarget(too_long + ":1", t));
}

// ---- Per-client serve logic (injectable transports + connector) ------------

RTSC_TEST(relay_server_serve_client_relays_both_directions) {
    auto client = std::make_unique<ScriptedTransport>();
    client->to_read = MakeConnectFrame("127.0.0.1:3389");
    const std::vector<uint8_t> request = Bytes("REQUEST-BYTES");
    client->to_read.insert(client->to_read.end(), request.begin(), request.end());
    client->eof_on_drain = true;

    auto target_sink = std::make_shared<ByteSink>();
    auto target = std::make_unique<ScriptedTransport>(target_sink);
    target->to_read = Bytes("RESPONSE-BYTES");
    target->eof_on_drain = true;

    ScriptedConnector connector;
    connector.targets.push_back(std::move(target));

    RelayCounters counters;
    const ClientOutcome outcome = ServeClient(*client, connector, &counters);

    CHECK(outcome == ClientOutcome::kRelayed);
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(1));
    CHECK(connector.calls[0].host == "127.0.0.1");
    CHECK_EQ(connector.calls[0].port, static_cast<uint16_t>(3389));
    CHECK(Text(target_sink->bytes) == "REQUEST-BYTES");
    CHECK(Text(client->written()) == "RESPONSE-BYTES");
    CHECK_EQ(counters.bytes_client_to_target, static_cast<uint64_t>(13));
    CHECK_EQ(counters.bytes_target_to_client, static_cast<uint64_t>(14));
    CHECK(target_sink->closed);
}

RTSC_TEST(relay_server_serve_client_one_side_eof_drains_other) {
    auto client = std::make_unique<ScriptedTransport>();
    client->to_read = MakeConnectFrame("h:1234");
    client->eof_on_drain = true;

    auto target_sink = std::make_shared<ByteSink>();
    auto target = std::make_unique<ScriptedTransport>(target_sink);
    target->to_read = Bytes("TAIL-FROM-TARGET");
    target->eof_on_drain = true;

    ScriptedConnector connector;
    connector.targets.push_back(std::move(target));

    const ClientOutcome outcome = ServeClient(*client, connector);

    CHECK(outcome == ClientOutcome::kRelayed);
    CHECK(Text(client->written()) == "TAIL-FROM-TARGET");
    CHECK(target_sink->bytes.empty());
    CHECK(client->closed);
    CHECK(target_sink->closed);
}

RTSC_TEST(relay_server_serve_client_rejects_bad_connect_frame) {
    ScriptedConnector connector;

    auto wrong_type = std::make_unique<ScriptedTransport>();
    RelayFrame data;
    data.type = FrameType::kData;
    data.payload = Bytes("h:1");
    wrong_type->to_read = EncodeRelayFrame(data);
    wrong_type->eof_on_drain = true;
    CHECK(ServeClient(*wrong_type, connector) == ClientOutcome::kBadConnectFrame);

    auto bad_payload = std::make_unique<ScriptedTransport>();
    bad_payload->to_read = MakeConnectFrame("not-a-target");
    bad_payload->eof_on_drain = true;
    CHECK(ServeClient(*bad_payload, connector) == ClientOutcome::kBadConnectFrame);

    auto truncated = std::make_unique<ScriptedTransport>();
    std::vector<uint8_t> full = MakeConnectFrame("h:1");
    truncated->to_read.assign(full.begin(), full.end() - 1);
    truncated->eof_on_drain = true;
    CHECK(ServeClient(*truncated, connector) == ClientOutcome::kBadConnectFrame);

    CHECK_EQ(connector.calls.size(), static_cast<size_t>(0));
}

RTSC_TEST(relay_server_serve_client_reports_connect_failure) {
    auto client = std::make_unique<ScriptedTransport>();
    client->to_read = MakeConnectFrame("unreachable:3389");
    client->eof_on_drain = true;

    ScriptedConnector connector;  // no targets => Connect() fails
    CHECK(ServeClient(*client, connector) == ClientOutcome::kTargetConnectFailed);
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(1));
}

// ---- Injectable accept loop -------------------------------------------------

RTSC_TEST(relay_server_run_loop_accepts_and_serves_each_client) {
    ScriptedListener listener;
    ScriptedConnector connector;

    for (const std::string& payload : {"FIRST", "SECOND"}) {
        auto client = std::make_unique<ScriptedTransport>();
        client->to_read = MakeConnectFrame("target:4321");
        const std::vector<uint8_t> payload_bytes = Bytes(payload);
        client->to_read.insert(client->to_read.end(), payload_bytes.begin(),
                               payload_bytes.end());
        client->eof_on_drain = true;
        listener.clients.push_back(std::move(client));

        auto target = std::make_unique<ScriptedTransport>();
        target->eof_on_drain = true;
        connector.targets.push_back(std::move(target));
    }

    const ServerLoopStats stats = RunServerLoop(listener, connector, 2);

    CHECK_EQ(stats.accepted, static_cast<size_t>(2));
    CHECK_EQ(stats.relayed, static_cast<size_t>(2));
    CHECK_EQ(stats.rejected, static_cast<size_t>(0));
    CHECK_EQ(stats.connect_failed, static_cast<size_t>(0));
    CHECK_EQ(connector.calls.size(), static_cast<size_t>(2));
}

RTSC_TEST(relay_server_run_loop_stops_when_listener_returns_null) {
    ScriptedListener listener;
    ScriptedConnector connector;

    auto client = std::make_unique<ScriptedTransport>();
    client->to_read = MakeConnectFrame("target:4321");
    client->eof_on_drain = true;
    listener.clients.push_back(std::move(client));

    auto target = std::make_unique<ScriptedTransport>();
    target->eof_on_drain = true;
    connector.targets.push_back(std::move(target));

    const ServerLoopStats stats = RunServerLoop(listener, connector, 10);
    CHECK_EQ(stats.accepted, static_cast<size_t>(1));
    CHECK_EQ(stats.relayed, static_cast<size_t>(1));
}

int main() { return ::rtsc::test::run_all("rtsc_relay_server_tests"); }
