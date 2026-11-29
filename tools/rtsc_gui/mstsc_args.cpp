// mstsc-compatible command-line parsing helpers.

#include "mstsc_args.h"

#include <cstddef>

namespace rtsc::gui {
namespace {

bool HostHasForbiddenByte(const std::string& host) {
    for (char c : host) {
        // CR/LF would smuggle a header break; NUL and space are never valid in
        // a host and would be rejected by the connect path anyway.
        if (c == '\r' || c == '\n' || c == '\0' || c == ' ') return true;
    }
    return false;
}

bool ParsePort(const std::string& value, uint16_t& out) {
    if (value.empty() || value.size() > 5) return false;
    uint32_t port = 0;
    for (char c : value) {
        if (c < '0' || c > '9') return false;
        port = port * 10 + static_cast<uint32_t>(c - '0');
    }
    if (port == 0 || port > 65535) return false;
    out = static_cast<uint16_t>(port);
    return true;
}

}  // namespace

CliSpecial ClassifyCliSpecial(const std::string& arg) {
    if (arg == "--help" || arg == "-h" || arg == "/?") {
        return CliSpecial::kHelp;
    }
    if (arg == "--version" || arg == "-V") {
        return CliSpecial::kVersion;
    }
    return CliSpecial::kNone;
}

bool ParseMstscEndpoint(const std::string& value, MstscEndpoint& out) {
    if (value.empty()) return false;

    std::string host;
    std::string port_text;
    if (value.front() == '[') {
        const size_t close = value.find(']');
        if (close == std::string::npos || close == 1) return false;
        host = value.substr(1, close - 1);
        const std::string rest = value.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':' || rest.size() == 1) return false;
            port_text = rest.substr(1);
        }
    } else {
        size_t colon_count = 0;
        for (char c : value) {
            if (c == ':') ++colon_count;
        }
        if (colon_count == 1) {
            const size_t colon = value.find(':');
            host = value.substr(0, colon);
            port_text = value.substr(colon + 1);
            if (port_text.empty()) return false;
        } else {
            // Zero colons: host only. Two or more: a bare IPv6 literal.
            host = value;
        }
    }

    if (host.empty() || HostHasForbiddenByte(host)) return false;

    MstscEndpoint endpoint;
    endpoint.host = host;
    if (!port_text.empty() && !ParsePort(port_text, endpoint.port)) {
        return false;
    }
    out = endpoint;
    return true;
}

bool ParseMstscDimension(const std::string& value, uint16_t& out) {
    if (value.empty() || value.size() > 5) return false;
    uint32_t v = 0;
    for (char c : value) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<uint32_t>(c - '0');
    }
    if (v == 0 || v > 65535) return false;
    out = static_cast<uint16_t>(v);
    return true;
}

bool ResolveEndpoint(const std::string& explicit_host, uint16_t explicit_port,
                     const std::string& rdp_full_address,
                     MstscEndpoint& out) {
    if (!explicit_host.empty()) {
        out.host = explicit_host;
        out.port = explicit_port != 0 ? explicit_port : 3389;
        return true;
    }
    if (rdp_full_address.empty()) return false;
    return ParseMstscEndpoint(rdp_full_address, out);
}

std::string FormatFullAddress(const std::string& host, uint16_t port) {
    std::string out;
    const bool already_bracketed =
        host.size() >= 2 && host.front() == '[' && host.back() == ']';
    if (!already_bracketed && host.find(':') != std::string::npos) {
        out = "[" + host + "]";
    } else {
        out = host;
    }
    if (port != 3389) {
        out += ":";
        out += std::to_string(port);
    }
    return out;
}

std::vector<std::string> BuildStaticChannelNames(bool rail_mode,
                                                 bool dynamic_channels,
                                                 bool clipboard_redirect,
                                                 bool audio_redirect,
                                                 bool graphics,
                                                 bool microphone_redirect,
                                                 bool camera_redirect) {
    std::vector<std::string> channels = {"rdpdr"};
    if (clipboard_redirect) channels.push_back("cliprdr");
    if (audio_redirect) channels.push_back("rdpsnd");
    if (rail_mode) channels.push_back("rail");
    // The Graphics Pipeline Extension ([MS-RDPEGFX] 1.5.1) rides on drdynvc:
    // a client that supports RDPGFX must advertise the drdynvc static channel
    // so the server can create the "Microsoft::Windows::RDS::Graphics"
    // dynamic channel. Without it the server sends no RDPGFX traffic at all.
    // RDPEAI microphone redirection rides the same transport for the same
    // reason: no advertised channel means no server-initiated AUDIO_INPUT. A
    // camera is another independent consumer (URBDRC device redirection), so
    // --camera alone must advertise and instantiate the transport too.
    if (dynamic_channels || graphics || microphone_redirect || camera_redirect)
        channels.push_back("drdynvc");
    return channels;
}

bool NeedsDynamicChannelTransport(bool usb_gate, bool disp_enabled,
                                  bool graphics,
                                  bool microphone_redirect,
                                  bool camera_redirect) {
    // Mirrors BuildStaticChannelNames' drdynvc entry: the transport (and its
    // consumers: RdpGfxClient, the RDPEAI audio-input handler and the URBDRC
    // USB device redirection a camera rides on) exists exactly when the channel
    // name was advertised, so an advertised drdynvc channel always has a
    // consumer.
    return usb_gate || disp_enabled || graphics || microphone_redirect ||
           camera_redirect;
}

