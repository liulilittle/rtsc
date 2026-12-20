// rtsc_gui: a runnable RDP client that ties the connection driver, the
// graphics pipeline, and a window backend together.
//
// Usage:
//   rtsc_gui <host> [port] [domain] [user] [password] [width] [height] [backend]
//
// The backend is one of "headless" (default when no display is available),
// "win32", "x11", or "wayland"; an empty value asks for the platform default.
// The tool connects, then loops: pump the socket, composite the surface into
// the window, present, and forward window input as Fast-Path input PDUs.

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#endif

#include "connection_info_dialog_win32.h"
#include "connect_dialog_win32.h"
#include "diag_format.h"
#include "view_size_tracker.h"
#include "error_dialog_win32.h"
#include "help_dialog_win32.h"
#include "file_trace.h"
#include "mstsc_args.h"
#include "screenshot_save.h"
#include "usb_reconcile.h"
#include "usb_spec.h"
#include "cli_args.h"
#include "rtsc/ui/window.h"
#include "rtsc/client/client.h"
#include "rtsc/debug/gui_debug_host.h"
#include "rtsc/debug/pending_command_queue.h"
#include "rtsc/debug/ui_debug_server.h"
#include "rtsc/proto/utf16.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <unordered_set>
#include "rtsc/audio/audio_sink.h"
#include "rtsc/audio/wasapi_capture.h"
#include "rtsc/audio/wasapi_render.h"
#include "rtsc/audio/wav_recorder.h"
#include "rtsc/channel/cliprdr_client.h"
#include "rtsc/channel/display_control_client.h"
#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpdr_client.h"
#include "rtsc/channel/rdpgfx_client.h"
#include "rtsc/channel/rdpsnd_client.h"
#include "rtsc/channel/rdpusb_client.h"
#include "rtsc/config/rdp_file.h"
#include "rtsc/config/credential_store.h"
#include "rtsc/clipboard/clipboard.h"
#include "rtsc/clipboard/drop_files.h"
#include "rtsc/client/client.h"
#include "rtsc/client/session_info.h"
#include "rtsc/client/version.h"
#include "rtsc/client/view.h"
#include "rtsc/net/gateway_transport.h"
#include "rtsc/net/relay/relay_client.h"
#include "rtsc/net/transport.h"
#include "rtsc/net/tls.h"
#include "rtsc/proto/connect_machine.h"
#include "rtsc/proto/rdp_neg.h"
#include "rtsc/proto/share.h"
#include "rtsc/rdpdr/drive_enum.h"
#include "rtsc/rdpdr/file_system.h"
#include "rtsc/rdpdr/path_guard.h"
#include "rtsc/rdpdr/printer_win32.h"
#include "rtsc/rdpdr/serial_win32.h"
#include "rtsc/security/connection_driver.h"
#include "rtsc/smartcard/backend.h"
#include "rtsc/ui/clipboard_bind.h"
#include "rtsc/ui/window.h"
#include "rtsc/ui/display_enum.h"
#include "rtsc/ui/surface.h"
#include "rtsc/usb/usb_device.h"
#include "rtsc/usb/usb_gate.h"
#include "rtsc/util/crash_guard.h"
#include "rtsc/util/timer_resolution.h"
#if defined(_WIN32)
#include "rtsc/usb/usb_win32.h"
#endif

namespace {

constexpr const char* kVersion = "rtsc_gui " RTSC_VERSION_STRING;

#if defined(_WIN32)
// UTF-8 <-> UTF-16 for the ANSI-free Win32 dialogs. The front-end stores every
// path as UTF-8 (std::string), while GetSaveFileNameW works in UTF-16.
std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                        static_cast<int>(text.size()), nullptr,
                                        0);
    if (len <= 0) return std::wstring();
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(),
                        static_cast<int>(text.size()), wide.data(), len);
    return wide;
}

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty()) return std::string();
    const int len = WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                        static_cast<int>(text.size()), nullptr,
                                        0, nullptr, nullptr);
    if (len <= 0) return std::string();
    std::string utf8(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(),
                        static_cast<int>(text.size()), utf8.data(), len,
                        nullptr, nullptr);
    return utf8;
}

