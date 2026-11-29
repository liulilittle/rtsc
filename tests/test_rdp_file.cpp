// RDP connection file (.rdp) settings codec tests.
//
// Expected values come from "Supported RDP properties" (Microsoft Learn,
// rdp-files): the key names, the s/i types and the documented ranges.

#include "rtsc/config/rdp_file.h"
#include "rtsc/config/credential_store.h"

#include <string>

#include "rtsc/proto/client_info.h"
#include "test_framework.h"
#include "test_main.h"

using rtsc::config::ParseRdpFile;
using rtsc::config::RdpFileSettings;
using rtsc::config::WriteRdpFile;

RTSC_TEST(rdp_file_parses_mstsc_sample) {
    const std::string text =
        "full address:s:server.example:3389\r\n"
        "username:s:alice\r\n"
        "domain:s:CONTOSO\r\n"
        "gatewayhostname:s:gw.example:443\r\n"
        "screen mode id:i:1\r\n"
        "desktopwidth:i:1920\r\n"
        "desktopheight:i:1080\r\n"
        "use multimon:i:1\r\n"
        "smart sizing:i:1\r\n"
        "redirectclipboard:i:1\r\n"
        "audiomode:i:2\r\n"
        "authentication level:i:1\r\n"
        "enablecredsspsupport:i:0\r\n"
        "redirectsmartcards:i:0\r\n"
        "keyboardhook:i:3\r\n"
        "drivestoredirect:s:C:\\;E:\\;\r\n"
        "\r\n";
    const RdpFileSettings s = ParseRdpFile(text);
    CHECK(s.full_address == "server.example:3389");
    CHECK(s.username == "alice");
    CHECK(s.domain == "CONTOSO");
    CHECK(s.gateway_hostname == "gw.example:443");
    CHECK_EQ(s.screen_mode_id, 1);
    CHECK_EQ(s.desktop_width, 1920);
    CHECK_EQ(s.desktop_height, 1080);
    CHECK_EQ(s.use_multimon, 1);
    CHECK_EQ(s.smart_sizing, 1);
    CHECK_EQ(s.redirect_clipboard, 1);
    CHECK_EQ(s.audiomode, 2);
    CHECK_EQ(s.authentication_level, 1);
    CHECK_EQ(s.enable_credssp, 0);
    CHECK_EQ(s.redirect_smartcards, 0);
    CHECK_EQ(s.keyboard_hook, 3);
    CHECK(s.drive_redirect == "C:\\;E:\\;");
}

RTSC_TEST(rdp_file_ignores_unknown_and_malformed) {
    const std::string text =
        "full address:s:host\r\n"
        "unknown key:s:value\r\n"
        "no separator\r\n"
        "bad type:x:1\r\n"
        "audiomode:i:not-a-number\r\n"
        "desktopwidth:i:\r\n"
        "screen mode id:i:1\r\n";
    const RdpFileSettings s = ParseRdpFile(text);
    CHECK(s.full_address == "host");
    CHECK_EQ(s.audiomode, 0);        // default kept
    CHECK_EQ(s.desktop_width, 0);    // unset
    CHECK_EQ(s.screen_mode_id, 1);   // parsed after the malformed lines
}

RTSC_TEST(rdp_file_last_duplicate_wins) {
    const RdpFileSettings s =
        ParseRdpFile("username:s:first\r\nusername:s:second\r\n");
    CHECK(s.username == "second");
}

RTSC_TEST(rdp_file_ignores_out_of_range_integers) {
    const std::string text =
        "desktopwidth:i:99999\r\n"
        "desktopheight:i:100\r\n"
        "audiomode:i:9\r\n"
        "screen mode id:i:0\r\n"
        "use multimon:i:2\r\n";
    const RdpFileSettings s = ParseRdpFile(text);
    CHECK_EQ(s.desktop_width, 0);
    CHECK_EQ(s.desktop_height, 0);
    CHECK_EQ(s.audiomode, 0);
    CHECK_EQ(s.screen_mode_id, 2);
    CHECK_EQ(s.use_multimon, 0);
}

RTSC_TEST(rdp_file_keys_are_case_insensitive) {
    const RdpFileSettings s =
        ParseRdpFile("FULL ADDRESS:s:host\r\nRedirectClipboard:i:1\r\n");
    CHECK(s.full_address == "host");
    CHECK_EQ(s.redirect_clipboard, 1);
}

RTSC_TEST(rdp_file_value_may_contain_colons) {
    const RdpFileSettings s =
        ParseRdpFile("full address:s:[::1]:3389\r\n");
    CHECK(s.full_address == "[::1]:3389");
}

