// RDP connection file (.rdp) settings codec.
//
// The format is the de-facto INI-like text mstsc reads and writes: one
// `key:type:value` line per entry, where the type is `s` (string) or `i`
// (integer/boolean). Keys are compared case-insensitively and may contain
// spaces ("full address", "screen mode id").
//
// Reference: "Supported RDP properties" (Microsoft Learn, rdp-files):
// https://learn.microsoft.com/windows-server/remote/remote-desktop-services/clients/rdp-files
//
// This module only translates text <-> settings. It does not touch the
// network, the registry or the credential store.

#pragma once

#include <cstdint>
#include <string>

namespace rtsc::config {

struct RdpFileSettings {
    // "host" or "host:port" (the caller splits it; IPv6 literals keep their
    // brackets).
    std::string full_address;
    std::string username;
    std::string domain;
    std::string gateway_hostname;
    // drivestoredirect: empty = no drives, "*" = all, or "C:\;E:\;".
    std::string drive_redirect;

    // 1 = windowed, 2 = full screen.
    int screen_mode_id = 2;
    // 0 = unset (match the local device); otherwise 200..8192.
    int desktop_width = 0;
    int desktop_height = 0;
    int use_multimon = 0;
    int smart_sizing = 0;
    // "session bpp": colour depth requested for the session (8/15/16/24/32).
    // 0 = unset (the client default of 32 bpp applies).
    int desktop_bpp = 0;
    // redirectclipboard: 1 = share the clipboard both ways. mstsc's default is
    // 1 (the RDP property's own default), so an absent key in a parsed file must
    // not turn it off; see BuildSessionRdpFile, which passes the resolved value.
    int redirect_clipboard = 1;
    // 0 = local, 1 = remote, 2 = none.
    int audiomode = 0;
    // 0..3, see "authentication level".
    int authentication_level = 3;
    int enable_credssp = 1;
    int redirect_smartcards = 1;
    // redirectcomports: 1 = share every local serial port.
    int redirect_comports = 0;
    // redirectprinters: 1 = share every local printer queue. mstsc's client
    // default is 1 (the Printers check box starts checked).
    int redirect_printers = 1;
    // 0..3, see "keyboardhook".
    int keyboard_hook = 2;
    // Presence flags for the properties whose 0 value is meaningful (so a
    // caller cannot tell "absent" from "explicitly 0"). True only when the key
    // appeared with an accepted in-range value.
    bool authentication_level_set = false;
    bool enable_credssp_set = false;
    bool redirect_smartcards_set = false;
    bool keyboard_hook_set = false;
    // "autoreconnection enabled": mstsc retries a dropped session by default,
    // and the .rdp property turns that off. RTSC always reconnects, so without
    // this field a file asking for no reconnection is silently ignored.
    int autoreconnection_enabled = 1;
    bool autoreconnection_enabled_set = false;
    // "span monitors": one window spanning every monitor (the /span switch).
    // Distinct from use_multimon: multimon gives one window per monitor, span
    // gives a single window across the union. 0 = one window per monitor.
    int span_monitors = 0;
    bool span_monitors_set = false;
    // "alternate shell" / "shell working directory": start a program instead of
    // the full desktop ([MS-RDPBCGR] 2.2.1.11.1.1). Empty = full desktop.
    std::string alternate_shell;
    std::string shell_working_dir;
    // "remoteapplicationmode": 1 = RAIL RemoteApp session (the rail channel,
    // INFO_RAIL and TS_RAIL_CAPS). The CLI equivalent is --rail; without this
    // property a .rdp asking for RemoteApp was silently downgraded to a desktop
    // session (black window, no app).
    int remoteapplicationmode = 0;
    bool remoteapplicationmode_set = false;
    // "connection type": the network hint in CS_CORE (mstsc's Experience tab).
    // 0 = unspecified (RTSC defaults to LAN), 1 modem .. 7 autodetect. The
    // value maps straight onto the wire field, which only takes effect with
    // RNS_UD_CS_VALID_CONNECTION_TYPE (always set by the connection machine).
    int connection_type = 0;
    bool connection_type_set = false;
    // Performance toggles ([MS-RDPBCGR] 2.2.5.1.1 performanceFlags). Each .rdp
    // key is the inverse of its wire bit (disable * wallpaper = kDisableWallpaper),
    // so a set property contributes its bit; the enable keys
    // ("allow font smoothing" / "allow desktop composition") contribute theirs.
    // Unset means "keep RTSC's full-quality default".
    bool disable_wallpaper_set = false;
    int disable_wallpaper = 0;
    bool disable_full_window_drag_set = false;
    int disable_full_window_drag = 0;
    bool disable_menu_anims_set = false;
    int disable_menu_anims = 0;
    bool disable_themes_set = false;
    int disable_themes = 0;
    bool allow_font_smoothing_set = false;
    int allow_font_smoothing = 0;
    bool allow_desktop_composition_set = false;
    int allow_desktop_composition = 0;
    // "disable cursor setting": 1 = the server must not apply cursor shape
    // updates from the client. RTSC does not render cursor shapes yet, so this
    // is a protocol-level hint only.
    bool disable_cursor_setting_set = false;
    int disable_cursor_setting = 0;
    // "disable cursor shadow": 1 = disable the cursor shadow effect.
    bool disable_cursor_shadow_set = false;
    int disable_cursor_shadow = 0;