// Standard Save dialog for the screenshot command. Returns an empty string when
// the operator cancels (or the dialog cannot be shown), which the caller treats
// as "do nothing".
std::string ShowSaveScreenshotDialog(HWND owner, const std::string& suggested) {
    wchar_t file[MAX_PATH] = {};
    const std::wstring wide = Utf8ToWide(suggested);
    if (!wide.empty()) {
        wcsncpy_s(file, MAX_PATH, wide.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"BMP image (*.bmp)\0*.bmp\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"bmp";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn) == 0) return std::string();
    return WideToUtf8(file);
}

// Standard Save dialog for the "save connection file" command.
std::string ShowSaveConnectionFileDialog(HWND owner,
                                         const std::string& suggested) {
    wchar_t file[MAX_PATH] = {};
    const std::wstring wide = Utf8ToWide(suggested);
    if (!wide.empty()) {
        wcsncpy_s(file, MAX_PATH, wide.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"RDP file (*.rdp)\0*.rdp\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"rdp";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn) == 0) return std::string();
    return WideToUtf8(file);
}
#endif  // defined(_WIN32)

// Static virtual channel names ([MS-RDPBCGR] 2.2.1.11). The server assigns the
// ids in the Server Network Data block; they are NOT fixed by the protocol, so
// the tool resolves them per session with ChannelIdForName and falls back to
// the ids observed on the real peer (192.168.1.7: rdpdr=1004, cliprdr=1005,
// rdpsnd=1006) only when the server did not report the channel.
constexpr const char* kNameRdpdr = "rdpdr";
constexpr const char* kNameCliprdr = "cliprdr";
constexpr const char* kNameRdpsnd = "rdpsnd";
constexpr uint16_t kFallbackChannelRdpdr = 1004;
constexpr uint16_t kFallbackChannelCliprdr = 1005;
constexpr uint16_t kFallbackChannelRdpsnd = 1006;

// RAIL ([MS-RDPERP]): the client's Handshake build number and the ClientStatus
// feature flags. Zero flags claim no optional RAIL features; the handler still
// parses every inbound order.
constexpr uint32_t kRailBuildNumber = 0x00001DB0;
constexpr uint32_t kRailClientFlags = 0;

// RTSC_REDIRECT_USB gate, mirroring the RTSC_REDIRECT_DRIVES opt-in policy
// (drive_enum_win32.cpp): an unset/empty spec redirects nothing, "ALL" shares
// every enumerated device, and a comma-separated "VID:PID" list is a
// whitelist. An invalid token selects nothing - it never widens the set.
#if defined(_WIN32)
bool UsbSpecAllows(const char* spec, const rtsc::usb::UsbDeviceInfo& info) {
    // Delegated to usb_spec.cpp so the whitelist semantics are unit-testable.
    return rtsc::gui::usb_spec::Allows(spec, info.vendor_id, info.product_id);
}

// True when the RTSC_REDIRECT_USB spec asks for every device (after the same
// trim + uppercase normalisation UsbSpecAllows applies), so the privacy notice
// can advertise the "ALL" scope without contradicting the effective filter.
bool UsbSpecIsAll(const char* spec) {
    return rtsc::gui::usb_spec::IsAll(spec);
}
#endif  // _WIN32

void usage() {
    std::printf(
        "%s\n"
        "usage: rtsc_gui <host> [port] [domain] [user] [password] "
        "[width] [height] [backend] [zoom] [fit] [viewport_w] [viewport_h] "
        "[multimon] [--rdp] [--frames N] [--seconds N] [--input-probe]\n"
        "  --rdp-file <path>: read connection defaults from an mstsc .rdp\n"
        "  file (full address, username, domain, desktop size, multimon,\n"
        "  smart sizing, screen mode); explicit arguments still win.\n"
        "  --save-rdp <path>: write the effective settings as an .rdp file\n"
        "  --redirect-com / --no-redirect-com: share every local serial port\n"
        "  with the session; --no-redirect-com keeps it off even when the\n"
        "  environment or the .rdp file asks for it.\n"
        "  --redirect-printers / --no-redirect-printers: share every local\n"
        "  printer with the session; --no-redirect-printers is the opt-out.\n"
        "  --save-credential: store user/password in the Windows Credential\n"
        "  Manager under TERMSRV/<host> and exit; --use-credential fills a\n"
        "  missing user/password from there.\n"
        "  --rdp  request PROTOCOL_RDP (Standard RDP Security, RC4 data plane)\n"
        "  --input-probe: queue one key and one mouse event after activation\n"
        "  (automation only; headless loopback input check).\n"
        "  port defaults to 3389; width/height: 200-8192, defaulting to the\n"
        "  desktop size the server grants (1280x1024). The view defaults to\n"
        "  fit (smart sizing, see below), so the session is shown whole even\n"
        "  in a smaller window. Values outside 200-8192 are rejected: they\n"
        "  cannot be expressed in a DISPLAYCONTROL monitor layout.\n"
        "  backend: headless | win32 | x11 | wayland (default: platform).\n"
        "  zoom: 1.0 = 1:1. fit: 1 = fit to window (the default: aspect-\n"
        "  preserving smart sizing); fit=0 selects the exact 1:1 view.\n"
        "  viewport_w/h: force the window surface size (drives auto-resize).\n"
        "  --bpp=N: request 4/8/15/16/24/32-bit session color depth (default 32).\n"
        "  --disp: enable dynamic display resize (Display Control dynamic\n"
        "  virtual channel); a local window resize asks the server to adopt\n"
        "  the new size.\n"
        "  --microphone[=true|false] / --no-microphone: redirect the local\n"
        "  microphone into the\n"
        "  session (RDPEAI audio input over the drdynvc dynamic channel).\n"
        "  Off by default; requires a capture backend, otherwise the session\n"
        "  is told no device is available and nothing is streamed.\n"
        "  --camera[=true|false] / --no-camera: redirect the local camera into\n"
        "  the session\n"
        "  (USB video class device redirection over URBDRC, the RDP path for a\n"
        "  webcam). Off by default; only UVC-class devices are shared.\n"
        "  --record-microphone: also write the redirected microphone capture to\n"
        "  a WAV file (rtsc-recording-<UTC>.wav in the working directory), so\n"
        "  what was sent can be audited. Off by default.\n"
        "  mstsc-compatible: /v:host[:port] (or [ipv6]:port), /w:N, /h:N,\n"
        "  /f (fullscreen), /span, /multimon, /admin (console session).\n"
        "  Slash options override the positional equivalents; /public,\n"
        "  /edit and /migrate are rejected as unsupported.\n"
        "  --shell <cmd>: start a program instead of the full desktop (an\n"
        "  alternate shell, as the .rdp 'alternate shell' would).\n"
        "  --shell-wd <dir>: working directory for --shell.\n"
        "  --bitmap-cache-dir=<dir>: keep the persistent bitmap cache\n"
        "  (Cache*.bin, RDP8bmp) in <dir> across sessions; default off.\n"
        "  --rail: RemoteApp mode (RAIL channel plus INFO_RAIL); only for a\n"
        "  published app, a desktop session must not claim it.\n"
        "  --drives=<spec> / --no-drives: share local drives (spec like\n"
        "  'c', 'c,d', or '*'); --no-drives clears the request.\n"
        "  --usb-spec=<spec> / --no-usb: share local USB devices (spec like\n"
        "  'ALL' or 'VID:PID,VID:PID'); --no-usb clears the request. A\n"
        "  malformed token rejects the whole spec instead of widening it.\n"
        "  --relay=host:port: tunnel through an rtsc relay server instead of a\n"
        "  direct connection.\n"
        "  --ui-debug-port=N: serve the loopback debug JSON port on N.\n"
        "  --clipboard[=true|false] / --no-clipboard: share the clipboard.\n"
        "  --audio[=true|false] / --no-audio: redirect remote audio to the\n"
        "  local device.\n"
        "  multimon: 1 = one window per monitor when the server reports a\n"
        "  multi-monitor layout; 0 (default) = one span window for the union.\n"
        "  --gateway=host:port (or RTSC_GATEWAY): tunnel through an RD Gateway\n"
        "  (RDGSP, dual IN/OUT connections) instead of a direct TCP connection.\n"
        "  TLS: BOTH layers default to strict validation. Deregulate only with\n"
        "  explicit switches: --tls-insecure (inner RDP TLS/CredSSP), and for\n"
        "  the gateway TLS --gateway-insecure or --gateway-trust=<64-hex SPKI>.\n"
        "  --frames N / --seconds N: bound the run (automation only). The default\n"
        "  is unlimited, so a real session renders until the window is closed.\n"
        "  In-session: a plain wheel scrolls the remote desktop; Ctrl+wheel\n"
        "  zooms (fine steps), Ctrl+1..7 select 100/125/150/200/300/400/500%%,\n"
        "  Ctrl+0 fits;\n"
        "  the View menu offers the same.\n",
        kVersion);
}

// RDPGFX pipeline opt-in (鎵?79): the DYNVC_GFX early flag + the drdynvc/RDPGFX
// transport are OFF by default. A Windows server that gets the flag switches
// onto the RDPGFX pipeline; when its graphics-channel CAPS_CONFIRM never
// completes the surface stays black, so the client keeps the traditional RFX
// pipeline by default, which it renders (鎵?79 real-server A/B: turning the
// DYNVC_GFX flag off reproduced the last-known-good 1299806 non-black
// surface). Set RTSC_ENABLE_GFX to opt into the RDPGFX pipeline instead.
bool GfxEnabledByEnv() {
    // RDPGFX ([MS-RDPEGFX]) is the modern graphics pipeline; a server that
    // supports it streams fewer, larger frames than the legacy bitmap path,
    // which makes dragging a window feel responsive. However, advertising
    // SUPPORT_DYNVC_GFX_PROTOCOL on a server that does NOT complete the
    // RDPGFX capability exchange leaves the session with NO graphics at all:
    // the client waits for CAPS_CONFIRM and the server sends no bitmap
    // fallback (measured against 192.168.1.7: channel_opened=1, advertise=1,
    // confirm=0, surface 0 non-black).
    //
    // mstsc negotiates this per server and falls back to the bitmap path; a
    // single switch cannot express both, so RTSC stays off by default and an
    // explicit RTSC_ENABLE_GFX=1 opts in for servers known to support it.
    char buf[32] = {0};
#if defined(_WIN32)
    size_t buf_len = 0;
    if (getenv_s(&buf_len, buf, sizeof(buf), "RTSC_ENABLE_GFX") == 0 &&
        buf[0] != 0 && buf[0] != '0') {
        return true;
    }
#else
    const char* enable_gfx = std::getenv("RTSC_ENABLE_GFX");
    if (enable_gfx != nullptr && enable_gfx[0] != 0 && enable_gfx[0] != '0') {
        return true;
    }
#endif
    return false;
}

rtsc::security::ConnectionDriver MakeDriver(const std::string& host,
                                            const std::string& domain,
                                            const std::string& user,
                                            const std::string& password,
                                            bool standard_rdp,
                                            bool rail_mode,
                                            bool usb_redirect,
                                            bool disp_enabled,
                                            bool clipboard_redirect,
                                            bool audio_redirect,
                                            bool microphone_redirect,
                                            bool camera_redirect,
                                            bool admin_session,
                                            bool tls_insecure,
                                            int color_bpp,
                                            uint16_t desktop_width,
                                            uint16_t desktop_height,
                                            bool request_multimon,
                                            const std::string& alternate_shell,
                                            const std::string& working_dir,
                                            int connection_type,
                                            uint32_t perf_flags_override,
                                            const std::string& bitmap_cache_dir) {
    rtsc::proto::ConnectMachine::Config mcfg;
    mcfg.cookie = "Cookie: mstshash=rtsc";
    mcfg.admin_session = admin_session;
    // The requested remote-desktop size ([MS-RDPBCGR] 2.2.1.1.4 TS_UD_CS_CORE:
    // desktopWidth/desktopHeight). Without this the server always assigns its
    // default (1280x1024) and the window is forced to scale, so a /w:/h: or
    // .rdp desktopwidth/height request is silently ignored.
    mcfg.desktop_width = desktop_width;
    mcfg.desktop_height = desktop_height;
    // Persistent bitmap cache directory ([MS-RDPBCGR] 3.1.1.13): read the
    // client's Cache*.bin files before Confirm Active and advertise their keys.
    mcfg.bitmap_cache_dir = bitmap_cache_dir;
    // clientBuild ([MS-RDPBCGR] 2.2.1.3.2): the server uses this to gate
    // version-dependent policy (an unknown/0 build can push the session into
    // a legacy compatibility mode). Report a current Windows build so the
    // server treats the client like mstsc rather than a pre-2007 client.
    // Windows 10 22H2 / Windows 11 22H2+
    mcfg.client_build = 19045;
    // .rdp "connection type": the network hint. An explicit value (1..7, mstsc's
    // Experience tab) overrides the connection machine's LAN default; 0 keeps
    // that default.
    if (connection_type != 0) {
        mcfg.connection_type = static_cast<uint32_t>(connection_type);
    }
    // .rdp performance properties (disable wallpaper / full window drag /
    // menu anims / themes, allow font smoothing / desktop composition). A
    // present key replaces RTSC's built-in full-quality set wholesale.
    mcfg.performance_flags_override = perf_flags_override;
    // The local monitor layout ([MS-RDPBCGR] 2.2.1.3.6 TS_UD_CS_MONITOR).
    // Without it the server never sends its Monitor Layout PDU, so
    // has_monitor_layout() stays false and the multi-window path is dead code.
    if (request_multimon) {
        mcfg.monitors = rtsc::ui::EnumerateDisplays();
    }
    // The caller validated the bpp; an unsupported value keeps the spec default
    // (32bpp) rather than silently negotiating something else.
    rtsc::proto::ApplyClientColorDepth(color_bpp, mcfg.high_color_depth,
                                       mcfg.supported_color_depths,
                                       mcfg.early_capability_flags);
    if (standard_rdp) {
        mcfg.requested_protocols = rtsc::proto::kProtocolRdp;
        // Advertise 40/128/56-bit Standard RDP Security. The server picks the
        // strongest method and returns the matching RSA certificate.
        mcfg.encryption_methods = 0x0000001B;
    } else {
        mcfg.requested_protocols = rtsc::proto::kProtocolSsl |
                                   rtsc::proto::kProtocolHybrid |
                                   rtsc::proto::kProtocolHybridEx;
        mcfg.encryption_methods = 0;
    }
    mcfg.client_name = "RTSC";
    // RDPGFX pipeline is opt-in (RTSC_ENABLE_GFX, 鎵?79): by default the
    // client keeps the traditional RFX pipeline, which renders on real
    // Windows servers; opt-in DYNVC_GFX switches the server onto RDPGFX.
    const bool gfx_enabled = GfxEnabledByEnv();
    mcfg.support_dynvc_gfx_protocol = gfx_enabled;
    // Static virtual channels ([MS-RDPBCGR] 2.2.1.11). The "rail" channel is
    // only advertised in RemoteApp (--rail): a desktop session claiming it
    // makes the server prepare a RemoteApp session with a black desktop.
    // "drdynvc" (the URBDRC and Display Control dynamic-virtual-channel
    // transport) is advertised only when USB redirection or dynamic display
    // resize is requested; advertising it unconditionally wastes a static
    // channel and widens the attack surface for no benefit. Clipboard and
    // audio follow the .rdp redirectclipboard / audiomode properties.
    mcfg.channel_names = rtsc::gui::BuildStaticChannelNames(
        rail_mode, usb_redirect || disp_enabled || microphone_redirect,
        clipboard_redirect, audio_redirect, /*graphics=*/gfx_enabled,
        /*microphone=*/microphone_redirect, /*camera=*/camera_redirect);
    // Print the advertised static channel list once: it is the authoritative
    // answer to "did --no-clipboard / --no-audio actually reach the Client Info
    // PDU?" (the runtime chunk counters only show what the server sent back).
    std::printf("static channels:");
    for (const auto& name : mcfg.channel_names) {
        std::printf(" %s", name.c_str());
    }
    std::printf("\n");

    rtsc::proto::ConnectMachine::Credentials creds;
    creds.domain = domain;
    creds.user_name = user;
    creds.password = password;
    // alternate shell ([MS-RDPBCGR] 2.2.1.11.1.1): start a program instead of the
    // full desktop. The protocol layer always carried the fields; without the
    // CLI/.rdp wiring below they could never be set from the GUI.
    creds.alternate_shell = alternate_shell;
    creds.working_dir = working_dir;

    rtsc::security::Config scfg;
    scfg.tls_config.peer_host = host;
    // D-A3 (P0): the inner RDP TLS/CredSSP transport defaults to STRICT
    // validation. kInsecure used to be the default, which let a MITM read the
    // CredSSP step-5 plaintext password. Deregation is now an explicit opt-in
    // (--tls-insecure) for isolated lab environments only.
    scfg.tls_config.cert_policy =
        tls_insecure ? rtsc::tls::CertPolicy::kInsecure
                     : rtsc::tls::CertPolicy::kStrict;
    scfg.credentials.domain = domain;
    scfg.credentials.user = user;
    scfg.credentials.password = password;

    return rtsc::security::ConnectionDriver(mcfg, creds, scfg);
}

// Splits "--gateway=host:port" into host and port. The last colon is the port
// separator unless the value is a bracketed IPv6 literal "[...]:port"; a bare
// IPv6 literal (no port) is accepted whole. Returns false for a bad port.
bool SplitGatewayAddress(const std::string& addr, std::string& host,
                         uint16_t& port) {
    host.clear();
    port = 443;
    if (addr.empty()) return false;
    const auto is_all_digits = [](const std::string& s) {
        return !s.empty() &&
               s.find_first_not_of("0123456789") == std::string::npos;
    };
    if (addr.size() >= 2 && addr.front() == '[') {
        const size_t close = addr.find(']');
        if (close == std::string::npos) return false;
        host = addr.substr(1, close - 1);
        if (host.empty()) return false;
        const std::string rest = addr.substr(close + 1);
        if (rest.empty()) return true;  // "[::1]" -> default port
        if (rest.front() != ':') return false;
        const std::string p = rest.substr(1);
        if (!is_all_digits(p)) return false;
        const unsigned long v = std::strtoul(p.c_str(), nullptr, 10);
        if (v == 0 || v > 65535) return false;
        port = static_cast<uint16_t>(v);
        return true;
    }
    const size_t colon = addr.rfind(':');
    if (colon == std::string::npos) {
        host = addr;
        return true;
    }
    // More than one colon and a non-numeric tail: treat the whole value as an
    // IPv6 literal (no port).
    if (addr.find(':') != colon || !is_all_digits(addr.substr(colon + 1))) {
        host = addr;
        return true;
    }
    host = addr.substr(0, colon);
    if (host.empty()) return false;
    const unsigned long v =
        std::strtoul(addr.substr(colon + 1).c_str(), nullptr, 10);
    if (v == 0 || v > 65535) return false;
    port = static_cast<uint16_t>(v);
    return true;
}

// Builds the RD Gateway transport chain (stage-2 D): TCP(+ outer gateway TLS)
// -> RdgspTransport, and RUNS the RdgspTransport handshake (H0-H8) here so a
// handshake failure surfaces as a clear error instead of a silent connect.
// The two channels share the gateway authority; each gets its own connection
// (dual-connection ruling, gateway-stage2-evidence.md section 10).
std::unique_ptr<rtsc::net::Transport> CreateGatewayTransport(
    const std::string& gateway_address, bool gateway_insecure,
    const std::array<uint8_t, 32>& pinned_spki, const std::string& domain,
    const std::string& user, const std::string& password,
    std::string& error) {
    std::string gw_host;
    uint16_t gw_port = 0;
    if (!SplitGatewayAddress(gateway_address, gw_host, gw_port) ||
        gw_host.empty()) {
        error = "--gateway / RTSC_GATEWAY must be host:port";
        return nullptr;
    }
    const bool has_pin =
        pinned_spki != std::array<uint8_t, 32>{};  // all-zero = no pin

    rtsc::net::RdgspTransport::Config cfg;
    cfg.host = gw_host;
    cfg.port = gw_port;
    // The connection id is a client-generated GUID carried on both channels.
    cfg.connection_id = rtsc::client::GenerateActivityId();
    cfg.domain = domain;
    cfg.user_name = user;
    cfg.password = password;
    // The factory's UA string; the rest of the header set comes from the
    // channel builder.
    cfg.user_agent = "MS-RDGateway/1.0";
    // Reduce the handshake deadlines from the factory table's general values
    // to something a CLI connect can wait for; the wire behaviour is governed
    // by the evidence table (120/60/30/90/30 s).
    cfg.connect_out = [gw_host, gw_port, gateway_insecure, pinned_spki,
                       has_pin, &error](
                          std::string& e) -> std::unique_ptr<rtsc::net::Transport> {
        auto tcp = rtsc::net::ConnectTcp(gw_host, gw_port, e);
        if (!tcp) return nullptr;
        if (gateway_insecure) return tcp;  // explicit deregulation only
        rtsc::tls::Config tls_cfg;
        tls_cfg.peer_host = gw_host;
        if (has_pin) {
            // Pinned SPKI: trust the pinned identity instead of the CA chain
            // (the only self-signed path short of --gateway-insecure).
            tls_cfg.cert_policy = rtsc::tls::CertPolicy::kTofu;
            tls_cfg.pinned_spki_sha256 = pinned_spki;
            tls_cfg.pin_is_set = true;
        } else {
            tls_cfg.cert_policy = rtsc::tls::CertPolicy::kStrict;
        }
        auto tls = rtsc::net::TlsByteTransport::Wrap(std::move(tcp), tls_cfg, e);
        if (!tls) return nullptr;
        return tls;
    };
    cfg.connect_in = cfg.connect_out;  // each channel runs its own connection

    auto transport = std::make_unique<rtsc::net::RdgspTransport>(cfg);
    if (!transport->Connect(error)) {
        if (error.empty()) error = "RD Gateway handshake failed";
        return nullptr;
    }
    return transport;
}

// Builds the transport for a session attempt. Three mutually exclusive shapes,
// all returning a plain net::Transport so the driver never learns the
// difference:
//   relay_address  -> TCP to rtsc_relay_server + CONNECT frame naming host:port
//   gateway_address-> RD Gateway chain (CreateGatewayTransport)
//   neither        -> direct TCP to host:port
// Both the first connect and the reconnect loop go through here, so the three
// paths can never drift apart.
std::unique_ptr<rtsc::net::Transport> CreateSessionTransport(
    const std::string& relay_address, const std::string& gateway_address,
    bool gateway_insecure, const std::array<uint8_t, 32>& gateway_pin,
    const std::string& domain, const std::string& user,
    const std::string& password, const std::string& host, uint16_t port,
    std::string& error) {
    if (!relay_address.empty()) {
        std::string relay_host;
        uint16_t relay_port = 0;
        if (!SplitGatewayAddress(relay_address, relay_host, relay_port) ||
            relay_host.empty()) {
            error = "--relay must be host:port";
            return nullptr;
        }
        // A relay session id only has to be unique per relay for debugging; the
        // server currently keys on the connection itself, so a fixed value is
        // truthful rather than pretending to route by id.
        return rtsc::relay::OpenRelayTransport(relay_host, relay_port, host,
                                               port, 1, error);
    }
    if (!gateway_address.empty()) {
        return CreateGatewayTransport(gateway_address, gateway_insecure,
                                      gateway_pin, domain, user, password,
                                      error);
    }
    return rtsc::net::ConnectTcp(host, port, error);
}

}  // namespace

// Defers the fullscreen toggle off the WM_COMMAND/TrackPopupMenu dispatch stack.
// Clicking a popup-menu item dispatches WM_COMMAND while TrackPopupMenu is still
// active; doing SetMenu(nullptr)+WS_POPUP in that stack re-enters the menu/window
// message machinery and can land the window on WM_CLOSE (process exit). The
// command is instead posted as a self-message and consumed by a LATER main-loop
// iteration. F11/ESC/restore-button raise the same command, so they share this
// path too.
static void PostDeferredFullscreenToggle(
    const std::vector<std::unique_ptr<rtsc::ui::Window>>& windows) {
    if (windows.empty()) return;
    windows.front()->RequestFullscreenToggle();
}

// Applies the toggle from a drained self-message and keeps the shared view/menu
// state identical to the old synchronous path (every window shares the state).
static void ApplyDeferredFullscreenToggle(
    const std::vector<std::unique_ptr<rtsc::ui::Window>>& windows,
    rtsc::ui::ViewMenuState& menu_state, bool& view_dirty) {
    if (windows.empty()) return;
    rtsc::ui::ToggleFullscreen(windows);
    menu_state.fullscreen = windows[0]->fullscreen();
    for (auto& w : windows) w->SetViewMenuState(menu_state);
    view_dirty = true;
}

// The argument parsers moved to cli_args.{h,cpp} so the test suite can link
// them directly. The wrappers below keep the existing call sites unchanged.
bool ParseZoom(const char* text, double* out) {
    return rtsc::gui::cli::ParseZoom(text, out);
}

bool ParseBpp(const char* text, int* out) {
    return rtsc::gui::cli::ParseBpp(text, out);
}

bool ParsePort(const char* text, uint16_t* out) {
    return rtsc::gui::cli::ParsePort(text, out);
}

// RDP target port: 0 is not a port here (the resolver reads 0 as "not given"
// and would substitute 3389), unlike --ui-debug-port where 0 means ephemeral.
bool ParseTargetPort(const char* text, uint16_t* out) {
    return rtsc::gui::cli::ParseTargetPort(text, out);
}

bool ParseDimensionArg(const char* text, const char* name, uint16_t* out) {
    return rtsc::gui::cli::ParseDimensionArg(text, name, out);
}

bool ParseNonNegativeLong(const char* text, const char* name, long* out) {
    return rtsc::gui::cli::ParseNonNegativeLong(text, name, out);
}

bool ParseOptionalDim(const char* text, const char* name, uint16_t* out) {
    return rtsc::gui::cli::ParseOptionalDim(text, name, out);
}

// All six argument parsers are delegated to cli_args.{h,cpp} above; the
// originals lived here but main.cpp is an executable the tests cannot link.

int main(int argc, char** argv) {
#if defined(_WIN32)
    // DPI awareness must be set before ANY window/dialog is created. Without it
    // Windows bitmap-stretches the whole window on a >96 DPI display, blurring
    // every glyph. Per-monitor-v2 is the current mode (same shape as
    // rtsc::server::EnablePerMonitorDpiAwareness in desktop_gdi.cpp); on older
    // systems that lack it, fall back to the system-aware SetProcessDPIAware.
    // Best effort: a manifest or an earlier call may already have fixed the mode.
    if (!::SetProcessDpiAwarenessContext(
            DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        (void)::SetProcessDPIAware();
    }
#endif
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    rtsc::util::InstallCrashGuard("rtsc_gui");
    // batch547: the session loop forwards input from the same thread that waits
    // for server data, and that wait is a bounded select() timeout. Windows
    // quantizes such a timeout to the system timer tick (15.6 ms at the default
    // 64 Hz), so the requested 2 ms actually blocks a whole tick and every
    // forwarded key/click lands up to 15 ms late. Raising the resolution to
    // 1 ms is what mstsc does; the scope restores it on exit.
    rtsc::util::ScopedHighResolutionTimer high_resolution_timer(1);

    // Optional run bounds (automation only), parsed out of the positional list
    // so they can appear anywhere after the host. The default is unlimited: a
    // real session renders until the window is closed.
    long max_frames = 0;   // 0 = unlimited
    long max_seconds = 0;  // 0 = unlimited
    bool standard_rdp = false;
    bool input_probe = false;
    bool rail_mode = false;
    // Reconnect stability gate: a session that ends within this long of having
    // become active is a reject, not a clean disconnect, and must keep the
    // backoff floor so the peer is not hammered with instant retries.
    constexpr auto kReconnectStableThreshold = std::chrono::seconds(30);
    auto session_active_since = std::chrono::steady_clock::now();
    // alternate shell / working dir: empty = full desktop (mstsc's default).
    std::string alternate_shell;
    std::string working_dir;
    bool disp_enabled = false;
    // mstsc-compatible switches (/v:, /w:, /h:, /f, /span, /multimon). They are
    // applied after the positional arguments below: an explicit switch wins.
    std::string mstsc_host;
    uint16_t mstsc_port = 0;  // 0 = not specified in /v:
    uint16_t mstsc_width = 0;
    uint16_t mstsc_height = 0;
    bool have_mstsc_endpoint = false;
    bool mstsc_fullscreen = false;
    bool mstsc_span = false;
    bool mstsc_multimon = false;
    bool mstsc_admin = false;
    // TLS policy (D-A3, P0): the default on both TLS layers is STRICT. The
    // explicit switches are the only way to deregulate, for isolated labs.
    bool tls_insecure = false;
    bool gateway_insecure = false;
    std::string gateway_address;  // "--gateway=host:port"
    std::string gateway_pinned_spki;  // "--gateway-trust=<64-hex>"
    // "--relay=host:port": connect through an rtsc_relay_server instead of
    // dialing the RDP target directly. Empty means a direct TCP connection.
    std::string relay_address;
    // 0 = debug channel disabled (the default). Binds 127.0.0.1 only.
    uint16_t ui_debug_port = 0;
    int color_bpp = 32;
    // --bitmap-cache-dir=<path>: where the persistent bitmap cache files
    // (Cache*.bin, RDP8bmp format) are read from and written to. Empty keeps
    // the historical behaviour: no disk persistence.
    std::string bitmap_cache_dir;
    // --save-rdp: write the effective connection settings as an .rdp file and
    // exit without connecting (mstsc's "Save As", scriptable).
    std::string save_rdp_path;
    // Saved-connection credentials (Windows Credential Manager, TERMSRV/<host>).
    bool save_credential = false;
    bool use_credential = false;
    // --redirect-com: share every local serial port (mstsc redirectcomports).
    bool redirect_com_flag = false;
    // Set by --no-redirect-com: an explicit off must beat the environment
    // and the .rdp file, otherwise a dialog untick could not turn a
    // default-on COM redirect off.
    bool no_redirect_com_flag = false;
    // --redirect-printers: share every local printer (mstsc redirectprinters).
    bool redirect_printers_flag = false;
    bool no_redirect_printers_flag = false;
    // Local-resource three-state switches. `have_*` distinguishes "not given"
    // (keep the historical default) from an explicit true/false, which is what
    // makes --no-clipboard / --no-audio possible.
    std::string drive_spec_arg;
std::string usb_spec_arg;
    bool have_usb_spec = false;
    // Outlives the usb_spec pointer below (a local std::string's data() is
    // only stable while the string is alive, and usb_spec is read later).
    std::string usb_spec_arg_storage;
    bool have_drive_spec = false;
    bool clipboard_switch = true;
    bool have_clipboard_switch = false;
    bool audio_switch = true;
    bool have_audio_switch = false;
    // --microphone: redirect the local microphone into the session (RDPEAI,
    // [MS-RDPEAI] 2.1 over the drdynvc dynamic channel). Off by default, like
    // USB redirection: an opt-in resource must not be announced unasked.
    bool microphone_switch = false;
    bool have_microphone_switch = false;
    // --camera: redirect the local camera (UVC class 0x0E) into the session over
    // URBDRC, the RDP path for a webcam. Opt-in like USB redirection.
    bool camera_switch = false;
    bool have_camera_switch = false;
    // Three-state resource choices filled by the connection dialog when it was
    // used to supply missing credentials. 0 = the dialog did not touch the box
    // (keep the command-line/.rdp default); 1/2 = explicitly on/off. They live
    // outside the _WIN32 block below so the channel advertisement below can
    // merge them into the redirect flags; without this the resource tick boxes
    // in the credential-repair dialog were read, validated and then dropped.
    int dialog_clipboard = 0;
    int dialog_audio = 0;
    int dialog_microphone = 0;
    int dialog_camera = 0;
    // --record-microphone: keep a WAV copy of the redirected capture. Off by
    // default (privacy: writing what was captured is opt-in).
    bool record_microphone = false;
    // --rdp-file: an mstsc connection file supplies defaults for the endpoint,
    // the account, the desktop geometry and the view. Explicit positional
    // arguments and mstsc switches still win, as they do in mstsc.
    rtsc::config::RdpFileSettings rdp_file;
    bool have_rdp_file = false;    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* path = nullptr;
        if (std::strcmp(a, "--rdp-file") == 0 && i + 1 < argc) {
            path = argv[++i];
        } else if (std::strncmp(a, "--rdp-file=", 11) == 0) {
            path = a + 11;
        } else {
            continue;
        }
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            std::printf("rtsc_gui: cannot open RDP file '%s'\n", path);
#if defined(_WIN32)
            {
                const std::u16string wide =
                    rtsc::proto::Utf8ToUtf16Lossy(path);
                rtsc::gui::ReportFailure("RTSC: cannot open connection file", path, false);
            }
#endif
            return 2;
        }
        const std::string text((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        rdp_file = rtsc::config::ParseRdpFile(text);
        have_rdp_file = true;
        // "authentication level" (mstsc): 0 = no auth, 1 = don't require server
        // authentication, 2 = required. The two permissive levels are the file
        // form of --tls-insecure; the value was parsed but had no consumer, so
        // a saved insecure session reopened with strict validation and could
        // not connect to a self-signed host.
        if (rdp_file.authentication_level_set &&
            rdp_file.authentication_level < 2) {
            tls_insecure = true;
        }
    }
    // The .rdp "alternate shell" / "shell working directory" start a program
    // instead of the full desktop ([MS-RDPBCGR] 2.2.1.11.1.1). They were parsed
    // but dropped: MakeDriver/rail exec only ever saw the CLI --shell value, so
    // a RemoteApp file (remoteapplicationmode:i:1 + alternate shell:s:||app)
    // degraded to a black desktop. Seed the locals here; an explicit --shell on
    // the command line still wins below.
    if (have_rdp_file && !rdp_file.alternate_shell.empty()) {
        alternate_shell = rdp_file.alternate_shell;
    }
    if (have_rdp_file && !rdp_file.shell_working_dir.empty()) {
        working_dir = rdp_file.shell_working_dir;
    }
    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(argc));
    // Every option the parser recognises, in original spelling. The no-target
    // path re-enters main() with the dialog's values as positional arguments;
    // without this list every option given on the original command line (/f,
    // /span, /multimon, --redirect-com, --bpp, --rail, --gateway, ...) would
    // be silently dropped and the session would not match what was asked for.
    std::vector<std::string> recognised_options;
    auto remember_option = [&recognised_options](const char* value) {
        if (value != nullptr && *value != '\0') recognised_options.push_back(value);
    };
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (std::strcmp(a, "--rdp-file") == 0 && i + 1 < argc) {
            ++i;  // already consumed by the pre-pass
            continue;
        }
        if (std::strncmp(a, "--rdp-file=", 11) == 0) continue;
        if (std::strcmp(a, "--save-rdp") == 0 && i + 1 >= argc) {
            std::printf("--save-rdp requires a path\n");
            return 2;
        }
        if (std::strcmp(a, "--save-rdp") == 0 && i + 1 < argc) {
            save_rdp_path = argv[++i];
            remember_option("--save-rdp");
            remember_option(save_rdp_path.c_str());
            continue;
        }
        if (std::strncmp(a, "--save-rdp=", 11) == 0) {
            save_rdp_path = a + 11;
            remember_option("--save-rdp");
            remember_option(save_rdp_path.c_str());
            continue;
        }
        if (std::strcmp(a, "--save-credential") == 0) {
            save_credential = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--use-credential") == 0) {
            use_credential = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--redirect-com") == 0) {
            redirect_com_flag = true;
            no_redirect_com_flag = false;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--no-redirect-com") == 0) {
            redirect_com_flag = false;
            no_redirect_com_flag = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--redirect-printers") == 0) {
            redirect_printers_flag = true;
            no_redirect_printers_flag = false;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--no-redirect-printers") == 0) {
            redirect_printers_flag = false;
            no_redirect_printers_flag = true;
            remember_option(a);
            continue;
        }
        // Local-resource three-state switches. The defaults are the historical
        // ones (clipboard and audio redirected, drives off), so an explicit
        // --no-* is the only way to turn a resource off from the command line.
        // Drives take the same spec as RTSC_REDIRECT_DRIVES ("C,E", "ALL").
        if (std::strncmp(a, "--drives=", 9) == 0 ||
            std::strcmp(a, "--drives") == 0) {
            drive_spec_arg = (a[8] == '=') ? a + 9 : "";
            have_drive_spec = true;
            // Remember the complete argv entry, never the bare flag: the
            // no-target path replays these tokens verbatim, and a dangling
            // "--drives" would be read as a positional width.
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--no-drives") == 0) {
            drive_spec_arg.clear();
            have_drive_spec = true;
            remember_option(a);
            continue;
        }
        if (std::strncmp(a, "--usb-spec=", 11) == 0) {
            // usage: --usb-spec=<spec>; the value is mandatory. A bare
            // --usb-spec is out of contract and falls through to the
            // unsupported-option rejection (never reads past the NUL).
            usb_spec_arg = a + 11;
            have_usb_spec = true;
            remember_option(a);
            continue;
        }
if (std::strcmp(a, "--no-usb") == 0) {
            have_usb_spec = true;
            usb_spec_arg.clear();
            remember_option(a);
            continue;
        }
        if (std::strncmp(a, "--clipboard=", 12) == 0 ||
            std::strcmp(a, "--clipboard") == 0 ||
            std::strcmp(a, "--no-clipboard") == 0) {
            bool v = true;
            const bool with_value = a[11] == '=';
            if (with_value) {
                if (!rtsc::gui::ParseToggleValue(a + 12, v)) {
                    std::printf("rtsc_gui: invalid --clipboard value '%s' "
                                "(expected true or false)\n",
                                a + 12);
                    return 2;
                }
            } else if (std::strcmp(a, "--no-clipboard") == 0) {
                v = false;  // --no-clipboard
            }
            clipboard_switch = v;
            have_clipboard_switch = true;
            remember_option(a);
            continue;
        }
        if (std::strncmp(a, "--audio=", 8) == 0 ||
            std::strcmp(a, "--audio") == 0 ||
            std::strcmp(a, "--no-audio") == 0) {
            bool v = true;
            const bool with_value = a[7] == '=';
            if (with_value) {
                if (!rtsc::gui::ParseToggleValue(a + 8, v)) {
                    std::printf("rtsc_gui: invalid --audio value '%s' "
                                "(expected true or false)\n",
                                a + 8);
                    return 2;
                }
            } else if (std::strcmp(a, "--no-audio") == 0) {
                v = false;  // --no-audio
            }
            audio_switch = v;
            have_audio_switch = true;
            remember_option(a);
            continue;
        }
        if (std::strncmp(a, "--microphone=", 13) == 0 ||
            std::strcmp(a, "--microphone") == 0 ||
            std::strcmp(a, "--no-microphone") == 0) {
            bool v = true;
            const bool with_value = a[12] == '=';
            if (with_value) {
                if (!rtsc::gui::ParseToggleValue(a + 13, v)) {
                    std::printf("rtsc_gui: invalid --microphone value '%s' "
                                "(expected true or false)\n",
                                a + 13);
                    return 2;
                }
            } else if (std::strcmp(a, "--no-microphone") == 0) {
                v = false;  // --no-microphone
            }
            microphone_switch = v;
            have_microphone_switch = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--record-microphone") == 0) {
            record_microphone = true;
            remember_option("--record-microphone");
            continue;
        }
        if (std::strncmp(a, "--camera=", 9) == 0 ||
            std::strcmp(a, "--camera") == 0 ||
            std::strcmp(a, "--no-camera") == 0) {
            bool v = true;
            const bool with_value = a[8] == '=';
            if (with_value) {
                if (!rtsc::gui::ParseToggleValue(a + 9, v)) {
                    std::printf("rtsc_gui: invalid --camera value '%s' "
                                "(expected true or false)\n",
                                a + 9);
                    return 2;
                }
            } else if (std::strcmp(a, "--no-camera") == 0) {
                v = false;  // --no-camera
            }
            camera_switch = v;
            have_camera_switch = true;
            remember_option(a);
            continue;
        }
        const rtsc::gui::CliSpecial special = rtsc::gui::ClassifyCliSpecial(a);
        if (special == rtsc::gui::CliSpecial::kHelp) {
            usage();
            return 0;
        }
        if (special == rtsc::gui::CliSpecial::kVersion) {
            std::printf("%s\n", kVersion);
            return 0;
        }
        // mstsc-compatible switches. /v: accepts host, host:port and
        // [ipv6]:port; /w:/h: take 1..65535; /f, /span and /multimon are
        // booleans. Any other slash option is rejected rather than treated as
        // a positional host, so a typo cannot silently connect elsewhere.
        if (std::strncmp(a, "/v:", 3) == 0) {
            rtsc::gui::MstscEndpoint ep;
            if (!rtsc::gui::ParseMstscEndpoint(a + 3, ep)) {
                std::printf("rtsc_gui: invalid /v: value '%s'\n", a + 3);
                return 2;
            }
            mstsc_host = ep.host;
            mstsc_port = ep.port;
            have_mstsc_endpoint = true;
            continue;
        }
        if (std::strncmp(a, "/w:", 3) == 0) {
            if (!rtsc::gui::ParseMstscDimension(a + 3, mstsc_width)) {
                std::printf("rtsc_gui: invalid /w: value '%s'\n", a + 3);
                return 2;
            }
            remember_option(a);
            continue;
        }
        if (std::strncmp(a, "/h:", 3) == 0) {
            if (!rtsc::gui::ParseMstscDimension(a + 3, mstsc_height)) {
                std::printf("rtsc_gui: invalid /h: value '%s'\n", a + 3);
                return 2;
            }
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "/f") == 0) {
            mstsc_fullscreen = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "/span") == 0) {
            mstsc_span = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "/multimon") == 0) {
            mstsc_multimon = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "/admin") == 0) {
            mstsc_admin = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "/public") == 0 ||
            std::strcmp(a, "/edit") == 0 ||
            std::strcmp(a, "/migrate") == 0) {
            std::printf("rtsc_gui: %s is not supported\n", a);
            return 2;
        }
        if (a[0] == '/' && a[1] != '\0') {
            std::printf("rtsc_gui: unsupported option %s\n", a);
            return 2;
        }
        if (std::strcmp(a, "--rdp") == 0) {
            standard_rdp = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--input-probe") == 0) {
            input_probe = true;
            remember_option(a);
            continue;
        }
        // In-process debug channel (loopback HTTP + JSON). Default off:
        // nothing starts unless this flag is given. See
        // include/rtsc/debug/ui_debug_server.h for scope and safety.
        if (std::strncmp(a, "--ui-debug-port=", 16) == 0) {
            if (!ParsePort(a + 16, &ui_debug_port)) return 2;
            continue;
        }
        if (std::strcmp(a, "--ui-debug-port") == 0 && i + 1 < argc) {
            if (!ParsePort(argv[++i], &ui_debug_port)) return 2;
            remember_option("--ui-debug-port");
            remember_option(argv[i]);
            continue;
        }
        if (std::strcmp(a, "--bpp") == 0 && i + 1 >= argc) {
            std::printf("--bpp requires a value (4, 8, 15, 16, 24, or 32)\n");
            return 2;
        }
        if (std::strncmp(a, "--bpp=", 6) == 0 ||
            (std::strcmp(a, "--bpp") == 0 && i + 1 < argc)) {
            const char* bpp_text = (a[5] == '=') ? (a + 6) : argv[++i];
            int parsed_bpp = 0;
            if (!ParseBpp(bpp_text, &parsed_bpp)) return 2;
            color_bpp = parsed_bpp;
            remember_option("--bpp");
            remember_option(std::to_string(color_bpp).c_str());
            uint16_t probe_high = 0;
            uint16_t probe_supported = 0;
            uint16_t probe_flags = 0;
            if (!rtsc::proto::ApplyClientColorDepth(
                    color_bpp, probe_high, probe_supported, probe_flags)) {
                std::printf("invalid --bpp %d (expected 4, 8, 15, 16, 24, or 32)\n",
                            color_bpp);
                return 2;
            }
            continue;
        }
        if (std::strncmp(a, "--bitmap-cache-dir=", 19) == 0 ||
            (std::strcmp(a, "--bitmap-cache-dir") == 0 && i + 1 < argc)) {
            bitmap_cache_dir = (a[18] == '=') ? a + 19 : argv[++i];
            remember_option("--bitmap-cache-dir");
            remember_option(bitmap_cache_dir.c_str());
            continue;
        }
        if (std::strcmp(a, "--disp") == 0) {
            disp_enabled = true;
            remember_option(a);
            continue;
        }
        // .rdp "dynamic resolution" is the file-based equivalent of --disp:
        // resize the remote desktop when the local window is resized.
        if (have_rdp_file && rdp_file.dynamic_resolution_set &&
            rdp_file.dynamic_resolution != 0) {
            disp_enabled = true;
        }
        // .rdp "remoteapplicationmode" is the file-based equivalent of --rail.
        // Without it a RemoteApp file was silently downgraded to a desktop
        // session: RAIL caps and INFO_RAIL were never sent, so the server
        // prepared a normal desktop instead of the published app.
        if (have_rdp_file && rdp_file.remoteapplicationmode_set &&
            rdp_file.remoteapplicationmode != 0) {
            rail_mode = true;
        }
        if (std::strcmp(a, "--rail") == 0) {
            // RemoteApp (RAIL) mode: advertise the rail channel, INFO_RAIL and
            // TS_RAIL_CAPS. A desktop session must NOT claim them (mstsc only
            // does in remoteapplicationmode:i:1).
            rail_mode = true;
            remember_option(a);
            continue;
        }
        // alternate shell ([MS-RDPBCGR] 2.2.1.11.1.1): start a program on the
        // remote desktop instead of the full shell. The CLI equivalent of the
        // .rdp "alternate shell" property; --shell-wd sets its working dir.
        if (std::strcmp(a, "--shell") == 0 && i + 1 < argc) {
            alternate_shell = argv[++i];
            remember_option("--shell");
            remember_option(alternate_shell.c_str());
            continue;
        }
        if (std::strcmp(a, "--shell-wd") == 0 && i + 1 < argc) {
            working_dir = argv[++i];
            remember_option("--shell-wd");
            remember_option(working_dir.c_str());
            continue;
        }
        if (std::strcmp(a, "--frames") == 0 && i + 1 < argc) {
            if (!ParseNonNegativeLong(argv[i + 1], "--frames", &max_frames)) {
                return 2;
            }
            ++i;
            remember_option("--frames");
            remember_option(argv[i]);
            continue;
        }
        if (std::strcmp(a, "--seconds") == 0 && i + 1 < argc) {
            if (!ParseNonNegativeLong(argv[i + 1], "--seconds", &max_seconds)) {
                return 2;
            }
            ++i;
            remember_option("--seconds");
            remember_option(argv[i]);
            continue;
        }
        // D-A3 (P0): TLS deregulation switches. There is no other way to use
        // kInsecure; the default is strict on both the inner RDP TLS and the
        // outer gateway TLS.
        if (std::strcmp(a, "--tls-insecure") == 0) {
            tls_insecure = true;
            remember_option(a);
            continue;
        }
        if (std::strcmp(a, "--gateway-insecure") == 0) {
            gateway_insecure = true;
            remember_option(a);
            continue;
        }
        if (std::strncmp(a, "--gateway-trust=", 16) == 0) {
            gateway_pinned_spki = a + 16;
            remember_option("--gateway-trust");
            remember_option(gateway_pinned_spki.c_str());
            continue;
        }
        if (std::strncmp(a, "--gateway=", 10) == 0) {
            gateway_address = a + 10;
            remember_option("--gateway");
            remember_option(gateway_address.c_str());
            continue;
        }
        if (std::strncmp(a, "--relay=", 8) == 0) {
            relay_address = a + 8;
            remember_option("--relay");
            remember_option(relay_address.c_str());
            continue;
        }
        // Any remaining --long option is a typo (a real option is consumed
        // above). Sending it to the positional args shifts host/port by one and
        // the user gets "invalid port" or a connect attempt to the wrong
        // endpoint; reject it like the /switch options above.
        if (a[0] == '-' && a[1] == '-' && a[2] != '\0') {
            std::printf("rtsc_gui: unsupported option %s\n", a);
            return 2;
        }
        args.emplace_back(a);
    }
    // RTSC_GATEWAY environment fallback (same style as RTSC_REDIRECT_*). A
    // command-line --gateway wins over the environment.
    if (gateway_address.empty()) {
        char* env_gateway = nullptr;
        size_t env_len = 0;
        if (_dupenv_s(&env_gateway, &env_len, "RTSC_GATEWAY") == 0 &&
            env_gateway != nullptr) {
            gateway_address = env_gateway;
            std::free(env_gateway);
        }
    }
    // New external input surfaces are rejected up front for CR/LF/NUL (the
    // handshake builders would do the same, but a CLI value with a smuggled
    // header break must never reach them in the first place).
    if (gateway_address.find_first_of("\r\n") != std::string::npos ||
        gateway_address.find('\0') != std::string::npos) {
        std::printf("rtsc_gui: --gateway / RTSC_GATEWAY contains CRLF or NUL; "
                    "rejected\n");
        return 2;
    }
    std::array<uint8_t, 32> gateway_pin{};
    if (!gateway_pinned_spki.empty()) {
        // SPKI SHA-256 pin: exactly 64 lowercase/uppercase hex digits.
        if (gateway_pinned_spki.size() != 64 ||
            gateway_pinned_spki.find_first_not_of(
                "0123456789abcdefABCDEF") != std::string::npos) {
            std::printf(
                "rtsc_gui: --gateway-trust must be a 64-hex-digit SPKI SHA-256\n");
            return 2;
        }
        for (size_t i = 0; i < 32; ++i) {
            char hex[3] = {gateway_pinned_spki[i * 2],
                           gateway_pinned_spki[i * 2 + 1], 0};
            gateway_pin[i] =
                static_cast<uint8_t>(std::strtoul(hex, nullptr, 16));
        }
    }
    if (mstsc_span && mstsc_multimon) {
        std::printf("rtsc_gui: /span and /multimon are mutually exclusive\n");
        return 2;
    }
    // Endpoint precedence: explicit host (/v: or positional) > .rdp full
    // address > none. An explicit port wins; 0 means "not given".
    const std::string explicit_host =
        have_mstsc_endpoint ? mstsc_host : (args.empty() ? "" : args[0]);
    uint16_t positional_port = 0;
    if (!have_mstsc_endpoint && args.size() >= 2 &&
        !ParseTargetPort(args[1].c_str(), &positional_port)) {
        return 2;
    }
    const uint16_t explicit_port =
        have_mstsc_endpoint ? mstsc_port : positional_port;
    rtsc::gui::MstscEndpoint endpoint;
    const bool have_endpoint = rtsc::gui::ResolveEndpoint(
        explicit_host, explicit_port,
        have_rdp_file ? rdp_file.full_address : "", endpoint);
    // .rdp "gatewayhostname": an explicit --gateway / RTSC_GATEWAY wins, but a
    // .rdp value must not be silently dropped (the field was parsed and then
    // ignored, so a gateway connection could only be made from the command line).
    if (have_rdp_file && !rdp_file.gateway_hostname.empty() &&
        gateway_address.empty()) {
        gateway_address = rdp_file.gateway_hostname;
        // Re-validate through the same path as the CLI value so a malformed
        // .rdp gateway fails here, not deep inside the transport.
        if (gateway_address.find_first_of("\r\n") != std::string::npos ||
            gateway_address.find('\0') != std::string::npos) {
            std::printf("rtsc_gui: .rdp gatewayhostname contains CR/LF/NUL\n");
            return 2;
        }
    }
    // ---- In-process debug channel (opt-in) --------------------------------
    // The HTTP server runs on its own thread; commands are queued here and
    // answered from the render loop below (or from the connection dialog,
    // which drains the queue while it is modal). It starts before the dialog
    // so a CDP-style client can drive the dialog without touching the window.
    // Everything here is inert unless --ui-debug-port was given.
    //
    // `static`: the no-target path re-enters this function recursively with
    // the dialog's arguments. The channel must survive that re-entry, or the
    // HTTP server would hold the first instance's queue while the second
    // instance's render loop drained a different one (the operator sees
    // "ui thread did not answer" for a healthy session).
    static rtsc::debug::PendingCommandQueue dbg_queue;
    class GuiDebugHost final : public rtsc::debug::UiDebugHost {
     public:
        explicit GuiDebugHost(rtsc::debug::PendingCommandQueue* q) : q_(q) {}
        std::string Execute(const std::string& json_body) override {
            return q_ != nullptr ? q_->Run(json_body)
                                 : "\"ok\":false,\"error\":\"no queue\"";
        }
     private:
        rtsc::debug::PendingCommandQueue* q_;
    };

    static GuiDebugHost dbg_host(&dbg_queue);
    static rtsc::debug::UiDebugServer dbg_server;
    static bool dbg_started = false;
    // The no-target path re-enters this function recursively, so the start
    // must happen exactly once: a second Start on the same port would fail
    // (the first server owns it) and print a misleading error.
    if (ui_debug_port != 0 && !dbg_started) {
        dbg_started = true;
        std::string dbg_error;
        if (dbg_server.Start(ui_debug_port, &dbg_host, dbg_error)) {
            std::printf("ui debug channel: http://127.0.0.1:%u/debug\n",
                        static_cast<unsigned>(dbg_server.port()));
        } else {
            std::printf("ui debug channel failed: %s\n", dbg_error.c_str());
        }
    }

    // ---- Failure reporting -------------------------------------------------
    // A failure must reach the user when the program was launched from a
    // desktop, but must NEVER block an automated run: under --ui-debug-port
    // there is nobody to dismiss a modal box, and a box that waits forever is
    // indistinguishable from a hang. ReportFailure prints to stdout always and
    // shows the themed box only when modal reports are allowed.
    //
    // batch928: the box is the themed dialog (error_dialog_win32.cpp), not the
    // native MessageBoxW. The native box ignores the dark UI and reads its own
    // colours from the system theme, which produced a bright white panel in the
    // middle of a dark session.
    rtsc::gui::SetModalReportsAllowed(ui_debug_port == 0);
    // A self-signed / untrusted peer certificate (the common case for a work
    // workstation such as mstsc's "DESKTOP-*" name) is rejected by the default
    // strict policy with a chain error code that tells the operator nothing
    // about how to connect. mstsc shows a "do you want to continue" prompt;
    // this client's equivalent is the dialog's "忽略 TLS 证书" box or the
    // --tls-insecure switch. Surface that remedy instead of a bare hex code.
    const auto ConnectionFailureDetail = [&](const std::string& error) {
        const bool cert_rejected =
            error.find("certificate chain rejected") != std::string::npos ||
            error.find("certificate host mismatch") != std::string::npos ||
            error.find("certificate verify failed") != std::string::npos ||
            error.find("kCertRejected") != std::string::npos;
        if (!cert_rejected || tls_insecure) return error;
        return error +
               std::string("\n\nThe remote computer's certificate is not "
                           "trusted. To connect anyway, tick \"忽略 TLS 证书\" "
                           "(Ignore TLS certificate) in the connection dialog "
                           "and connect again, or start with --tls-insecure.");
    };
    const auto ReportError = [](const char* title, const std::string& detail,
                                 bool warning) {
        rtsc::gui::ReportFailure(title, detail, warning);
    };

    if (!have_endpoint) {
        if (have_rdp_file && !rdp_file.full_address.empty()) {
            std::printf("rtsc_gui: invalid 'full address' in the RDP file\n");
#if defined(_WIN32)
            rtsc::gui::ReportFailure(
                "RTSC: invalid connection file",
                "The connection file has no usable 'full address' value. Add "
                "full address:s:host or pass a host on the command line.",
                false);
#endif
            return 2;
        }
        // .rdp "prompt for credentials:i:0" is an explicit request for an
        // unattended run: do not open the connection dialog, report the
        // missing target instead. Without this the property was ignored and
        // every headless .rdp run blocked on a modal window.
        const bool prompt_allowed =
            !have_rdp_file ||
            !rdp_file.prompt_for_credentials_set ||
            rdp_file.prompt_for_credentials != 0;
        if (!prompt_allowed) {
            std::printf("rtsc_gui: no target and the RDP file sets "
                        "'prompt for credentials:i:0'; nothing to connect to\n");
            return 2;
        }
        // No target on the command line: mstsc opens its connection dialog
        // here instead of exiting. The dialog only exists on Win32 (the other
        // backends have no UI yet); on those platforms the usage text remains
        // the only way to learn the arguments.
#if defined(_WIN32)
        rtsc::gui::ConnectionRequest initial;
        if (have_rdp_file) {
            // A .rdp full address may carry ":port"; the dialog must show them
            // as distinct fields, so split before seeding (ParseMstscEndpoint
            // handles [ipv6]:port and brackets bare IPv6).
            rtsc::gui::MstscEndpoint rdp_endpoint;
            if (rtsc::gui::ParseMstscEndpoint(rdp_file.full_address,
                                              rdp_endpoint)) {
                initial.host = rdp_endpoint.host;
                initial.port = rdp_endpoint.port;
            } else {
                initial.host = rdp_file.full_address;
            }
            initial.domain = rdp_file.domain;
            initial.user = rdp_file.username;
        }
        initial.tls_insecure = tls_insecure;
        // Seed the local-resource boxes with the values the session would
        // actually use. Leaving them 0 made the dialog show "unticked" while
        // the redirects defaulted to on, and unticking then wrote "unset"
        // (which keeps the default) so the resource could never be turned off.
        // Code 1 = on, 2 = off (see ApplyDialogToggle), so the dialog's
        // unticked -> "0" round-trip can actually disable the resource.
        initial.clipboard =
            rtsc::gui::ApplyDialogToggle(0, clipboard_switch) ? 1 : 2;
        initial.audio = rtsc::gui::ApplyDialogToggle(0, audio_switch) ? 1 : 2;
        initial.microphone = rtsc::gui::ApplyDialogToggle(0, microphone_switch) ? 1 : 2;
        initial.camera = rtsc::gui::ApplyDialogToggle(0, camera_switch) ? 1 : 2;
        initial.printers = redirect_printers_flag ? 1 : 2;
        rtsc::gui::ConnectionRequest chosen;
        if (!rtsc::gui::ShowConnectionDialog(nullptr, initial, chosen,
                                             &dbg_queue)) {
            return 0;  // cancelled: not an error
        }
        if (!chosen.host.empty()) {
            // Re-enter the parser with the dialog values as positional
            // arguments, so there is exactly one connection code path (the
            // dialog cannot introduce settings the command line lacks).
            // Every option recognised on the first pass is replayed verbatim;
            // otherwise /f, /span, /multimon, --redirect-com, --bpp, --rail,
            // --gateway, ... would be silently dropped and the session would
            // not match what was asked for.
            const std::vector<std::string> dialog_args =
                rtsc::gui::ConnectionRequestToArgs(chosen);
            std::vector<std::string> args2 = dialog_args;
            // The backend is a positional slot (index 7), not an option, so it
            // must be padded into place rather than appended.
            const std::string backend_arg =
                args.size() >= 8 ? args[7] : "";
            if (!backend_arg.empty()) {
                while (args2.size() < 8) args2.push_back("");
                args2[7] = backend_arg;
            }
            // Replay the options in their original spelling. Skipped: the ones
            // already encoded as positional slots above (backend, --seconds,
            // --frames were carried by value already) would duplicate; instead
            // every recognised option is appended and the parser sees each
            // once. Options that take a value are stored as two entries.
            for (const std::string& opt : recognised_options) {
                args2.push_back(opt);
            }
            // Dialog values win over the replayed CLI: the dialog's explicit
            // option suffix is appended last so the parser sees it last.
            const size_t dialog_option_start =
                (chosen.width != 0 && chosen.height != 0) ? 7u : 5u;
            for (size_t k = dialog_option_start; k < dialog_args.size(); ++k) {
                args2.push_back(dialog_args[k]);
            }
            std::vector<char*> argv2;
            argv2.reserve(args2.size() + 1);
            argv2.push_back(argv[0]);
            for (const std::string& value : args2) {
                argv2.push_back(const_cast<char*>(value.c_str()));
            }
            return main(static_cast<int>(argv2.size()), argv2.data());
        }
#endif
        usage();
        return 2;
    }

    // The default window/viewport size is the desktop size the server grants,
    // so the default view is 1:1 lossless. ConnectMachine's default is the
    // pre-negotiation value; the authoritative size is latched from the Demand
    // Active PDU once the session is up (see below).
    const uint16_t default_desktop_w = static_cast<uint16_t>(
        rtsc::proto::ConnectMachine::Config{}.desktop_width);
    const uint16_t default_desktop_h = static_cast<uint16_t>(
        rtsc::proto::ConnectMachine::Config{}.desktop_height);

    std::string host = endpoint.host;
    uint16_t port = endpoint.port;
    std::string domain =
        args.size() >= 3 ? args[2] : (have_rdp_file ? rdp_file.domain : "");
    std::string user =
        args.size() >= 4 ? args[3] : (have_rdp_file ? rdp_file.username : "");
    std::string password = args.size() >= 5 ? args[4] : "";
    if (use_credential || save_credential) {
        std::unique_ptr<rtsc::config::CredentialStore> store =
            rtsc::config::CreatePlatformCredentialStore();
        if (!store) {
            std::printf("credential: no credential store on this platform\n");
            if (save_credential) return 2;
        } else {
            const std::string target = rtsc::config::CredentialTargetName(host);
            if (use_credential) {
                rtsc::config::StoredCredential saved;
                if (store->Load(target, saved)) {
                    if (user.empty()) user = saved.user;
                    if (password.empty()) password = saved.password;
                    std::printf("credential: loaded for %s\n", host.c_str());
                } else {
                    std::printf("credential: none saved for %s\n",
                                host.c_str());
                }
            }
            if (save_credential) {
                std::string cred_error;
                if (store->Save(target, {user, password}, cred_error)) {
                    std::printf("credential: saved for %s\n", host.c_str());
                    return 0;
                }
                std::printf("credential: %s\n", cred_error.c_str());
                return 2;
            }
        }
    }
    // Credentials the command line / .rdp did not supply. mstsc prompts for
    // them before connecting ("prompt for credentials"); RTSC's connection
    // dialog can fill the same gap when the target is already known. A file
    // that sets prompt for credentials:i:0 is an explicit unattended request,
    // so report the missing fields instead of opening a modal window.