RTSC_TEST(rdp_file_write_round_trip) {
    RdpFileSettings in;
    in.full_address = "server.example:3389";
    in.username = "alice";
    in.domain = "CONTOSO";
    in.gateway_hostname = "gw.example:443";
    in.drive_redirect = "C:\\;";
    in.screen_mode_id = 1;
    in.desktop_width = 1920;
    in.desktop_height = 1080;
    in.use_multimon = 1;
    in.smart_sizing = 1;
    in.redirect_clipboard = 1;
    in.audiomode = 2;
    in.authentication_level = 1;
    in.enable_credssp = 0;
    in.redirect_smartcards = 0;
    in.keyboard_hook = 3;

    const std::string text = WriteRdpFile(in);
    CHECK(!text.empty());
    CHECK(text.find("\r\n") != std::string::npos);
    const RdpFileSettings out = ParseRdpFile(text);
    CHECK(out.full_address == in.full_address);
    CHECK(out.username == in.username);
    CHECK(out.domain == in.domain);
    CHECK(out.gateway_hostname == in.gateway_hostname);
    CHECK(out.drive_redirect == in.drive_redirect);
    CHECK_EQ(out.screen_mode_id, in.screen_mode_id);
    CHECK_EQ(out.desktop_width, in.desktop_width);
    CHECK_EQ(out.desktop_height, in.desktop_height);
    CHECK_EQ(out.use_multimon, in.use_multimon);
    CHECK_EQ(out.smart_sizing, in.smart_sizing);
    CHECK_EQ(out.redirect_clipboard, in.redirect_clipboard);
    CHECK_EQ(out.audiomode, in.audiomode);
    CHECK_EQ(out.authentication_level, in.authentication_level);
    CHECK_EQ(out.enable_credssp, in.enable_credssp);
    CHECK_EQ(out.redirect_smartcards, in.redirect_smartcards);
    CHECK_EQ(out.keyboard_hook, in.keyboard_hook);
}

RTSC_TEST(rdp_file_write_rejects_line_break_injection) {
    RdpFileSettings s;
    s.full_address = "host";
    s.username = "alice\r\nfull address:s:evil.example";
    CHECK(WriteRdpFile(s).empty());

    s.username = "alice\nfull address:s:evil.example";
    CHECK(WriteRdpFile(s).empty());

    s.username = std::string("alice\0evil", 10);
    CHECK(WriteRdpFile(s).empty());
}

RTSC_TEST(rdp_file_write_omits_unset_geometry) {
    RdpFileSettings s;
    s.full_address = "host";
    const std::string text = WriteRdpFile(s);
    CHECK(!text.empty());
    CHECK(text.find("desktopwidth") == std::string::npos);
    CHECK(text.find("desktopheight") == std::string::npos);
    CHECK(text.find("drivestoredirect") == std::string::npos);
}

RTSC_TEST(rdp_file_builds_session_settings) {
    const RdpFileSettings s = rtsc::config::BuildSessionRdpFile(
        "server.example:3390", "alice", "CONTOSO", 1920, 1080, true, true,
        true, true, 1);
    CHECK(s.full_address == "server.example:3390");
    CHECK(s.username == "alice");
    CHECK(s.domain == "CONTOSO");
    CHECK_EQ(s.desktop_width, 1920);
    CHECK_EQ(s.desktop_height, 1080);
    CHECK_EQ(s.use_multimon, 1);
    CHECK_EQ(s.smart_sizing, 1);
    CHECK_EQ(s.screen_mode_id, 2);
    CHECK_EQ(s.redirect_clipboard, 1);
    CHECK_EQ(s.audiomode, 1);

    const RdpFileSettings off = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 2);
    CHECK_EQ(off.use_multimon, 0);
    CHECK_EQ(off.smart_sizing, 0);
    CHECK_EQ(off.screen_mode_id, 1);
    CHECK_EQ(off.redirect_clipboard, 0);
    CHECK_EQ(off.audiomode, 2);

    // multimon and fit are independent: this case keeps them different so a
    // swapped mapping cannot hide behind equal inputs.
    const RdpFileSettings mixed = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, true, false, false, false, 0);
    CHECK_EQ(mixed.use_multimon, 1);
    CHECK_EQ(mixed.smart_sizing, 0);

    // The built settings survive a write/parse round trip.
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(s));
    CHECK(parsed.full_address == s.full_address);
    CHECK_EQ(parsed.use_multimon, s.use_multimon);
    CHECK_EQ(parsed.smart_sizing, s.smart_sizing);
    CHECK_EQ(parsed.screen_mode_id, s.screen_mode_id);
    CHECK_EQ(parsed.audiomode, s.audiomode);
}

