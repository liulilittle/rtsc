// rtsc_relay_server: a standalone TCP relay. It listens on a port, accepts a
// client, performs an optional TLS handshake, reads one CONNECT frame naming a
// remote host:port, opens a TCP connection to that target, then forwards bytes
// between the two in both directions until one side closes.
//
// Usage:
//   rtsc_relay_server [--port N] [--host ADDR] [--once]
//                     [--auth-tokens "tok1:ttl1,tok2:ttl2"]
//                     [--tls-insecure | --tls-trust tofu|pinned|strict]
//                     [--tls-pinned-spki HEX32] [--sessions-file PATH]
//                     [--max-clients N]
//
//   --port N            listen port (default 3390; 1..65535)
//   --host ADDR         bind address (default 0.0.0.0)
//   --once              exit after serving a single client (useful for tests)
//   --auth-tokens SPEC  require clients to present "token:TOKEN" in the leading
//                       kAuth frame. SPEC = "tok1:ttl1,tok2:ttl2" where ttl is
//                       seconds until expiry (0 = never). Empty (default)
//                       allows all clients (backward compatible). Expired or
//                       unknown tokens are rejected with kDisconnect.
//   --tls-insecure      accept any peer certificate (isolated environments only)
//   --tls-trust MODE    certificate validation: tofu (chain only), pinned
//                       (pin IS the identity), strict (chain + hostname)
//   --tls-pinned-spki   base64-encoded SHA-256 of the pinned SubjectPublicKeyInfo
//   --sessions-file PATH persist session table to disk (append-only session id
//                       log, loaded on startup as closed sessions for audit)
//   --max-clients N     stop accepting after N connections (0 = no cap)
//   --help              print this help

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/net/relay/relay_server.h"
#include "rtsc/net/transport.h"
#include "rtsc/util/crash_guard.h"

namespace {

constexpr const char* kVersion = "rtsc_relay_server 0.1.0";

struct Options {
    uint16_t port = 3390;
    std::string host = "0.0.0.0";
    bool once = false;
    std::vector<rtsc::relay::AuthToken> auth_tokens;
    bool tls_enabled = false;
    bool tls_insecure = false;
    std::string tls_trust = "tofu";
    std::array<uint8_t, 32> pinned_spki_sha256{};
    bool pin_is_set = false;
    std::string sessions_file;
    size_t max_clients = 0;
};

void PrintUsage() {
    std::printf(
        "%s\n"
        "usage: rtsc_relay_server [--port N] [--host ADDR] [--once]\n"
        "                         [--auth-tokens \"tok1:ttl1,tok2:ttl2\"]\n"
        "                         [--tls-insecure | --tls-trust tofu|pinned|strict]\n"
        "                         [--tls-pinned-spki HEX32] [--sessions-file PATH]\n"
        "                         [--max-clients N] [--help]\n"
        "\n"
        "  --port N            listen port, 1..65535 (default 3390)\n"
        "  --host ADDR         bind address (default 0.0.0.0)\n"
        "  --once              exit after serving one client\n"
        "  --auth-tokens SPEC  require clients to present \"token:TOKEN\" in the\n"
        "                      leading kAuth frame; SPEC = \"tok1:ttl1,tok2:ttl2\",\n"
        "                      ttl in seconds (0 = never expires). Empty = no auth.\n"
        "  --tls-insecure      accept any peer certificate (isolated environments)\n"
        "  --tls-trust MODE    cert validation: tofu (default), pinned, strict\n"
        "  --tls-pinned-spki   hex-encoded SHA-256 of pinned SubjectPublicKeyInfo\n"
        "  --sessions-file PATH  persist session table to disk\n"
        "  --max-clients N     stop after N connections (0 = no cap)\n"
        "  --help              show this help\n",
        kVersion);
}

bool ParsePort(const std::string& text, uint16_t& out) {
    if (text.empty()) return false;
    unsigned long value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10UL + static_cast<unsigned long>(c - '0');
        if (value > 65535UL) return false;
    }
    if (value == 0) return false;
    out = static_cast<uint16_t>(value);
    return true;
}

