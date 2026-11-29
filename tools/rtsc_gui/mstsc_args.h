// mstsc-compatible command-line parsing helpers.
//
// These are pure functions so the compatibility rules can be unit tested
// without starting a session: the GUI itself is not linkable in tests.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "rtsc/ui/window.h"

namespace rtsc::gui {

// Switches that must be handled before any connection attempt.
enum class CliSpecial { kNone, kHelp, kVersion };

// Classifies --help/-h//? and --version/-V. Exact matches only: /h:1080 and
// /v:host must not be mistaken for help/version.
CliSpecial ClassifyCliSpecial(const std::string& arg);

struct MstscEndpoint {
    std::string host;
    uint16_t port = 3389;
};

// Parses the value of "/v:". Accepts "host", "host:port" and "[ipv6]:port".
// A bare IPv6 literal (two or more colons, no brackets) is treated as a host
// with the default port. Returns false for an empty host, a port outside
// 1..65535, trailing junk, or CR/LF/NUL/space in the host.
bool ParseMstscEndpoint(const std::string& value, MstscEndpoint& out);

// Parses the value of "/w:" or "/h:": decimal digits only, 1..65535.
bool ParseMstscDimension(const std::string& value, uint16_t& out);

// Resolves the connection endpoint with the mstsc precedence: an explicit
// host (positional or /v:) wins, then the .rdp "full address", then nothing.
// `explicit_port == 0` means "not given" and falls back to 3389. Returns false
// when no source yields a valid host.
bool ResolveEndpoint(const std::string& explicit_host, uint16_t explicit_port,
                     const std::string& rdp_full_address,
                     MstscEndpoint& out);

// Formats an endpoint as an .rdp "full address": a bare IPv6 host is
// bracketed and the default port (3389) is omitted.
std::string FormatFullAddress(const std::string& host, uint16_t port);

// Builds the static virtual channel name list for a desktop session:
// "rdpdr" always, "cliprdr" unless clipboard redirection is off, "rdpsnd"
// unless audio redirection is off, "rail" only in RemoteApp mode, "drdynvc"
// when USB, dynamic display, the RDPGFX graphics pipeline, the RDPEAI
// microphone or a camera needs it. Order is stable.
std::vector<std::string> BuildStaticChannelNames(bool rail_mode,
                                                 bool dynamic_channels,
                                                 bool clipboard_redirect,
                                                 bool audio_redirect,
                                                 bool graphics = false,
                                                 bool microphone_redirect = false,
                                                 bool camera_redirect = false);

// True when the dynamic-channel transport ("drdynvc") must be instantiated:
// exactly when BuildStaticChannelNames would have advertised the "drdynvc"
// channel name for the same argument set. Keeping the transport gate and the
// channel advertisement on one predicate means an advertised drdynvc channel
// always has a consumer (the RdpGfxClient and the RDPEAI audio-input handler
// ride on it; a server that streams RDPGFX otherwise gets no graphics at all).
//
// `microphone` is the RDPEAI audio-input redirection (--microphone) and
// `camera` the UVC camera redirection (--camera): both ride on the same
// transport, so each is another independent reason to advertise and instantiate
// it.
bool NeedsDynamicChannelTransport(bool usb_gate, bool disp_enabled,
                                  bool graphics,
                                  bool microphone_redirect = false,
                                  bool camera_redirect = false);

// Static virtual channel name that carries the RDPEAI "AUDIO_INPUT" dynamic
// channel ([MS-RDPEAI] 2.1 rides on [MS-RDPEDYC]). The GUI keeps exactly one
// dynamic-channel transport, so the microphone uses the same channel as USB,
// display control and RDPGFX rather than adding a second static channel.
inline constexpr const char* kAudioInputChannelName = "drdynvc";

// Maps the .rdp "keyboardhook" value (0..3) to the UI's WinKeyMode
// (rtsc::ui/window.h). Microsoft documents keyboardhook as
// "0: local, 1: remote, 2: remote only in full screen, 3: local only in full
// screen". Value 3 has no direct WinKeyMode equivalent: the three UI modes
// cannot express "local except fullscreen", so it maps to kLocal (the window
// keeps the Windows key for the local shell in both windowed and fullscreen).
// Returns kRemote for anything out of range.
rtsc::ui::WinKeyMode KeyboardHookToWinKeyMode(int keyboard_hook);

// The connection dialog's field set. mstsc opens this dialog when the user
// starts the client without a target; the front-end turns it into the same
// positional arguments the command line accepts, so there is exactly one
// connection path (no dialog-only settings).
struct ConnectionRequest {
    std::string host;
    uint16_t port = 3389;
    std::string domain;
    std::string user;
    std::string password;
    // Skip the inner RDP TLS/CredSSP certificate check (the command-line
    // --tls-insecure switch). Needed for peers with a self-signed or
    // mismatched certificate, which is the common case on a LAN host.
    bool tls_insecure = false;
    // Display configuration: the remote desktop size and colour depth. mstsc
    // shows these in its "Display" tab; 0 means "use the default".
    uint16_t width = 0;
    uint16_t height = 0;
    int color_bpp = 32;
    // Local resources, as three-state codes (0 = unset, 1 = on, 2 = off).
    // The dialog collects them; ConnectionRequestToArgs turns a non-zero code
    // into the explicit --clipboard / --no-clipboard form so the front-end's
    // parser applies exactly what was ticked.
    int clipboard = 0;
    int audio = 0;
    // Microphone (RDPEAI audio input, --microphone) and camera (UVC USB device
    // redirection, --camera): same three-state code. The dialog collects them,
    // ConnectionRequestToArgs emits the explicit --flag / --no-flag form.
    int microphone = 0;
    int camera = 0;
    // Drives / COM ports / printers: same three-state code. The dialog has
    // no per-letter drive picker, so "on" means the mstsc wildcard
    // (--drives=ALL) and "off" means no drive is shared.
    int drives = 0;
    int com_ports = 0;
    int printers = 0;
    // USB: 0 unset, 1 on (uses usb_spec whitelist or ALL), 2 explicit off.
    // usb_spec is a comma-separated VID:PID whitelist emitted as --usb-spec=.
    int usb = 0;
    std::string usb_spec;
};


// Parses the value of "--flag=true|false" / "--no-flag". The three-state form
// ("set", "explicitly on", "explicitly off") is what a connection dialog needs:
// unset keeps the parser's own default, the explicit forms override it in both
// directions. A value other than true/false is reported as invalid.
bool ParseToggleValue(const std::string& value, bool& out);

// Converts a raw dialog field ("1", "0", "" or anything else) into the
// three-state code a ConnectionRequest stores: 0 = unset (keep the front-end
// default), 1 = explicitly on, 2 = explicitly off. Empty means unset; any
// other non-"0"/"1" text is also treated as unset, never as on, so a garbled
// debug command cannot silently enable a resource.
int ParseDialogToggle(const std::string& value);

// Applies an optional three-state resource code (0 = unset, 1 = on, 2 = off)
// to a redirection flag that already carries the command-line/.rdp default. 0
// keeps the current value; 1/2 override it in both directions. The connection
// dialog re-fills missing credentials through this so a ticked or unticked
// clipboard/audio/microphone/camera survives into the channel advertisement.
bool ApplyDialogToggle(int dialog_code, bool current);

// Resolved local-resource state after merging a dialog result onto the
// command-line/.rdp defaults. An empty drive_spec means drives are not
// redirected; the two flags are the effective redirection switches.
struct LocalResourceMerge {
    std::string drive_spec;
    bool com_ports = false;
    bool printers = false;
};

// Merges a dialog's three-state resource codes onto the defaults the parser
// already resolved. Codes: 0 = unset (keep the current value), 1 = on, 2 = off.
// current_drive_spec is kept verbatim when the dialog leaves drives unset,
// because the caller has already resolved CLI > env > .rdp.
// Builds the text of the one-time "resources unavailable" notice.
// Returns an empty string when every requested category is fine; a
// non-empty list of single-line messages otherwise.
std::string MissingResourcesNote(bool audio_ok, bool serial_missing,
                                bool printers_missing, bool usb_missing,
                                bool drives_missing, bool usb_none_matched);

LocalResourceMerge MergeDialogLocalResources(int drives_code, int com_code,
                                             int printers_code,
                                             const std::string& current_drive_spec,
                                             bool current_com,
                                             bool current_printers);

// Converts a connection dialog result into the command-line arguments the
// parser already understands (host port domain user password [width height
// color_bpp] plus --tls-insecure when requested). All five positional slots
// are always present so a later field can never shift into an earlier slot
// when an optional one is empty.
std::vector<std::string> ConnectionRequestToArgs(const ConnectionRequest& req);

}  // namespace rtsc::gui