RTSC_TEST(rdp_file_redirect_comports_round_trip) {
    const RdpFileSettings on = ParseRdpFile("redirectcomports:i:1\r\n");
    CHECK_EQ(on.redirect_comports, 1);
    const RdpFileSettings off = ParseRdpFile("redirectcomports:i:0\r\n");
    CHECK_EQ(off.redirect_comports, 0);
    // Out-of-range values keep the default.
    const RdpFileSettings bad = ParseRdpFile("redirectcomports:i:7\r\n");
    CHECK_EQ(bad.redirect_comports, 0);

    RdpFileSettings settings;
    settings.redirect_comports = 1;
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(settings));
    CHECK_EQ(parsed.redirect_comports, 1);

    const RdpFileSettings built = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 0, true);
    CHECK_EQ(built.redirect_comports, 1);
    const RdpFileSettings built_off = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 0);
    CHECK_EQ(built_off.redirect_comports, 0);
}

RTSC_TEST(rdp_file_redirect_printers_round_trip) {
    const RdpFileSettings on = ParseRdpFile("redirectprinters:i:1\r\n");
    CHECK_EQ(on.redirect_printers, 1);
    const RdpFileSettings off = ParseRdpFile("redirectprinters:i:0\r\n");
    CHECK_EQ(off.redirect_printers, 0);
    // Out-of-range values keep the default (mstsc's own default is 1).
    const RdpFileSettings bad = ParseRdpFile("redirectprinters:i:7\r\n");
    CHECK_EQ(bad.redirect_printers, 1);

    RdpFileSettings settings;
    settings.redirect_printers = 1;
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(settings));
    CHECK_EQ(parsed.redirect_printers, 1);

    const RdpFileSettings built = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 0, false, true);
    CHECK_EQ(built.redirect_printers, 1);
    CHECK_EQ(built.redirect_comports, 0);
    const RdpFileSettings built_off = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 0);
    CHECK_EQ(built_off.redirect_printers, 0);
}

// An empty .rdp must parse to mstsc's property defaults: clipboard and printers
// on, audio played locally, smart cards on. Without this the structure defaults
// would silently turn them off for any caller that reads an empty file.
RTSC_TEST(empty_rdp_file_uses_mstsc_defaults) {
    const RdpFileSettings s = ParseRdpFile("");
    CHECK_EQ(s.redirect_clipboard, 1);
    CHECK_EQ(s.redirect_printers, 1);
    CHECK_EQ(s.redirect_smartcards, 1);
    CHECK_EQ(s.audiomode, 0);
    CHECK_EQ(s.redirect_comports, 0);
    // mstsc's "screen mode id" default is 2 (full screen): an absent key in a
    // .rdp opens the session full screen, unlike the windowed CLI default.
    CHECK_EQ(s.screen_mode_id, 2);
}

// alternate shell round-trips through BuildSessionRdpFile -> WriteRdpFile ->
// ParseRdpFile, so a saved connection file reproduces the launched program.
RTSC_TEST(alternate_shell_round_trip) {
    const RdpFileSettings built = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, true, 0, false, false,
        false, "", "cmd.exe", "C:\\Windows");
    CHECK(built.alternate_shell == "cmd.exe");
    CHECK(built.shell_working_dir == "C:\\Windows");
    const RdpFileSettings parsed =
        ParseRdpFile(WriteRdpFile(built));
    CHECK(parsed.alternate_shell == "cmd.exe");
    CHECK(parsed.shell_working_dir == "C:\\Windows");

    // Quoted values (paths with spaces) survive the same way.
    const RdpFileSettings quoted = ParseRdpFile(
        "alternate shell:s:\"C:\\Program Files\\app.exe\"\r\n");
    CHECK(quoted.alternate_shell == "C:\\Program Files\\app.exe");
}

// .rdp "connection type" is the mstsc Experience-tab network hint; an in-range
// value must be recorded as present, an out-of-range one ignored.
RTSC_TEST(connection_type_parses_and_bounds_check) {
    const RdpFileSettings lan = ParseRdpFile("connection type:i:6\r\n");
    CHECK(lan.connection_type_set);
    CHECK_EQ(lan.connection_type, 6);
    const RdpFileSettings auto_detect = ParseRdpFile("connection type:i:7\r\n");
    CHECK(auto_detect.connection_type_set);
    CHECK_EQ(auto_detect.connection_type, 7);
    const RdpFileSettings bad = ParseRdpFile("connection type:i:9\r\n");
    CHECK(!bad.connection_type_set);
    CHECK_EQ(bad.connection_type, 0);
    // An absent key leaves the default (unspecified).
    const RdpFileSettings absent = ParseRdpFile("");
    CHECK(!absent.connection_type_set);
}