#if defined(_WIN32)
    {
        const bool prompt_allowed =
            !have_rdp_file ||
            !rdp_file.prompt_for_credentials_set ||
            rdp_file.prompt_for_credentials != 0;
        const bool missing_credentials = user.empty() || password.empty();
        if (missing_credentials && prompt_allowed) {
            rtsc::gui::ConnectionRequest initial;
            initial.host = host;
            initial.port = port;
            initial.domain = domain;
            initial.user = user;
            initial.password = password;
            initial.tls_insecure = tls_insecure;
            // Same seeding rule as the no-target dialog: the boxes must start
            // in the state the session would really use (1 = on, 2 = off), or
            // an unticked box writes "unset" and silently keeps the default.
            initial.clipboard =
                rtsc::gui::ApplyDialogToggle(0, clipboard_switch) ? 1 : 2;
            initial.audio =
                rtsc::gui::ApplyDialogToggle(0, audio_switch) ? 1 : 2;
            initial.microphone = rtsc::gui::ApplyDialogToggle(0, microphone_switch) ? 1 : 2;
            initial.camera = rtsc::gui::ApplyDialogToggle(0, camera_switch) ? 1 : 2;
            initial.printers = redirect_printers_flag ? 1 : 2;
            rtsc::gui::ConnectionRequest filled;
            if (!rtsc::gui::ShowConnectionDialog(nullptr, initial, filled,
                                                 &dbg_queue)) {
                return 0;  // cancelled: not an error
            }
            // The dialog pre-fills the fields it was given and the operator
            // adds the missing ones. Re-read the endpoint so a corrected
            // host/port is honoured.
            rtsc::gui::MstscEndpoint refilled;
            if (!filled.host.empty() &&
                rtsc::gui::ResolveEndpoint(filled.host, filled.port, "",
                                           refilled)) {
                host = refilled.host;
                port = refilled.port;
            }
            if (!filled.domain.empty()) domain = filled.domain;
            if (!filled.user.empty()) user = filled.user;
            if (!filled.password.empty()) password = filled.password;
            // The dialog seeded this box from the command-line state, so the
            // returned value is the user's final answer either way. Only OR-ing
            // it in made an untick a no-op: the session stayed kInsecure after
            // the operator believed they had restored certificate validation.
            tls_insecure = filled.tls_insecure;
            // Display choices made in the credential-repair dialog must not be
            // dropped: the passwordless page renders and validates them, so a
            // user-typed size/colour depth would otherwise look set and yet
            // never reach the connection. 0 means "use the default".
            if (filled.width > 0) mstsc_width = filled.width;
            if (filled.height > 0) mstsc_height = filled.height;
            if (filled.color_bpp > 0) color_bpp = filled.color_bpp;
            // Local-resource choices made in the credential-repair dialog. The
            // channel advertisement below merges them into the redirect flags
            // (ApplyDialogToggle): an unticked box is as meaningful as a ticked
            // one when the dialog is the only source of the preference.
            dialog_clipboard = filled.clipboard;
            dialog_audio = filled.audio;
            dialog_microphone = filled.microphone;
            dialog_camera = filled.camera;
            // Drives / COM / printers use the same three-state code: 0 keeps
            // the command-line/env/.rdp default, 1 forces the resource on,
            // 2 forces it off. Dropping them here made the third dialog row
            // inert in the credential-repair path.
            if (filled.drives != 0 || filled.com_ports != 0 ||
                filled.printers != 0) {
                const rtsc::gui::LocalResourceMerge merged =
                    rtsc::gui::MergeDialogLocalResources(
                        filled.drives, filled.com_ports, filled.printers,
                        have_drive_spec ? drive_spec_arg : std::string(),
                        redirect_com_flag, redirect_printers_flag);
                if (filled.drives != 0) {
                    drive_spec_arg = merged.drive_spec;
                    have_drive_spec = true;
                }
                if (filled.com_ports != 0) {
                    redirect_com_flag = merged.com_ports;
                    no_redirect_com_flag = !merged.com_ports;
                }
                if (filled.printers != 0) {
                    redirect_printers_flag = merged.printers;
                    no_redirect_printers_flag = !merged.printers;
                }
            }
            // Microphone/camera are opt-in switches seeded here; the dialog can
            // turn them on (or off) before the channel list is built.
            microphone_switch = rtsc::gui::ApplyDialogToggle(
                filled.microphone, microphone_switch);
            camera_switch = rtsc::gui::ApplyDialogToggle(
                filled.camera, camera_switch);
        } else if (missing_credentials) {
            std::printf("rtsc_gui: credentials are missing and the RDP file "
                        "sets 'prompt for credentials:i:0'\n");
#if defined(_WIN32)
            rtsc::gui::ReportFailure(
                "RTSC: credentials are missing",
                "No credentials were supplied and the connection file sets "
                "'prompt for credentials:i:0', so the unattended run cannot "
                "continue. Supply a user and password, or allow prompting.",
                false);
#endif
            return 2;
        }
    }
#endif
    uint16_t arg_width = 0;
    if (args.size() >= 6 && !ParseDimensionArg(args[5].c_str(), "width",
                                               &arg_width)) {
        return 2;
    }
    const uint16_t width =
        mstsc_width != 0
            ? mstsc_width
            : (args.size() >= 6
                   ? arg_width
                   : (have_rdp_file && rdp_file.desktop_width > 0
                          ? static_cast<uint16_t>(rdp_file.desktop_width)
                          : default_desktop_w));
    uint16_t arg_height = 0;
    if (args.size() >= 7 && !ParseDimensionArg(args[6].c_str(), "height",
                                               &arg_height)) {
        return 2;
    }
    const uint16_t height =
        mstsc_height != 0
            ? mstsc_height
            : (args.size() >= 7
                   ? arg_height
                   : (have_rdp_file && rdp_file.desktop_height > 0
                          ? static_cast<uint16_t>(rdp_file.desktop_height)
                          : default_desktop_h));
    const std::string backend = args.size() >= 8 ? args[7] : "";
    // View options: zoom (1.0 = 1:1) and fit. The default is FIT: the remote
    // desktop is scaled to the application window (what mstsc calls "smart
    // sizing"), which is what a remote-desktop window is expected to do -- a
    // 1280x1024 session in a smaller window must be visible whole, not cropped.
    // Passing fit=0 explicitly selects the 1:1 lossless mode. Fit never enlarges
    // past 100%, so a window at least as large as the remote desktop still shows
    // a pixel-exact copy.
    // The pipeline/ZoomState defaults stay 1:1 (a library caller that asks for a
    // surface-sized frame keeps getting a pixel-exact copy); only this front-end
    // picks smart sizing.
    // Zoom is validated up front so a typo names the argument instead of
    // silently falling back to the 1:1 default.
    double zoom_arg = 1.0;
    const bool has_zoom = args.size() >= 9;
    if (has_zoom && !ParseZoom(args[8].c_str(), &zoom_arg)) return 2;
    uint16_t fit_value = 0;
    if (args.size() >= 10 &&
        !ParseOptionalDim(args[9].c_str(), "fit", &fit_value)) {
        return 2;
    }
    bool fit_arg = args.size() >= 10
                       ? fit_value != 0
                       : !(have_rdp_file && rdp_file.smart_sizing == 0);
    if (fit_arg && has_zoom) {
        // An explicit zoom means the caller asked for that scale; fit would
        // silently override it, so keep the requested zoom.
        fit_arg = false;
    }
    uint16_t viewport_w = 0;
    if (args.size() >= 11 &&
        !ParseOptionalDim(args[10].c_str(), "viewport width", &viewport_w)) {
        return 2;
    }
    uint16_t viewport_h = 0;
    if (args.size() >= 12 &&
        !ParseOptionalDim(args[11].c_str(), "viewport height", &viewport_h)) {
        return 2;
    }
    // Multi-monitor mode: one window per monitor. The default (0) is the
    // single-window span mode, which shows the whole virtual desktop.
    // .rdp "span monitors" is the file-based equivalent of /span: a single
    // window across the union. Without this the property was unparsed and a
    // file asking for span mode behaved as the CLI default.
    const bool span_requested =
        mstsc_span || (have_rdp_file && rdp_file.span_monitors_set &&
                       rdp_file.span_monitors != 0);
    uint16_t multimon_arg = 0;
    if (args.size() >= 13 &&
        !ParseOptionalDim(args[12].c_str(), "multimon", &multimon_arg)) {
        return 2;
    }
    const bool multimon =
        mstsc_multimon
            ? true
            : (span_requested
                   ? false
                   : (args.size() >= 13
                          ? multimon_arg != 0
                          : (have_rdp_file && rdp_file.use_multimon != 0)));

    const bool effective_fullscreen =
        mstsc_fullscreen || (have_rdp_file && rdp_file.screen_mode_id == 2);
    // .rdp redirectclipboard / audiomode. Without a file the historical
    // defaults stay (both redirected); audiomode 0 = play on the local
    // device, 1/2 = no local audio redirection.
    const bool clipboard_redirect = rtsc::gui::ApplyDialogToggle(
        dialog_clipboard,
        have_clipboard_switch
            ? clipboard_switch
            : (!have_rdp_file || rdp_file.redirect_clipboard != 0));
    const bool audio_redirect = rtsc::gui::ApplyDialogToggle(
        dialog_audio,
        have_audio_switch ? audio_switch
                          : (!have_rdp_file || rdp_file.audiomode == 0));
    // .rdp "enablecredsspsupport": 0 disables CredSSP and forces standard RDP
    // security. --rdp wins when given explicitly; without it a .rdp that asks
    // for enablecredsspsupport:i:0 must actually switch the security layer
    // (the field was previously parsed and then ignored).
    if (have_rdp_file && rdp_file.enable_credssp_set && rdp_file.enable_credssp == 0) {
        standard_rdp = true;
    }
    // Serial redirection is opt-in: --redirect-com, RTSC_REDIRECT_COM, or the
    // .rdp redirectcomports property. An explicit flag/env wins over the file.
    bool serial_redirect_requested = redirect_com_flag;
    if (!no_redirect_com_flag && !serial_redirect_requested) {
        char* com_env = nullptr;
        size_t com_env_len = 0;
        if (_dupenv_s(&com_env, &com_env_len, "RTSC_REDIRECT_COM") == 0 &&
            com_env != nullptr) {
            serial_redirect_requested =
                com_env[0] != '\0' && com_env[0] != '0';
        }
        std::free(com_env);
    }
    if (!no_redirect_com_flag && !serial_redirect_requested &&
        have_rdp_file) {
        serial_redirect_requested = rdp_file.redirect_comports != 0;
    }
    // Printer redirection follows the same chain as smart cards (批410):
    // --redirect-printers > RTSC_REDIRECT_PRINTERS > .rdp redirectprinters >
    // default. mstsc's client default is redirectprinters:i:1 (the Printers
    // check box starts checked), so a plain CLI connection must enable it too;
    // RTSC_REDIRECT_PRINTERS=0 remains the opt-out.
    bool printers_redirect_requested = redirect_printers_flag;
    if (!no_redirect_printers_flag && !printers_redirect_requested) {
        char* printer_env = nullptr;
        size_t printer_env_len = 0;
        const bool env_set =
            _dupenv_s(&printer_env, &printer_env_len,
                      "RTSC_REDIRECT_PRINTERS") == 0 &&
            printer_env != nullptr && printer_env[0] != '\0';
        if (env_set) {
            printers_redirect_requested = printer_env[0] != '0';
        }
        std::free(printer_env);
        if (!env_set && !have_rdp_file) {
            printers_redirect_requested = true;
        }
    }
    if (!no_redirect_printers_flag && !printers_redirect_requested &&
        have_rdp_file) {
        printers_redirect_requested = rdp_file.redirect_printers != 0;
    }
    if (!save_rdp_path.empty()) {
        // The saved file must carry the same drive redirection the run used,
        // so the effective spec (CLI --drives > env > .rdp) is resolved here
        // and translated back to the mstsc file syntax.
        std::string drive_spec;
        if (have_drive_spec) {
            drive_spec = drive_spec_arg;
        } else {
            char* env_spec = nullptr;
            size_t env_spec_len = 0;
            if (_dupenv_s(&env_spec, &env_spec_len,
                          "RTSC_REDIRECT_DRIVES") == 0 &&
                env_spec != nullptr) {
                drive_spec = env_spec;
                std::free(env_spec);
            }
        }
        if (drive_spec.empty() && have_rdp_file &&
            !rdp_file.drive_redirect.empty()) {
            drive_spec =
                rtsc::rdpdr::DriveRedirectToSpec(rdp_file.drive_redirect);
        }
        const std::string drive_redirect_text =
            rtsc::rdpdr::SpecToDriveRedirect(drive_spec);
        rtsc::config::RdpFileSettings saved =
            rtsc::config::BuildSessionRdpFile(
                rtsc::gui::FormatFullAddress(host, port), user, domain, width,
                height, multimon, fit_arg, effective_fullscreen,
                clipboard_redirect, audio_redirect ? 0 : 1,
                serial_redirect_requested, printers_redirect_requested,
                span_requested, drive_redirect_text,
                alternate_shell, working_dir,
                bitmap_cache_dir.empty() ? rdp_file.bitmap_cache_dir
                                         : bitmap_cache_dir);
        if (have_rdp_file) {
            rtsc::config::CarryConsumedSettings(rdp_file, saved);
        }
        const std::string text = rtsc::config::WriteRdpFile(saved);
        if (text.empty()) {
            std::printf("rtsc_gui: cannot encode the RDP file\n");
            rtsc::gui::ReportFailure(
                "RTSC: connection file not saved",
                "The connection settings cannot be encoded, so no file was "
                "written.",
                true);
            return 2;
        }
        std::ofstream out(save_rdp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::printf("rtsc_gui: cannot write '%s'\n",
                        save_rdp_path.c_str());
            {
                const std::u16string wide =
                    rtsc::proto::Utf8ToUtf16Lossy(save_rdp_path);
                rtsc::gui::ReportFailure("RTSC: connection file not saved",
                                         save_rdp_path, true);
            }
            return 2;
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out) {
            std::printf("rtsc_gui: write failed for '%s'\n",
                        save_rdp_path.c_str());
            {
                const std::u16string wide =
                    rtsc::proto::Utf8ToUtf16Lossy(save_rdp_path);
                rtsc::gui::ReportFailure("RTSC: connection file not saved",
                                         save_rdp_path, true);
            }
            return 2;
        }
        std::printf("rtsc_gui: saved connection file '%s'\n",
                    save_rdp_path.c_str());
        return 0;
    }

    std::printf("rtsc_gui: connecting to %s:%u (%ux%u, %s)\n", host.c_str(),
                static_cast<unsigned>(port), static_cast<unsigned>(width),
                static_cast<unsigned>(height),
                standard_rdp ? "PROTOCOL_RDP" : "external security");

    std::string why;
    std::vector<std::unique_ptr<rtsc::ui::Window>> windows;
    {
        auto first = rtsc::ui::CreateWindow(width, height, backend, why);
        if (!first) {
            std::printf("no window backend: %s\n", why.c_str());
            return 1;
        }
        std::printf("window backend: %s\n", first->backend_name());
        windows.push_back(std::move(first));
    }
    if (viewport_w != 0 && viewport_h != 0) {
        // A forced viewport drives the same resize path WM_SIZE uses, which is
        // how auto-resize is exercised without a display (headless).
        windows[0]->Resize(viewport_w, viewport_h);
        std::printf("viewport forced to %ux%u\n",
                    static_cast<unsigned>(viewport_w),
                    static_cast<unsigned>(viewport_h));
    }
    if (effective_fullscreen) {
        // /f or "screen mode id:i:2" enters fullscreen before the session
        // starts, matching mstsc. The toggle helper also updates the window's
        // View menu state.
        rtsc::ui::ToggleFullscreen(windows);
        std::printf("fullscreen: enabled at startup\n");
    }

    std::string error;
    std::unique_ptr<rtsc::net::Transport> transport;
    // batch532: non-owning concrete pointer for the gateway diagnostics. Null on
    // the plain-TCP path and cleared before the transport is destroyed, so the
    // exit summary never reads a dangling object.
    rtsc::net::RdgspTransport* gw_transport = nullptr;
    if (!relay_address.empty()) {
        std::printf("rtsc_gui: relay %s (server-relay byte forwarding)\n",
                    relay_address.c_str());
    } else if (!gateway_address.empty()) {
        // RD Gateway path (wired in phase 2 of the stage-2 work): the outer
        // gateway TLS policy is strict by default; --gateway-insecure or
        // --gateway-trust deregulate it. The transport chain itself is built
        // by CreateGatewayTransport below.
        std::printf("rtsc_gui: RD Gateway %s (gateway TLS %s%s)\n",
                    gateway_address.c_str(),
                    gateway_insecure ? "insecure" : "strict",
                    gateway_pinned_spki.empty() ? "" : ", SPKI pinned");
    }
    transport = CreateSessionTransport(
        relay_address, gateway_address, gateway_insecure, gateway_pin, domain,
        user, password, host, port, error);
    // The gateway pointer is only meaningful when the gateway path was taken;
    // CreateSessionTransport returns an RdgspTransport only in that case.
    if (!gateway_address.empty()) {
        gw_transport = dynamic_cast<rtsc::net::RdgspTransport*>(transport.get());
    }
    if (!transport) {
        std::printf("connection failed: %s\n", error.c_str());
        // Console output is invisible when the GUI is started from Explorer, so
        // an unreachable target (wrong port, firewall, server down) would make
        // the window vanish with no explanation. Surface the transport error
        // exactly like the later Client::Connect failure path does.
        ReportError("RTSC: connection failed", ConnectionFailureDetail(error),
                    false);
        return 1;
    }

    // USB redirection gate (RTSC_REDIRECT_USB), read before the driver is
    // built so the "drdynvc" static channel is only advertised when USB
    // redirection is actually requested. Unset and empty both mean off; "ALL"
    // = every device; "VID:PID,VID:PID" = a whitelist. Same opt-in policy as
    // RTSC_REDIRECT_DRIVES. The holder releases on every return path (RAII),
    // including the early Connect-failure return below.
    std::unique_ptr<char, decltype(&std::free)> usb_spec_holder(nullptr,
                                                               &std::free);
    size_t usb_spec_len = 0;
    char* usb_spec_raw = nullptr;
    if (_dupenv_s(&usb_spec_raw, &usb_spec_len, "RTSC_REDIRECT_USB") == 0 &&
        usb_spec_raw != nullptr) {
        usb_spec_holder.reset(usb_spec_raw);
    }
    const char* usb_spec = usb_spec_holder.get();
    // An explicit --usb-spec= / --no-usb on the command line wins over both
    // the environment variable and the .rdp file in either direction.
    if (have_usb_spec) {
        usb_spec_arg_storage = usb_spec_arg;
        usb_spec = usb_spec_arg_storage.empty() ? nullptr
                                                : usb_spec_arg_storage.c_str();
    }
    // --camera without an explicit whitelist: the gate opens for every device,
    // and the per-device filter below keeps only UVC cameras. Without this a
    // camera request would share nothing at all.
    const bool camera_only = camera_switch && usb_spec == nullptr;
    // .rdp "devicestoredirect" is the file-based equivalent of the environment
    // variable. An explicit env var still wins; without this a file asking for
    // device redirection was silently ignored.
    if (usb_spec == nullptr && have_rdp_file &&
        !rdp_file.devicestoredirect.empty()) {
        usb_spec = rdp_file.devicestoredirect.c_str();
    }

    rtsc::client::Client client(
        MakeDriver(host, domain, user, password, standard_rdp, rail_mode,
                   rtsc::usb::UsbGateEnabled(usb_spec) || camera_switch, disp_enabled,
                   clipboard_redirect, audio_redirect, microphone_switch, camera_switch,
                   mstsc_admin, tls_insecure, color_bpp, width, height, multimon,
                   alternate_shell, working_dir,
                    have_rdp_file && rdp_file.connection_type_set
                        ? rdp_file.connection_type : 0,
                    have_rdp_file ? rdp_file.PerformanceFlagsOverride() : 0,
                    bitmap_cache_dir.empty() ? rdp_file.bitmap_cache_dir
                                             : bitmap_cache_dir),
        width, height);

    // batch557: PDU rejection evidence capture. RTSC_PDU_REJECT_TRACE=<path> makes
    // the client dump the raw bytes of every post-active PDU the graphics
    // pipeline rejects, so a classification counter can be tied to the actual
    // frame (totalLength mismatch vs MCS segmentation fragment). Off unless set.
    // batch527: owned by a FileTrace guard so the handle is closed on every exit
    // path (including an early return before the loop) instead of leaking.
    rtsc::gui::FileTrace pdu_reject_trace;
#if defined(_WIN32)
    {
        char trace_path[4096];
        size_t trace_len = 0;
        if (getenv_s(&trace_len, trace_path, sizeof(trace_path),
                     "RTSC_PDU_REJECT_TRACE") == 0 &&
            trace_path[0] != 0) {
            std::FILE* f = nullptr;
            if (fopen_s(&f, trace_path, "wb") == 0 && f != nullptr) {
                pdu_reject_trace = rtsc::gui::FileTrace(f);
            }
        }
    }
#else
    const char* trace_env = std::getenv("RTSC_PDU_REJECT_TRACE");
    if (trace_env != nullptr && trace_env[0] != 0) {
        std::FILE* f = std::fopen(trace_env, "wb");
        if (f != nullptr) pdu_reject_trace = rtsc::gui::FileTrace(f);
    }
#endif
    if (pdu_reject_trace.ok()) {
        auto& trace_file = pdu_reject_trace;
        client.SetRejectedPduSink([&trace_file](
                                       const std::vector<uint8_t>& m) {
            // Unbounded on purpose: the rejected-PDU dump predates the RAII
            // refactor and recorded every byte, because the whole point is to
            // see the malformed tail a classification counter cannot show.
            trace_file.WriteHexLine("rejected", m.empty() ? nullptr : m.data(),
                                    m.size(), 0);
        });
    }

    // View (zoom / fit) state. The controller owns the state; the pipeline owns
    // the rendering. The default is 1:1 lossless: zoom 100% and fit off, so the
    // rendered frame is a pixel-for-pixel copy of the remote desktop.
    rtsc::client::ZoomState zs;
    zs.zoom = zoom_arg;
    zs.fit = fit_arg;
    client.graphics().set_zoom(zs.zoom);
    client.graphics().set_fit(zs.fit);

    // Publish the view state to the window backend so the View menu ticks and
    // labels match (zoom percent, "鏅鸿兘璋冩暣澶у皬" checked/unchecked). It is
    // refreshed below whenever a view command changes the state.
    rtsc::ui::ViewMenuState menu_state;
    menu_state.zoom = zs.zoom;
    menu_state.fit = zs.fit;
    menu_state.fullscreen = windows[0]->fullscreen();
    // .rdp "keyboardhook" selects where the Windows key is applied. The field
    // was previously parsed and ignored, so the UI always kept the mstsc
    // default (remote) regardless of the file.
    if (have_rdp_file && rdp_file.keyboard_hook_set) {
        menu_state.win_key_mode =
            rtsc::gui::KeyboardHookToWinKeyMode(rdp_file.keyboard_hook);
        for (auto& w : windows) w->SetWinKeyMode(menu_state.win_key_mode);
    }
    for (auto& w : windows) w->SetViewMenuState(menu_state);
    // mstsc shows the endpoint in the title bar, so several sessions stay
    // distinguishable. Before the connection is up the title says connecting;
    // the render-loop entry point below switches it to the live title. Every
    // window gets it: under /multimon the others would otherwise keep the
    // default caption until the render loop caught up.
    for (auto& w : windows) {
        w->SetTitle(rtsc::client::WindowTitleText(
            host, port, zs, rtsc::client::WindowConnectionState::kConnecting));
    }

    // Record the static virtual channel chunks the server sends; rdpdr is not
    // decoded, cliprdr runs the clipboard protocol, and rdpsnd runs the audio
    // protocol.
    unsigned vc_rdpdr = 0;
    unsigned vc_cliprdr = 0;
    unsigned vc_rail = 0;
    unsigned input_sends = 0;
    // Input events the window itself produced and the front-end forwarded to
    // the remote session (see DebugSnapshot::input_forwarded). Kept separate
    // from input_sends, which also counts CDP-injected queued events.
    unsigned input_forwarded = 0;
    unsigned channel_sends = 0;

    // Audio output: decode the server's Wave2 PDUs and play them through the
    // platform backend. The handler only borrows the sink, which lives here.
#if defined(_WIN32)
    std::unique_ptr<rtsc::audio::AudioSink> audio_sink =
        std::make_unique<rtsc::audio::NullAudioSink>();
    // Prefer the WASAPI render endpoint (low-latency shared-mode audio like the
    // system mixer); fall back to the waveOut backend and finally silence.
    // The WASAPI device is opened eagerly so its ok() is meaningful here: an
    // endpoint that exists but cannot initialise (engine format mismatch) must
    // fall through to waveOut instead of silently owning a dead sink.
    if (rtsc::audio::WasapiRenderDevice* wd =
            rtsc::audio::OpenWasapiRenderDevice()) {
        if (wd->Open()) {
            audio_sink = rtsc::audio::MakeWasapiRenderSink(wd);
        } else {
            delete wd;
        }
    }
    if (!audio_sink || !audio_sink->ok()) {
        audio_sink = rtsc::audio::CreateWaveOutSink();
        if (!audio_sink) {
            audio_sink = std::make_unique<rtsc::audio::NullAudioSink>();
        }
    }
#else
    std::unique_ptr<rtsc::audio::AudioSink> audio_sink =
        std::make_unique<rtsc::audio::NullAudioSink>();