bool ParseHex32(const std::string& text, std::array<uint8_t, 32>& out) {
    if (text.size() != 64) return false;
    for (size_t i = 0; i < 32; ++i) {
        unsigned int hi = 0, lo = 0;
        const char hc = text[2 * i];
        const char lc = text[2 * i + 1];
        if (hc >= '0' && hc <= '9') hi = hc - '0';
        else if (hc >= 'a' && hc <= 'f') hi = hc - 'a' + 10;
        else if (hc >= 'A' && hc <= 'F') hi = hc - 'A' + 10;
        else return false;
        if (lc >= '0' && lc <= '9') lo = lc - '0';
        else if (lc >= 'a' && lc <= 'f') lo = lc - 'a' + 10;
        else if (lc >= 'A' && lc <= 'F') lo = lc - 'A' + 10;
        else return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

bool ParseOptions(int argc, char** argv, Options& out) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return false;
        }
        if (arg == "--port") {
            if (i + 1 >= argc || !ParsePort(argv[++i], out.port)) {
                std::fprintf(stderr, "invalid --port value\n");
                return false;
            }
        } else if (arg == "--host") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--host requires a value\n");
                return false;
            }
            out.host = argv[++i];
        } else if (arg == "--once") {
            out.once = true;
            out.max_clients = 1;
        } else if (arg == "--auth-tokens") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--auth-tokens requires a value\n");
                return false;
            }
            std::string error;
            if (!rtsc::relay::ParseAuthTokens(argv[++i], out.auth_tokens, error)) {
                std::fprintf(stderr, "invalid --auth-tokens: %s\n", error.c_str());
                return false;
            }
        } else if (arg == "--tls-insecure") {
            out.tls_enabled = true;
            out.tls_insecure = true;
        } else if (arg == "--tls-trust") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--tls-trust requires a value\n");
                return false;
            }
            out.tls_enabled = true;
            out.tls_trust = argv[++i];
            if (out.tls_trust != "tofu" && out.tls_trust != "pinned" &&
                out.tls_trust != "strict") {
                std::fprintf(stderr, "invalid --tls-trust value (tofu|pinned|strict)\n");
                return false;
            }
        } else if (arg == "--tls-pinned-spki") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--tls-pinned-spki requires a value\n");
                return false;
            }
            out.tls_enabled = true;
            out.pin_is_set =
                ParseHex32(argv[++i], out.pinned_spki_sha256);
            if (!out.pin_is_set) {
                std::fprintf(stderr, "invalid --tls-pinned-spki (expect 64 hex chars)\n");
                return false;
            }
        } else if (arg == "--sessions-file") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--sessions-file requires a value\n");
                return false;
            }
            out.sessions_file = argv[++i];
        } else if (arg == "--max-clients") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--max-clients requires a value\n");
                return false;
            }
            unsigned long value = 0;
            const std::string text = argv[++i];
            for (const char c : text) {
                if (c < '0' || c > '9') {
                    std::fprintf(stderr, "invalid --max-clients value\n");
                    return false;
                }
                value = value * 10UL + static_cast<unsigned long>(c - '0');
            }
            out.max_clients = static_cast<size_t>(value);
        } else {
            std::fprintf(stderr, "unknown option: %s\n", arg.c_str());
            PrintUsage();
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    ::rtsc::util::InstallCrashGuard("rtsc_relay_server");

    Options options;
    if (!ParseOptions(argc, argv, options)) {
        return (argc > 1 && (std::string(argv[1]) == "--help" ||
                             std::string(argv[1]) == "-h"))
                   ? 0
                   : 2;
    }

    std::string error;
    std::unique_ptr<rtsc::net::Listener> listener =
        rtsc::net::ListenTcp(options.host, options.port, error);
    if (!listener) {
        std::fprintf(stderr, "listen %s:%u failed: %s\n", options.host.c_str(),
                     static_cast<unsigned>(options.port), error.c_str());
        return 1;
    }
    std::printf("%s listening on %s:%u (auth=%s tls=%s sessions=%s)\n", kVersion,
                options.host.c_str(), static_cast<unsigned>(listener->local_port()),
                options.auth_tokens.empty() ? "off" : "on",
                options.tls_enabled ? "on" : "off",
                options.sessions_file.empty() ? "off" : "on");

    rtsc::relay::RelayTlsOptions tls_options;
    tls_options.tls_enabled = options.tls_enabled;
    tls_options.tls_insecure = options.tls_insecure;
    tls_options.tls_trust = options.tls_trust;
    tls_options.pinned_spki_sha256 = options.pinned_spki_sha256;
    tls_options.pin_is_set = options.pin_is_set;

    std::unique_ptr<rtsc::relay::Connector> connector =
        rtsc::relay::MakeTcpConnector();

    std::atomic<size_t> active_sessions{0};

    const rtsc::relay::ServerLoopStats stats =
        rtsc::relay::RunConcurrentServerLoop(
            *listener, *connector, options.auth_tokens, tls_options,
            &active_sessions, options.max_clients, options.sessions_file);

    std::printf(
        "relay stopped: accepted=%zu relayed=%zu rejected=%zu "
        "connect_failed=%zu active_sessions=%zu\n",
        stats.accepted, stats.relayed, stats.rejected, stats.connect_failed,
        active_sessions.load());
    return 0;
}