// mstsc's Experience properties map to performanceFlags bits. The .rdp key is
// the inverse of its bit ("disable wallpaper:i:1" -> kDisableWallpaper), so a
// full-quality session that omits them keeps RTSC's default set.
RTSC_TEST(performance_properties_map_to_flags) {
    using rtsc::proto::perf::kDisableWallpaper;
    using rtsc::proto::perf::kDisableFullWindowDrag;
    using rtsc::proto::perf::kDisableMenuAnimations;
    using rtsc::proto::perf::kDisableTheming;
    using rtsc::proto::perf::kEnableFontSmoothing;
    using rtsc::proto::perf::kEnableDesktopComposition;
    using rtsc::proto::perf::kDisableCursorSettings;
    using rtsc::proto::perf::kDisableCursorShadow;
    const RdpFileSettings none = ParseRdpFile("");
    CHECK_EQ(none.PerformanceFlagsOverride(), 0u);

    const RdpFileSettings disabled = ParseRdpFile(
        "disable wallpaper:i:1\r\n"
        "disable full window drag:i:1\r\n"
        "disable menu anims:i:1\r\n"
        "disable themes:i:1\r\n");
    CHECK_EQ(disabled.PerformanceFlagsOverride(),
             static_cast<uint32_t>(kDisableWallpaper | kDisableFullWindowDrag |
                                   kDisableMenuAnimations | kDisableTheming));

    const RdpFileSettings enabled = ParseRdpFile(
        "allow font smoothing:i:1\r\n"
        "allow desktop composition:i:1\r\n");
    CHECK_EQ(enabled.PerformanceFlagsOverride(),
             static_cast<uint32_t>(kEnableFontSmoothing |
                                   kEnableDesktopComposition));

    // Cursor properties map to their wire bits.
    const RdpFileSettings cursor = ParseRdpFile(
        "disable cursor setting:i:1\r\n"
        "disable cursor shadow:i:1\r\n");
    CHECK_EQ(cursor.PerformanceFlagsOverride(),
             static_cast<uint32_t>(kDisableCursorSettings |
                                   kDisableCursorShadow));

    // "disable X:i:0" contributes nothing (the option stays enabled).
    const RdpFileSettings zero = ParseRdpFile("disable wallpaper:i:0\r\n");
    CHECK_EQ(zero.PerformanceFlagsOverride(), 0u);

    // Out-of-range values are ignored, so the override stays empty.
    const RdpFileSettings bad = ParseRdpFile("disable wallpaper:i:2\r\n");
    CHECK_EQ(bad.PerformanceFlagsOverride(), 0u);
}

RTSC_TEST(rdp_file_records_presence_of_zero_valued_properties) {
    // The four properties whose 0 value is meaningful need a presence flag so
    // the caller can tell "absent" from "explicitly 0".
    const RdpFileSettings absent;
    CHECK(!absent.authentication_level_set);
    CHECK(!absent.enable_credssp_set);
    CHECK(!absent.redirect_smartcards_set);
    CHECK(!absent.keyboard_hook_set);

    const RdpFileSettings explicit_zero = ParseRdpFile(
        "enablecredsspsupport:i:0\r\n"
        "redirectsmartcards:i:0\r\n"
        "keyboardhook:i:0\r\n"
        "authentication level:i:0\r\n");
    CHECK(explicit_zero.enable_credssp_set);
    CHECK(explicit_zero.redirect_smartcards_set);
    CHECK(explicit_zero.keyboard_hook_set);
    CHECK(explicit_zero.authentication_level_set);
    CHECK_EQ(explicit_zero.enable_credssp, 0);
    CHECK_EQ(explicit_zero.redirect_smartcards, 0);
    CHECK_EQ(explicit_zero.keyboard_hook, 0);
    CHECK_EQ(explicit_zero.authentication_level, 0);

    // Out-of-range values are ignored and must not be recorded as present.
    const RdpFileSettings bad = ParseRdpFile(
        "enablecredsspsupport:i:7\r\nkeyboardhook:i:9\r\n");
    CHECK(!bad.enable_credssp_set);
    CHECK(!bad.keyboard_hook_set);
}