#endif

    // Sends a complete channel message (CHANNEL_PDU_HEADER + channel PDU) on a
    // static virtual channel through the application data plane. The client
    // picks the security model: TLS/CredSSP wraps the MCS frame in the TLS
    // Static virtual channel ids are assigned by the server in the Server
    // Network Data block and are only known after Connect(). They are resolved
    // per session with ChannelIdForName (the same dynamic path rail/drdynvc
    // already use) and fall back to the ids observed on the real peer only when
    // the server did not report the channel. Before Connect() they are 0, which
    // is why the senders below read them at call time, not at bind time.
    uint16_t channel_rdpdr = 0;
    uint16_t channel_cliprdr = 0;
    uint16_t channel_rdpsnd = 0;

    // stream, Standard RDP Security puts it in MCS and applies RC4.
    const auto send_channel = [&](uint16_t channel_id,
                                  const std::vector<uint8_t>& message) {
        std::string send_error;
        if (client.SendChannelPdu(*transport, channel_id, message, send_error)) {
            ++channel_sends;
            return true;
        }
        std::printf("channel write failed: %s\n", send_error.c_str());
        return false;
    };
    const auto send_rdpsnd = [&](const std::vector<uint8_t>& message) {
        send_channel(channel_rdpsnd, message);
    };

    // RAIL (Remote Programs, [MS-RDPERP]): the client sends the RAIL orders on
    // the "rail" static virtual channel through the same application data
    // plane. The channel id is resolved from the Server Network Data once the
    // channel join completed, so the sender is bound here and used by
    // StartRailChannel() after Connect().
    client.SetRailSender([&](uint16_t channel_id,
                             const std::vector<uint8_t>& message) {
        return send_channel(channel_id, message);
    });

    // Clipboard redirection (CLIPRDR): decode the cliprdr static virtual channel
    // and synchronise the local clipboard with the remote session. The handler
    // only borrows the platform clipboard, which lives here.
    std::unique_ptr<rtsc::clipboard::Clipboard> local_clipboard =
        rtsc::clipboard::CreatePlatformClipboard();
    if (!local_clipboard) {
        local_clipboard = std::make_unique<rtsc::clipboard::NullClipboard>();
    }

    // Clipboard redirection (CLIPRDR) sends through the same application
    // data plane, so it works under both TLS and Standard RDP Security.
    const auto send_cliprdr = [&](const std::vector<uint8_t>& message) {
        send_channel(channel_cliprdr, message);
    };

    rtsc::channel::CliprdrClient cliprdr(local_clipboard.get(), send_cliprdr);
    // The failure-aware sender: a clipboard payload larger than one channel
    // chunk must stop when a write fails, or a dead socket turns one large
    // bitmap into thousands of blocked writes and log lines (measured: 8713
    // failed writes and 1.1 fps from a 14 MB clipboard).
    cliprdr.SetReliableSendFn([&](const std::vector<uint8_t>& message) {
        return send_channel(channel_cliprdr, message);
    });
    // Stream file clip (CB_FILECONTENTS) is off by default; direction A turns
    // it on here. Huge-file support stays off (v1 default).
    cliprdr.EnableFileClip();

    rtsc::channel::RdpsndClient rdpsnd(audio_sink.get(), send_rdpsnd);
    rdpsnd.SetReliableSendFn([&](const std::vector<uint8_t>& message) {
        return send_channel(channel_rdpsnd, message);
    });

    // Drive redirection (RDPDR): redirect local drives to the remote session.
    // The handler owns no file-system state; HostFileSystem must live at least
    // as long as RdpdrClient, and RdpdrClient must be declared before
    // RegisterChannel (the channel lambda captures it by reference).
    auto host_fs = std::make_unique<rtsc::rdpdr::HostFileSystem>();
    // A drive spec was given but no drive matched; the resources-unavailable
    // summary surfaces this once instead of leaving it to the console log.
    bool drives_missing = false;
    std::vector<rtsc::channel::RdpdrClient::Device> devices;
    {
        uint32_t device_id = 1;
        char* env_spec = nullptr;
        size_t env_spec_len = 0;
        const char* spec = nullptr;
        // An explicit --drives / --no-drives wins over the environment and the
        // .rdp file, so a script can both request drives by letter and disable
        // them entirely from the command line.
        if (have_drive_spec) {
            spec = drive_spec_arg.c_str();
        } else if (_dupenv_s(&env_spec, &env_spec_len,
                             "RTSC_REDIRECT_DRIVES") == 0 &&
                   env_spec != nullptr) {
            spec = env_spec;
        }
        // The .rdp "drivestoredirect" property is the file-based equivalent;
        // an explicit RTSC_REDIRECT_DRIVES still wins.
        std::string file_drive_spec;
        if (spec == nullptr && have_rdp_file &&
            !rdp_file.drive_redirect.empty()) {
            file_drive_spec =
                rtsc::rdpdr::DriveRedirectToSpec(rdp_file.drive_redirect);
            spec = file_drive_spec.c_str();
        }
        std::vector<std::string> present_drive_names;
        for (const auto& drive : rtsc::rdpdr::EnumerateLocalDrives(spec)) {
            present_drive_names.push_back(drive.dos_name);
            devices.push_back(
                {device_id++, drive.dos_name, drive.local_root});
        }
        std::free(env_spec);
        // Drive redirection is opt-in (RTSC_REDIRECT_DRIVES or .rdp
        // drivestoredirect), so an empty list is the normal case. Print what
        // is actually shared - the remote peer gets read/write access to every
        // redirected drive, and silently sharing a whole disk would be a nasty
        // surprise.
        if (devices.empty()) {
            std::printf("rdpdr: no drives redirected "
                        "(set RTSC_REDIRECT_DRIVES=C,E or ALL, or "
                        "drivestoredirect in the .rdp file)\n");
            // A drive spec was given (--drives / env / .rdp) yet no drive
            // matched: the user asked for redirection and got nothing. Leave
            // the steady-state diagnostics quiet when no drive was requested.
            drives_missing = (spec != nullptr);
        } else {
            std::printf("rdpdr: redirecting %zu drive(s):", devices.size());
            for (const auto& device : devices) {
                std::printf(" %s", device.dos_name.c_str());
            }
            std::printf(" (remote peer has read/write access)\n");
        }
        // A spec that asks for a drive the machine does not have is
        // silently skipped by SelectDrives; tell the user so they can tell
        // a missing drive from a redirected one.
        const std::vector<char> unmatched = rtsc::rdpdr::UnmatchedDrives(
            spec, present_drive_names);
        if (!unmatched.empty()) {
            std::string missing;
            for (size_t i = 0; i < unmatched.size(); ++i) {
                if (i > 0) missing += ',';
                missing += unmatched[i];
            }
            std::printf(
                "rdpdr: warning - drive(s) %s requested but not present; "
                "skipped\n",
                missing.c_str());
        }
    }
    // Serial port redirection (rdpdr PORT device): opt-in like drives. Every
    // local COM port is announced; the backend opens a port on CREATE.
    bool serial_missing = false;
    bool printer_missing = false;
    bool usb_missing = false;
    bool usb_none_matched = false;
    std::unique_ptr<rtsc::rdpdr::Win32SerialBackend> serial_backend;
    std::vector<std::string> serial_ports;
    if (serial_redirect_requested) {
        serial_ports = rtsc::rdpdr::EnumerateSerialPorts();
        uint32_t next_id = static_cast<uint32_t>(devices.size()) + 1;
        for (const auto& com_port : serial_ports) {
            devices.push_back({next_id++, com_port, "",
                               rtsc::channel::RdpdrClient::DeviceType::kSerial});
        }
        if (serial_ports.empty()) {
            std::printf(
                "rdpdr: serial redirection requested but no COM port was "
                "found\n");
            serial_missing = true;
        } else {
            serial_backend =
                std::make_unique<rtsc::rdpdr::Win32SerialBackend>();
            std::printf("rdpdr: redirecting %zu serial port(s):",
                        serial_ports.size());
            for (const auto& com_port : serial_ports) {
                std::printf(" %s", com_port.c_str());
            }
            std::printf("\n");
        }
    }
    const auto send_rdpdr = [&](const std::vector<uint8_t>& message) {
        send_channel(channel_rdpdr, message);
    };
    // Printer redirection (rdpdr PRINT device): opt-in like drives. Every
    // local printer queue is announced; the backend starts a spooler job on
    // CREATE and streams the RAW job bytes on WRITE.
    std::unique_ptr<rtsc::rdpdr::Win32PrinterBackend> printer_backend;
    std::vector<rtsc::rdpdr::LocalPrinter> local_printers;
    if (printers_redirect_requested) {
        local_printers = rtsc::rdpdr::EnumeratePrinters();
        uint32_t next_id = static_cast<uint32_t>(devices.size()) + 1;
        uint32_t next_dos = 1;
        for (const auto& printer : local_printers) {
            devices.push_back(
                {next_id++, "PRN" + std::to_string(next_dos++), "",
                 rtsc::channel::RdpdrClient::DeviceType::kPrinter,
                 printer.name, printer.driver});
        }
        if (local_printers.empty()) {
            std::printf(
                "rdpdr: printer redirection requested but no printer was "
                "found\n");
            printer_missing = true;
        } else {
            printer_backend =
                std::make_unique<rtsc::rdpdr::Win32PrinterBackend>();
            std::printf("rdpdr: redirecting %zu printer(s):",
                        local_printers.size());
            for (const auto& printer : local_printers) {
                std::printf(" %s", printer.name.c_str());
            }
            std::printf("\n");
        }
    }
    // The backend is declared before the handler so it outlives it: the
    // asynchronous smart card worker is joined in ~RdpdrClient and may still
    // be inside a backend call at that point.
    std::unique_ptr<rtsc::smartcard::ISmartCardBackend> scard_backend;
    rtsc::channel::RdpdrClient rdpdr(host_fs.get(), std::move(devices), "RTSC",
                                     send_rdpdr);
    rdpdr.SetReliableSendFn([&](const std::vector<uint8_t>& message) {
        return send_channel(channel_rdpdr, message);
    });
    if (serial_backend != nullptr) {
        rdpdr.EnableSerial(serial_backend.get());
    }
    if (printer_backend != nullptr) {
        rdpdr.EnablePrinter(printer_backend.get());
    }

    // Smart card redirection ([MS-RDPESC]) is opt-in like the drive and USB
    // redirection paths: RTSC_REDIRECT_SMARTCARD=1 announces the SCARD device
    // over rdpdr and answers its SCARD_IOCTL_* requests from the local Smart
    // Cards for Windows stack. The backend lives for the whole session
    // (RdpdrClient only borrows it). The device list is sent once, when the
    // server confirms the client id ([MS-RDPEFS] 2.2.2.9), so this must be
    // enabled before the first inbound message - the menu item below reports
    // that a reconnect is needed instead of pretending to hot-plug a device.
    {
        char* scard_env = nullptr;
        size_t scard_env_len = 0;
        const bool env_set =
            _dupenv_s(&scard_env, &scard_env_len, "RTSC_REDIRECT_SMARTCARD") == 0 &&
            scard_env != nullptr && scard_env[0] != '\0';
        const bool requested =
            env_set && scard_env[0] != '0';
        std::free(scard_env);
        // .rdp "redirectsmartcards": 0 turns the sharing off, 1 turns it on.
        // The field was previously parsed and ignored, so a .rdp could not
        // disable a locally enabled reader either.
        const bool scard_from_rdp =
            have_rdp_file && rdp_file.redirect_smartcards_set;
        // mstsc's default is redirectsmartcards:i:1 (the RDP property's own
        // default). Without a .rdp and without an explicit env var we must
        // therefore enable the device, matching mstsc; RTSC_REDIRECT_SMARTCARD=0
        // remains the opt-out. (The earlier default-off made a plain CLI
        // connection silently lose smart card support that mstsc would have.)
        const bool scard_requested =
            scard_from_rdp ? rdp_file.redirect_smartcards != 0
                           : (env_set ? requested : true);
        if (scard_requested) {
            scard_backend = rtsc::smartcard::MakeSmartCardBackend();
            if (scard_backend != nullptr && scard_backend->available()) {
                rdpdr.EnableSmartCard(scard_backend.get());
                // Run the SCARD_IOCTL calls on a worker thread: a pending
                // SCardGetStatusChange can wait for the whole request timeout
                // and must not freeze the event loop. Completions are written
                // by PollSmartCard() below.
                rdpdr.SetAsyncSmartCard(true);
                std::printf(
                    "rdpdr: smart card redirection enabled; the local smart card "
                    "readers are shared with the remote session\n");
            } else {
                scard_backend.reset();
                std::printf(
                    "rdpdr: RTSC_REDIRECT_SMARTCARD is set but the Smart Card "
                    "service (winscard.dll) is unavailable; no local smart card "
                    "is shared\n");
            }
        } else {
            std::printf(
                "rdpdr: smart card redirection off (set "
                "RTSC_REDIRECT_SMARTCARD=1 to share local readers)\n");
        }
        menu_state.smart_card = scard_backend != nullptr;
    }
    for (auto& w : windows) w->SetViewMenuState(menu_state);
    // D-A6 (recorded, P2): Client::Connect is a synchronous handshake on the UI
    // thread, so a slow or dead peer freezes the message pump until the
    // connection deadline. This batch records the limitation only; converting
    // to an async handshake is a follow-up. The bounded Client::Connect
    // deadline (30 s) is the only thing standing between a dead gateway and a
    // frozen window.
    if (!client.Connect(*transport, error)) {
        std::printf("connection failed: %s\n", error.c_str());
        // Console output is invisible when launched from the desktop/double
        // click, so surface the real reason in a modal box instead of letting
        // the window flash black and vanish. Batch 823 (feedback on failure).
        ReportError("RTSC: connection failed", ConnectionFailureDetail(error),
                    false);
        // batch796: this return skips the end-of-session summary, so the license
        // phase would never be reported -- the one failure where it matters most
        // (a server that demands a CAL the client refuses). Report it here.
        const rtsc::proto::LicenseState* ls =
            client.driver().licensing_state();
        if (ls != nullptr) {
            std::printf("%s\n", rtsc::gui::FormatLicenseLine(
                                 {ls->phase, ls->error_code, ls->error})
                                     .c_str());
        }
        return 1;
    }
    // Resolve and register the static virtual channel ids the server assigned.
    // The ids are not fixed by the protocol: a server may hand out a different
    // set after reconnect, so the same operation must be repeatable for each
    // new Server Network Data block. The sender lambdas above capture these
    // variables by reference and therefore use the current session's ids.
    const auto rebind_static_channels = [&]() {
        // ResetForReconnect rebuilds the session channel table but deliberately
        // preserves handlers. Remove the old bindings before installing the
        // current session's ids; otherwise a changed id is unrouted and an old
        // id continues to retain a live protocol callback.
        if (channel_rdpdr != 0) {
            client.UnregisterChannel(channel_rdpdr);
        }
        if (channel_cliprdr != 0) {
            client.UnregisterChannel(channel_cliprdr);
        }
        if (channel_rdpsnd != 0) {
            client.UnregisterChannel(channel_rdpsnd);
        }

        channel_rdpdr = client.driver().ChannelIdForName(kNameRdpdr);
        if (channel_rdpdr == 0) channel_rdpdr = kFallbackChannelRdpdr;
        channel_cliprdr = client.driver().ChannelIdForName(kNameCliprdr);
        if (channel_cliprdr == 0) channel_cliprdr = kFallbackChannelCliprdr;
        channel_rdpsnd = client.driver().ChannelIdForName(kNameRdpsnd);
        if (channel_rdpsnd == 0) channel_rdpsnd = kFallbackChannelRdpsnd;

        client.RegisterChannel(channel_rdpdr,
                               [&](const uint8_t* data, size_t size) {
                                   ++vc_rdpdr;
                                   rdpdr.OnChannelData(data, size);
                               });
        client.RegisterChannel(channel_cliprdr,
                               [&](const uint8_t* data, size_t size) {
                                   ++vc_cliprdr;
                                   cliprdr.OnChannelData(data, size);
                               });
        client.RegisterChannel(channel_rdpsnd,
                               [&](const uint8_t* data, size_t size) {
                                   rdpsnd.OnChannelData(data, size);
                               });
    };
    // Registering before Connect would bind the handlers to id 0 and every
    // inbound chunk would be dropped as unrouted.
    rebind_static_channels();
    cliprdr.Start();

    // Minimal direction-A GUI hook: as soon as the server advertises the
    // file-clip format (FileGroupDescriptorW), ask once for the remote file
    // list. RequestRemoteFileList no-ops when stream file clip was not
    // negotiated or the format is unknown.
    bool file_list_requested = false;
    std::vector<std::u16string> downloaded_files;

    // Microphone redirection (RDPEAI, [MS-RDPEAI] 2.1): the client opens the
    // "AUDIO_INPUT" dynamic channel on the drdynvc transport and streams PCM
    // from the local capture endpoint once the server asks for it. Opt-in via
    // --microphone; without a capture endpoint the handler advertises no format,
    // so the server never opens a stream (fail closed).
    // The recorder outlives the setup block: it is borrowed by the session-time
    // RdpeiClient (recorder_ is a raw pointer), so it must live until the session
    // ends or the borrow is a use-after-free.
    std::unique_ptr<rtsc::audio::WavRecorder> recorder;
    if (microphone_switch) {
#if defined(_WIN32)
        // Bridges the WASAPI capture endpoint to the RDPEAI device interface:
        // Supports() answers only the negotiated format, Open() starts capture,
        // Read() forwards at most one block (FramesPerPacket x frame bytes).
        struct WasapiDevice final : public rtsc::channel::IAudioCaptureDevice {
            bool Supports(const rtsc::proto::SndinAudioFormat& f) const override {
                return device != nullptr && f == device->format();
            }
            bool Open(const rtsc::proto::SndinAudioFormat&) override {
                return device != nullptr && device->Open();
            }
            void Close() override {
                if (device != nullptr) device->Close();
            }
            bool Read(std::vector<uint8_t>& pcm) override {
                return device != nullptr && device->Read(pcm, kBlockBudget);
            }
            bool ok() const override {
                return device != nullptr && device->ok();
            }
            // FramesPerPacket can be as low as 2; the budget must cover any
            // legal value, and RdpeiClient truncates to the block it sends.
            enum : size_t { kBlockBudget = 1u << 20 };
            rtsc::audio::WasapiCaptureDevice* device =
                rtsc::audio::OpenWasapiCaptureDevice();
        };
#else
        struct NoCaptureDevice final : public rtsc::channel::IAudioCaptureDevice {
            bool Supports(const rtsc::proto::SndinAudioFormat&) const override {
                return false;
            }
            bool Open(const rtsc::proto::SndinAudioFormat&) override { return false; }
            void Close() override {}
            bool Read(std::vector<uint8_t>&) override { return false; }
            bool ok() const override { return false; }
        };
#endif
        struct NullRdpeiSink final : public rtsc::channel::IRdpeiDataSink {
            void OnAudio(const std::vector<uint8_t>&,
                         const rtsc::channel::RdpeiPcmInfo&) override {}
        };
        static NullRdpeiSink null_rdpei_sink;
#if defined(_WIN32)
        static WasapiDevice wasapi_device;
        rtsc::channel::IAudioCaptureDevice* capture = &wasapi_device;
#else
        static NoCaptureDevice no_capture_device;
        rtsc::channel::IAudioCaptureDevice* capture = &no_capture_device;
#endif
        client.SetChannelSender([&](uint16_t channel_id,
                                    const std::vector<uint8_t>& message) {
            send_channel(channel_id, message);
        });
        client.SetReliableChannelSender(
            [&](uint16_t channel_id, const std::vector<uint8_t>& message) {
                return send_channel(channel_id, message);
            });
        // --record-microphone: keep a WAV copy of what is redirected, so the
        // capture can be audited afterwards. The handler arms the file itself on
        // MSG_SNDIN_OPEN (it owns the negotiated format), and the session loop
        // announces where it landed.
        if (record_microphone) {
            recorder = std::make_unique<rtsc::audio::WavRecorder>();
        }
        client.InstallAudioInput(capture, &null_rdpei_sink,
                                 rtsc::gui::kAudioInputChannelName);
        if (client.StartAudioInput(kRailBuildNumber, 0)) {
            // The handler arms the file itself on MSG_SNDIN_OPEN: it owns the
            // only copy of the negotiated format.
            if (recorder != nullptr) {
                client.audio_input()->set_recorder(recorder.get());
            }
            std::printf("audio-input: requested on static channel '%s' "
                        "(no capture backend: streaming nothing)\n",
                        rtsc::gui::kAudioInputChannelName);
        } else {
            std::printf("audio-input: server did not assign the '%s' static "
                        "virtual channel; microphone redirection disabled\n",
                        rtsc::gui::kAudioInputChannelName);
        }
    }

    // RAIL: register the handler on the server-assigned "rail" static virtual
    // channel and start the RAIL session. The server sends its Handshake first
    // ([MS-RDPERP] 2.2.2.2.1); the client responds and sends its ClientStatus.
    // Skipped entirely outside RemoteApp mode: the channel was never offered.
    if (rail_mode) {
        client.rail().SetHandler([&](const rtsc::proto::RailPdu& pdu) {
            ++vc_rail;
            (void)pdu;  // the RailClient state holds the decoded orders
        });
        const uint16_t rail_id =
            client.StartRailChannel(kRailBuildNumber, kRailClientFlags);
        if (rail_id == 0) {
            std::printf(
                "rail: server did not assign a rail static virtual channel\n");
        } else {
            std::printf("rail: static virtual channel id %u\n",
                        static_cast<unsigned>(rail_id));
            // [MS-RDPERP] 3.2.5.2.1: the Client Execute PDU is what actually
            // launches the RemoteApp. The handshake response (Handshake +
            // ClientStatus + Sysparam) is triggered by the server's Handshake /
            // HandshakeEx, which arrives right after the channel joins; Exec is
            // sent once that handshake has been answered.
            if (!alternate_shell.empty()) {
                const bool sent = client.LaunchRemoteApp(
                    rtsc::proto::Utf8ToUtf16Lossy(alternate_shell),
                    rtsc::proto::Utf8ToUtf16Lossy(working_dir), std::u16string{});
                std::printf("rail: exec %s for '%s'\n",
                            sent ? "sent" : "rejected",
                            alternate_shell.c_str());
            }
        }
    }

    // Dynamic virtual channel transport ("drdynvc"). It is advertised only
    // when something needs it: USB redirection (URBDRC, opt-in through
    // RTSC_REDIRECT_USB), dynamic display resize (--disp), or the RDPGFX
    // graphics pipeline (opt-in through RTSC_ENABLE_GFX, 鎵?79: off by
    // default because a real server leaves the RDPGFX channel unconfirmed).
    // The transport is created outside the Win32 gate so Display Control and
    // RDPGFX also work on the headless/X11 backends; only the USB
    // enumerator is Win32-only.
    std::unique_ptr<rtsc::channel::DrdynvcClient> drdynvc;
    std::unique_ptr<rtsc::channel::DisplayControlClient> disp_client;
    std::unique_ptr<rtsc::channel::RdpGfxClient> rdpgfx;
    // The transport is instantiated exactly when BuildStaticChannelNames would
    // have advertised the "drdynvc" channel name for this session: USB
    // redirection, dynamic display resize, or the RDPGFX graphics pipeline.
    const bool dynamic_channels_needed = rtsc::gui::NeedsDynamicChannelTransport(
        rtsc::usb::UsbGateEnabled(usb_spec) || camera_switch, disp_enabled,
        /*graphics=*/GfxEnabledByEnv(), /*microphone=*/microphone_switch,
        /*camera=*/camera_switch);
    uint16_t drdynvc_id = 0;
    std::function<bool()> rebind_drdynvc;
    rtsc::gui::FileTrace dvc_trace;
    const auto trace_drdynvc = [&dvc_trace](const char* dir,
                                             const std::vector<uint8_t>& m) {
        if (!dvc_trace.ok()) return;
        dvc_trace.WriteHexLine(dir, m.empty() ? nullptr : m.data(), m.size());
    };
    if (dynamic_channels_needed) {
        drdynvc_id = client.driver().ChannelIdForName("drdynvc");
        if (drdynvc_id == 0) {
            std::printf(
                "drdynvc: server did not assign the static virtual channel; "
                "USB redirection, dynamic resize and RDPGFX are disabled\n");
        } else {
            // Optional DVC wire trace (RTSC_DVC_TRACE=<path>): dump every
            // inbound static-channel chunk and every outbound PDU as hex, so the
            // drdynvc command flow (caps / create / data) can be read directly
            // off the wire instead of guessed. batch527: FileTrace owns the
            // handle so it is closed even when the session exits early.
#if defined(_WIN32)
            {
                char path_buf[4096];
                size_t len = 0;
                if (getenv_s(&len, path_buf, sizeof(path_buf), "RTSC_DVC_TRACE") ==
                        0 &&
                    path_buf[0] != 0) {
                    std::FILE* f = nullptr;
                    if (fopen_s(&f, path_buf, "wb") == 0 && f != nullptr) {
                        dvc_trace = rtsc::gui::FileTrace(f);
                    }
                }
            }
#else
            const char* dvc_trace_env = std::getenv("RTSC_DVC_TRACE");
            if (dvc_trace_env != nullptr && dvc_trace_env[0] != 0) {
                std::FILE* f = std::fopen(dvc_trace_env, "wb");
                if (f != nullptr) dvc_trace = rtsc::gui::FileTrace(f);
            }
#endif
            const auto send_drdynvc = [&](const std::vector<uint8_t>& m) {
                trace_drdynvc("OUT", m);
                send_channel(drdynvc_id, m);
            };
            drdynvc = std::make_unique<rtsc::channel::DrdynvcClient>(
                nullptr, send_drdynvc);
            drdynvc->SetReliableSendFn([&](const std::vector<uint8_t>& message) {
                trace_drdynvc("OUT", message);
                return send_channel(drdynvc_id, message);
            });
            rebind_drdynvc = [&]() {
                drdynvc_id = client.driver().ChannelIdForName("drdynvc");
                if (drdynvc_id == 0) return false;
                client.RegisterChannel(
                    drdynvc_id,
                    [&](const uint8_t* data, size_t size) {
                        trace_drdynvc("IN",
                                      std::vector<uint8_t>(data, data + size));
                        drdynvc->OnChannelData(data, size);
                    });
                drdynvc->Reset();
                drdynvc->Start();
                return true;
            };
            rebind_drdynvc();
            drdynvc->Start();
            std::printf("drdynvc: static channel id %u\n",
                        static_cast<unsigned>(drdynvc_id));
        }
    }

    // RDPGFX ([MS-RDPEGFX]): open the "Microsoft::Windows::RDS::Graphics"
    // dynamic channel and forward every decoded PDU into the graphics
    // pipeline, so the server's graphics stream lands on the same surface the
    // fast-path updates use. The channel is created only when the drdynvc
    // transport exists; a server that did not assign drdynvc gets no RDPGFX.
    // Monotonic landed-op counter for the data-plane triage (鎵?76):
    // distinguishes "no RDPGFX data arrived" from "data arrived but applied
    // zero ops" from "ops applied but the render gate skipped". Declared
    // outside the drdynvc block so the exit summary can print it.
    unsigned rdpgfx_landed_ops = 0;
    if (drdynvc != nullptr) {
        rdpgfx = std::make_unique<rtsc::channel::RdpGfxClient>(*drdynvc);
        rdpgfx->set_wire_callback(
            [&](const rtsc::proto::RdpGfxWireToSurface1& p) {
                rdpgfx_landed_ops += static_cast<unsigned>(
                    client.graphics().ApplyRdpGfxWireToSurface(p));
            });
        rdpgfx->set_wire2_callback(
            [&](const rtsc::proto::RdpGfxWireToSurface2& p) {
                rdpgfx_landed_ops += static_cast<unsigned>(
                    client.graphics().ApplyRdpGfxWireToSurface(p));
            });
        rdpgfx->set_pdu_callback(
            [&](const rtsc::proto::RdpGfxSolidFill& p) {
                client.graphics().ApplyRdpGfxSolidFill(p);
            },
            [&](const rtsc::proto::RdpGfxDeleteSurface& p) {
                client.graphics().ApplyRdpGfxDeleteSurface(p);
            },
            [&](const rtsc::proto::RdpGfxResetGraphics& p) {
                client.graphics().ApplyRdpGfxResetGraphics(p);
            },
            // [MS-RDPEGFX] 2.2.2.12: every command between START_FRAME and
            // END_FRAME is one logical frame. Holding the dirty region until
            // END_FRAME is what stops a presenter from showing the top half of
            // the new picture over the bottom half of the old one -- the
            // horizontal tear the fast-path Frame Marker path had too.
            [&](const rtsc::proto::RdpGfxEndFrame&) {
                client.graphics().CloseFrame();
            });
        rdpgfx->set_surface_to_surface_callback(
            [&](const rtsc::proto::RdpGfxSurfaceToSurface& p) {
                client.graphics().ApplyRdpGfxSurfaceToSurface(p);
            });
        rdpgfx->set_cache_to_surface_callback(
            [&](const rtsc::proto::RdpGfxCacheToSurface& p) {
                client.graphics().ApplyRdpGfxCacheToSurface(p);
            });
        rdpgfx->set_surface_to_cache_callback(
            [&](const rtsc::proto::RdpGfxSurfaceToCache& p) {
                client.graphics().ApplyRdpGfxSurfaceToCache(p);
            });
        rdpgfx->set_evict_cache_entry_callback(
            [&](const rtsc::proto::RdpGfxEvictCacheEntry& p) {
                client.graphics().ApplyRdpGfxEvictCacheEntry(p);
            });
        rdpgfx->set_create_surface_callback(
            [&](const rtsc::proto::RdpGfxCreateSurface& p) {
                client.graphics().ApplyRdpGfxCreateSurface(p);
            });
        rdpgfx->set_map_surface_to_output_callback(
            [&](const rtsc::proto::RdpGfxMapSurfaceToOutput& p) {
                client.graphics().ApplyRdpGfxMapSurfaceToOutput(p);
            });
        rdpgfx->set_map_surface_to_scaled_output_callback(
            [&](const rtsc::proto::RdpGfxMapSurfaceToScaledOutput& p) {
                client.graphics().ApplyRdpGfxMapSurfaceToScaledOutput(p);
            });
        rdpgfx->set_map_surface_to_window_callback(
            [&](const rtsc::proto::RdpGfxMapSurfaceToWindow& p) {
                client.graphics().ApplyRdpGfxMapSurfaceToWindow(p);
            });
        rdpgfx->set_map_surface_to_scaled_window_callback(
            [&](const rtsc::proto::RdpGfxMapSurfaceToScaledWindow& p) {
                client.graphics().ApplyRdpGfxMapSurfaceToScaledWindow(p);
            });
        rdpgfx->set_delete_encoding_context_callback(
            [&](const rtsc::proto::RdpGfxDeleteEncodingContext& p) {
                client.graphics().ApplyRdpGfxDeleteEncodingContext(p);
            });
        // batch665: CACHE_IMPORT_REPLY ([MS-RDPEGFX] 2.2.2.15) was dispatched by
        // DispatchWire but no consumer was wired here, so every reply the server
        // sent was dropped at the callback gate. The reply is how the server
        // reports which cache slots it accepted; with no consumer the offer is
        // accepted silently and the client cannot tell a refusal.
        rdpgfx->set_cache_import_reply_callback(
            [](const rtsc::proto::RdpGfxCacheImportReply&) {});
        // START_FRAME ([MS-RDPEGFX] 2.2.2.11) opens the frame in the graphics
        // pipeline: everything the server sends until END_FRAME is one picture.
        rdpgfx->set_start_frame_callback(
            [&](const rtsc::proto::RdpGfxStartFrame&) {
                client.graphics().OpenFrame();
            });
        if (rdpgfx->Start()) {
            std::printf("rdpgfx: waiting for the Graphics channel\n");
        } else {
            std::printf("rdpgfx: no dynamic channel id available\n");
        }
    }

    // Display Control ([MS-RDPEDISP]): ask the server to follow local window
    // resizes. Requires the drdynvc transport above.
    if (disp_enabled) {
        if (drdynvc == nullptr) {
            std::printf("disp: no drdynvc transport; dynamic resize disabled\n");
        } else {
            disp_client =
                std::make_unique<rtsc::channel::DisplayControlClient>(*drdynvc);
            if (disp_client->Start()) {
                std::printf("disp: waiting for the Display Control channel\n");
            } else {
                std::printf("disp: channel id exhausted; dynamic resize "
                            "disabled\n");
            }
        }
    }

    // USB device redirection (URBDRC over the drdynvc static virtual channel)
    // is opt-in: the RTSC_REDIRECT_USB gate was read above, and the drdynvc
    // channel is only advertised when it is set. Here the URBDRC state machine
    // is started for that same spec, and devices are announced once the
    // channel finished its capability exchange.
    unsigned usb_devices_added_count = 0;
    unsigned usb_devices_skipped = 0;
#if defined(_WIN32)
    std::unique_ptr<rtsc::usb::UsbDeviceEnumerator> usb_enumerator;
    // Batch 941 C2: AddDevice only queues ADD_DEVICE; the server confirms the
    // redirection by driving the device channel afterwards. The provider turns
    // that confirmation into a monotonic event stream the frame loop drains
    // once, so the privacy notice and the added-device count never depend on
    // AddDevice's queueing return value.
    std::deque<uint32_t> confirmed_usb_events;
    struct UsbConfirmationProvider final : rtsc::channel::ITvcProvider {
        std::deque<uint32_t>& events;
        unsigned& usb_devices_added_count;
        UsbConfirmationProvider(std::deque<uint32_t>& event_queue,
                                unsigned& added_count_ref)
            : events(event_queue), usb_devices_added_count(added_count_ref) {}
        void OnDeviceAdded(uint32_t usb_device,
                           const rtsc::usb::UsbDeviceInfo&) override {
            // A confirmed device was accepted by the peer, so the count and the
            // notice are driven from here, never from AddDevice's queueing
            // return value.
            ++usb_devices_added_count;
            events.push_back(usb_device);
        }
        void OnDeviceRemoved(uint32_t) override {}
        std::vector<uint32_t> TakeConfirmedEvents() {
            std::vector<uint32_t> drained;
            drained.reserve(events.size());
            while (!events.empty()) {
                drained.push_back(events.front());
                events.pop_front();
            }
            return drained;
        }
    };
    UsbConfirmationProvider usb_provider(confirmed_usb_events,
                                         usb_devices_added_count);
    std::unique_ptr<rtsc::channel::RdpUsbClient> rdpusb;
    // The enumerator exists when a whitelist matched or a camera was asked for:
    // --camera without RTSC_REDIRECT_USB shares every UVC device, and a gate
    // that only checked UsbGateEnabled would never create the enumerator, so
    // the camera was announced as nothing at all.
    if (rtsc::usb::UsbGateEnabled(usb_spec) || camera_switch) {
        if (drdynvc == nullptr) {
            std::printf(
                "rdpusb: no drdynvc transport; USB redirection disabled\n");
            usb_missing = true;
        } else {
            usb_enumerator = rtsc::usb::CreateWin32Enumerator();
            if (usb_enumerator == nullptr) {
                std::printf("rdpusb: no WinUSB enumerator; USB redirection "
                            "disabled\n");
                usb_missing = true;
            } else {
                // drdynvc lives outside this block so the RdpUsbClient
                // destructor (which removes its listener from the transport)
                // sees a live DrdynvcClient.
                rdpusb = std::make_unique<rtsc::channel::RdpUsbClient>(
                    usb_enumerator.get(), drdynvc.get(), &usb_provider);
                rdpusb->Start();
                std::printf(
                    "rdpusb: waiting for the URBDRC channel before announcing "
                    "devices\n");
            }
        }
    }
