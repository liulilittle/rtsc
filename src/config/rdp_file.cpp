// RDP connection file (.rdp) settings codec.

#include "rtsc/config/rdp_file.h"

#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

#include "rtsc/proto/client_info.h"

namespace rtsc::config {
namespace {

std::string ToLower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(
            std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// Splits `key:type:value` into its three fields. Keys may contain spaces, so
// the first ':' ends the key and the second ends the type; the rest is the
// value (which may itself contain ':').
bool SplitLine(const std::string& line, std::string& key, char& type,
               std::string& value) {
    const size_t first = line.find(':');
    if (first == std::string::npos) return false;
    const size_t second = line.find(':', first + 1);
    if (second == std::string::npos) return false;
    if (second != first + 2) return false;  // exactly one type character
    key = line.substr(0, first);
    type = line[first + 1];
    value = line.substr(second + 1);
    return !key.empty();
}

bool ParseInt(const std::string& text, long& out) {
    if (text.empty()) return false;
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0') return false;
    out = value;
    return true;
}

// Applies an integer setting only when it is inside [low, high]. Out-of-range
// values are ignored so the default stays in effect. Returns true when the
// value was accepted, so the caller can record the key as present.
bool SetInt(const std::string& value, long low, long high, int& field) {
    long parsed = 0;
    if (!ParseInt(value, parsed)) return false;
    if (parsed < low || parsed > high) return false;
    field = static_cast<int>(parsed);
    return true;
}

bool HasLineBreak(const std::string& s) {
    for (const char c : s) {
        if (c == '\r' || c == '\n' || c == '\0') return true;
    }
    return false;
}

// mstsc wraps string values that contain spaces in double quotes. A matching
// outer pair is stripped; anything else (including a lone quote) is kept as-is.
std::string StripQuotes(const std::string& s) {
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

}  // namespace

RdpFileSettings ParseRdpFile(const std::string& text) {
    RdpFileSettings out;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = text.find('\n', start);
        std::string line = text.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        std::string key;
        char type = 0;
        std::string value;
        if (SplitLine(line, key, type, value)) {
            const std::string name = ToLower(key);
            if (type == 's') {
                if (name == "full address") out.full_address = value;
                else if (name == "username") out.username = value;
                else if (name == "domain") out.domain = value;
                else if (name == "gatewayhostname") out.gateway_hostname = value;
                else if (name == "drivestoredirect") out.drive_redirect = value;
                else if (name == "devicestoredirect") {
                    out.devicestoredirect = value;
                } else if (name == "alternate shell") {
                    // mstsc wraps paths with spaces in quotes; the wire encoding
                    // sends the bare path, so strip a matching outer pair.
                    out.alternate_shell = StripQuotes(value);
                } else if (name == "shell working directory") {
                    out.shell_working_dir = StripQuotes(value);
                } else if (name == "bitmapcachesavedir") {
                    // RTSC-specific key: the persistent bitmap cache directory.
                    out.bitmap_cache_dir = StripQuotes(value);
                }
            } else if (type == 'i') {
                if (name == "screen mode id") {
                    SetInt(value, 1, 2, out.screen_mode_id);
                } else if (name == "desktopwidth") {
                    SetInt(value, 200, 8192, out.desktop_width);
                } else if (name == "desktopheight") {
                    SetInt(value, 200, 8192, out.desktop_height);
                } else if (name == "use multimon") {
                    SetInt(value, 0, 1, out.use_multimon);
                } else if (name == "smart sizing") {
                    SetInt(value, 0, 1, out.smart_sizing);
                } else if (name == "session bpp") {
                    // Only the depths the client can request are accepted; any
                    // other number is ignored (desktop_bpp stays 0 = default).
                    long depth = 0;
                    if (ParseInt(value, depth) &&
                        (depth == 4 || depth == 8 || depth == 15 || depth == 16 ||
                         depth == 24 || depth == 32)) {
                        out.desktop_bpp = static_cast<int>(depth);
                    }
                } else if (name == "redirectclipboard") {
                    SetInt(value, 0, 1, out.redirect_clipboard);
                } else if (name == "redirectcomports") {
                    SetInt(value, 0, 1, out.redirect_comports);
                } else if (name == "redirectprinters") {
                    SetInt(value, 0, 1, out.redirect_printers);
                } else if (name == "audiomode") {
                    SetInt(value, 0, 2, out.audiomode);
                } else if (name == "authentication level") {
                    out.authentication_level_set =
                        SetInt(value, 0, 3, out.authentication_level);
                } else if (name == "enablecredsspsupport") {
                    out.enable_credssp_set =
                        SetInt(value, 0, 1, out.enable_credssp);
                } else if (name == "redirectsmartcards") {
                    out.redirect_smartcards_set =
                        SetInt(value, 0, 1, out.redirect_smartcards);
                } else if (name == "keyboardhook") {
                    out.keyboard_hook_set =
                        SetInt(value, 0, 3, out.keyboard_hook);
                } else if (name == "autoreconnection enabled") {
                    out.autoreconnection_enabled_set =
                        SetInt(value, 0, 1, out.autoreconnection_enabled);
                } else if (name == "span monitors") {
                    out.span_monitors_set = SetInt(value, 0, 1, out.span_monitors);
                } else if (name == "dynamic resolution") {
                    out.dynamic_resolution_set =
                        SetInt(value, 0, 1, out.dynamic_resolution);
                } else if (name == "prompt for credentials") {
                    out.prompt_for_credentials_set =
                        SetInt(value, 0, 1, out.prompt_for_credentials);
                } else if (name == "remoteapplicationmode") {
                    out.remoteapplicationmode_set =
                        SetInt(value, 0, 1, out.remoteapplicationmode);
                } else if (name == "connection type") {
                    // mstsc's values: 1 modem, 2 low broadband, 3 satellite,
                    // 4 high broadband, 5 WAN, 6 LAN, 7 autodetect. Anything
                    // outside the set keeps the default (unspecified).
                    out.connection_type_set =
                        SetInt(value, 1, 7, out.connection_type);
                } else if (name == "disable wallpaper") {
                    out.disable_wallpaper_set =
                        SetInt(value, 0, 1, out.disable_wallpaper);
                } else if (name == "disable full window drag") {
                    out.disable_full_window_drag_set =
                        SetInt(value, 0, 1, out.disable_full_window_drag);
                } else if (name == "disable menu anims") {
                    out.disable_menu_anims_set =
                        SetInt(value, 0, 1, out.disable_menu_anims);
                } else if (name == "disable themes") {
                    out.disable_themes_set =
                        SetInt(value, 0, 1, out.disable_themes);
                } else if (name == "allow font smoothing") {
                    out.allow_font_smoothing_set =
                        SetInt(value, 0, 1, out.allow_font_smoothing);
                } else if (name == "allow desktop composition") {
                    out.allow_desktop_composition_set =
                        SetInt(value, 0, 1, out.allow_desktop_composition);
                } else if (name == "disable cursor setting") {
                    out.disable_cursor_setting_set =
                        SetInt(value, 0, 1, out.disable_cursor_setting);
                } else if (name == "disable cursor shadow") {
                    out.disable_cursor_shadow_set =
                        SetInt(value, 0, 1, out.disable_cursor_shadow);
                }
            }
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

std::string WriteRdpFile(const RdpFileSettings& settings) {
    // A string value with a line break would add arbitrary keys to the file,
    // so every string this function emits is checked -- not just the original
    // five.
    const std::string* strings[] = {
        &settings.full_address,       &settings.username,
        &settings.domain,             &settings.gateway_hostname,
        &settings.drive_redirect,     &settings.devicestoredirect,
        &settings.alternate_shell,    &settings.shell_working_dir,
        &settings.bitmap_cache_dir};
    for (const std::string* value : strings) {
        if (HasLineBreak(*value)) return {};
    }

    std::string out;
    const auto write_s = [&out](const char* key, const std::string& value) {
        out += key;
        out += ":s:";
        out += value;
        out += "\r\n";
    };
    const auto write_i = [&out](const char* key, int value) {
        out += key;
        out += ":i:";
        out += std::to_string(value);
        out += "\r\n";
    };

    // A string property with an empty value carries no information; mstsc
    // omits the line entirely (an empty "gatewayhostname:s:" is not a setting,
    // and some servers read it as one).
    if (!settings.full_address.empty()) {
        write_s("full address", settings.full_address);
    }
    if (!settings.username.empty()) {
        write_s("username", settings.username);
    }
    if (!settings.domain.empty()) {
        write_s("domain", settings.domain);
    }
    if (!settings.gateway_hostname.empty()) {
        write_s("gatewayhostname", settings.gateway_hostname);
    }
    write_i("screen mode id", settings.screen_mode_id);
    if (settings.desktop_width > 0) {
        write_i("desktopwidth", settings.desktop_width);
    }
    if (settings.desktop_height > 0) {
        write_i("desktopheight", settings.desktop_height);
    }
    write_i("use multimon", settings.use_multimon);
    write_i("smart sizing", settings.smart_sizing);
    // Only emit the depth the caller actually chose: 0 means "unset" and the
    // client's 32 bpp default applies, which is what mstsc writes by omission.
    if (settings.desktop_bpp > 0) {
        write_i("session bpp", settings.desktop_bpp);
    }
    write_i("redirectclipboard", settings.redirect_clipboard);
    write_i("redirectcomports", settings.redirect_comports);
    write_i("redirectprinters", settings.redirect_printers);
    write_i("audiomode", settings.audiomode);
    write_i("authentication level", settings.authentication_level);
    write_i("enablecredsspsupport", settings.enable_credssp);
    write_i("redirectsmartcards", settings.redirect_smartcards);
    write_i("keyboardhook", settings.keyboard_hook);
    write_i("autoreconnection enabled", settings.autoreconnection_enabled);
    write_i("span monitors", settings.span_monitors);
    write_i("dynamic resolution", settings.dynamic_resolution);
    write_i("prompt for credentials", settings.prompt_for_credentials);
    if (!settings.drive_redirect.empty()) {
        write_s("drivestoredirect", settings.drive_redirect);
    }
    if (!settings.devicestoredirect.empty()) {
        write_s("devicestoredirect", settings.devicestoredirect);
    }
    if (!settings.alternate_shell.empty()) {
        // Quote the value when it carries a space (mstsc's own convention); the
        // parser strips a matching outer pair on read.
        std::string shell = settings.alternate_shell;
        if (shell.find(' ') != std::string::npos &&
            (shell.size() < 2 || shell.front() != '"' || shell.back() != '"')) {
            shell = "\"" + shell + "\"";
        }
        write_s("alternate shell", shell);
    }
    if (!settings.shell_working_dir.empty()) {
        write_s("shell working directory", settings.shell_working_dir);
    }
    if (settings.remoteapplicationmode != 0) {
        write_i("remoteapplicationmode", settings.remoteapplicationmode);
    }
    if (!settings.bitmap_cache_dir.empty()) {
        write_s("bitmapcachesavedir", settings.bitmap_cache_dir);
    }
    // Experience-tab settings. These were parsed but never written, so a save
    // silently reset every one of them to the struct default on reopen.
    if (settings.connection_type_set) {
        write_i("connection type", settings.connection_type);
    }
    if (settings.disable_wallpaper_set) {
        write_i("disable wallpaper", settings.disable_wallpaper);
    }
    if (settings.disable_full_window_drag_set) {
        write_i("disable full window drag", settings.disable_full_window_drag);
    }
    if (settings.disable_menu_anims_set) {
        write_i("disable menu anims", settings.disable_menu_anims);
    }
    if (settings.disable_themes_set) {
        write_i("disable themes", settings.disable_themes);
    }
    if (settings.allow_font_smoothing_set) {
        write_i("allow font smoothing", settings.allow_font_smoothing);
    }
    if (settings.allow_desktop_composition_set) {
        write_i("allow desktop composition", settings.allow_desktop_composition);
    }
    if (settings.disable_cursor_setting_set) {
        write_i("disable cursor setting", settings.disable_cursor_setting);
    }
    if (settings.disable_cursor_shadow_set) {
        write_i("disable cursor shadow", settings.disable_cursor_shadow);
    }
    return out;
}

uint32_t RdpFileSettings::PerformanceFlagsOverride() const {
    uint32_t flags = 0;
    bool any = false;
    if (disable_wallpaper_set) {
        flags |= disable_wallpaper ? rtsc::proto::perf::kDisableWallpaper : 0;
        any = true;
    }
    if (disable_full_window_drag_set) {
        flags |= disable_full_window_drag
                     ? rtsc::proto::perf::kDisableFullWindowDrag
                     : 0;
        any = true;
    }
    if (disable_menu_anims_set) {
        flags |= disable_menu_anims ? rtsc::proto::perf::kDisableMenuAnimations
                                    : 0;
        any = true;
    }
    if (disable_themes_set) {
        flags |= disable_themes ? rtsc::proto::perf::kDisableTheming : 0;
        any = true;
    }
    if (allow_font_smoothing_set) {
        flags |= allow_font_smoothing ? rtsc::proto::perf::kEnableFontSmoothing
                                      : 0;
        any = true;
    }
    if (allow_desktop_composition_set) {
        flags |= allow_desktop_composition
                     ? rtsc::proto::perf::kEnableDesktopComposition
                     : 0;
        any = true;
    }
    if (disable_cursor_setting_set) {
        flags |= disable_cursor_setting ? rtsc::proto::perf::kDisableCursorSettings
                                        : 0;
        any = true;
    }
    if (disable_cursor_shadow_set) {
        flags |= disable_cursor_shadow ? rtsc::proto::perf::kDisableCursorShadow
                                       : 0;
        any = true;
    }
    return any ? flags : 0;
}

RdpFileSettings BuildSessionRdpFile(const std::string& full_address,
                                    const std::string& username,
                                    const std::string& domain,
                                    uint16_t width, uint16_t height,
                                    bool multimon, bool fit, bool fullscreen,
                                    bool clipboard, int audiomode,
                                    bool comports, bool printers,
                                    bool span, const std::string& drive_redirect,
                                    const std::string& alternate_shell,
                                    const std::string& shell_working_dir,
                                    const std::string& bitmap_cache_dir, int desktop_bpp,
  int authentication_level, bool redirect_smartcards) {
    RdpFileSettings out;
    out.full_address = full_address;
    out.username = username;
    out.domain = domain;
    out.desktop_width = width;
    out.desktop_height = height;
    out.use_multimon = multimon ? 1 : 0;
    out.span_monitors = span ? 1 : 0;
    out.smart_sizing = fit ? 1 : 0;
  out.desktop_bpp = desktop_bpp;
  out.authentication_level = authentication_level;
  out.authentication_level_set = true;
  out.redirect_smartcards = redirect_smartcards ? 1 : 0;
  out.redirect_smartcards_set = true;
    out.screen_mode_id = fullscreen ? 2 : 1;
    out.redirect_clipboard = clipboard ? 1 : 0;
    out.audiomode = audiomode;
    out.redirect_comports = comports ? 1 : 0;
    out.redirect_printers = printers ? 1 : 0;
    out.bitmap_cache_dir = bitmap_cache_dir;
    // The mstsc file syntax uses drive letters with backslashes ("C:\;E:\"),
    // so the internal spec ("C,E" / "ALL") is translated back through
    // DriveRedirectToSpec's inverse. An empty value means "share nothing",
    // which WriteRdpFile omits (an absent drivestoredirect is the same).
    if (!drive_redirect.empty()) {
        out.drive_redirect = drive_redirect;
    }
    out.alternate_shell = alternate_shell;
    out.shell_working_dir = shell_working_dir;
    return out;
}

void CarryConsumedSettings(const RdpFileSettings& from, RdpFileSettings& to) {
    // Only fields that were PRESENT in the source file are carried: an absent
    // key must keep the built record's value so mstsc's "omit = default" stays
    // true after a save.
    if (from.enable_credssp_set) {
        to.enable_credssp = from.enable_credssp;
        to.enable_credssp_set = true;
    }
    if (from.keyboard_hook_set) {
        to.keyboard_hook = from.keyboard_hook;
        to.keyboard_hook_set = true;
    }
    if (from.autoreconnection_enabled_set) {
        to.autoreconnection_enabled = from.autoreconnection_enabled;
        to.autoreconnection_enabled_set = true;
    }
    if (from.remoteapplicationmode_set) {
        to.remoteapplicationmode = from.remoteapplicationmode;
        to.remoteapplicationmode_set = true;
    }
    if (from.dynamic_resolution_set) {
        to.dynamic_resolution = from.dynamic_resolution;
        to.dynamic_resolution_set = true;
    }
    if (from.prompt_for_credentials_set) {
        to.prompt_for_credentials = from.prompt_for_credentials;
        to.prompt_for_credentials_set = true;
    }
    if (from.connection_type_set) {
        to.connection_type = from.connection_type;
        to.connection_type_set = true;
    }
    if (from.disable_wallpaper_set) {
        to.disable_wallpaper = from.disable_wallpaper;
        to.disable_wallpaper_set = true;
    }
    if (from.disable_full_window_drag_set) {
        to.disable_full_window_drag = from.disable_full_window_drag;
        to.disable_full_window_drag_set = true;
    }
    if (from.disable_menu_anims_set) {
        to.disable_menu_anims = from.disable_menu_anims;
        to.disable_menu_anims_set = true;
    }
    if (from.disable_themes_set) {
        to.disable_themes = from.disable_themes;
        to.disable_themes_set = true;
    }
    if (from.allow_font_smoothing_set) {
        to.allow_font_smoothing = from.allow_font_smoothing;
        to.allow_font_smoothing_set = true;
    }
    if (from.allow_desktop_composition_set) {
        to.allow_desktop_composition = from.allow_desktop_composition;
        to.allow_desktop_composition_set = true;
    }
    if (from.disable_cursor_setting_set) {
        to.disable_cursor_setting = from.disable_cursor_setting;
        to.disable_cursor_setting_set = true;
    }
    if (from.disable_cursor_shadow_set) {
        to.disable_cursor_shadow = from.disable_cursor_shadow;
        to.disable_cursor_shadow_set = true;
    }
}
}  // namespace rtsc::config