RTSC_TEST(rdp_file_write_omits_empty_string_properties) {
    // mstsc omits a string property whose value is empty: writing
    // "gatewayhostname:s:" (or an empty username/domain/full address) adds no
    // information and some servers treat the empty value as a real setting.
    RdpFileSettings s;
    const std::string text = WriteRdpFile(s);
    CHECK(!text.empty());
    CHECK(text.find("full address:s:\r\n") == std::string::npos);
    CHECK(text.find("username:s:\r\n") == std::string::npos);
    CHECK(text.find("domain:s:\r\n") == std::string::npos);
    CHECK(text.find("gatewayhostname:s:\r\n") == std::string::npos);

    // A non-empty gateway must still be written.
    s.full_address = "host";
    s.gateway_hostname = "gw.example:443";
    const std::string with_gw = WriteRdpFile(s);
    CHECK(with_gw.find("gatewayhostname:s:gw.example:443\r\n") !=
          std::string::npos);
}

RTSC_TEST(rdp_file_autoreconnection_enabled_round_trip) {
    using rtsc::config::ParseRdpFile;
    // Default: reconnect (mstsc behaviour).
    const RdpFileSettings def = ParseRdpFile("");
    CHECK_EQ(def.autoreconnection_enabled, 1);
    CHECK(!def.autoreconnection_enabled_set);

    // Explicit off must be recorded (the reconnect path is otherwise
    // unconditional and the file's request would be silently ignored).
    const RdpFileSettings off =
        ParseRdpFile("autoreconnection enabled:i:0\r\n");
    CHECK_EQ(off.autoreconnection_enabled, 0);
    CHECK(off.autoreconnection_enabled_set);

    const RdpFileSettings on =
        ParseRdpFile("autoreconnection enabled:i:1\r\n");
    CHECK_EQ(on.autoreconnection_enabled, 1);
    CHECK(on.autoreconnection_enabled_set);

    // Out-of-range keeps the default and is not recorded.
    const RdpFileSettings bad =
        ParseRdpFile("autoreconnection enabled:i:7\r\n");
    CHECK_EQ(bad.autoreconnection_enabled, 1);
    CHECK(!bad.autoreconnection_enabled_set);

    // Round trip.
    RdpFileSettings settings;
    settings.autoreconnection_enabled = 0;
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(settings));
    CHECK_EQ(parsed.autoreconnection_enabled, 0);
}

RTSC_TEST(rdp_file_span_monitors_round_trip) {
    using rtsc::config::ParseRdpFile;
    // Default: no span (one window per monitor when the server reports a
    // layout, or one union window depending on the CLI default).
    const RdpFileSettings def = ParseRdpFile("");
    CHECK_EQ(def.span_monitors, 0);
    CHECK(!def.span_monitors_set);

    const RdpFileSettings on = ParseRdpFile("span monitors:i:1\r\n");
    CHECK_EQ(on.span_monitors, 1);
    CHECK(on.span_monitors_set);

    // "span monitors" and "use multimon" are independent properties; both may
    // appear in one file (the front-end applies its own precedence).
    const RdpFileSettings both =
        ParseRdpFile("span monitors:i:1\r\nuse multimon:i:1\r\n");
    CHECK_EQ(both.span_monitors, 1);
    CHECK_EQ(both.use_multimon, 1);

    // Out-of-range keeps the default and is not recorded.
    const RdpFileSettings bad = ParseRdpFile("span monitors:i:9\r\n");
    CHECK_EQ(bad.span_monitors, 0);
    CHECK(!bad.span_monitors_set);

    // Round trip.
    RdpFileSettings settings;
    settings.span_monitors = 1;
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(settings));
    CHECK_EQ(parsed.span_monitors, 1);
}

RTSC_TEST(rdp_file_build_session_carries_span_flag) {
    // The built settings must carry the span flag: a "Save As" round trip is
    // how an operator persists /span, so dropping it here loses the setting.
    const RdpFileSettings span_on = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 0, false, false,
        true);
    CHECK_EQ(span_on.span_monitors, 1);
    CHECK_EQ(span_on.use_multimon, 0);

    const RdpFileSettings span_off = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, true, false, false, false, 0, false, false,
        false);
    CHECK_EQ(span_off.span_monitors, 0);
    CHECK_EQ(span_off.use_multimon, 1);
}