#endif

    // H2 A/B (鎵?79): the server initiates every DVC channel creation
    // (CoreInput, MouseCursor, Graphics). A client that rejects the sibling
    // channels may leave the server's graphics state machine wedged before it
    // sends CAPS_CONFIRM. RTSC_GFX_ACCEPT_UNKNOWN=1 installs a no-op listener
    // that accepts every channel name no real consumer claimed, so the server
    // gets S_OK on all of them; data on those channels is ignored by the real
    // consumers (they only act on their own id).
    struct GfxAcceptUnknownListener final : rtsc::channel::IDrdynvcListener {
        std::vector<std::string> accepted_names;
        bool OnChannelCreateRequest(const std::string& name) override {
            accepted_names.push_back(name);
            return true;
        }
    };
    std::unique_ptr<GfxAcceptUnknownListener> gfx_accept_unknown;
    {
        char buf[32] = {0};
#if defined(_WIN32)
        size_t buf_len = 0;
        if (getenv_s(&buf_len, buf, sizeof(buf), "RTSC_GFX_ACCEPT_UNKNOWN") == 0 &&
            buf[0] != 0) {
            gfx_accept_unknown = std::make_unique<GfxAcceptUnknownListener>();
        }
#else
        const char* accept_unknown = std::getenv("RTSC_GFX_ACCEPT_UNKNOWN");
        if (accept_unknown != nullptr && accept_unknown[0] != 0) {
            gfx_accept_unknown = std::make_unique<GfxAcceptUnknownListener>();
        }
#endif
    }
    if (gfx_accept_unknown != nullptr && drdynvc != nullptr) {
        // Added after every real consumer (rdpgfx, disp, rdpusb): it only
        // claims the names none of them accepted.
        drdynvc->AddListener(gfx_accept_unknown.get());
        std::printf(
            "drdynvc: RTSC_GFX_ACCEPT_UNKNOWN on (accepting unknown DVC "
            "channels)\n");
    }

    // H3 A/B (鎵?79): a real server can stay silent after a 10-capset
    // CAPS_ADVERTISE. RTSC_GFX_MINIMAL=1 makes the client offer only
    // VERSION8 + VERSION81 (the exact list FreeRDP advertises by default
    // with H.264 enabled), isolating "the capset list itself" as the
    // cause of the missing CAPS_CONFIRM.
    {
        char buf[32] = {0};
#if defined(_WIN32)
        size_t buf_len = 0;
        if (getenv_s(&buf_len, buf, sizeof(buf), "RTSC_GFX_MINIMAL") == 0 &&
            buf[0] != 0) {
            if (rdpgfx != nullptr) {
                rdpgfx->set_advertise_minimal(true);
            }
            std::printf("rdpgfx: RTSC_GFX_MINIMAL on (minimal capset "
                        "advertise)\n");
        }
#else
        const char* minimal_env = std::getenv("RTSC_GFX_MINIMAL");
        if (minimal_env != nullptr && minimal_env[0] != 0) {
            if (rdpgfx != nullptr) {
                rdpgfx->set_advertise_minimal(true);
            }
            std::printf("rdpgfx: RTSC_GFX_MINIMAL on (minimal capset "
                        "advertise)\n");
        }
#endif
    }

    // H4 A/B (鎵?79): RTSC_GFX_V10_FLAGS=<hex> selects the VERSION10.x
    // flags of the full-list CAPS_ADVERTISE. The default 0x20 (AVC_DISABLED)
    // and known-good defaults (0x00 = FreeRDP h264) both leave the real
    // server silent, so this knob isolates the flags byte.
    {
        char buf[32] = {0};
#if defined(_WIN32)
        size_t buf_len = 0;
        if (getenv_s(&buf_len, buf, sizeof(buf), "RTSC_GFX_V10_FLAGS") == 0 &&
            buf[0] != 0) {
            const uint32_t flags = static_cast<uint32_t>(
                std::strtoul(buf, nullptr, 0));
            if (rdpgfx != nullptr) {
                rdpgfx->set_advertise_v10_flags(flags);
            }
            std::printf("rdpgfx: RTSC_GFX_V10_FLAGS=0x%x\n", flags);
        }
#else
        const char* v10_env = std::getenv("RTSC_GFX_V10_FLAGS");
        if (v10_env != nullptr && v10_env[0] != 0) {
            const uint32_t flags = static_cast<uint32_t>(
                std::strtoul(v10_env, nullptr, 0));
            if (rdpgfx != nullptr) {
                rdpgfx->set_advertise_v10_flags(flags);
            }
            std::printf("rdpgfx: RTSC_GFX_V10_FLAGS=0x%x\n", flags);
        }
#endif
    }

    // Size the window and the surface to the desktop the server granted (the
    // Demand Active bitmap capability). This is what makes the default 1:1 view
    // lossless even when the requested window size differed from the negotiated
    // desktop: the surface is recreated at the authoritative size before the
    // desktop is painted.
    //
    // One remembered client size per window. A single shared pair is only
    // correct for one window: under /multimon each window is a different
    // monitor, so the pair was overwritten by window 0 and then disagreed with
    // window 1 (and back again on the next iteration). The comparison then
    // reported a change on every loop, so the full-source repaint ran forever
    // on an idle session -- a permanent CPU burn and a continuous stream of
    // presents (the "UI is slow / the picture keeps flickering" report).
    rtsc::gui::ViewSizeTracker view_sizes;
    // Last viewport size handed to the Display Control channel, so a steady
    // window does not re-send the same layout every iteration. Starts at the
    // negotiated size: the server already has it, and only a local resize
    // should ask for a new layout.
    int last_disp_w = static_cast<int>(windows[0]->surface().width());
    int last_disp_h = static_cast<int>(windows[0]->surface().height());
    const uint16_t desk_w = client.desktop_width();
    const uint16_t desk_h = client.desktop_height();
    const bool multi_window = multimon && client.has_monitor_layout();
    if (client.has_monitor_layout()) {
        // The server reported a multi-monitor session: the pipeline becomes a
        // virtual desktop (the union of the monitors) plus one surface per
        // monitor. Span mode shows the union in the single window; multi-window
        // mode replaces the single window with one window per monitor.
        const auto& monitors = client.monitors();
        client.graphics().set_monitor_layout(monitors);
        std::printf("monitor layout: %zu monitor(s)\n", monitors.size());
        for (size_t i = 0; i < monitors.size(); ++i) {
            std::printf("  monitor %zu: %dx%d at (%d,%d)%s\n", i,
                        static_cast<unsigned>(monitors[i].width()),
                        static_cast<unsigned>(monitors[i].height()),
                        monitors[i].left, monitors[i].top,
                        monitors[i].primary() ? " primary" : "");
        }
        if (multi_window) {
            // Rebuilding the windows must replay the session-level UI state the
            // connection set on the original window: the Win-key routing mode
            // (keyboardhook), the View menu ticks (menu_state), the title and
            // a request for fullscreen (/f). Without this the new windows come
            // up with the backend defaults (kFullscreenOnly win-key, "RTSC"
            // title, windowed), so /multimon silently lost the user's settings.
            const rtsc::ui::WinKeyMode rebuild_win_key =
                windows[0]->win_key_mode();
            const bool rebuild_fullscreen = windows[0]->fullscreen();
            windows.clear();
            // The remembered sizes belong to the windows that were just
            // destroyed. Keeping them would let a new window whose client size
            // happens to match an old one be reported as "unchanged" and never
            // painted.
            view_sizes.Reset();
            for (const auto& m : monitors) {
                auto w = rtsc::ui::CreateWindow(
                    static_cast<uint16_t>(m.width()),
                    static_cast<uint16_t>(m.height()), backend, why);
                if (!w) {
                    std::printf("no window backend: %s\n", why.c_str());
                    return 1;
                }
                windows.push_back(std::move(w));
            }
            for (auto& w : windows) {
                w->SetWinKeyMode(rebuild_win_key);
                w->SetViewMenuState(menu_state);
                w->SetTitle(rtsc::client::WindowTitleText(host, port, zs));
                if (rebuild_fullscreen) w->SetFullscreen(true);
            }
        } else {
            windows[0]->Resize(
                static_cast<uint16_t>(client.graphics().virtual_width()),
                static_cast<uint16_t>(client.graphics().virtual_height()));
        }
    } else if (rtsc::gui::ShouldAdoptDesktopSize(viewport_w, viewport_h, desk_w,
                                                 desk_h) &&
               (desk_w != windows[0]->surface().width() ||
                desk_h != windows[0]->surface().height())) {
        windows[0]->Resize(desk_w, desk_h);
        client.graphics().Resize(desk_w, desk_h);
        std::printf("desktop size %ux%u: window/surface resized from %ux%u\n",
                    static_cast<unsigned>(desk_w), static_cast<unsigned>(desk_h),
                    static_cast<unsigned>(width), static_cast<unsigned>(height));
    }
    // Attach the clipboard observer to the final window set. This must run
    // after the multi-monitor rebuild above: that path destroys the initial
    // window and creates one per monitor, so binding earlier (to windows[0])
    // would leave the live windows without a callback. One call covers both the
    // single-window and the multi-window layout.
    // Direction B: serve a local file selection to the peer. When the local
    // clipboard carries CF_HDROP, parse the selection into a DropFileList and
    // install it as the file-clip provider; when CF_HDROP leaves the clipboard
    // (or cannot be read) drop the provider so the serve path fails closed
    // again. The provider outlives the binding: it is captured by reference
    // and lives until the session ends, while the channel only borrows the raw
    // pointer (no ownership).
    std::vector<uint8_t> hdrop_bytes;
    std::unique_ptr<rtsc::clipboard::DropFileList> hdrop_provider;
    rtsc::ui::BindClipboardToWindows(windows, [&] {
        if (local_clipboard->read(rtsc::clipboard::kCfHdrop, hdrop_bytes)) {
            hdrop_provider =
                rtsc::clipboard::CreateDropFileListFromBytes(hdrop_bytes);
            cliprdr.SetFileListProvider(hdrop_provider.get());
        } else {
            // Single-threaded UI callback invariant: clear the channel's
            // borrowed pointer before dropping the owned provider, so no other
            // thread can touch the provider after it is released.
            cliprdr.SetFileListProvider(nullptr);
            hdrop_provider.reset();
        }
        cliprdr.OnLocalClipboardChanged();
    });
    // Give every window access to the platform clipboard so drag-and-drop can
    // publish CF_HDROP (Win32Window::OnNativeMessage WM_DROPFILES).
    for (const auto& window : windows) {
        if (window) window->SetClipboard(local_clipboard.get());
    }
    if (input_probe) {
        rtsc::ui::InputEvent probe_key;
        probe_key.kind = rtsc::ui::InputEvent::Kind::kKey;
        probe_key.scancode = 0x1E;  // 'A'
        windows[0]->PushEventForTest(probe_key);
        rtsc::ui::InputEvent probe_move;
        probe_move.kind = rtsc::ui::InputEvent::Kind::kMouseMove;
        probe_move.x = 11;
        probe_move.y = 13;
        windows[0]->PushEventForTest(probe_move);
        std::printf("input probe queued: key 0x1E, mouse (11,13)\n");
    }
    // The session is live: switch every window from "connecting" to the
    // connected title (zoom status). The window created at startup showed
    // "connecting" while the handshake ran.
    for (auto& w : windows) {
        w->SetTitle(rtsc::client::WindowTitleText(host, port, zs));
    }
    std::printf("session active; desktop %ux%u; entering the render loop\n",
                static_cast<unsigned>(client.desktop_width()),
                static_cast<unsigned>(client.desktop_height()));
    session_active_since = std::chrono::steady_clock::now();
    // Audio was requested but no playback device came up: the operator hears
    // nothing and (launched from the desktop) nothing tells them why. Surface
    // it once instead of leaving the silence unexplained.
    if ((audio_redirect && !audio_sink->ok()) || serial_missing ||
        printer_missing || usb_missing || drives_missing ||
        usb_none_matched) {
#if defined(_WIN32)
        const std::string note = rtsc::gui::MissingResourcesNote(
            audio_redirect && !audio_sink->ok(), serial_missing,
            printer_missing, usb_missing, drives_missing, usb_none_matched);
        const std::u16string note_wide =
            rtsc::proto::Utf8ToUtf16Lossy(note);
        rtsc::gui::ReportFailure("RTSC: resources unavailable", note, true);
#else
        if (audio_redirect && !audio_sink->ok())
            std::printf("audio redirection on but no playback device; running silently\n");
        if (serial_missing)
            std::printf("serial redirection requested but no COM port was found\n");
        if (printer_missing)
            std::printf("printer redirection requested but no printer was found\n");
        if (drives_missing)
            std::printf("drives: redirection requested but no matching drive was found\n");
        if (usb_missing)
            std::printf("usb: redirection requested but no URBDRC channel was available\n");
        if (usb_none_matched)
            std::printf("usb: redirection requested but no device matched the filter\n");
#endif
    }

    unsigned frames = 0;    // loop iterations (input responsiveness)
    unsigned renders = 0;   // actual Present() calls
    const auto started = std::chrono::steady_clock::now();
    auto last_render = started;
    auto last_fps = started;
    // batch993: when the drain keeps stopping on its budget the surface stays
    // mid-picture, and refusing to present forever would freeze the window on
    // a peer that streams without ever going quiet. The escape is counted in
    // consecutive missing pictures, not elapsed time.
    int idle_drain_streak = 0;
    int present_starve_streak = 0;
    // D6: presents withheld because a protocol frame was open (MayPresent saw
    // frame_open()). Exposed on the debug snapshot so a torn-looking picture
    // can be told from a stuck pipeline: a positive count means the hard frame
    // gate is holding, not that nothing arrived to present.
    uint64_t frame_open_block_count = 0;
    constexpr int kStarvePresentAfter = 120;
    unsigned fps_frames = 0;
    unsigned fps_renders = 0;
    // Render CALLS per reporting window: one per dirty rectangle. render_ms_acc
    // is accumulated per call, so it must be divided by the call count, not by
    // the frame count (a frame with N regions used to report N times the cost).
    unsigned fps_render_calls = 0;
    // Ring of the last few cumulative render counts, sampled after each Present().
    // The "frames" debug command reports this so an operator can see the render
    // cadence (not just the total) without a full pixel walk.
    std::vector<unsigned> frame_ring;
    constexpr size_t kFrameRingMax = 8;
    bool view_dirty = true;  // the first frame must be rendered
    double render_ms_acc = 0.0;
    double present_ms_acc = 0.0;
    int last_dirty_w = 0;
    int last_dirty_h = 0;
    // CDP-injected input events queued for a paced flush (see the input
    // command handler): draining a batch synchronously blocks the render loop.
    std::vector<rtsc::ui::InputEvent> pending_input;
    unsigned pending_input_flush_per_frame = 4;
    // batch451: the queue's own ceiling, independent of the parser cap. The
    // paced flush (4/frame at ~60 fps) keeps up with a normal automation
    // batch; this bounds the accumulation when many commands arrive in one
    // iteration. A legitimate operator batch is far below it.
    constexpr size_t kMaxPendingInputEvents = 256 * 1024;
    unsigned input_drop_count = 0;
    // Last desktop size the server granted. A Deactivation-Reactivation can
    // change it after a DISP layout request; the window follows only when the
    // server's size changes, so a local resize in flight is never fought.
    int last_desktop_w = static_cast<int>(client.desktop_width());
    int last_desktop_h = static_cast<int>(client.desktop_height());
    // At most ~60 FPS. A remote desktop rarely updates faster than that, and the
    // cap keeps a fast server from driving the render loop (and a core) to 100%.
    constexpr auto kMinFrameInterval = std::chrono::milliseconds(16);
    // Where a save command writes when the operator cannot be asked (an
    // automated run: the system file dialog would own the message loop and stop
    // the render loop from draining the debug queue). The executable's own
    // directory keeps a shot next to the binary that produced it instead of
    // wherever the process happened to be started from.
    std::string save_directory;
#if defined(_WIN32)
    {
        wchar_t exe_path[MAX_PATH] = {};
        const DWORD n = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::string utf8 = WideToUtf8(std::wstring(exe_path, n));
            const size_t slash = utf8.find_last_of("\\/");
            if (slash != std::string::npos) {
                save_directory = utf8.substr(0, slash + 1);
            }
        }
    }