rtsc::ui::WinKeyMode KeyboardHookToWinKeyMode(int keyboard_hook) {
    switch (keyboard_hook) {
        case 0:
            return rtsc::ui::WinKeyMode::kLocal;
        case 1:
            return rtsc::ui::WinKeyMode::kRemote;
        case 2:
            return rtsc::ui::WinKeyMode::kFullscreenOnly;
        case 3:
            // "local only in full screen": the three UI modes cannot express
            // "local except fullscreen", so keep the Windows key local.
            return rtsc::ui::WinKeyMode::kLocal;
        default:
            // mstsc's keyboardhook default is 2 ("Apply Windows key combinations
            // on the remote computer" only while full screen). The previous
            // kRemote here made a plain CLI connection steal the local Win key
            // in windowed mode, unlike mstsc.
            return rtsc::ui::WinKeyMode::kFullscreenOnly;
    }
}

bool ParseToggleValue(const std::string& value, bool& out) {
    if (value == "true") {
        out = true;
        return true;
    }
    if (value == "false") {
        out = false;
        return true;
    }
    return false;
}

int ParseDialogToggle(const std::string& value) {
    if (value == "1") return 1;
    if (value == "0") return 2;
    return 0;
}

std::vector<std::string> ConnectionRequestToArgs(const ConnectionRequest& req) {
    std::vector<std::string> args;
    args.reserve(12);
    args.push_back(req.host);
    args.push_back(std::to_string(req.port));
    args.push_back(req.domain);
    args.push_back(req.user);
    args.push_back(req.password);
    // Width/height: 0 means "let the server pick" (the command-line parser's
    // own default), so they are only emitted when the dialog set them.
    if (req.width != 0 && req.height != 0) {
        args.push_back(std::to_string(req.width));
        args.push_back(std::to_string(req.height));
    }
    if (req.color_bpp != 32) {
        args.push_back("--bpp");
        args.push_back(std::to_string(req.color_bpp));
    }
    // Local resources: an explicit dialog choice becomes the matching
    // --flag / --no-flag switch so the front-end parser applies exactly what
    // was ticked; 0 (unset) emits nothing and keeps the historical default.
    if (req.clipboard == 1) {
        args.push_back("--clipboard=true");
    } else if (req.clipboard == 2) {
        args.push_back("--no-clipboard");
    }
    if (req.audio == 1) {
        args.push_back("--audio=true");
    } else if (req.audio == 2) {
        args.push_back("--no-audio");
    }
    if (req.microphone == 1) {
        args.push_back("--microphone=true");
    } else if (req.microphone == 2) {
        args.push_back("--no-microphone");
    }
    if (req.camera == 1) {
        args.push_back("--camera=true");
    } else if (req.camera == 2) {
        args.push_back("--no-camera");
    }
    // Drives / COM ports / printers. "on" for drives uses the wildcard so
    // the dialog needs no per-letter picker; the explicit off forms exist so
    // an untick beats both the environment and the .rdp file.
    if (req.drives == 1) {
        args.push_back("--drives=ALL");
    } else if (req.drives == 2) {
        args.push_back("--no-drives");
    }
    if (req.com_ports == 1) {
        args.push_back("--redirect-com");
    } else if (req.com_ports == 2) {
        args.push_back("--no-redirect-com");
    }
    if (req.printers == 1) {
        args.push_back("--redirect-printers");
    } else if (req.printers == 2) {
        args.push_back("--no-redirect-printers");
    }
    // USB: the dialog emits either an explicit whitelist or an explicit off
    // so it beats the environment variable and the .rdp file in both
    // directions. An unset code emits nothing and keeps the historical gate.
    if (req.usb == 1 && !req.usb_spec.empty()) {
        args.push_back("--usb-spec=" + req.usb_spec);
    } else if (req.usb == 1) {
        args.push_back("--usb-spec=ALL");
    } else if (req.usb == 2) {
        args.push_back("--no-usb");
    }
    if (req.tls_insecure) args.push_back("--tls-insecure");
    return args;
}

bool ApplyDialogToggle(int dialog_code, bool current) {
    if (dialog_code == 1) return true;
    if (dialog_code == 2) return false;
    return current;
}

LocalResourceMerge MergeDialogLocalResources(int drives_code, int com_code,
                                             int printers_code,
                                             const std::string& current_drive_spec,
                                             bool current_com,
                                             bool current_printers) {
    LocalResourceMerge merged;
    // Unset keeps whatever CLI/env/.rdp already decided; an explicit on uses
    // the wildcard because the dialog has no per-letter picker; an explicit
    // off clears the spec so no drive is announced.
    merged.drive_spec = drives_code == 1
                            ? std::string("ALL")
                            : (drives_code == 2 ? std::string()
                                                : current_drive_spec);
    merged.com_ports = ApplyDialogToggle(com_code, current_com);
    merged.printers = ApplyDialogToggle(printers_code, current_printers);
    return merged;
}


std::string MissingResourcesNote(bool audio_missing, bool serial_missing,
                                bool printers_missing, bool usb_missing,
                                bool drives_missing, bool usb_none_matched) {
    std::string note;
    if (audio_missing)
        note += "audio: no playback device; the session runs silently\n";
    if (serial_missing)
        note += "serial: redirection requested but no COM port was found\n";
    if (printers_missing)
        note += "printers: redirection requested but no printer was found\n";
    if (usb_missing)
        note += "usb: redirection requested but no URBDRC channel was available\n";
    if (drives_missing)
        note += "drives: redirection requested but no matching drive was found\n";
    if (usb_none_matched)
        note += "usb: redirection requested but no device matched the filter\n";
    return note;
}

}  // namespace rtsc::gui