RTSC_TEST(rdp_file_dynamic_resolution_round_trip) {
    using rtsc::config::ParseRdpFile;
    const RdpFileSettings def = ParseRdpFile("");
    CHECK_EQ(def.dynamic_resolution, 0);
    CHECK(!def.dynamic_resolution_set);

    const RdpFileSettings on = ParseRdpFile("dynamic resolution:i:1\r\n");
    CHECK_EQ(on.dynamic_resolution, 1);
    CHECK(on.dynamic_resolution_set);

    const RdpFileSettings off = ParseRdpFile("dynamic resolution:i:0\r\n");
    CHECK_EQ(off.dynamic_resolution, 0);
    CHECK(off.dynamic_resolution_set);

    // Out-of-range keeps the default and is not recorded.
    const RdpFileSettings bad = ParseRdpFile("dynamic resolution:i:9\r\n");
    CHECK_EQ(bad.dynamic_resolution, 0);
    CHECK(!bad.dynamic_resolution_set);

    RdpFileSettings settings;
    settings.dynamic_resolution = 1;
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(settings));
    CHECK_EQ(parsed.dynamic_resolution, 1);
}

RTSC_TEST(rdp_file_prompt_for_credentials_round_trip) {
    using rtsc::config::ParseRdpFile;
    // Default: prompt (mstsc behaviour).
    const RdpFileSettings def = ParseRdpFile("");
    CHECK_EQ(def.prompt_for_credentials, 1);
    CHECK(!def.prompt_for_credentials_set);

    const RdpFileSettings off =
        ParseRdpFile("prompt for credentials:i:0\r\n");
    CHECK_EQ(off.prompt_for_credentials, 0);
    CHECK(off.prompt_for_credentials_set);

    const RdpFileSettings on =
        ParseRdpFile("prompt for credentials:i:1\r\n");
    CHECK_EQ(on.prompt_for_credentials, 1);
    CHECK(on.prompt_for_credentials_set);

    const RdpFileSettings bad =
        ParseRdpFile("prompt for credentials:i:9\r\n");
    CHECK_EQ(bad.prompt_for_credentials, 1);
    CHECK(!bad.prompt_for_credentials_set);

    RdpFileSettings settings;
    settings.prompt_for_credentials = 0;
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(settings));
    CHECK_EQ(parsed.prompt_for_credentials, 0);
}

RTSC_TEST(rdp_file_devicestoredirect_round_trip) {
    using rtsc::config::ParseRdpFile;
    const RdpFileSettings none = ParseRdpFile("");
    CHECK(none.devicestoredirect.empty());

    // "*" shares every device; a specific id shares one.
    const RdpFileSettings all =
        ParseRdpFile("devicestoredirect:s:*\r\n");
    CHECK(all.devicestoredirect == "*");

    const RdpFileSettings one = ParseRdpFile(
        "devicestoredirect:s:USB\\VID_1234&PID_5678\r\n");
    CHECK(one.devicestoredirect == "USB\\VID_1234&PID_5678");

    // Round trip, and the empty value is omitted (not written as ":s:").
    RdpFileSettings settings;
    settings.devicestoredirect = "*";
    const std::string text = WriteRdpFile(settings);
    CHECK(text.find("devicestoredirect:s:*\r\n") != std::string::npos);
    const RdpFileSettings parsed = ParseRdpFile(text);
    CHECK(parsed.devicestoredirect == "*");

    const RdpFileSettings empty_out = ParseRdpFile(WriteRdpFile(RdpFileSettings()));
    CHECK(empty_out.devicestoredirect.empty());
}

RTSC_TEST(credential_target_name_matches_mstsc) {
    CHECK(rtsc::config::CredentialTargetName("server.example") ==
          "TERMSRV/server.example");
    CHECK(rtsc::config::CredentialTargetName("10.0.0.1") ==
          "TERMSRV/10.0.0.1");
    CHECK(rtsc::config::CredentialTargetName("") == "TERMSRV/");
}