#endif
    if (save_directory.empty()) save_directory = ".\\";
    // True once every window is closed.
    const auto all_closed = [&windows]() {
        for (const auto& w : windows) {
            if (!w->closed()) return false;
        }
        return true;
    };

    // Logon notification ([MS-RDPBCGR] 2.2.10.1.1): report the session id
    // and the account the server logged on, once per session.
    bool logon_reported = false;
    // batch459: Set Error Info ([MS-RDPBCGR] 2.2.5.1.1) can arrive while the
    // session is still healthy (a warning before a later disconnect), so it must
    // be reported when it appears, not only after Pump() fails. Reported once
    // per session, like the logon line; the failure path still names the reason
    // again because by then the operator needs it most.
    bool error_info_reported = false;
    // Reconnect state: whether the client is in a reconnect loop, and the
    // last error that triggered it (for logging).
    bool reconnecting = false;
    std::string last_reconnect_error;
    rtsc::client::ReconnectSchedule reconnect_schedule;
    // A modeless connection-information dialog owned by this loop. It is
    // opened by the "连接信息" menu command and pumped once per iteration, so
    // the session (network pump, render, automation commands) keeps running
    // underneath it instead of freezing while the box is open (batch1041).
    void* conn_info_dialog = nullptr;
    // The same contract for the help/about dialog: modeless, opened by the
    // "帮助" menu command and pumped once per iteration (batch1044).
    void* help_dialog = nullptr;
    while (!all_closed()) {
        // Drive the modeless dialogs once per iteration: their window messages
        // must be serviced while the network pump continues. On dismiss each
        // dialog is destroyed here so its handle never dangles across a
        // session exit.
        if (conn_info_dialog != nullptr) {
            if (!rtsc::gui::PumpConnectionInfoDialog(conn_info_dialog)) {
                rtsc::gui::CloseConnectionInfoDialog(conn_info_dialog);
                conn_info_dialog = nullptr;
            }
        }
        if (help_dialog != nullptr) {
            if (!rtsc::gui::PumpHelpDialog(help_dialog)) {
                rtsc::gui::CloseHelpDialog(help_dialog);
                help_dialog = nullptr;
            }
        }
        // The modeless failure-report dialog: ReportFailure/ShowThemedMessage
        // opened it (at most one), and it must be pumped every iteration so a
        // failure announced during a live session (screenshot/save/smart-card/
        // input write) never freezes the render loop (batch1045).
        rtsc::gui::PumpOpenErrorDialogs();
        // Logon notification ([MS-RDPBCGR] 2.2.10.1.1): report the session id
        // and the account the server logged on, once per session.
        if (!logon_reported) {
            const auto& logon = client.driver().logon_info();
            if (logon.has_logon) {
                logon_reported = true;
                std::printf("session: logon %s\\%s id=%u\n",
                            logon.domain.c_str(), logon.user_name.c_str(),
                            static_cast<unsigned>(logon.session_id));
            }
        }
        // batch459: surface a Set Error Info the moment it is recorded, not only
        // when the session later ends. A code like ERRINFO_LICENSE_INTERNAL or
        // ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES can precede the disconnect by
        // seconds; losing it makes the eventual "session ended" unexplained.
        if (!error_info_reported && client.driver().has_error_info()) {
            error_info_reported = true;
            const uint32_t info = client.driver().error_info();
            // ERRINFO_NONE (0) is defined by the protocol but "SHOULD be
            // ignored" ([MS-RDPBCGR] 2.2.5.1.1): a server may send it as a
            // keep-alive-style notification. Printing "server error: no error"
            // would make a healthy session look like it failed, so only a real
            // code is reported here.
            if (info != 0) {
                std::printf("server error: %s (0x%08X)\n",
                            rtsc::proto::SetErrorInfoText(info),
                            static_cast<unsigned>(info));
            }
        }
        // Pump() waits at most kReadTimeoutMs for network data, so this loop
        // iterates several times a second even when the server is silent. That
        // is what keeps the Win32 window responsive: PollEvent() below runs
        // every iteration and its PeekMessageW is non-blocking, so keyboard and
        // mouse input is forwarded to the server promptly instead of the message
         // queue being starved while a blocking recv() waited on a quiet peer.
         // Answer queued debug commands on the UI thread, before the pump,
         // so a command sees the state the last frame left behind. Bounded:
         // one drain per iteration, never a blocking wait.
         rtsc::debug::PendingCommand cmd;
         while (dbg_queue.Pop(cmd)) {
             rtsc::debug::DebugSnapshot snap;
             snap.desktop_width = client.desktop_width();
             snap.desktop_height = client.desktop_height();
             snap.view_width = static_cast<int>(windows[0]->surface().width());
             snap.view_height = static_cast<int>(windows[0]->surface().height());
             snap.zoom = client.graphics().zoom();
             snap.fit = client.graphics().fit();
             // The pan offset is the only observable of the 1:1 overflow fix:
             // without it a debug client cannot tell a moved view from a
             // swallowed drag.
             snap.pan_x = client.graphics().pan_x();
             snap.pan_y = client.graphics().pan_y();
             snap.frames_rendered = renders;
             snap.loop_iterations = frames;
             snap.frame_open_block_count = frame_open_block_count;
             snap.inbound_bytes_total = client.inbound_bytes_total();
             snap.pump_decode_ms = client.pump_decode_ms();
             snap.pump_data_calls = client.pump_data_calls();
             snap.outbound_bytes_total = client.outbound_bytes_total();
             snap.read_ms = client.read_ms();
             snap.read_calls = client.read_calls();
             snap.input_events_sent = input_sends;
             snap.input_forwarded = input_forwarded;
             snap.fastpath_input_supported =
                 client.driver().server_supports_fastpath_input();
             const auto& dr = client.graphics().dirty_region();
             snap.dirty_left = dr.left;
             snap.dirty_top = dr.top;
             snap.dirty_right = dr.right;
             snap.dirty_bottom = dr.bottom;
            snap.session_active = true;
            // The mode controls: their only observable effect is this state.
            // Without it an injected kUiCommand answers "injected":1 and can
            // never be proven to have done anything.
            snap.fullscreen = windows[0]->fullscreen();
            snap.win_key_mode = static_cast<int>(windows[0]->win_key_mode());
            snap.smart_card = rdpdr.smartcard_enabled();
            snap.host = host;
            snap.backend = windows[0]->backend_name();
            // The connection dialog is gone once the session is up; report it
            // honestly so a dialog_* command issued here gets an explicit error
            // instead of a silent no-op.
            snap.dialog_open = false;
            // The dialog is gone, but its last values are the session's own
            // connection fields: report them so a "dialog_state" query after
            // connecting still tells the operator what was connected to (an
            // empty report would look like "nothing was ever entered").
            snap.dialog_host = host;
            snap.dialog_domain = domain;
            snap.dialog_user = user;
            snap.dialog_tls_insecure = tls_insecure;
// The pixel walk is O(width*height) with a hash set, so it runs only
              // when the command actually asked for it. A "state" or "ping" query
              // must not cost a full-surface scan.
              if (rtsc::debug::CommandRequestsSurface(cmd.body)) {
                  const rtsc::ui::Surface& srv = windows[0]->surface();
                  const size_t px_count =
                      static_cast<size_t>(srv.width()) * srv.height();
                  snap.total_pixels = static_cast<unsigned>(px_count);
                  if (px_count > 0) {
                      const uint8_t* p = srv.data();
                      unsigned non_black = 0;
                      std::unordered_set<std::uint64_t> colours;
                      colours.reserve(px_count);
                      for (size_t i = 0; i < px_count; ++i) {
                          const std::uint64_t rgba =
                              static_cast<std::uint64_t>(p[0]) |
                              (static_cast<std::uint64_t>(p[1]) << 8) |
                              (static_cast<std::uint64_t>(p[2]) << 16) |
                              (static_cast<std::uint64_t>(p[3]) << 24);
                          if ((rgba & 0x00FFFFFFu) != 0) ++non_black;
                          colours.insert(rgba);
                          p += 4;
                      }
                      snap.non_black_pixels = non_black;
                      snap.distinct_colours =
                          static_cast<unsigned>(colours.size());
                  }
              }

              if (rtsc::debug::CommandRequestsScreenshot(cmd.body)) {
                  std::string path;
                  if (rtsc::debug::ScreenshotPath(cmd.body, path) && !path.empty()) {
                      const rtsc::ui::Surface& srv = windows[0]->surface();
                      std::string bmp = rtsc::debug::EncodeBmp32(srv.data(), srv.width(), srv.height());
                      bool ok = false;
                      if (!bmp.empty()) {
                          FILE* f = nullptr;
                          errno_t err = fopen_s(&f, path.c_str(), "wb");
                          if (err == 0 && f) {
                              size_t written = fwrite(bmp.data(), 1, bmp.size(), f);
                              ok = (written == bmp.size());
                              fclose(f);
                          }
                      }
                      snap.screenshot_path = ok ? path : "";
                  } else {
                      snap.screenshot_path.clear();
                  }
              }

if (rtsc::debug::CommandRequestsFrames(cmd.body)) {
                snap.frame_samples = frame_ring;
            }

            if (rtsc::debug::CommandRequestsResize(cmd.body)) {
                int resize_w = 0;
                int resize_h = 0;
                std::string resize_error;
                if (rtsc::debug::ResizeRequest(cmd.body, resize_w, resize_h, resize_error)) {
                    windows[0]->Resize(static_cast<uint16_t>(resize_w),
                                       static_cast<uint16_t>(resize_h));
                }
            }

if (rtsc::debug::CommandRequestsInput(cmd.body)) {
                std::vector<rtsc::debug::InputEventSpec> events;
                std::string input_error;
if (rtsc::debug::ParseInputEvents(cmd.body, snap.desktop_width, snap.desktop_height, events,
                                          input_error)) {
                    std::vector<rtsc::ui::InputEvent> ui_events;
                    if (!rtsc::debug::ToUiInputEvents(events, ui_events)) {
                        snap.input_error = "input event kind not supported";
                    } else {
                        // Queue, don't send inline: each SendInput does a TLS
                        // encrypt + socket write, so draining a 100-event array
                        // in one iteration blocks the render loop for hundreds
                        // of milliseconds (measured: renders stall at ~1 fps
                        // while a batch is injected). The loop flushes a few
                        // per frame from pending_input_ instead.
                        //
                        // batch451: bound the queue independently of the parser
                        // cap. The parse-side limit (kMaxInputEvents) is per
                        // command; a stream of commands can still accumulate
                        // here faster than the paced flush drains. Dropping the
                        // overflow is correct ONLY because each command is an
                        // independent automation unit (a key, a click) -- but
                        // silently discarding would desynchronise an operator's
                        // intent, so it is counted and logged, never quiet.
                        // Split by destination BEFORE the backlog check:
                        // a UI command never enters pending_input, so charging
                        // it against that queue would report a drop for an
                        // event that was in fact delivered to its dispatcher.
                        std::vector<rtsc::ui::InputEvent> send_events;
                        send_events.reserve(ui_events.size());
                        int commands_routed = 0;
                        // A local command drives the CLIENT-side view: a pan
                        // gesture never reaches the wire, so injecting it as
                        // remote input cannot exercise the view at all. Every
                        // other non-command event keeps the default route to
                        // the remote desktop.
                        const bool local_input =
                            rtsc::debug::InputIsLocal(cmd.body);
                        for (const auto& ev : ui_events) {
                            if (rtsc::debug::IsUiCommandEvent(ev) || local_input) {
                                for (auto& w : windows) w->PushEventForTest(ev);
                                ++commands_routed;
                            } else {
                                send_events.push_back(ev);
                            }
                        }
                        if (pending_input.size() + send_events.size() >
                            kMaxPendingInputEvents) {
                            ++input_drop_count;
                            std::printf(
                                "input: dropped %zu queued event(s): backlog "
                                "exceeds %u (total dropped %u)\n",
                                send_events.size(),
                                static_cast<unsigned>(kMaxPendingInputEvents),
                                input_drop_count);
                        } else {
                            pending_input.insert(pending_input.end(),
                                                  send_events.begin(),
                                                  send_events.end());
                        }
                        // Report what this command delivered: the queued send
                        // events plus the commands handed to the dispatcher. A
                        // command that took effect must never answer
                        // injected:0, or the reply contradicts the state.
                        snap.input_injected = commands_routed;
                        if (!send_events.empty() &&
                            pending_input.size() + send_events.size() <=
                                kMaxPendingInputEvents) {
                            snap.input_injected +=
                                static_cast<int>(send_events.size());
                        }
             snap.input_events_sent = input_sends;
             snap.input_forwarded = input_forwarded;
             snap.fastpath_input_supported =
                 client.driver().server_supports_fastpath_input();
             // batch526: capability-gated drops. These are the only way an
             // operator can tell "the server did not advertise INPUT_FLAG_*" from
             // "the input never reached the wire".
             snap.input_dropped_hwheel = client.dropped_hwheel_count();
             snap.input_dropped_relative = client.dropped_relative_mouse_count();
             snap.input_dropped_extended_button =
                 client.dropped_extended_button_count();
             // batch529: same counter, wheel-chunk-cap lane.
             snap.input_dropped_wheel_units = client.dropped_wheel_units_count();
                    }
} else {
                    snap.input_error = input_error;
                }
            }

            dbg_queue.AnswerTo(cmd,
                            rtsc::debug::ExecuteGuiCommand(snap, cmd.body));
         }

        // Paced flush of queued CDP input: a few events per iteration so the render
        // loop never blocks on a large batch. Sending is still synchronous (the
        // TLS + socket write is cheap for one event), but the batch is spread.
        if (!pending_input.empty() && transport != nullptr) {
            const size_t n = std::min<size_t>(pending_input.size(), pending_input_flush_per_frame);
            // Count what actually left the queue. The old code erased `n`
            // entries unconditionally, so a SendInput failure in the middle of
            // the batch silently dropped every remaining event after it.
            size_t consumed = 0;
            for (size_t i = 0; i < n; ++i) {
                bool encoded = false;
                std::string input_error;
                if (!client.SendInput(*transport, pending_input[i], input_error, &encoded)) {
                    std::printf("input write failed: %s\n", input_error.c_str());
                    break;
                }
                ++consumed;
                if (!encoded) continue;
                ++input_sends;
                client.NoteInputSent();  // closes the round-trip on next inbound data
            }
            pending_input.erase(pending_input.begin(),
                                pending_input.begin() +
                                    static_cast<std::ptrdiff_t>(consumed));
        }
        // RDPEAI microphone redirection: pull one captured block per iteration.
        // Without this the channel negotiates and then streams silence, which
        // is indistinguishable from a muted microphone.
        client.PumpAudioInput();
        // batch993: the classic slow path carries no frame boundary at all, so
        // the only local evidence that a picture is whole is that the socket has
        // gone quiet. One quiet drain is not enough: the server writes a full
        // repaint as hundreds of 16 KB band PDUs and the socket can run dry in
        // the middle of that burst. Measured on 1920x1080 -- 515 reads brought
        // rows 0..1038, the socket paused, then 20 more reads brought 1038..1080.
        // Presenting after that first pause showed the new picture on top and the
        // old one at the bottom: the horizontal tear. Two quiescent drains in a
        // row cannot come from a single mid-picture gap, so the pair is the
        // boundary the protocol does not give us.
        //
        // The budget must cover a full-surface repaint, because that picture can
        // legitimately arrive without ever pausing: a fixed 64 reads was five
        // times too small for 1280x1024 and is thirty times too small for 4K.
        constexpr uint64_t kReadChunkBytes = 16384;
        const uint64_t frame_bytes =
            static_cast<uint64_t>(client.graphics().surface().width()) *
            static_cast<uint64_t>(client.graphics().surface().height()) * 4;
        int drain_budget =
            static_cast<int>((frame_bytes + kReadChunkBytes - 1) /
                             kReadChunkBytes) +
            8;
        if (drain_budget > 8192) drain_budget = 8192;  // 128 MiB of reads
        bool pump_reached_idle = false;
        // batch1023: a peer that streams without pause (a test-pattern server,
        // a saturated remote) makes every Read carry data, so an unlimited
        // drain spends hundreds of milliseconds decoding per iteration. The
        // Win32 window dispatches nothing meanwhile -- menus, clicks and keys
        // queue behind the decode and the window looks frozen. Capping one
        // drain's wall clock keeps the render loop returning to the message
        // pump within ~20 ms no matter how fast the peer sends; reached_idle
        // stays false under an open frame, so the picture is never presented
        // partial.
        int pumped = -1;
        if (transport != nullptr) {
            pumped = client.PumpDrain(*transport, error, &pump_reached_idle,
                                      drain_budget, 20);
        } else {
            error = "no transport (reconnect pending)";
        }
        if (pumped == 0 || pump_reached_idle) {
            ++idle_drain_streak;
        } else {
            idle_drain_streak = 0;
        }
        const bool picture_whole = idle_drain_streak >= 2;
        // A server that accepted the Surface Commands capability set marks every
        // picture with Frame Marker, and the pipeline withholds the dirty
        // rectangle until END lands (graphics.cpp CloseFrame). That boundary is
        // exact, so it wins: adding the quiescence heuristic on top would delay
        // every real frame by a refresh for no benefit. `frames_completed()` is
        // the evidence that the server has used the boundary at least once, and
        // an OPEN frame is never presentable -- END has not arrived, so the
        // surface is mid-picture by definition.
        const bool protocol_framed = client.graphics().frames_completed() > 0;
        const bool protocol_ready =
            protocol_framed && !client.graphics().frame_open();
        // A peer that never pauses at all must not freeze the window forever.
        // This cannot fire for a normal server -- a 2 ms read timeout always
        // produces a quiet drain -- so it only bounds a pathological continuous
        // stream. It is counted in missing pictures, not milliseconds: a time
        // bound fires from the inside of a large repaint (515 reads take longer
        // than any reasonable deadline) and reintroduces the tear. It must only
        // count iterations that were actually blocked; counting while the
        // heuristic already allows a present would force the very partial
        // frames the heuristic exists to suppress.
        const bool whole_by_heuristic = !protocol_framed && picture_whole;
        const bool blockable = !(protocol_ready || whole_by_heuristic);
        const bool starved_for_present =
            blockable && ++present_starve_streak >= kStarvePresentAfter;
        // D6: an open protocol frame is mid-picture by definition, and the two
        // escape routes above (the heuristic and the starve window) do not know
        // that. Over a slow link the drain can stop on its budget with data still
        // queued (reached_idle=false), the heuristic guesses wrong, the starve
        // window opens, and "the new frame's top over the old frame's bottom"
        // reaches the screen -- the tear the expose-surface gate exists to suppress.
        // The pipeline withholds the dirty rectangle during an open frame, but the
        // starve escape publishes exactly one of those withheld mid-frame
        // rectangles. So the present verdict itself hard-blocks an open frame,
        // before either escape can sneak a partial picture onto the screen.
        if (client.graphics().frame_open()) {
            ++frame_open_block_count;
        }
        const bool may_present =
            !client.graphics().frame_open() &&
            (protocol_ready || whole_by_heuristic || starved_for_present);
        if (pumped < 0) {
            // Set Error Info ([MS-RDPBCGR] 2.2.5.1.1): name the server's
            // reason before the generic transport error, so the user can tell
            // an idle timeout / forced logoff from a network failure.
            if (client.driver().has_error_info()) {
                const uint32_t info = client.driver().error_info();
                // ERRINFO_NONE (0) means "no error" and MUST NOT be presented as
                // a disconnect reason: at this point the session has already
                // failed, so a bare transport message is the honest report.
                if (info != 0) {
                    std::printf("server error: %s (0x%08X)\n",
                                rtsc::proto::SetErrorInfoText(info),
                                static_cast<unsigned>(info));
                }
            }
            std::printf("session ended: %s\n", error.c_str());
            if (client.driver().has_error_info()) {
                const uint32_t info = client.driver().error_info();
                if (rtsc::proto::SetErrorInfoStopsReconnect(info)) {
                    const char* advice =
                        rtsc::proto::SetErrorInfoReconnectAdvice(info);
                    std::printf("reconnect: not retried: %s\n",
                                advice[0] != '\0'
                                    ? advice
                                    : rtsc::proto::SetErrorInfoText(info));
                    for (auto& w : windows) {
                        w->SetTitle(rtsc::client::WindowTitleText(
                            host, port, zs,
                            rtsc::client::WindowConnectionState::kDisconnected));
                    }
#if defined(_WIN32)
                    rtsc::gui::ReportFailure(
                        "RTSC: session rejected by server",
                        advice[0] != '\0' ? advice
                                          : rtsc::proto::SetErrorInfoText(info),
                        true);
#endif
                    break;
                }
            }
            // A session that ran long enough before dropping is a clean
            // disconnect: reset the backoff so the next attempt is immediate.
            // A drop moments after connecting is a reject (the peer keeps
            // kicking us); keeping the backoff floor prevents an instant
            // retry storm that lands a fresh session on the peer each time.
            // Only a real disconnect (a transport existed) resets: a
            // null-transport self-retry pass must keep the counter climbing,
            // else Reset(true) zeroes it every pass once the session has been
            // up >= the stable threshold and the delay sticks at 0 (busy spin,
            // never exhausted).
            if (transport != nullptr) {
                reconnect_schedule.Reset(
                    std::chrono::steady_clock::now() - session_active_since >=
                    kReconnectStableThreshold);
            }
            // Reconnect ([MS-RDPBCGR] 1.3.1.5): on a clean disconnect or
            // protocol failure, attempt to reconnect with the same cookie.
            // The client preserves its graphics surface and statistics;
            // virtual channel handlers stay registered. An .rdp asking for
            // "autoreconnection enabled:i:0" must actually stop the retry
            // loop: reconnecting unconditionally would ignore the file.
            const bool autoreconnect_allowed =
                !have_rdp_file || rdp_file.autoreconnection_enabled != 0;
            if (!reconnecting && !all_closed() && autoreconnect_allowed) {
                const int delay_ms = reconnect_schedule.NextDelayMs();
                if (delay_ms < 0) {
                    std::printf("reconnect: exhausted (%u attempts); giving up\n",
                                reconnect_schedule.attempts());
                    // The operator launched this from the desktop, where stdout
                    // is invisible; the window would sit on the last live
                    // (or "connecting") title forever. Tell them the session
                    // finished and show the reason once.
                    for (auto& w : windows) {
                        w->SetTitle(rtsc::client::WindowTitleText(
                            host, port, zs,
                            rtsc::client::WindowConnectionState::kDisconnected));
                    }
#if defined(_WIN32)
                    const std::string lost_reason =
                        last_reconnect_error.empty()
                            ? "connection lost; reconnection exhausted"
                            : last_reconnect_error;
                    const std::u16string wide =
                        rtsc::proto::Utf8ToUtf16Lossy(lost_reason);
                    rtsc::gui::ReportFailure("RTSC: connection lost", lost_reason, true);
#endif
                    break;
                }
                std::printf("reconnect: waiting %d ms before attempt %u...\n",
                            delay_ms, reconnect_schedule.attempts());
                // Tell the operator the session is retrying, not frozen: the
                // window would otherwise hold the stale "disconnected" (or last
                // live) title for the whole backoff with no feedback.
                for (auto& w : windows) {
                    w->SetTitle(rtsc::client::WindowTitleText(
                        host, port, zs,
                        rtsc::client::WindowConnectionState::kConnecting));
                }
                // Sleep in small slices so a window close during the backoff
                // is honoured promptly: one long sleep_for would block the
                // message pump for up to the full delay (15 s) and keep
                // rebuilding the transport after every window was closed.
                for (int waited = 0; waited < delay_ms; waited += 250) {
                    // The backoff window must not swallow the operator's
                    // intent: PollEvent pops the event, and a menu command that
                    // is not handled here (a click during a 15 s backoff) would
                    // be discarded, so a session mid-backoff looks stuck and
                    // every menu item does nothing. WM_CLOSE and the explicit
                    // "断开" menu command both close the session; every other
                    // command is replayed into the window's queue so the main
                    // loop below applies it once the retry is done.
                    std::vector<std::pair<rtsc::ui::Window*, rtsc::ui::InputEvent>>
                        deferred;
for (auto& body_window : windows) {
                        rtsc::ui::InputEvent backoff_event;
                        while (body_window->PollEvent(backoff_event)) {
                            if (backoff_event.kind ==
                                    rtsc::ui::InputEvent::Kind::kClose ||
                                (backoff_event.kind ==
                                     rtsc::ui::InputEvent::Kind::kUiCommand &&
 backoff_event.command ==
 rtsc::ui::kCmdDisconnect)) {
                                for (auto& w : windows) w->Close();
                                break;
                            }
                            deferred.emplace_back(body_window.get(),
                                                  std::move(backoff_event));
                        }
                        if (all_closed()) break;
                    }
                    for (auto& [target, replay] : deferred) {
                        target->PushEventForTest(std::move(replay));
                    }
                    // batch1048 defect1: this backoff can sleep up to 15 s while
                    // the render loop (the only other dbg_queue drain) is not
                    // running. A debug command enqueued during it would wait out
                    // its 5 s budget and report "ui thread did not answer",
                    // indistinguishable from a hung UI. Answer queued commands
                    // with an explicit busy reply so the operator learns the
                    // session is reconnecting. This does NOT swallow a genuine
                    // kCmdDisconnect: that intent travels through the window
                    // PollEvent path above (which closes all windows), not
                    // through dbg_queue.
                    dbg_queue.AnswerAllWith(
                        "\"ok\":false,\"error\":\"busy: reconnecting\"");
                    if (all_closed()) break;
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(250));
                }
                if (all_closed()) break;
                reconnecting = true;
                last_reconnect_error = error;
                // Close the old transport. batch532: drop the non-owning
                // gateway pointer first, so no code can read the old object.
                gw_transport = nullptr;
                transport.reset();
                // Rebuild the transport through the same factory as the first
                // connect, so relay/gateway/direct cannot drift apart.
                gw_transport = nullptr;
                transport = CreateSessionTransport(
                    relay_address, gateway_address, gateway_insecure,
                    gateway_pin, domain, user, password, host, port, error);
                if (!gateway_address.empty()) {
                    gw_transport =
                        dynamic_cast<rtsc::net::RdgspTransport*>(transport.get());
                }
                if (!transport) {
                    std::printf("reconnect: transport rebuild failed: %s\n", error.c_str());
                    reconnecting = false;
                    // The transport is null now. Continuing is safe because
                    // the loop-top guard turns a null transport into
                    // pumped = -1 without dereferencing it, which re-enters
                    // this reconnect block with the next (longer) delay;
                    // NextDelayMs < 0 still ends the session when the attempts
                    // are exhausted. Ending the loop here instead made a
                    // brief server outage (measured on a killed test-pattern
                    // peer) exit on attempt 1. The reason must reach the
                    // user, not just stdout.
#if defined(_WIN32)
                    {
                        const std::u16string wide =
                            rtsc::proto::Utf8ToUtf16Lossy(error);
                        rtsc::gui::ReportFailure("RTSC: reconnection failed",
                                                error, true);
                    }
#endif
                    continue;
                }
                // Reconnect on the same client object.
                if (!client.Reconnect(*transport, error)) {
                    std::printf("reconnect: failed: %s\n", error.c_str());
                    // A failed reconnect leaves `transport` established but
                    // handshake-less: Client::Pump then answers kReadTimeout
                    // with true forever, so the top of the loop would spin on a
                    // session that can never recover. Ending the loop here
                    // (the previous behaviour) made a brief server outage
                    // look like a dead program. Dropping the half-handshake
                    // transport and continuing lets the schedule count this
                    // attempt and retry after the next backoff; the loop-top
                    // null-transport guard turns the retry into a fresh
                    // session-ended pass instead of dereferencing null, and
                    // NextDelayMs < 0 still ends the session when the attempts
                    // are exhausted. The reason must reach the user, not just
                    // stdout.
reconnecting = false;
#if defined(_WIN32)
                    {
                        const std::u16string wide =
                            rtsc::proto::Utf8ToUtf16Lossy(error);
                        rtsc::gui::ReportFailure("RTSC: reconnection failed",
                                                error, true);
                    }
#endif
                    transport.reset();
                    continue;
                }
                std::printf("reconnect: success\n");
                reconnecting = false;
                session_active_since = std::chrono::steady_clock::now();
                rebind_static_channels();
                // The backoff set every title to "connecting"; the session is
                // live again now, so restore the normal endpoint/zoom title.
                // Without this the window kept the connecting text until some
                // unrelated action (zoom, resize) refreshed it.
                for (auto& w : windows) {
                    w->SetTitle(rtsc::client::WindowTitleText(host, port, zs));
                }
                // The static virtual channel handlers kept their per-session
                // protocol state from the old connection. Drop it and re-arm
                // the channels against the new session: cliprdr waits for the
                // new Monitor Ready, drdynvc re-runs the capability exchange,
                // rdpdr waits for the new Server Announce, rdpsnd waits for
                // the new Server Audio Formats. The configuration (clipboard,
                // drives, audio sink, listeners) is preserved.
                cliprdr.Reset();
                cliprdr.Start();
                rdpdr.Reset();
                rdpsnd.Reset();
                client.rail().Reset();
                if (rail_mode) {
                    client.StartRailChannel(kRailBuildNumber, kRailClientFlags);
                    // A reconnect tears the RemoteApp down; re-launch it when the
                    // new session's handshake completes ([MS-RDPBCGR] 1.3.1.5).
                    if (!alternate_shell.empty()) {
                        client.LaunchRemoteApp(
                            rtsc::proto::Utf8ToUtf16Lossy(alternate_shell),
                            rtsc::proto::Utf8ToUtf16Lossy(working_dir),
                            std::u16string{});
                    }
                }
                if (drdynvc != nullptr) {
                    rebind_drdynvc();
                }
                if (rdpgfx != nullptr) {
                    rdpgfx->Reset();
                    rdpgfx->Start();
                }
                if (disp_client != nullptr) {
                    disp_client->Reset();
                    disp_client->Start();
                }
#if defined(_WIN32)
                if (rdpusb != nullptr) {
                    rdpusb->Reset();
                    rdpusb->Start();
                    usb_devices_added_count = 0;
                    usb_devices_skipped = 0;
                    // Confirmations queued before the reset belong to the dead
                    // session; draining them after reconnect would re-print a
                    // stale notice.
                    confirmed_usb_events.clear();
                }
#endif
                // The audio input channel rides the same drdynvc transport.
                // Reconnect clears its session state (phase, channel id,
                // started_) so the new session can open a fresh AUDIO_INPUT
                // channel; without this the microphone silently stops after a
                // reconnect (the stale channel id never matches the new DVC).
                if (client.audio_input() != nullptr) {
                    client.RebindAudioInputForReconnectForTest();
                }
                // The logon notification belongs to the new session.
                logon_reported = false;
                error_info_reported = false;
                file_list_requested = false;
                downloaded_files.clear();
                continue;
            }
            // Retrying is not allowed here (the .rdp set
            // "autoreconnection enabled:i:0", or a reconnect was already in
            // progress). Every other loss exit tells the operator why the
            // window is going away; this one used to break silently, which
            // looks exactly like a crash.
            for (auto& w : windows) {
                w->SetTitle(rtsc::client::WindowTitleText(
                    host, port, zs,
                    rtsc::client::WindowConnectionState::kDisconnected));
            }
#if defined(_WIN32)
            {
                const std::string reason =
                    last_reconnect_error.empty() ? error : last_reconnect_error;
                const std::u16string wide =
                    rtsc::proto::Utf8ToUtf16Lossy(reason);
                rtsc::gui::ReportFailure("RTSC: connection lost", reason, true);
            }
#endif
            break;
        }
        cliprdr.Poll(std::chrono::steady_clock::now());
        // Smart card IOCTLs run on the worker thread; write back whatever it
        // finished since the last frame. Cheap when the queue is empty.
        rdpdr.PollSmartCard();
        // Report device announcements the server refused. The GUI must tell the
        // user which drive/serial/printer did not come up ([MS-RDPEFS] 2.2.2.1:
        // result_code != 0) instead of silently dropping it.
        for (const auto& rej : rdpdr.TakeRejectedDeviceReports()) {
            std::string name = "device " + std::to_string(rej.first);
            for (const auto& dev : rdpdr.devices()) {
                if (dev.device_id == rej.first) {
                    name = dev.dos_name;
                    break;
                }
            }
            std::printf("rdpdr: server rejected %s (result code 0x%X)\n",
                        name.c_str(), rej.second);
        }
        // USB redirection reconcile: the URBDRC channel is ready, so diff
        // the physical USB snapshot against what was already announced.
        // A device inserted after connect is announced right away, and a
        // device physically unplugged is retracted - otherwise the server
        // keeps a stale redirection handle for a device that no longer
        // exists. (The single-shot usb_devices_added gate would never
        // re-enumerate, so hot-plugged devices were never shared.)
#if defined(_WIN32)
        if (rdpusb != nullptr && rdpusb->ready()) {
            const auto usb_devices = usb_enumerator->Enumerate();
            const auto tracked_ids = rdpusb->TrackedInstanceIds();
            unsigned usb_matched = 0;
            for (const auto& device : usb_devices) {
                if (camera_only ? rtsc::usb::IsCameraDevice(device)
                                : UsbSpecAllows(usb_spec, device)) {
                    ++usb_matched;
                } else {
                    ++usb_devices_skipped;
                }
            }
            const auto actions = rtsc::gui::UsbReconcile(
                usb_devices, tracked_ids,
                [&](const rtsc::usb::UsbDeviceInfo& device) {
                    return camera_only ? rtsc::usb::IsCameraDevice(device)
                                       : UsbSpecAllows(usb_spec, device);
                });
            unsigned usb_removed_this_frame = 0;
            for (const auto& action : actions) {
                if (action.remove) {
                    const uint32_t usb_device =
                        rdpusb->FindDeviceByInstanceId(action.instance_id);
                    if (usb_device != 0) {
                        rdpusb->RemoveDevice(usb_device);
                        ++usb_removed_this_frame;
                    }
                } else {
                    // Only queues ADD_VIRTUAL_CHANNEL/CREATE/ADD_DEVICE. A
                    // successful return is not a confirmation: the count and
                    // the notice below come from the drained provider events.
                    rdpusb->AddDevice(action.info);
                }
            }
            // Batch 941 C2: drain the confirmed events once per frame, so a
            // confirmation that arrived in the same frame is consumed instead
            // of being missed by a before/after delta.
            const auto confirmed_events = usb_provider.TakeConfirmedEvents();
            const unsigned usb_added_this_frame =
                static_cast<unsigned>(confirmed_events.size());
            if (usb_added_this_frame > 0) {
                // Privacy notice reports what was actually redirected this
                // frame (the remote peer can access the redirected local
                // USB devices).
                std::printf(
                    "rdpusb: redirected %u newly inserted USB device(s)%s; "
                    "the remote peer can access the redirected local USB "
                    "devices\n",
                    usb_added_this_frame,
                    UsbSpecIsAll(usb_spec) ? " (ALL)" : "");
            } else if (usb_matched > 0 && rdpusb->device_count() == 0 &&
                       confirmed_events.empty()) {
                std::printf(
                    "rdpusb: %u USB device(s) matched the gate but none could "
                    "be opened; no local USB device is shared\n",
                    usb_matched);
            } else if (usb_matched == 0 && rdpusb->device_count() == 0 &&
                       confirmed_events.empty() && tracked_ids.empty()) {
                std::printf(
"rdpusb: RTSC_REDIRECT_USB is set but no device matched "
                    "the gate; no local USB device is shared\n");
                usb_none_matched = true;
            } else if (usb_removed_this_frame > 0) {
                std::printf(
                    "rdpusb: retracted %u USB device(s) that were unplugged\n",
                    usb_removed_this_frame);
            }
        }