    // Combines the five performance properties into the
    // [MS-RDPBCGR] 2.2.5.1.1 performanceFlags value, or returns 0 when no key was
    // present (RTSC then keeps its full-quality default). The wire bits are the
    // inverse of the .rdp key names: "disable X:i:1" sets the kDisableX bit,
    // "allow X:i:1" sets the kEnableX bit.
    uint32_t PerformanceFlagsOverride() const;
    // "dynamic resolution": resize the remote desktop when the local window
    // is resized (the Display Control channel). The --disp switch is the CLI
    // equivalent; without this field a .rdp asking for it was ignored.
    int dynamic_resolution = 0;
    bool dynamic_resolution_set = false;
    // "bitmapcachesavedir": RTSC-specific key naming the directory that holds
    // the persistent bitmap cache (RDP8bmp Cache*.bin files). Empty = no disk
    // persistence. Not an mstsc property; mstsc keeps its cache under its own
    // profile path.
    std::string bitmap_cache_dir;
    // "prompt for credentials": ask the operator for missing credentials
    // before connecting. mstsc's default is to prompt; RTSC's connection
    // dialog does the same, so a file can turn it off for an unattended run.
    int prompt_for_credentials = 1;
    bool prompt_for_credentials_set = false;
    // "devicestoredirect": share local devices (USB) with the session.
    // Empty = none, "*" = every device (the RTSC_REDIRECT_USB environment
    // variable has the same syntax).
    std::string devicestoredirect;
};

// Parses the file text. Unknown keys and malformed lines are ignored; a later
// duplicate key wins (mstsc behavior). Integers outside the documented range
// are ignored, so the default is kept instead of a surprising clamped value.
//
// Only keys that were actually present and accepted in the file are recorded in
// the corresponding `*_set` flag below. A property that is absent must leave
// the caller's default untouched (a .rdp cannot say "use the default" with a
// value, because 0 is itself a meaningful value for these keys).
RdpFileSettings ParseRdpFile(const std::string& text);

// Writes the settings with CRLF line endings. Returns an empty string when a
// string value contains CR, LF or NUL: such a value would inject extra lines
// into the file.
std::string WriteRdpFile(const RdpFileSettings& settings);

// Builds the .rdp settings for the current session. `full_address` is already
// formatted (see FormatFullAddress in the GUI). The booleans map to the
// documented integer properties: multimon -> use multimon, fit -> smart
// sizing, fullscreen -> screen mode id 2 (windowed is 1), clipboard ->
// redirectclipboard, comports -> redirectcomports, printers ->
// redirectprinters.
RdpFileSettings BuildSessionRdpFile(const std::string& full_address,
                                    const std::string& username,
                                    const std::string& domain,
                                    uint16_t width, uint16_t height,
                                    bool multimon, bool fit, bool fullscreen,
                                    bool clipboard, int audiomode,
                                    bool comports = false,
                                    bool printers = false,
                                    bool span = false,
                                    const std::string& drive_redirect = "",
                                    const std::string& alternate_shell = "",
                                    const std::string& shell_working_dir = "",
                                    const std::string& bitmap_cache_dir = "",
    int desktop_bpp = 0,
    int authentication_level = 3,
    bool redirect_smartcards = true);

// Copies the settings the GUI only consumes (Experience/performance flags,
// keyboardhook, enablecredsspsupport, autoreconnection enabled,
// remoteapplicationmode, dynamic resolution, prompt for credentials,
// connection type) from a parsed file onto a built session record, so saving
// a connection does not reset them to the struct defaults.
void CarryConsumedSettings(const RdpFileSettings& from, RdpFileSettings& to);

}  // namespace rtsc::config