RTSC_TEST(rdp_file_round_trips_session_bpp) {
    // Batch876 (audit #7b): the .rdp writer had no colour-depth key at all, so
    // a --bpp 16 session saved and reopened at the client default 32 bpp.
    RdpFileSettings s;
    s.full_address = "host:3389";
    s.desktop_bpp = 16;
    const std::string text = WriteRdpFile(s);
    CHECK(text.find("session bpp:i:16") != std::string::npos);
    CHECK_EQ(ParseRdpFile(text).desktop_bpp, 16);

    // Batch896: 4 bpp is a legal session depth -- ApplyClientColorDepth maps it
    // to HIGH_COLOR_4BPP (connect_machine.cpp:617) and the CLI accepts
    // `--bpp 4` -- but this parser skipped it, so a hand-written
    // "session bpp:i:4" was silently ignored and the session fell back to the
    // default depth. The file form must accept every depth --bpp accepts.
    {
        const RdpFileSettings four =
            ParseRdpFile("full address:s:host\r\nsession bpp:i:4\r\n\r\n");
        CHECK_EQ(four.desktop_bpp, 4);
        RdpFileSettings d4;
        d4.full_address = "host:3389";
        d4.desktop_bpp = 4;
        CHECK_EQ(ParseRdpFile(WriteRdpFile(d4)).desktop_bpp, 4);
    }

    // Every depth the client can request must survive the round trip.
    for (const int depth : {4, 8, 15, 16, 24, 32}) {
        RdpFileSettings d;
        d.full_address = "host:3389";
        d.desktop_bpp = depth;
        CHECK_EQ(ParseRdpFile(WriteRdpFile(d)).desktop_bpp, depth);
    }

    // Unset (0) writes no key at all, matching mstsc's "omit = default".
    RdpFileSettings unset;
    unset.full_address = "host:3389";
    CHECK(WriteRdpFile(unset).find("session bpp") == std::string::npos);
    CHECK_EQ(ParseRdpFile(WriteRdpFile(unset)).desktop_bpp, 0);

    // Invalid depths in a parsed file are ignored, not accepted.
    for (const char* bad : {"session bpp:i:7\r\n", "session bpp:i:64\r\n",
                            "session bpp:i:-16\r\n"}) {
        const std::string t =
            std::string("full address:s:host\r\n") + bad + "\r\n";
        CHECK_EQ(ParseRdpFile(t).desktop_bpp, 0);
    }
}

RTSC_TEST(rdp_file_authentication_level_marks_set_and_round_trips) {
    // Batch878 (audit #7c): "authentication level" was parsed but marked with
    // authentication_level_set only on accept, and nothing consumed it, so the
    // permissive levels (0/1 = do not require server authentication) never
    // reached the certificate policy and a saved insecure session reopened
    // strict. The set flag must reflect presence so main.cpp can act on it.
    const std::string permissive =
        "full address:s:host\r\nauthentication level:i:1\r\n\r\n";
    const RdpFileSettings s1 = ParseRdpFile(permissive);
    CHECK(s1.authentication_level_set);
    CHECK_EQ(s1.authentication_level, 1);

    const std::string strict =
        "full address:s:host\r\nauthentication level:i:2\r\n\r\n";
    const RdpFileSettings s2 = ParseRdpFile(strict);
    CHECK(s2.authentication_level_set);
    CHECK_EQ(s2.authentication_level, 2);

    // Absent key leaves the flag clear so the client default applies.
    const RdpFileSettings s3 =
        ParseRdpFile("full address:s:host\r\n\r\n");
    CHECK(!s3.authentication_level_set);
    CHECK_EQ(s3.authentication_level, 3);

    // Out-of-range values are ignored (flag stays clear).
    const RdpFileSettings s4 = ParseRdpFile(
        "full address:s:host\r\nauthentication level:i:9\r\n\r\n");
    CHECK(!s4.authentication_level_set);
}

RTSC_TEST(rdp_file_builds_live_smartcard_state) {
    // Batch879 (C9 sibling of #7c): "redirectsmartcards" was written from a
    // hard-coded default, so a session where the operator turned smart card
    // redirection off through the menu still saved redirectsmartcards:i:1 and
    // reopened with it on. The builder must take the live value.
    const RdpFileSettings on = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 0, false, false,
        false, "", "", "", "", 0, 3, true);
    CHECK_EQ(on.redirect_smartcards, 1);

    const RdpFileSettings off = rtsc::config::BuildSessionRdpFile(
        "host", "", "", 800, 600, false, false, false, false, 0, false, false,
        false, "", "", "", "", 0, 3, false);
    CHECK_EQ(off.redirect_smartcards, 0);

    // And the value survives the file round trip.
    const RdpFileSettings parsed = ParseRdpFile(WriteRdpFile(off));
    CHECK_EQ(parsed.redirect_smartcards, 0);
}