#endif
        if (!file_list_requested && cliprdr.remote_file_list_format_id() != 0) {
            cliprdr.RequestRemoteFileList();
            file_list_requested = true;
        }
        // Consume a remote FILELIST once it arrives: download every regular
        // file into RTSC_CLIPBOARD_DIR (default %USERPROFILE%\Downloads\
        // rtsc-clipboard). Without this the list was fetched and then dropped,
        // so copying files from the remote session to the local machine never
        // worked end to end.
        if (cliprdr.have_remote_file_list()) {
            const auto& remote_files = cliprdr.remote_file_list();
            for (uint32_t i = 0; i < remote_files.size(); ++i) {
                if (remote_files[i].is_directory()) continue;
                // Skip already-downloaded entries: the list can be re-fetched
                // after a clipboard change, and a second fetch would re-download
                // every file.
                bool already_done = false;
                for (const auto& done : downloaded_files) {
                    if (done == remote_files[i].file_name) {
                        already_done = true;
                        break;
                    }
                }
                if (already_done) {
                    // Same-name entries are skipped, so a second clipboard file
                    // with the same name is silently lost. Report it: an
                    // operator must be able to tell a skip from a download.
                    std::printf(
                        "clipboard: skipping duplicate name \"%s\"\n",
                        WideToUtf8(std::wstring(
                                         remote_files[i].file_name.begin(),
                                         remote_files[i].file_name.end()))
                            .c_str());
                    continue;
                }
                // An empty descriptor name has no local target: reject it now
                // rather than letting ResolvePathUnderRoot return the download
                // directory itself.
                if (remote_files[i].file_name.empty()) {
                    downloaded_files.push_back(remote_files[i].file_name);
                    std::printf("clipboard: rejected empty file name\n");
                    continue;
                }
                // kMaxInflightFileOps is 1: only one transfer at a time. The
                // callback below records the name and the next loop iteration
                // (after this one returns) retries the remaining files, so a
                // multi-file clipboard downloads serially instead of dropping
                // every entry after the first.
                cliprdr.RequestRemoteFile(
                    i, [&, name = remote_files[i].file_name](
                           uint32_t, std::u16string, uint64_t size,
                           const std::vector<uint8_t>& data, bool ok) {
                        if (!ok) {
                            // Record the failure too: without it the entry is
                            // retried every frame forever (the in-flight slot
                            // frees immediately on failure), a silent transfer
                            // storm. A failed name is skipped on re-fetches.
                            downloaded_files.push_back(name);
                            std::printf("clipboard: download failed for %s\n",
                                        WideToUtf8(std::wstring(
                                                         name.begin(),
                                                         name.end()))
                                            .c_str());
                            return;
                        }
                        // An empty file is a successful transfer (ok=true)
                        // with zero bytes; only a real write error may delete
                        // it, never an empty payload.
                        std::string dir;
                        char* env_dir = nullptr;
                        size_t env_len = 0;
                        if (_dupenv_s(&env_dir, &env_len, "RTSC_CLIPBOARD_DIR") ==
                                0 &&
                            env_dir != nullptr) {
                            dir = env_dir;
                            std::free(env_dir);
                        }
                        if (dir.empty()) {
                            char* user_profile = nullptr;
                            size_t up_len = 0;
                            if (_dupenv_s(&user_profile, &up_len, "USERPROFILE") ==
                                    0 &&
                                user_profile != nullptr) {
                                dir = std::string(user_profile) +
                                      "\\Downloads\\rtsc-clipboard";
                                std::free(user_profile);
                            } else {
                                dir = ".\\rtsc-clipboard";
                            }
                        }
                        CreateDirectoryA(dir.c_str(), nullptr);
                        // The descriptor name is UTF-16 from the untrusted
                        // server. Resolve it under `dir` so a traversal,
                        // absolute path or reserved device name cannot escape
                        // the download directory.
                        const std::wstring wide_name(name.begin(), name.end());
                        const std::string name_utf8 = WideToUtf8(wide_name);
                        std::string safe_path;
                        if (!rtsc::rdpdr::ResolvePathUnderRoot(
                                dir, name_utf8, safe_path)) {
                            downloaded_files.push_back(name);
                            std::printf("clipboard: rejected unsafe file name "
                                        "\"%s\"\n",
                                        name_utf8.c_str());
                            return;
                        }
                        std::ofstream out(safe_path, std::ios::binary |
                                                        std::ios::trunc);
                        if (!out) {
                            // Record the failure like every other exit here:
                            // an unwritable directory would otherwise be
                            // retried every frame with one printf each.
                            downloaded_files.push_back(name);
                            std::printf("clipboard: failed to open local file "
                                        "\"%s\" for writing\n",
                                        safe_path.c_str());
                            return;
                        }
                        // write() with a zero-size payload is well-defined and
                        // creates the empty file; data.data() may be nullptr.
                        if (!data.empty()) {
                            out.write(reinterpret_cast<const char*>(
                                          data.data()),
                                      static_cast<std::streamsize>(
                                          data.size()));
                        }
                        if (!out) {
                            out.close();
                            DeleteFileA(safe_path.c_str());
                            // Same as the open failure: record it, or the
                            // entry retries every frame forever.
                            downloaded_files.push_back(name);
                            std::printf("clipboard: failed to write local file "
                                        "\"%s\" (%llu bytes)\n",
                                        safe_path.c_str(),
                                        static_cast<unsigned long long>(size));
                            return;
                        }
                        out.close();
                        std::printf("clipboard: saved %s (%llu bytes)\n",
                                    safe_path.c_str(),
                                    static_cast<unsigned long long>(size));
                        downloaded_files.push_back(name);
                    });
                // Only one transfer per frame: the rest are retried on the next
                // loop iteration once the in-flight slot frees.
                break;
            }
        }

        for (size_t wi = 0; wi < windows.size(); ++wi) {
            if (windows[wi]->closed()) continue;  // skip dead windows
            rtsc::ui::InputEvent ev;
            while (windows[wi]->PollEvent(ev)) {
                if (ev.kind == rtsc::ui::InputEvent::Kind::kClose) {
                    for (auto& w : windows) w->Close();
                    break;
                }
                // SAS / Pause are client-side commands the window raises
                // (Ctrl+Alt+End, and the Pause/Break key). They must reach the
                // protocol as dedicated PDUs (EncodeCtrlAltDel / EncodePauseKey),
                // never as ordinary forwarded input, so they are dispatched here
                // before the view controls and the send path, in every window
                // mode (a plain input event would encode to nothing).
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    (ev.command == rtsc::ui::kCmdSendCtrlAltDel ||
                     ev.command == rtsc::ui::kCmdSendPause)) {
                    std::string cmd_error;
                    const bool sent =
                        ev.command == rtsc::ui::kCmdSendCtrlAltDel
                            ? client.SendCtrlAltDel(*transport, cmd_error)
                            : client.SendPauseKey(*transport, cmd_error);
                    if (!sent) {
                        std::printf("input write failed: %s\n",
                                    cmd_error.c_str());
#if defined(_WIN32)
                        {
                            const std::u16string wide =
                                rtsc::proto::Utf8ToUtf16Lossy(cmd_error);
                            rtsc::gui::ReportFailure("RTSC: input write failed",
                                                    cmd_error, true);
                        }
#endif
                        for (auto& w : windows) w->Close();
                        break;
                    }
++input_sends;
                     continue;
                }
                // "连接>断开" closes the whole session: every monitor window,
                // not just the one whose menu was clicked. Closing just this
                // window would leave the session running in the rest.
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdDisconnect) {
                    for (auto& w : windows) w->Close();
                    break;
                }
                // Fullscreen is a window-owner command the 鐩爣(M) menu raises
                // (kCmdToggleFullscreen). It must never fall through to the
                 // send path: EncodeInput turns kUiCommand into nothing, so
                 // without this branch the menu item was a silent no-op. Every
                 // window toggles together; the View menu tick follows the state
                 // of the first window (they all share it). The toggle is POSTED
                 // to a self-message and applied on a LATER loop iteration:
                 // applying it inside the TrackPopupMenu WM_COMMAND dispatch
                 // stack (SetMenu(nullptr)+WS_POPUP) can re-enter the menu/window
                 // machinery and land on WM_CLOSE / exit the process. F11/ESC/
                 // restore-button raise the same command and share this path.
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdToggleFullscreen) {
                    PostDeferredFullscreenToggle(windows);
                    continue;
                }
                // Connection information is a window-owner command the 杩炴帴淇℃伅(C)
                // menu raises (kCmdConnectionInfo). Like fullscreen it must never
                // fall through to the send path: EncodeInput turns kUiCommand into
                // nothing, so without this branch the menu item was a silent no-op.
                // The dialog runs modal to Windows and collects the live session
                // statistics through the client (frame rate from NoteFrame,
                // inbound traffic for bandwidth). The input round-trip stays
                // N/A: the front-end's NoteInputSent hook is not wired (a
                // non-encoding input would start a spurious RTT timer), so no
                // measurement is fabricated.
                // Help is a window-owner command the title-bar "甯姪(H)"
                // item raises (kCmdHelp). Like fullscreen and connection info
                // it must never fall through to the send path: EncodeInput turns
                // kUiCommand into nothing, so before this branch the menu item
                // was a silent no-op. See help_dialog_win32.h for why this is an
                // about box and not a Windows Help viewer.
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdHelp) {
#if defined(_WIN32)
                    if (rtsc::gui::ModalReportsAllowed()) {
                        // Modeless (batch1044): opening returns immediately and
                        // the render loop pumps the dialog every iteration, so
                        // the session stays live while the box is open. If one
                        // is already up, treat the command as bring-to-front
                        // (do not stack a second instance).
                        if (help_dialog == nullptr) {
                            help_dialog = rtsc::gui::OpenHelpDialog(
                                windows[0]->native_handle(), kVersion,
                                &dbg_queue);
                        }
                    } else {
                        std::printf(
                            "help: no dialog in automation mode "
                            "(version %s)\n",
                            kVersion);
                    }
#else
                    std::printf("help: no dialog backend on this platform\n");
#endif
                    continue;
                }
                // Windows-key routing is a window-owner command the view menu
                // raises (kCmdCycleWinKey). It must never fall through to the
                // send path: EncodeInput turns kUiCommand into nothing, so
                // without this branch the menu item was a silent no-op. The
                // cycle is local -> remote -> fullscreen-only and is applied to
                // the window the command came from.
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdCycleWinKey) {
                    const rtsc::ui::WinKeyMode current =
                        windows[wi]->win_key_mode();
                    const rtsc::ui::WinKeyMode next =
                        current == rtsc::ui::WinKeyMode::kLocal
                            ? rtsc::ui::WinKeyMode::kRemote
                            : (current == rtsc::ui::WinKeyMode::kRemote
                                   ? rtsc::ui::WinKeyMode::kFullscreenOnly
                                   : rtsc::ui::WinKeyMode::kLocal);
                    // The Win-key route is a session-wide decision shared by
                    // every monitor window: apply it to all of them so the
                    // forwards gate and the menu labels stay consistent.
                    for (auto& w : windows) w->SetWinKeyMode(next);
                    menu_state.win_key_mode = next;
                    for (auto& w : windows) w->SetViewMenuState(menu_state);
                    continue;
                }
                // Smart card redirection is a session-level decision: the SCARD
                // device is announced once in the device list ([MS-RDPEFS]
                // 2.2.2.9) and that list was already sent. Report the actual
                // state instead of faking a hot-plug that the protocol cannot
                // express, and leave the menu tick alone.
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdSaveScreenshot) {
                    // The screenshot saves the exact surface the operator sees
                    // (the render loop just composited it), so it must run
                    // before the next frame can overwrite it and it must never
                    // fall through to the send path.
#if defined(_WIN32)
                    // An automated run must never reach the system file dialog:
                    // it runs its own modal loop, so the render loop stops
                    // draining the debug queue and every /debug request answers
                    // "ui thread did not answer" until a human dismisses it.
                    // ModalReportsAllowed() is the same gate the failure box
                    // uses (--ui-debug-port disables it), so the path is derived
                    // instead of prompted for.
                    const std::string shot_name =
                        rtsc::gui::DefaultScreenshotName(std::time(nullptr));
                    const std::string path =
                        rtsc::gui::ModalReportsAllowed()
                            ? ShowSaveScreenshotDialog(
                                  static_cast<HWND>(windows[wi]->native_handle()),
                                  shot_name)
                            : rtsc::gui::DefaultSavePath(save_directory,
                                                         shot_name);
                    if (!path.empty()) {
                        std::string shot_error;
                        if (rtsc::gui::SaveScreenshotBmp(
                                windows[wi]->surface(), path, shot_error)) {
                            std::printf("screenshot: saved %s\n", path.c_str());
                        } else {
                            std::printf("screenshot: %s\n",
                                        shot_error.c_str());
                            const std::u16string wide =
                                rtsc::proto::Utf8ToUtf16Lossy(shot_error);
                            rtsc::gui::ReportFailure("RTSC: screenshot not saved",
                                                    shot_error, true);
                        }
                    }
#else
                    std::printf("screenshot: no dialog backend on this "
                                "platform\n");
#endif
                    continue;
                }
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdSaveConnectionFile) {
                    // Write the settings this session actually uses, so the
                    // file can reproduce it (mstsc's "Save As").
#if defined(_WIN32)
                    // Same rule as the screenshot command: the system dialog's
                    // own modal loop blacks out the debug channel, so an
                    // automated run derives the path instead of prompting.
                    const std::string path =
                        rtsc::gui::ModalReportsAllowed()
                            ? ShowSaveConnectionFileDialog(
                                  static_cast<HWND>(windows[wi]->native_handle()),
                                  "rtsc-connection.rdp")
                            : rtsc::gui::DefaultSavePath(
                                  save_directory, "rtsc-connection.rdp");
                    if (!path.empty()) {
                        // Same drive-redirection resolution as the --save-rdp
                        // path: the saved file carries what the session used.
                        std::string drive_spec;
                        if (have_drive_spec) {
                            drive_spec = drive_spec_arg;
                        } else {
                            char* env_spec = nullptr;
                            size_t env_spec_len = 0;
                            if (_dupenv_s(&env_spec, &env_spec_len,
                                          "RTSC_REDIRECT_DRIVES") == 0 &&
                                env_spec != nullptr) {
                                drive_spec = env_spec;
                                std::free(env_spec);
                            }
                        }
                        if (drive_spec.empty() && have_rdp_file &&
                            !rdp_file.drive_redirect.empty()) {
                            drive_spec = rtsc::rdpdr::DriveRedirectToSpec(
                                rdp_file.drive_redirect);
                        }
                        const std::string drive_redirect_text =
                            rtsc::rdpdr::SpecToDriveRedirect(drive_spec);
                        // Save the LIVE view state, not the launch flags: the
                        // operator may have toggled smart sizing or fullscreen
                        // during the session, and a saved file that ignores
                        // that cannot reproduce what they are looking at.
                        const bool saved_fit = menu_state.fit;
                        const bool saved_fullscreen = windows[0]->fullscreen();
                        // --disp resizes the remote desktop during the
                        // session; the file must reopen what is on screen, not
                        // the launch geometry.
                        const uint16_t saved_desktop_w =
                            client.desktop_width() != 0
                                ? client.desktop_width()
                                : width;
                        const uint16_t saved_desktop_h =
                            client.desktop_height() != 0
                                ? client.desktop_height()
                                : height;
                        rtsc::config::RdpFileSettings saved =
                            rtsc::config::BuildSessionRdpFile(
                                rtsc::gui::FormatFullAddress(host, port), user,
                                domain, saved_desktop_w, saved_desktop_h,
                                multimon, saved_fit,
                                saved_fullscreen, clipboard_redirect,
                                audio_redirect ? 0 : 1,
                                serial_redirect_requested,
                                printers_redirect_requested, span_requested,
                                drive_redirect_text,
                                alternate_shell, working_dir,
                                bitmap_cache_dir.empty()
                                    ? rdp_file.bitmap_cache_dir
                                    : bitmap_cache_dir,
                                // Persist the depth the session actually uses;
                                // without it a --bpp 16 session reopened at the
                                // client default 32 bpp.
                                color_bpp,
                                // And persist the certificate policy: an
                                // insecure session must reopen insecure, or a
                                // self-signed host fails strict validation on
                                // the next open.
                                tls_insecure ? 1 : 3,
                                // Smart card redirection is menu-switchable at
                                // runtime; save what the session is using, not
                                // the builder default, or a saved file turns
                                // redirection back on behind the operator.
                                rdpdr.smartcard_enabled());
                        // Keep the settings this session only consumed:
                        // saving must not reset them to the struct defaults.
                        if (have_rdp_file) {
                            rtsc::config::CarryConsumedSettings(rdp_file, saved);
                        }
                        const std::string text =
                            rtsc::config::WriteRdpFile(saved);
                        if (text.empty()) {
                            std::printf("rdp file: cannot encode the "
                                        "settings\n");
                            rtsc::gui::ReportFailure("RTSC: connection file not saved",
                                "The connection settings cannot be encoded, so no "
                                "file was written.",
                                true);
                        } else {
                            std::ofstream out(path, std::ios::binary |
                                                      std::ios::trunc);
                            if (!out) {
                                std::printf("rdp file: cannot write %s\n",
                                            path.c_str());
                                const std::u16string wide =
                                    rtsc::proto::Utf8ToUtf16Lossy(path);
                                rtsc::gui::ReportFailure("RTSC: connection file not saved",
                                                         path, true);
                            } else {
                                out.write(text.data(),
                                          static_cast<std::streamsize>(
                                              text.size()));
                                if (!out) {
                                    std::printf(
                                        "rdp file: write failed for %s\n",
                                        path.c_str());
                                    const std::u16string wide =
                                        rtsc::proto::Utf8ToUtf16Lossy(path);
                                    rtsc::gui::ReportFailure("RTSC: connection file not saved",
                                                             path, true);
                                } else {
                                    std::printf("rdp file: saved %s\n",
                                                path.c_str());
                                }
                            }
                        }
                    }
#else
                    std::printf("rdp file: no dialog backend on this "
                                "platform\n");
#endif
                    continue;
                }
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdToggleSmartCard) {
                    // batch829: the toggle really switches redirection. The
                    // handler announces/retracts the SCARD device in the live
                    // session ([MS-RDPEFS] 2.2.3.1/2.2.3.2), so no restart is
                    // needed. It used to only print a hint and repaint the tick.
                    if (rdpdr.smartcard_enabled()) {
                        rdpdr.DisableSmartCard();
                        scard_backend.reset();
                        std::printf(
                            "smartcard: redirection disabled for this session; "
                            "the remote session no longer sees local readers\n");
                    } else {
                        scard_backend = rtsc::smartcard::MakeSmartCardBackend();
                        if (scard_backend != nullptr &&
                            scard_backend->available()) {
                            rdpdr.EnableSmartCard(scard_backend.get());
                            rdpdr.SetAsyncSmartCard(true);
                            std::printf(
                                "smartcard: redirection enabled for this "
                                "session; local readers are shared now\n");
                        } else {
                            scard_backend.reset();
                            std::printf(
                                "smartcard: cannot enable redirection; the "
                                "smart card service (winscard.dll) is "
                                "unavailable\n");
                            rtsc::gui::ReportFailure("RTSC: smart card redirection",
                                "Smart card redirection could not be enabled: the smart "
                                "card service (winscard.dll) is unavailable on this "
                                "machine.",
                                true);
                        }
                    }
                    menu_state.smart_card = rdpdr.smartcard_enabled();
                    for (auto& w : windows) w->SetViewMenuState(menu_state);
                    continue;
                }
                if (ev.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    ev.command == rtsc::ui::kCmdConnectionInfo) {
                    const auto collect = [&]() -> rtsc::client::SessionInfo {
                        rtsc::client::SessionInfoInput input;
                        input.host = host;
                        input.activity_id = client.activity_id();
                        input.frames_per_second = client.frames_per_second();
                        input.has_rtt = client.has_rtt();
                        input.rtt_ms = client.rtt_ms();
                        input.bandwidth_mbps = client.bandwidth_mbps();
                        // Stage-2 (E): when tunnelled through an RD Gateway the
                        // dialog reports the actual gateway + authentication
                        // method instead of "娌℃湁鍦ㄤ娇鐢ㄤ腑".
                        input.gateway_name = gateway_address;
                        if (!gateway_address.empty()) {
                            input.gateway_logon_method =
                                "NTLM (RDGSP)";
                        }
                        const auto& logon = client.driver().logon_info();
                        input.has_logon = logon.has_logon;
                        input.session_id = logon.session_id;
                        input.logon_domain = logon.domain;
                        input.logon_user = logon.user_name;
                        return rtsc::client::CollectSessionInfo(
                            input, std::time(nullptr));
                    };
#if defined(_WIN32)
                    // batch992: same automation gate as the help dialog. An
                    // unwanted modal here also blocks the render loop for the
                    // rest of an automated run.
                    if (rtsc::gui::ModalReportsAllowed()) {
                        // Modeless (batch1041): opening returns immediately and
                        // the render loop pumps the dialog every iteration, so
                        // the session stays live while the box is open. If one
                        // is already up, treat the command as bring-to-front
                        // (do not stack a second instance).
                        if (conn_info_dialog == nullptr) {
                            conn_info_dialog = rtsc::gui::OpenConnectionInfoDialog(
                                windows[wi]->native_handle(), collect,
                                &dbg_queue);
                        }
                    } else {
                        // Print the same facts the dialog would show, so an
                        // automated run still gets an answer.
                        const rtsc::client::SessionInfo info = collect();
                        std::printf(
                            "connection info: %s | session %s | %s | %s\n",
                            info.remote_computer.c_str(),
                            info.remote_session_type.c_str(),
                            info.transport_protocol.c_str(),
                            info.frame_rate.c_str());
                    }
#else
                    (void)collect;
                    std::printf("connection info: no dialog backend on this "
                                "platform\n");
#endif
                    continue;
                }
                bool consumed = false;
                // Client-side view controls run in EVERY mode. The zoom
                // presets, fit and the Ctrl+wheel step are window commands, not
                // desktop input: under /multimon they were left inside the
                // single-window branch, so choosing "缩放 200%" from the menu
                // did nothing at all there (and the unconsumed command fell
                // through to the send path, where EncodeInput drops it).
                // The pan decision is geometric: an image larger than the
                // viewport is clipped even at 1:1, so that is what the view
                // layer is told, not the zoom factor. /multimon has no view of
                // its own (each window is 1:1 with one monitor), so it passes
                // an unknown geometry and keeps the zoom-only rule.
                rtsc::client::GeoView geo;
                if (!multi_window) {
                    geo.source_w =
                        static_cast<int>(client.graphics().surface().width());
                    geo.source_h =
                        static_cast<int>(client.graphics().surface().height());
                    geo.view_w =
                        static_cast<int>(windows[0]->surface().width());
                    geo.view_h =
                        static_cast<int>(windows[0]->surface().height());
                }
                if (ev.kind == rtsc::ui::InputEvent::Kind::kMouseWheel && zs.ctrl) {
                    consumed = rtsc::client::ApplyZoomInput(ev, zs, geo);
                } else if (ev.kind != rtsc::ui::InputEvent::Kind::kMouseWheel) {
                    consumed = rtsc::client::ApplyZoomInput(ev, zs, geo);
                }
                if (consumed) {
                    client.graphics().set_zoom(zs.zoom);
                    client.graphics().set_fit(zs.fit);
                    // batch942 H2/H4: ApplyZoomInput pans with the wheel
                    // (zoom > 1) and with a left-button drag, so the new
                    // offset must reach the pipeline or the frame does not
                    // move.
                    client.graphics().set_pan(zs.pan_x, zs.pan_y);
                    // The transform is the only authority on how far the pan
                    // may go; write its clamped value back so a drag past an
                    // edge does not accumulate an invisible offset that would
                    // jump the view after the next zoom change.
                    if (!multi_window && geo.view_w > 0 && geo.view_h > 0) {
                        const rtsc::client::ViewTransform vt =
                            client.graphics().view_transform(geo.view_w,
                                                             geo.view_h);
                        zs.pan_x = vt.pan_x;
                        zs.pan_y = vt.pan_y;
                        client.graphics().set_pan(zs.pan_x, zs.pan_y);
                    }
                    view_dirty = true;
                    const std::string view_status =
                        rtsc::client::ZoomStatusText(zs);
                    const std::string title =
                        rtsc::client::WindowTitleText(host, port, zs);
                    // Every window carries the same view state; retitling
                    // only windows[0] left the other /multimon windows
                    // showing a stale zoom.
                    for (auto& w : windows) w->SetTitle(title);
                    // Keep the View menu ticked in sync with the zoom/fit
                    // state (matches the title-bar status line).
                    menu_state.zoom = zs.zoom;
                    menu_state.fit = zs.fit;
                    for (auto& w : windows) w->SetViewMenuState(menu_state);
                    std::printf("view: %s\n", view_status.c_str());
                    continue;
                }
                if (multi_window) {
                    // Each window is 1:1 with its monitor, so the local pointer
                    // is offset into the virtual desktop coordinate space. There
                    // is no zoom in this mode. Pointer events carry an unsigned
                    // position relative to the union of every monitor, so the
                    // union origin has to be subtracted: a monitor left of or
                    // above the primary has a negative left/top and adding it
                    // directly wrapped the coordinate (a -1920 edge became
                    // 63616).
                    if (ev.kind == rtsc::ui::InputEvent::Kind::kMouseMove ||
                        ev.kind == rtsc::ui::InputEvent::Kind::kMouseButton ||
                        ev.kind == rtsc::ui::InputEvent::Kind::kMouseWheel) {
                        const auto& m = client.monitors()[wi];
                        int origin_x = 0;
                        int origin_y = 0;
                        int union_w = 0;
                        int union_h = 0;
                        for (const auto& other : client.monitors()) {
                            origin_x = std::min(origin_x, other.left);
                            origin_y = std::min(origin_y, other.top);
                        }
                        for (const auto& other : client.monitors()) {
                            union_w = std::max(union_w, other.right - origin_x + 1);
                            union_h = std::max(union_h, other.bottom - origin_y + 1);
                        }
                        int dx = 0;
                        int dy = 0;
                        rtsc::client::MapMonitorPointToDesktop(
                            m.left, m.top, origin_x, origin_y, union_w, union_h,
                            static_cast<int>(ev.x), static_cast<int>(ev.y), dx, dy);
                        ev.x = static_cast<uint16_t>(dx);
                        ev.y = static_cast<uint16_t>(dy);
                    }
                } else {
                    if (ev.kind == rtsc::ui::InputEvent::Kind::kMouseMove ||
                        ev.kind == rtsc::ui::InputEvent::Kind::kMouseButton ||
                        ev.kind == rtsc::ui::InputEvent::Kind::kMouseWheel) {
                        // While zoomed/fitted the local pointer must be mapped
                        // back to the remote desktop coordinate under it.
                        const auto vt = client.graphics().view_transform(
                            static_cast<int>(windows[0]->surface().width()),
                            static_cast<int>(windows[0]->surface().height()));
                        int rx = 0, ry = 0;
                        rtsc::client::MapViewportPoint(
                            vt, static_cast<int>(client.surface().width()),
                            static_cast<int>(client.surface().height()),
                            static_cast<int>(ev.x), static_cast<int>(ev.y), rx,
                            ry);
                        ev.x = static_cast<uint16_t>(rx);
                        ev.y = static_cast<uint16_t>(ry);
                    }
                }
                // Post-active input is application data on the secured
                // transport. SendInput lets the connection driver pick the
                // framing: both security models place the Fast-Path PDU in an
                // MCS Send Data Request on the I/O channel, then Standard RDP
                // Security applies RC4 and TLS/CredSSP wraps it in TLS.
                std::string input_error;
                bool encoded = false;
                if (!client.SendInput(*transport, ev, input_error, &encoded)) {
                    std::printf("input write failed: %s\n",
                                input_error.c_str());
                    for (auto& w : windows) w->Close();
                    break;
                }
                // batch1048 defect2: a driver that refuses the PDU during a
                // reconnect (no user/I/O channel ids) drops it before the wire.
                // encoded=false means nothing reached the server, so counting
                // it as forwarded would inflate debug state with a phantom
                // "sent" input. The drop is observable via
                // Client::input_wire_empty_count().
                if (!encoded) continue;
                ++input_sends;
                ++input_forwarded;
                client.NoteInputSent();  // close the round-trip on next inbound
            }
        }

        // A fullscreen toggle raised by a menu item / F11 / ESC / the connection
        // bar was posted as self-messages above. PeekMessageW in PollEvent has
        // since dispatched them (on a LATER pump iteration, clear of the
        // TrackPopupMenu WM_COMMAND stack), so apply one toggle per request
        // now. Doing the SetMenu(nullptr)+WS_POPUP swap synchronously in the
        // command handler is what could re-enter the menu/window machinery
        // and exit the process. Pump returns a COUNT (not a bool): N requests
        // in one frame yield N toggles, so a rapid double F11/ESC returns to
        // the original windowed state instead of stranding in fullscreen.
        int fullscreen_toggles_due = 0;
        for (auto& w : windows) {
            fullscreen_toggles_due += w->PumpFullscreenToggleRequest();
        }
        for (int i = 0; i < fullscreen_toggles_due; ++i) {
            ApplyDeferredFullscreenToggle(windows, menu_state, view_dirty);
        }

        // A window resize invalidates the current frame (the backend recreated
        // its surface), so the next render must repaint. With Display Control
        // enabled, the same boundary asks the server to adopt the new size
        // ([MS-RDPEDISP] 3.1.5.1.1); only an actual size change sends a layout,
        // so a steady window never floods the channel.
        // A server-granted desktop size change (Deactivation-Reactivation after
        // a DISP request) resizes the window/surface and re-syncs DISP so the
        // adopted size is not sent straight back.
        if (!multi_window && client.desktop_width() != 0 &&
            client.desktop_height() != 0 &&
            (static_cast<int>(client.desktop_width()) != last_desktop_w ||
             static_cast<int>(client.desktop_height()) != last_desktop_h)) {
            last_desktop_w = static_cast<int>(client.desktop_width());
            last_desktop_h = static_cast<int>(client.desktop_height());
            // A forced viewport presents into a surface of the requested size;
            // the granted desktop size must not silently replace it. The
            // graphics surface still follows the session (it is the source of
            // the scaling), only the window keeps the forced size.
            if (rtsc::gui::ShouldAdoptDesktopSize(viewport_w, viewport_h,
                                                 last_desktop_w,
                                                 last_desktop_h)) {
                windows[0]->Resize(static_cast<uint16_t>(last_desktop_w),
                                   static_cast<uint16_t>(last_desktop_h));
            }
            client.graphics().Resize(static_cast<uint16_t>(last_desktop_w),
                                     static_cast<uint16_t>(last_desktop_h));
            last_disp_w = last_desktop_w;
            last_disp_h = last_desktop_h;
            std::printf("desktop size %dx%d: window/surface resized after "
                        "reactivation\n",
                        last_desktop_w, last_desktop_h);
        }
        for (size_t wi = 0; wi < windows.size(); ++wi) {
            const int w = static_cast<int>(windows[wi]->surface().width());
            const int h = static_cast<int>(windows[wi]->surface().height());
            if (view_sizes.Observe(wi, w, h)) view_dirty = true;
        }
        // Multi-window mode has no single viewport to request; send the layout
        // only for the window the Display Control channel was opened for.
        // The size comes from the tracker, which remembers window 0's own size
        // rather than whichever window the loop looked at last.
        const int view_w = view_sizes.last_width(0);
        const int view_h = view_sizes.last_height(0);
        if (disp_client != nullptr && !multi_window &&
            (view_w != last_disp_w || view_h != last_disp_h)) {
            rtsc::proto::DisplayControlMonitor monitor;
            if (rtsc::proto::MakePrimaryMonitorFromViewport(
                    static_cast<uint32_t>(view_w),
                    static_cast<uint32_t>(view_h), monitor)) {
                const bool sent = disp_client->SetMonitors({monitor});
                // Before caps arrive SetMonitors remembers the request and
                // returns false; retry on the next iteration is unnecessary
                // because the client flushes it when caps land.
                if (sent || disp_client->has_pending()) {
                    last_disp_w = view_w;
                    last_disp_h = view_h;
                }
            }
        }

        // Render only when the surface or the view changed, and at most at
        // ~60 FPS. On an idle session neither is true, so the loop just waits
        // out the read timeout: this is what stops an idle remote desktop from
        // pinning a core.
        //
        // [MS-RDPRFX] 2.2.3.1: once a Frame Marker frame has been presented, the
        // client owes the server an acknowledgement for that frameID. The server
        // uses the acknowledgements to decide how many frames it may keep in
        // flight; a client that never answers leaves it with no choice but to
        // throttle the whole session, which is what a user feels as a stuttering
        // desktop. One drain can complete several frames, so every pending id is
        // acknowledged, oldest first -- draining only the newest leaves the
        // server's window stuck on the ones before it.
        // batch D5: this lambda serves the bitmap-cache FRAME_ACKNOWLEDGE path
        // ([MS-RDPRFX] surface-bits frames completed by GraphicsPipeline::CloseFrame).
        // RDPGFX sessions acknowledge separately on the drdynvc channel
        // (rdpgfx_client's FRAME_ACKNOWLEDGE), so drain_frame_acks stays empty
        // there by design; it is not a missing ack path.
        const auto drain_frame_acks = [&]() {
            if (client.graphics().frame_ack_overflow()) {
                // Ids were dropped because the queue filled: one "acknowledge
                // every in-flight frame" covers them.
                client.graphics().ClearFrameAckOverflow();
                std::string ack_error;
                if (!client.SendFrameAcknowledge(*transport, 0xFFFFFFFFu,
                                                 ack_error)) {
                    std::printf("frame acknowledge failed: %s\n",
                                ack_error.c_str());
                }
            }
            for (uint32_t acked_frame_id =
                     client.graphics().TakeCompletedFrameId();
                 acked_frame_id != 0;
                 acked_frame_id = client.graphics().TakeCompletedFrameId()) {
                std::string ack_error;
                if (!client.SendFrameAcknowledge(*transport, acked_frame_id,
                                                 ack_error)) {
                    std::printf("frame acknowledge failed: %s\n",
                                ack_error.c_str());
                }
            }
        };
        // batch993: never present a picture that is only partly applied. When
        // the drain stopped on its budget with data still queued, the pixels on
        // the surface are the top of the next picture over the bottom of the
        // previous one; presenting that is the tear. Skipping the render keeps
        // the previous whole picture on screen and the next iteration drains the
        // remainder, so the worst case is one frame of latency instead of a torn
        // frame.
        if (may_present && (view_dirty || client.graphics().dirty())) {
            const auto now = std::chrono::steady_clock::now();
            if (now - last_render >= kMinFrameInterval) {
                // Only the changed part of the remote surface is re-composited
                // and re-uploaded. A full repaint (first frame, resize, zoom or
                // fit change) passes the whole source surface: RenderTo and
                // RenderMonitorTo read `dirty` in SOURCE coordinates (the remote
                // desktop; with a monitor layout the union of all monitors), so
                // the full rectangle must be the source size, not the window
                // (destination) size. Using the window size leaves the far side
                // of a scaled view or the trailing monitors of a multi-monitor
                // layout unpainted until the server repaints them.
                const rtsc::client::Rect dirty =
                    view_dirty
                        ? rtsc::client::Rect{
                              0, 0,
                              static_cast<int>(
                                  client.graphics().surface().width()),
                              static_cast<int>(
                                  client.graphics().surface().height())}
                        : client.graphics().dirty_region();
                // The window hides the system arrow over the remote picture
                // only while the session is compositing its own pointer.
                // SetCursor(nullptr) removes the cursor outright, so a hidden
                // remote pointer (TS_PTR_NULL_ATTR) or a server that has not
                // sent a shape yet would otherwise leave the client area with
                // no cursor at all.
                for (auto& w : windows) {
                    w->SetRemoteCursorDrawn(client.graphics().cursor_visible());
                }
                if (multi_window) {
                    for (size_t i = 0; i < windows.size(); ++i) {
                        if (windows[i]->closed()) continue;  // skip dead windows
                        rtsc::client::Rect local;
                        if (!client.graphics().RenderMonitorTo(
                                i, windows[i]->surface(), dirty, local)) {
                            continue;  // this monitor saw no change
                        }
                        windows[i]->PresentRect(local.left, local.top,
                                                local.width(), local.height());
                        // Staged uploads are published once, after every
                        // rectangle of this frame: a presenter that waits for
                        // the display refresh must not wait per region.
                        windows[i]->EndFrame();
                    }
                } else {
                    // Per-frame timing split: the render (resample+composite)
                    // and the present (RGBA->BGRA + invalidate) are the two
                    // costs that matter, and lumping them hides which one
                    // dominates. Reported in the 1 s fps line below.
                    const auto t0 = std::chrono::steady_clock::now();
                    if (view_dirty) {
                        // A view change (first frame, resize, zoom/fit/pan)
                        // invalidates the whole destination, so the whole
                        // source is re-composited exactly once.
                        rtsc::client::Rect present_rect = dirty;
                        client.graphics().RenderTo(windows[0]->surface(), dirty,
                                                   &present_rect);
                        const auto t1 = std::chrono::steady_clock::now();
                        windows[0]->PresentRect(present_rect.left,
                                                present_rect.top,
                                                present_rect.width(),
                                                present_rect.height());
                        const auto t2 = std::chrono::steady_clock::now();
                        render_ms_acc +=
                            std::chrono::duration<double, std::milli>(t1 - t0)
                                .count();
                        ++fps_render_calls;
                        present_ms_acc +=
                            std::chrono::duration<double, std::milli>(t2 - t1)
                                .count();
                    } else {
                        // batch942 H4/R5: repaint per merged dirty rectangle.
                        // Two carets 1700 px apart stay two cheap presents
                        // instead of one whole-desktop pass.
                        const std::vector<rtsc::client::Rect>& regions =
                            client.graphics().dirty_regions();
                        const auto render_one = [&](const rtsc::client::Rect& r) {
                            rtsc::client::Rect present_rect = r;
                            const auto rt0 = std::chrono::steady_clock::now();
                            client.graphics().RenderTo(windows[0]->surface(), r,
                                                       &present_rect);
                            const auto rt1 = std::chrono::steady_clock::now();
                            if (!present_rect.empty()) {
                                windows[0]->PresentRect(
                                    present_rect.left, present_rect.top,
                                    present_rect.width(),
                                    present_rect.height());
                            }
                            const auto rt2 = std::chrono::steady_clock::now();
                            render_ms_acc += std::chrono::duration<double,
                                std::milli>(rt1 - rt0).count();
                            ++fps_render_calls;
                            present_ms_acc += std::chrono::duration<double,
                                std::milli>(rt2 - rt1).count();
                        };
                        if (regions.empty()) {
                            // Compatibility: a caller that only populated the
                            // bounding box (or an old pipeline) still paints.
                            render_one(dirty);
                        } else {
                            for (const rtsc::client::Rect& r : regions) {
                                render_one(r);
                            }
                        }
                    }
                    // One publish per frame after every staged rectangle.
                    windows[0]->EndFrame();
                    last_dirty_w = dirty.width();
                    last_dirty_h = dirty.height();
                }
                client.graphics().clear_dirty();
                view_dirty = false;
                last_render = now;
                present_starve_streak = 0;
                ++renders;
                ++fps_renders;
                frame_ring.push_back(renders);
                if (frame_ring.size() > kFrameRingMax) {
                    frame_ring.erase(frame_ring.begin());
                }
                client.NoteFrame();
                // [MS-RDPRFX] 2.2.3.1: once a Frame Marker frame has been
                // presented, the client owes the server an acknowledgement for
                // that frameID. The server uses the acknowledgements to decide
                // how many frames it may keep in flight; a client that never
                // answers leaves it with no choice but to throttle the whole
                // session, which is what a user feels as a stuttering desktop.
                // One drain can complete several frames, so every pending id is
                // acknowledged, oldest first -- draining only the newest leaves
                // the server's window stuck on the ones before it.
                drain_frame_acks();
            }
        }
        // A completed frame whose pixels did not change publishes no dirty
        // rectangle (CloseFrame only publishes what accumulated, and a frame
        // carrying no surface bits accumulates nothing). Waiting for a render
        // that will never be scheduled would leave its acknowledgement owed
        // forever, and the server's window would stay full on a frame this
        // client already considers delivered. There is nothing to put on
        // screen, so `rendered on the screen` is already true.
        if (!client.graphics().dirty()) drain_frame_acks();

        ++frames;
        ++fps_frames;
        const auto now = std::chrono::steady_clock::now();
        if (now - last_fps >= std::chrono::seconds(1)) {
            const double secs =
                std::chrono::duration<double>(now - last_fps).count();
            std::printf(
                "fps: %.1f loop, %.1f rendered over %.1f s (%.1f ms/frame; "
                "render %.2f ms/call present %.2f ms/call dirty %dx%d calls %u)\n",
                fps_frames / secs, fps_renders / secs, secs,
                secs * 1000.0 / static_cast<double>(fps_frames),
                fps_render_calls > 0 ? render_ms_acc / fps_render_calls : 0.0,
                fps_render_calls > 0 ? present_ms_acc / fps_render_calls : 0.0,
                last_dirty_w, last_dirty_h, fps_render_calls);
            last_fps = now;
            fps_frames = 0;
            fps_renders = 0;
            fps_render_calls = 0;
            render_ms_acc = 0.0;
            present_ms_acc = 0.0;
        }

        // Bounded run for automation only. The default is unlimited, so a real
        // session (win32) renders until the window is closed.
        if (max_frames > 0 && frames >= static_cast<unsigned>(max_frames)) break;
        if (max_seconds > 0 &&
            std::chrono::duration_cast<std::chrono::seconds>(now - started)
                    .count() >= max_seconds) {
            break;
        }
    }

    // Surface statistics: a real session renders a non-trivial image (the
    // desktop), not a blank surface. Report non-black pixels and the number of
    // distinct colours so a run can be judged without a display. The same
    // statistics are reported for the scaled view (the window surface), which
    // verifies that scaling did not blank the image.
    {
        const auto count_non_black = [](const rtsc::ui::Surface& s) {
            const uint8_t* p = s.data();
            const size_t n = static_cast<size_t>(s.width()) * s.height();
            size_t non_black = 0;
            std::vector<uint32_t> colours;
            // Sample the WHOLE surface. The previous version pushed only the
            // first 1024 pixels (one row of a 1280-wide desktop), so a surface
            // whose first row was uniform reported 1 distinct colour even though
            // the rest of it was a full gradient. That made the only diagnostic
            // an operator has for 'is the desktop actually painted?' blind to
            // everything below row 0.
            colours.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                const uint32_t v = static_cast<uint32_t>(p[i * 4]) |
                                    (static_cast<uint32_t>(p[i * 4 + 1]) << 8) |
                                    (static_cast<uint32_t>(p[i * 4 + 2]) << 16);
                if (v != 0) ++non_black;
                colours.push_back(v);
            }
            std::sort(colours.begin(), colours.end());
            const size_t distinct = static_cast<size_t>(
                std::unique(colours.begin(), colours.end()) - colours.begin());
            return std::pair<size_t, size_t>(non_black, distinct);
        };

        const auto& s = client.surface();
        const auto remote = count_non_black(s);
        std::printf(
            "surface: %ux%u, %zu pixels, %zu non-black, %zu distinct colours\n",
            static_cast<unsigned>(s.width()), static_cast<unsigned>(s.height()),
            static_cast<size_t>(s.width()) * s.height(), remote.first,
            remote.second);
        // Dominant colour and per-quadrant fill: a solid surface (one colour)
        // means the remote app did not paint, while a varied surface means it
        // did. Sample each quadrant's centre.
        {
            const uint8_t* p = s.data();
            const int w = static_cast<int>(s.width());
            const int h = static_cast<int>(s.height());
            auto px = [&](int x, int y) -> uint32_t {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4;
                return static_cast<uint32_t>(p[i]) |
                       (static_cast<uint32_t>(p[i + 1]) << 8) |
                       (static_cast<uint32_t>(p[i + 2]) << 16);
            };
            std::printf("quadrants:");
            for (int qy = 0; qy < 2; ++qy) {
                for (int qx = 0; qx < 2; ++qx) {
                    std::printf(" %06X", px(w / 4 + qx * w / 2,
                                           h / 4 + qy * h / 2));
                }
            }
            std::printf("\n");
            // Count pixels that differ from the most common colour to see how
            // much of the surface actually varies.
            {
                const uint32_t bg = px(w / 4, h / 4);
                size_t differing = 0;
                for (int y = 0; y < h; y += 4) {
                    for (int x = 0; x < w; x += 4) {
                        if (px(x, y) != bg) ++differing;
                    }
                }
                std::printf("diff-from-bg: %zu sampled pixels\n", differing);
            }
        }
        // Black-pixel geometry: which rows/columns still hold black pixels? A
        // handful of leftover blacks at a tile boundary or in one corner is a
        // different defect from blacks spread across the surface.
        {
            const uint8_t* p = s.data();
            const size_t n =
                static_cast<size_t>(s.width()) * s.height();
            std::vector<size_t> per_row(s.height(), 0);
            size_t min_x = SIZE_MAX, max_x = 0, min_y = SIZE_MAX, max_y = 0;
            for (size_t i = 0; i < n; ++i) {
                const uint32_t v = static_cast<uint32_t>(p[i * 4]) |
                                   (static_cast<uint32_t>(p[i * 4 + 1]) << 8) |
                                   (static_cast<uint32_t>(p[i * 4 + 2]) << 16);
                if (v != 0) continue;
                const size_t y = i / s.width();
                const size_t x = i % s.width();
                ++per_row[y];
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
            size_t total = 0;
            for (size_t c : per_row) total += c;
            std::printf("black: %zu pixels, bbox x[%zu..%zu] y[%zu..%zu]\n",
                        total, min_x == SIZE_MAX ? 0 : min_x, max_x,
                        min_y == SIZE_MAX ? 0 : min_y, max_y);
            size_t shown = 0;
            for (size_t y = 0; y < per_row.size() && shown < 12; ++y) {
                if (per_row[y] == 0) continue;
                std::printf("black row %zu: %zu\n", y, per_row[y]);
                ++shown;
            }
            // Cluster analysis: a decode failure leaves isolated single pixels,
            // while black UI text forms contiguous runs. Report the run-length
            // histogram so the two can be told apart.
            {
                size_t singles = 0, runs_of_2_4 = 0, runs_of_5_plus = 0;
                for (size_t y = 0; y < s.height(); ++y) {
                    size_t run = 0;
                    for (size_t x = 0; x <= s.width(); ++x) {
                        const bool black =
                            x < s.width() &&
                            ((static_cast<uint32_t>(p[(y * s.width() + x) * 4]) |
                              (static_cast<uint32_t>(
                                   p[(y * s.width() + x) * 4 + 1])
                               << 8) |
                              (static_cast<uint32_t>(
                                   p[(y * s.width() + x) * 4 + 2])
                               << 16)) == 0);
                        if (black) {
                            ++run;
                            continue;
                        }
                        if (run == 0) continue;
                        if (run == 1) ++singles;
                        else if (run <= 4) ++runs_of_2_4;
                        else ++runs_of_5_plus;
                        run = 0;
                    }
                }
                std::printf("black runs: single=%zu 2-4=%zu 5+=%zu\n", singles,
                            runs_of_2_4, runs_of_5_plus);
            }
        }

        const auto& view = windows[0]->surface();
        const auto vt = client.graphics().view_transform(
            static_cast<int>(view.width()), static_cast<int>(view.height()));
        const auto scaled = count_non_black(view);
        // The window size is printed alongside the source so a forced viewport
        // (viewport_w/h) can be told apart from the negotiated desktop size.
        // Only the source pair used to be shown, which made "the desktop was
        // scaled to NxM" and "the window is NxM" read identically.
        std::printf(
            "view: %ux%u -> %dx%d at (%d,%d), scale %.3f (%s), window %ux%u, "
            "%zu non-black\n",
            static_cast<unsigned>(s.width()), static_cast<unsigned>(s.height()),
            vt.width, vt.height, vt.x, vt.y, vt.scale,
            zs.fit ? "fit" : "zoom",
            static_cast<unsigned>(view.width()),
            static_cast<unsigned>(view.height()), scaled.first);

        // batch455: PDU rejection triage. Without this line the three counters
        // exist but no operator can see them, so a malformed/desynchronised
        // stream is indistinguishable from a server that sends nothing.
        // batch540: the text is FormatPduLine (unit-tested); success/failure lanes
        // stay separate so a framing bug cannot hide behind a codec error.
        std::printf("%s\n", rtsc::gui::FormatPduLine(
                                 {client.fastpath_pdu_count(),
                                  client.fastpath_update_count(),
                                  client.fastpath_parse_fail_count(),
                                  client.fastpath_reassembly_fail_count(),
                                  client.slowpath_pdu_count(),
                                  client.slowpath_update_count(),
                                  client.slowpath_parse_fail_count(),
                                  client.slowpath_nongraphics_count(),
                                  static_cast<unsigned long long>(
                                      client.graphics_applied_ops())})
                                 .c_str());
        // batch462: update-level triage. Client counts PDU successes and applied
        // operations; these separate "a malformed update was rejected" from "the
        // remote desktop really is static" -- both previously looked identical.
        // batch540: the text is FormatGraphicsUpdateLine (unit-tested).
        std::printf(
            "%s\n",
            rtsc::gui::FormatGraphicsUpdateLine(
                {static_cast<unsigned long long>(
                     client.graphics().bitmap_update_count()),
                 static_cast<unsigned long long>(
                     client.graphics().bitmap_reject_count()),
                 static_cast<unsigned long long>(
                     client.graphics().orders_update_count()),
                 static_cast<unsigned long long>(
                     client.graphics().orders_parse_fail_count()),
                 static_cast<unsigned long long>(
                     client.graphics().palette_update_count()),
                 static_cast<unsigned long long>(
                     client.graphics().palette_reject_count()),
                 static_cast<unsigned long long>(
                     client.graphics().pointer_update_count()),
static_cast<unsigned long long>(
                       client.graphics().pointer_decode_fail_count()),
                   // batch794: unimplemented order variants. Non-zero means a
                   // block the server redrew never reached the surface (stale).
                   static_cast<unsigned long long>(
                       client.graphics().unsupported_order_count()),
                   // batch559: SURFCMDS commands the parser or a decoder
                   // rejected -- the signal that a server switched to a codec
                   // the client never advertised.
                   static_cast<unsigned long long>(
                       client.graphics().surface_command_reject_count())})
                .c_str());

        // Lossless check: in the default 1:1 view the window surface must be a
        // byte-for-byte copy of the remote surface (no scaling loss).
        if (!zs.fit && zs.zoom == 1.0 &&
            vt.width == static_cast<int>(s.width()) &&
            vt.height == static_cast<int>(s.height()) && vt.x == 0 && vt.y == 0) {
            const bool identical = view.size() == s.size() &&
                                   std::memcmp(view.data(), s.data(), view.size()) == 0;
            std::printf("lossless 1:1: %s (%zu bytes compared)\n",
                        identical ? "bit-exact" : "MISMATCH", view.size());
        }
    }

    std::printf("virtual channel chunks: rdpdr=%u cliprdr=%u rail=%u\n", vc_rdpdr,
                 vc_cliprdr, vc_rail);
    // batch460: rdpdr I/O triage. A session where every printer control got an
    // empty SUCCESS (the normal XPS capability probe) previously looked identical
    // to one where the request was refused, because control_count_ lumped
    // printer/serial/unknown together.
    // batch536: the text is FormatRdpdrIoDiagLine (unit-tested).
    std::printf("%s\n", rtsc::gui::FormatRdpdrIoDiagLine(
                             {rdpdr.create_count(), rdpdr.read_count(),
                              rdpdr.write_count(), rdpdr.close_count(),
                              rdpdr.query_directory_count(),
                              rdpdr.query_volume_count(),
                              rdpdr.query_information_count(),
                              rdpdr.set_information_count(),
                              rdpdr.notify_change_count(),
                              rdpdr.lock_control_count(), rdpdr.control_count(),
                              rdpdr.printer_control_count(),
                              rdpdr.serial_control_count(),
                              rdpdr.unknown_control_count(),
                              rdpdr.printer_io_count(),
                              rdpdr.open_printer_count(),
                              rdpdr.serial_io_count(),
                              rdpdr.open_serial_count(),
                              rdpdr.smartcard_count(),
                              rdpdr.reassembly_fail_count(),
                              // batch536: fail-closed paths (smart card rejects,
                              // devices with an unroutable local_root).
                              rdpdr.smartcard_reject_count(),
                              rdpdr.device_root_invalid_count(),
                              // batch756: open drive file handles.
                              rdpdr.open_file_count()})
                             .c_str());
    // batch530: device-announce triage. server_capability==0 after a session
    // means the server never sent its RDPDR capability set (the client would
    // then be guessing the device list); a non-zero announce/name count with a
    // zero device list means the server announced devices it never named.
    // batch538: the text is FormatRdpdrAnnounceLine (unit-tested).
    std::printf("%s\n", rtsc::gui::FormatRdpdrAnnounceLine(
                             {rdpdr.server_capability_count(),
                              rdpdr.client_announce_count(),
                              rdpdr.client_name_count(), rdpdr.set_volume_count(),
                              rdpdr.query_volume_count(),
                              // batch543: the device-announce handshake lane;
                              // each step had no host consumer.
                              rdpdr.server_announce_count(),
                              rdpdr.client_capability_count(),
                              rdpdr.device_list_announce_count(),
                              rdpdr.device_reply_count(),
                              rdpdr.device_remove_count()})
                             .c_str());
    // DVC/RDPGFX diagnostics (鎵?77): distinguishes "DVC caps exchange never
    // completed" (caps_response=0 and not ready) from "caps OK but the
    // Graphics channel was never created" (create_rsp=0) from "channel open
    // but caps confirm missing" (confirm=0), so a black surface has a named
    // breakpoint instead of a guess.
    // batch541: the text is FormatDvcDiagLine (unit-tested).
    std::printf("%s\n", rtsc::gui::FormatDvcDiagLine(
                             {drdynvc != nullptr && drdynvc->ready(),
                              drdynvc ? drdynvc->caps_request_count() : 0u,
                              drdynvc ? drdynvc->caps_response_count() : 0u,
                              drdynvc ? drdynvc->create_request_count() : 0u,
                              drdynvc ? drdynvc->create_response_count() : 0u,
                              drdynvc ? drdynvc->pending_channels() : 0,
                              rdpgfx && rdpgfx->channel_opened(),
                              rdpgfx && rdpgfx->ready(),
                              rdpgfx ? rdpgfx->advertise_count() : 0u,
                              rdpgfx ? rdpgfx->confirm_count() : 0u,
                              // batch761: negotiated protocol version.
                          drdynvc ? drdynvc->negotiated_version() : 0u})
                             .c_str());
    // batch461: static-channel framing errors. A desynchronised chunk stream
    // (second FIRST, changed declared length, LAST with a mismatched payload
    // sum) silently dropped every DVC message before this counter existed.
    // batch541: the text is FormatDvcFailureLine (unit-tested).
    std::printf("%s\n", rtsc::gui::FormatDvcFailureLine(
                             {drdynvc ? drdynvc->reassembly_fail_count() : 0u,
                              drdynvc ? drdynvc->compressed_data_count() : 0u,
                              drdynvc ? drdynvc->compressed_failure_count()
                                      : 0u,
                              // batch530: a CloseChannel for an id this client
                              // never opened (or already closed). Non-zero means
                              // the server drives a channel state that differs
                              // from ours.
                              drdynvc ? drdynvc->refused_data_count() : 0u,
                              drdynvc ? drdynvc->refused_close_count() : 0u})
                             .c_str());
    // DVC channel creation initiated BY THE SERVER ([MS-RDPEDYC] 2.2.2.1):
    // the server names the channel and asks the client to open it. If the
    // server wants a Graphics DVC and no client listener accepts the name,
    // the count is non-zero and the channel never opens (鎵?78: the
    // RdpGfxClient must accept "Microsoft::Windows::RDS::Graphics").
    std::printf("%s\n", rtsc::gui::FormatServerCreateLine(
                             drdynvc ? drdynvc->server_create_count() : 0u)
                             .c_str());
    // RDPGFX confirm triage (鎵?78): distinguishes "no channel data arrived
    // at all" (channel_data=0, a transport drop) from "data arrived but the
    // server's CAPS_CONFIRM was malformed or an unknown cap version"
    // (parse_fail>0, channel_data>0) from "confirmed but no graphics yet"
    // (confirm>0).
    // batch535: the line text is FormatRdpgfxDiagLine so the exact
    // operator-visible fields are unit-tested (see tests/test_diag_format.cpp).
    std::printf("%s\n", rtsc::gui::FormatRdpgfxDiagLine(
                             {(rdpgfx ? rdpgfx->channel_data_count() : 0u),
                              (rdpgfx ? rdpgfx->confirm_parse_fail_count() : 0u),
                              ((rdpgfx && rdpgfx->ready()) ? 1 : 0),
                              (rdpgfx ? rdpgfx->caps().version : 0u),
                              (rdpgfx ? rdpgfx->total_frames_decoded() : 0u),
                              // Frame Acknowledge ([MS-RDPEGFX] 2.2.2.9). Non-zero
                              // means the server is acknowledging client-requested
                              // frame ids; zero with frames_decoded>0 is expected
                              // for a server that never sets FRAME_ACKNOWLEDGE.
                              (rdpgfx ? rdpgfx->frame_acknowledge_count() : 0u),
                              // Cache Import Offer (2.2.2.14) and the separate QoE
                              // timestamp ack (2.2.2.10).
                              (rdpgfx ? rdpgfx->cache_import_offer_count() : 0u),
                              // batch665: CACHE_IMPORT_REPLY received ([MS-RDPEGFX]
                              // 2.2.2.15). Pairs with the offer above: an offer with
                              // zero replies means the server ignored the request.
                              (rdpgfx ? rdpgfx->cache_import_reply_count() : 0u),
                             (rdpgfx ? rdpgfx->qoe_frame_acknowledge_count()
                                      : 0u),
                             // batch551: Surface to Window Mapping ADM entries
                             // ([MS-RDPEGFX] 3.3.1.15). The callbacks above
                             // already forward the PDUs into Graphics; this is
                             // the only operator-visible proof they landed.
                               client.graphics().window_mapping_count(),
                               // batch557: AVC access units the H.264 decoder
                               // rejected (I/IDR only). Non-zero means the
                               // server switched to P/B frames and the picture
                               // is frozen while every other counter looks fine.
static_cast<size_t>(
                                  client.graphics().avc_decode_fail_count()),
                              // batch728: RDP_SEGMENTED_DATA structures the bulk
                              // decompressor rejected ([MS-RDPEGFX] 2.1).
                              // Non-zero with confirm_parse_fail=0 means the wire
                              // framing/segment history is corrupt, not that the
                              // server's capability set was unacceptable.
                              (rdpgfx ? rdpgfx->segmented_decode_fail_count()
                                      : 0u),
                              // batch743: graphics PDUs this client subscribed to but
                              // could not decode. Non-zero with both fail counters
                              // above at zero means the peer sent an RDPGFX payload
                              // whose declared length disagrees with its body.
                              (rdpgfx ? rdpgfx->pdu_parse_fail_count() : 0u),
                              // batch748: RDPGFX headers that could not be identified at all.
                              // Non-zero with every other fail counter at zero means the peer's
                              // message framing broke before any PDU could be dispatched.
                              (rdpgfx ? rdpgfx->header_parse_fail_count() : 0u),
                              // batch759: MAP_SURFACE_TO_OUTPUT mapping.
                              static_cast<unsigned>(client.graphics().output_surface_id()),
                              client.graphics().output_origin_x(),
                              client.graphics().output_origin_y(),
                              client.graphics().output_target_width(),
                              client.graphics().output_target_height()})
                             .c_str());
    // batch531: Display Control (monitors layout). layout_count counts the
    // server's layout PDUs; a non-zero value with an unchanged surface means the
    // server redrew monitors but this client did not re-lay out.
    if (disp_client != nullptr) {
        std::printf("%s\n", rtsc::gui::FormatDisplayControlLine(
                             disp_client->layout_count())
                             .c_str());
    }
    // batch532: RD Gateway transport diagnostics. auth_retry>0 means the gateway
    // challenged more than once (the NTLM/Basic leg sequence); in_retry counts
    // inbound-side waits; frame_backlog_reject>0 means the decoded-frame queue
    // batch795: licensing runs before the session can go active, so its phase
    // is the first thing an operator needs when a session never comes up. A
    // null state means the machine was never created (the connection never
    // reached Client Info).
    {
        const rtsc::proto::LicenseState* ls =
            client.driver().licensing_state();
        if (ls != nullptr) {
            std::printf("%s\n", rtsc::gui::FormatLicenseLine(
                                 {ls->phase, ls->error_code, ls->error})
                                     .c_str());
        }
    }
    // hit its cap and dropped frames under load.
    if (gw_transport != nullptr) {
        // batch762: the text is FormatGatewayLine (unit-tested).
        std::printf("%s\n",
                    rtsc::gui::FormatGatewayLine(
                        {gw_transport->auth_retry_count(),
                         gw_transport->in_retry_count(),
                         gw_transport->frame_backlog_reject_count(),
                         gw_transport->upgraded() ? true : false,
                         gw_transport->hresult()})
                        .c_str());
    }
