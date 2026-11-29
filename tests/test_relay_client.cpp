// Relay client transport (批783): the client-side counterpart of
// rtsc_relay_server. It opens a TCP connection to the relay, sends one CONNECT
// frame naming the final RDP target, and then exposes the remaining byte stream
// as a plain Transport. These cases pin the CONNECT frame construction and the
// send-failure path with injected transports (no real sockets).

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/net/relay/relay.h"
#include "rtsc/net/relay/relay_client.h"
#include "rtsc/net/relay/relay_server.h"
#include "rtsc/net/transport.h"
#include "test_framework.h"
#include "test_main.h"

using rtsc::net::Transport;
using namespace rtsc::relay;

namespace {

class RecordingTransport : public Transport {
  public:
    std::vector<uint8_t> written;
    bool write_ok = true;
    bool closed = false;

    int Read(uint8_t*, size_t) override { return rtsc::net::kReadTimeout; }
    bool Write(const uint8_t* data, size_t size) override {
        if (!write_ok) return false;
        written.insert(written.end(), data, data + size);
        return true;
    }
    void Close() override { closed = true; }
};

}  // namespace

RTSC_TEST(relay_client_connect_frame_names_target_and_preserves_session) {
    RecordingTransport tcp;
    std::string error;
    const bool ok = SendRelayConnect(tcp, "10.1.2.3", 3389, 7, error);
    CHECK(ok);
    CHECK(error.empty());
    CHECK_EQ(tcp.written.size(), kRelayHeaderSize + std::strlen("10.1.2.3:3389"));

    RelayFrame frame;
    size_t consumed = 0;
    CHECK(DecodeRelayFrame(tcp.written.data(), tcp.written.size(), frame,
                           consumed));
    CHECK_EQ(consumed, tcp.written.size());
    CHECK_EQ(static_cast<int>(frame.type), static_cast<int>(FrameType::kConnect));
    CHECK_EQ(frame.session_id, static_cast<uint32_t>(7));
    CHECK(std::string(frame.payload.begin(), frame.payload.end()) ==
          "10.1.2.3:3389");
}

RTSC_TEST(relay_client_connect_frame_rejects_bad_target) {
    RecordingTransport tcp;
    std::string error;
    CHECK(!SendRelayConnect(tcp, "", 3389, 1, error));
    CHECK(!error.empty());
    CHECK(tcp.written.empty());

    error.clear();
    CHECK(!SendRelayConnect(tcp, "host", 0, 1, error));
    CHECK(!error.empty());
    CHECK(tcp.written.empty());

    error.clear();
    CHECK(!SendRelayConnect(tcp, "has space", 3389, 1, error));
    CHECK(!error.empty());
    CHECK(tcp.written.empty());

    // A ':' in the host would desynchronise the server's own parser, which
    // splits at the single colon: reject it before it reaches the wire.
    error.clear();
    CHECK(!SendRelayConnect(tcp, "a:b", 3389, 1, error));
    CHECK(!error.empty());
    CHECK(tcp.written.empty());

    // Control characters (e.g. a smuggled NUL) must be refused for the same
    // reason: the server's target text would no longer name what we validated.
    error.clear();
    CHECK(!SendRelayConnect(tcp, std::string("ab\0cd", 5), 3389, 1, error));
    CHECK(!error.empty());
    CHECK(tcp.written.empty());
}

RTSC_TEST(relay_client_connect_frame_reports_write_failure) {
    RecordingTransport tcp;
    tcp.write_ok = false;
    std::string error;
    CHECK(!SendRelayConnect(tcp, "10.1.2.3", 3389, 1, error));
    CHECK(!error.empty());
}

RTSC_TEST(relay_client_connect_frame_length_boundary) {
    RecordingTransport tcp;
    std::string error;
    const std::string max_host(kMaxConnectTargetBytes - 1 - 5, 'a');
    CHECK(SendRelayConnect(tcp, max_host, 3389, 2, error));
    CHECK(error.empty());

    RecordingTransport tcp2;
    std::string error2;
    const std::string too_long(kMaxConnectTargetBytes, 'a');
    CHECK(!SendRelayConnect(tcp2, too_long, 3389, 2, error2));
    CHECK(!error2.empty());
    CHECK(tcp2.written.empty());
}

int main() { return ::rtsc::test::run_all("rtsc_relay_client_tests"); }