RTSC_TEST(rdp_file_save_preserves_experience_and_connection_settings) {
    // Batch897: BuildSessionRdpFile only filled the fields the GUI itself
    // drives. The .rdp keys the GUI merely CONSUMES -- Experience/perf flags,
    // keyboardhook, enablecredsspsupport, autoreconnection enabled,
    // remoteapplicationmode, dynamic resolution, prompt for credentials,
    // connection type -- were left at their struct defaults, so saving a
    // connection dropped every one of them: reopening the saved file gave the
    // operator a different session than the one they had.
    const std::string source =
        "full address:s:host\r\n"
        "connection type:i:6\r\n"
        "keyboardhook:i:3\r\n"
        "enablecredsspsupport:i:0\r\n"
        "autoreconnection enabled:i:0\r\n"
        "remoteapplicationmode:i:1\r\n"
        "dynamic resolution:i:1\r\n"
        "prompt for credentials:i:0\r\n"
        "disable wallpaper:i:1\r\n"
        "disable full window drag:i:1\r\n"
        "disable menu anims:i:1\r\n"
        "disable themes:i:1\r\n"
        "allow font smoothing:i:1\r\n"
        "allow desktop composition:i:1\r\n"
        "disable cursor setting:i:1\r\n"
        "disable cursor shadow:i:1\r\n"
        "\r\n";
    const RdpFileSettings parsed = ParseRdpFile(source);
    // Sanity: the source really did carry them.
    CHECK_EQ(parsed.connection_type, 6);
    CHECK_EQ(parsed.keyboard_hook, 3);
    CHECK_EQ(parsed.enable_credssp, 0);
    CHECK_EQ(parsed.autoreconnection_enabled, 0);
    CHECK_EQ(parsed.remoteapplicationmode, 1);
    CHECK_EQ(parsed.dynamic_resolution, 1);
    CHECK_EQ(parsed.prompt_for_credentials, 0);
    CHECK_EQ(parsed.disable_wallpaper, 1);
    CHECK_EQ(parsed.disable_themes, 1);
    CHECK_EQ(parsed.allow_font_smoothing, 1);

    // Saving must carry the consumed settings through unchanged.
    RdpFileSettings saved = rtsc::config::BuildSessionRdpFile(
        "host:3389", "", "", 1920, 1080, false, false, false, false, 0);
    rtsc::config::CarryConsumedSettings(parsed, saved);
    const RdpFileSettings reopened = ParseRdpFile(WriteRdpFile(saved));

    CHECK_EQ(reopened.connection_type, 6);
    CHECK(reopened.connection_type_set);
    CHECK_EQ(reopened.keyboard_hook, 3);
    CHECK(reopened.keyboard_hook_set);
    CHECK_EQ(reopened.enable_credssp, 0);
    CHECK(reopened.enable_credssp_set);
    CHECK_EQ(reopened.autoreconnection_enabled, 0);
    CHECK(reopened.autoreconnection_enabled_set);
    CHECK_EQ(reopened.remoteapplicationmode, 1);
    CHECK(reopened.remoteapplicationmode_set);
    CHECK_EQ(reopened.dynamic_resolution, 1);
    CHECK(reopened.dynamic_resolution_set);
    CHECK_EQ(reopened.prompt_for_credentials, 0);
    CHECK(reopened.prompt_for_credentials_set);
    // The performance flags travel as their ms-RDPBCGR bitmap.
    const uint32_t perf = reopened.PerformanceFlagsOverride();
    CHECK((perf & rtsc::proto::perf::kDisableWallpaper) != 0);
    CHECK((perf & rtsc::proto::perf::kDisableTheming) != 0);
    CHECK((perf & rtsc::proto::perf::kEnableFontSmoothing) != 0);
}

int main() { return ::rtsc::test::run_all("rtsc_rdp_file_tests"); }

// ---- 批620: every string written to the file must reject line breaks -------
//
// WriteRdpFile guards only full_address/username/domain/gateway_hostname/
// drive_redirect against CR/LF/NUL, but it also writes devicestoredirect,
// alternate shell, shell working directory and bitmapcachesavedir. A line
// break in any of those injects an extra key -- e.g. a redirected drive that
// the user never chose -- because ParseRdpFile treats every line as a setting.
RTSC_TEST(rdp_file_write_rejects_line_break_in_every_string_field) {
    const char* const injection = "x\r\ndrivestoredirect:s:C:\\";
    for (int field = 0; field < 4; ++field) {
        RdpFileSettings s;
        s.full_address = "host";
        switch (field) {
            case 0: s.devicestoredirect = injection; break;
            case 1: s.alternate_shell = injection; break;
            case 2: s.shell_working_dir = injection; break;
            case 3: s.bitmap_cache_dir = injection; break;
        }
        CHECK(WriteRdpFile(s).empty());
    }
}

RTSC_TEST(rdp_file_write_still_accepts_clean_optional_strings) {
    RdpFileSettings s;
    s.full_address = "host";
    s.devicestoredirect = "DynamicDrives";
    s.alternate_shell = "cmd.exe";
    s.shell_working_dir = "C:\\Temp";
    s.bitmap_cache_dir = "C:\\cache";
    const std::string text = WriteRdpFile(s);
    CHECK(!text.empty());
    CHECK(text.find("devicestoredirect:s:DynamicDrives") != std::string::npos);
    CHECK(text.find("bitmapcachesavedir:s:C:\\cache") != std::string::npos);
}