#if defined(_WIN32)
    // batch536: the text is FormatRdpusbDiagLine (unit-tested). USB redirection
    // is opt-in (RTSC_REDIRECT_USB), so every count here is zero unless that
    // gate was set; a non-zero urb_no_ack / ioctl_overflow with a ready channel
    // is the signal that the URBDRC lane is dropping work.
    std::printf("%s\n", rtsc::gui::FormatRdpusbDiagLine(
{rdpusb != nullptr
                                   ? (rdpusb->device_count() > 0
                                          ? (rdpusb->ready() ? "ready"
                                                             : "not-ready")
                                          : "not-started")
                                   : "off",
                              usb_devices_added_count, usb_devices_skipped,
                              rdpusb ? rdpusb->channel_created_count() : 0u,
                              rdpusb ? rdpusb->add_virtual_channel_count() : 0u,
                              rdpusb ? rdpusb->add_device_count() : 0u,
                              rdpusb ? rdpusb->transfer_in_count() : 0u,
                              rdpusb ? rdpusb->transfer_out_count() : 0u,
                              rdpusb ? rdpusb->urb_completion_count() : 0u,
                              rdpusb ? rdpusb->no_ack_urb_count() : 0u,
                              rdpusb ? rdpusb->io_control_count() : 0u,
                              rdpusb ? rdpusb->io_control_completion_count()
                                     : 0u,
                              rdpusb ? rdpusb->io_control_overflow_count() : 0u,
                              rdpusb ? rdpusb->retract_device_count() : 0u,
                              // batch758: live attached set.
                              rdpusb ? rdpusb->device_count() : 0u})
                             .c_str());
#endif
    std::printf("%s\n", rtsc::gui::FormatApplicationSendLine(
                             {input_sends, channel_sends})
                             .c_str());
    // batch526: capability-gated input drops. Without this line the three
    // counters exist but no operator can see them, so a server that did not
    // advertise INPUT_FLAG_MOUSE_RELATIVE / _MOUSEX / _MOUSE_HWHEEL looks
    // identical to one where the user simply never moved the mouse.
    // batch538: the text is FormatInputGateLine (unit-tested); dropped_wheel_units
    // is a separate lane from the hwheel gate (see the struct comment).
    std::printf("%s\n", rtsc::gui::FormatInputGateLine(
                             {client.dropped_hwheel_count(),
                              client.dropped_relative_mouse_count(),
                              client.dropped_extended_button_count(),
                              client.dropped_wheel_units_count()})
                             .c_str());
    // batch539: Unicode events are gated on INPUT_FLAG_UNICODE ([MS-RDPBCGR]
    // 2.2.7.1.6), the one input lane that had no drop counter.
    std::printf("%s\n", rtsc::gui::FormatUnicodeGateLine(
                             client.dropped_unicode_event_count())
                             .c_str());
    // Data-plane triage (鎵?76): three mutually-exclusive root-cause lanes for
    // a blank surface. Zero fast/slow/rdpgfx PDUs after active means the server
    // sent no graphics (capability gap or a server-side idle desktop). Non-zero
    // PDUs but zero landed ops means the updates were parsed but applied
    // nothing (dispatch/codec gap). Non-zero landed ops with zero renders means
    // the dirty-region gate never re-presented (render-gate gap).
    // batch538: the text is FormatDataPlaneLine (unit-tested).
    std::printf("%s\n", rtsc::gui::FormatDataPlaneLine(
                             {client.fastpath_pdu_count(),
                              client.fastpath_update_count(),
                              client.slowpath_pdu_count(),
                              client.slowpath_update_count(),
                              rdpgfx_landed_ops,
                              static_cast<unsigned long long>(
                                  client.graphics_applied_ops()),
                              renders})
                             .c_str());
    // Outbound channel-PDU triage (鎵?77): user_channel==0 after active means
    // the attach-user/join exchange never completed and every static VC PDU is
    // dropped before TLS (wire_empty). A non-zero wire_empty with wire_ok==0
    // points at the security layer; write_failed means the TLS write itself
    // failed.
    // batch538: the text is FormatOutboundChannelLine (unit-tested); unrouted
    // counts inbound data on a channel id with no handler.
    std::printf("%s\n", rtsc::gui::FormatOutboundChannelLine(
                             {client.driver().user_channel_id(),
                              client.channel_wire_empty_count(),
                              client.channel_write_failed_count(),
                              client.channel_write_ok_count(),
                              client.driver().unrouted_channel_count()})
                             .c_str());
    // batch536: the text is FormatRailDiagLine (unit-tested); appid_resp_ex is
    // [MS-RDPERP] 2.2.2.8.2, the RemoteApp process image name.
    std::printf("%s\n", rtsc::gui::FormatRailDiagLine(
                             {client.rail().pdu_count(),
                              client.rail().window_move_count(),
                              client.rail().minmax_info_count(),
                              client.rail().taskbar_count(),
                              client.rail().langbar_count(),
                              client.rail().exec_count(),
                              client.rail().exec_result_count(),
                              client.rail().get_app_id_req_count(),
                              client.rail().get_app_id_resp_count(),
                              client.rail().get_app_id_resp_ex_count(),
                              // batch542: server-sent order counters that had no
                              // host consumer (handshake/syscommand/sysmenu).
                              client.rail().handshake_count(),
                              client.rail().handshake_ex_count(),
                              // batch543: ClientStatus order had no consumer.
                              client.rail().client_status_count(),
                              client.rail().syscommand_count(),
                              client.rail().sysmenu_count(),
                              client.rail().incomplete_message_count(),
                              client.rail().send_count(),
                              // batch760: the extended ApplicationId window id.
                              client.rail().has_app_id_ex() ? true : false,
                              client.rail().app_id_ex_window()})
                             .c_str());
    if (client.rail().has_app_id()) {
        std::printf("rail: appid window=%u appid=%s\n",
                    static_cast<unsigned>(client.rail().app_id_window()),
                    "received");
    }
    if (client.rail().has_exec_result()) {
        std::printf("rail: exec_result=%u raw=%u\n",
                    static_cast<unsigned>(client.rail().exec_result().exec_result),
                    static_cast<unsigned>(client.rail().exec_result().raw_result));
    }
    // batch540: the text is FormatClipboardSummaryLine (unit-tested).
    std::printf(
        "%s\n",
        rtsc::gui::FormatClipboardSummaryLine(
            {cliprdr.long_format_names(),
             cliprdr.remote_formats().size(), cliprdr.clip_caps_count(),
             cliprdr.server_caps_count(), cliprdr.remote_format_list_count(),
             cliprdr.local_format_list_count(),
             cliprdr.format_list_response_count(),
             cliprdr.format_list_response_received_count(),
             cliprdr.last_format_list_response_ok(),
             cliprdr.format_data_request_count(),
             cliprdr.format_data_response_sent_count(),
             cliprdr.format_data_response_count(),
             cliprdr.remote_file_list_received(),
             cliprdr.transfer_timeout_count(), cliprdr.max_download_rejected_count(),
             cliprdr.format_request_timeout_count(),
             // Remote copy that could not be applied locally: the paste
             // returns the previous clipboard, so this is the only trace.
             cliprdr.local_apply_fail_count(), cliprdr.temp_directory(),
             cliprdr.lock_clipdata_count(), cliprdr.unlock_clipdata_count()})
            .c_str());
    // batch531: clipboard rejection triage. A non-zero malformed_pdu means the
    // server sent a CLIPRDR PDU this client could not parse (the transfer then
    // silently stops); monitor_ready>0 after an active session means the server
    // redrew monitors; temp_directory>0 with no file transfer is benign.
    // batch535: the line text is FormatClipboardRejectLine so the exact
    // operator-visible fields are unit-tested (see tests/test_diag_format.cpp).
    std::printf("%s\n", rtsc::gui::FormatClipboardRejectLine(
                             {cliprdr.malformed_pdu_count(),
                              cliprdr.monitor_ready_count(),
                              cliprdr.temp_directory_sent_count(),
                              client.graphics().deleted_encoding_context_count(),
                              // Inbound-side clipboard PDUs ([MS-RDPECLIP]
                              // 2.2.1.3 / 2.2.4.2): a server that stops after
                              // capability exchange leaves both at zero, which
                              // is indistinguishable from a stall without them.
cliprdr.monitor_ready_received_count(),
                               cliprdr.temp_directory_count(),
                               // batch755: the file-clip half. The client counts
                               // these but had no operator-visible lane, so a
                               // server that never answered a File Contents
                               // Request looked like one that never asked.
                               cliprdr.file_contents_request_sent(),
                               cliprdr.file_contents_request_received(),
                               cliprdr.file_contents_request_rejected(),
                               cliprdr.file_contents_response_sent(),
                               cliprdr.file_contents_response_received()})
                              .c_str());
    const auto& audio_format = rdpsnd.selected_format();
    // batch538: the text is FormatAudioLine (unit-tested).
    std::printf("%s\n", rtsc::gui::FormatAudioLine(
                             {rdpsnd.server_formats_count(),
                              rdpsnd.client_formats_count(),
                              rdpsnd.quality_mode_count(), rdpsnd.wave2_count(),
                              rdpsnd.wave_confirm_count(),
                              rdpsnd.training_confirm_count(),
                              rdpsnd.close_count(), rdpsnd.bytes_played(),
                              rdpsnd.audio_received()})
                             .c_str());
    // batch529: audio reject/timeout triage. A server that offers formats this
    // client cannot use, or that rejects wave PDUs, looks identical to "no audio"
    // without these counters.
    // batch538: the text is FormatAudioRejectLine (unit-tested).
    std::printf("%s\n",
                rtsc::gui::FormatAudioRejectLine(
                    {rdpsnd.format_reject_count(), rdpsnd.wave_reject_count(),
                     // batch749: PDUs the handler could not parse at all.
                     rdpsnd.malformed_pdu_count()})
                    .c_str());
    std::printf(
        "audio: backend %s, server version %u, selected format %u Hz %u ch "
        "%u-bit PCM\n",
        audio_sink->ok() ? "ok" : "unavailable",
        static_cast<unsigned>(rdpsnd.server_version()),
        static_cast<unsigned>(audio_format.samples_per_sec),
        static_cast<unsigned>(audio_format.channels),
        static_cast<unsigned>(audio_format.bits_per_sample));
    // batch499: persist the bitmap cache before the summary so the next
    // connection can advertise these keys and skip re-downloading them.
    if (!client.SavePersistentBitmapCache()) {
        std::printf("bitmap_cache: save failed or no directory configured\n");
    } else {
        std::printf("bitmap_cache: saved to %s\n",
                    client.driver().bitmap_cache_dir().c_str());
    }
    // --record-microphone: say where the capture went. The recorder arms its
    // file on the negotiated format, so the GUI only learns the outcome here;
    // without this line the operator had no idea whether anything was
    // recorded, or that the file could not be opened at all.
    if (record_microphone) {
        const rtsc::channel::RdpeiClient* input = client.audio_input();
        const std::string recorded =
            input != nullptr ? input->recording_path() : std::string();
        if (!recorded.empty()) {
            // Include the payload size: an opened-but-silent capture and a
            // healthy one both leave a file behind, so the path alone cannot
            // tell them apart.
            std::printf("audio-input: microphone recording saved to %s "
                        "(%llu bytes of PCM)\n",
                        recorded.c_str(),
                        static_cast<unsigned long long>(
                            recorder != nullptr ? recorder->data_bytes() : 0));
        } else {
            std::printf("audio-input: microphone recording was requested but "
                        "no file was written (capture never started or the "
                        "file could not be opened)\n");
        }
    }
    // Microphone triage: without these two counters a silent microphone looks
    // exactly like a server that sends no SNDIN_DATA, so the operator cannot
    // tell "the remote is mute" from "our capture never produced a block".
    if (const rtsc::channel::RdpeiClient* input = client.audio_input()) {
        std::printf("audio-input: %u data blocks, %zu capture bytes\n",
                    input->data_incoming_count(), input->bytes_captured());
    }

    std::printf("rtsc_gui: %u loop frames, %u rendered (%.1f fps loop)\n", frames,
                renders,
                static_cast<double>(frames) /
                    std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - started)
                        .count());
    return 0;
}
