// mstsc-compatible /v: /w: /h: parsing.

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "mstsc_args.h"
#include "test_framework.h"
#include "test_main.h"

using rtsc::gui::MstscEndpoint;

RTSC_TEST(mstsc_endpoint_accepts_host_and_port) {
    MstscEndpoint ep;
    CHECK(rtsc::gui::ParseMstscEndpoint("server.example", ep));
    CHECK(ep.host == "server.example");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3389));

    CHECK(rtsc::gui::ParseMstscEndpoint("server.example:3390", ep));
    CHECK(ep.host == "server.example");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3390));
}

RTSC_TEST(mstsc_endpoint_accepts_bracketed_ipv6) {
    MstscEndpoint ep;
    CHECK(rtsc::gui::ParseMstscEndpoint("[::1]:3391", ep));
    CHECK(ep.host == "::1");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3391));

    CHECK(rtsc::gui::ParseMstscEndpoint("[2001:db8::5]", ep));
    CHECK(ep.host == "2001:db8::5");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3389));
}

RTSC_TEST(mstsc_endpoint_accepts_bare_ipv6) {
    MstscEndpoint ep;
    CHECK(rtsc::gui::ParseMstscEndpoint("2001:db8::5", ep));
    CHECK(ep.host == "2001:db8::5");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3389));
}

RTSC_TEST(mstsc_endpoint_rejects_bad_values) {
    MstscEndpoint ep;
    CHECK(!rtsc::gui::ParseMstscEndpoint("", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint(":3390", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("host:", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("host:0", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("host:65536", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("host:12x", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("host name", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("host\r\nInjected: 1", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("[::1]:0", ep));
    CHECK(!rtsc::gui::ParseMstscEndpoint("[]:3390", ep));
}

RTSC_TEST(mstsc_dimension_accepts_in_range) {
    uint16_t v = 0;
    CHECK(rtsc::gui::ParseMstscDimension("1", v));
    CHECK_EQ(v, static_cast<uint16_t>(1));
    CHECK(rtsc::gui::ParseMstscDimension("1920", v));
    CHECK_EQ(v, static_cast<uint16_t>(1920));
    CHECK(rtsc::gui::ParseMstscDimension("65535", v));
    CHECK_EQ(v, static_cast<uint16_t>(65535));
}

RTSC_TEST(mstsc_dimension_rejects_bad_values) {
    uint16_t v = 0;
    CHECK(!rtsc::gui::ParseMstscDimension("", v));
    CHECK(!rtsc::gui::ParseMstscDimension("0", v));
    CHECK(!rtsc::gui::ParseMstscDimension("65536", v));
    CHECK(!rtsc::gui::ParseMstscDimension("-1", v));
    CHECK(!rtsc::gui::ParseMstscDimension("12x", v));
    CHECK(!rtsc::gui::ParseMstscDimension(" 12", v));
}

RTSC_TEST(mstsc_cli_special_is_exact_match) {
    using rtsc::gui::CliSpecial;
    CHECK(rtsc::gui::ClassifyCliSpecial("--help") == CliSpecial::kHelp);
    CHECK(rtsc::gui::ClassifyCliSpecial("-h") == CliSpecial::kHelp);
    CHECK(rtsc::gui::ClassifyCliSpecial("/?") == CliSpecial::kHelp);
    CHECK(rtsc::gui::ClassifyCliSpecial("--version") == CliSpecial::kVersion);
    CHECK(rtsc::gui::ClassifyCliSpecial("-V") == CliSpecial::kVersion);
    // Slash options with a value must not be classified as help.
    CHECK(rtsc::gui::ClassifyCliSpecial("/h:1080") == CliSpecial::kNone);
    CHECK(rtsc::gui::ClassifyCliSpecial("/v:host") == CliSpecial::kNone);
    CHECK(rtsc::gui::ClassifyCliSpecial("host") == CliSpecial::kNone);
    CHECK(rtsc::gui::ClassifyCliSpecial("") == CliSpecial::kNone);
}

RTSC_TEST(mstsc_endpoint_explicit_values_win_over_rdp_file) {
    MstscEndpoint ep;
    CHECK(rtsc::gui::ResolveEndpoint("cli.example", 3390,
                                     "file.example:3391", ep));
    CHECK(ep.host == "cli.example");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3390));

    // No explicit port: the default, not the file's port.
    CHECK(rtsc::gui::ResolveEndpoint("cli.example", 0, "file.example:3391",
                                     ep));
    CHECK(ep.host == "cli.example");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3389));
}

RTSC_TEST(mstsc_endpoint_falls_back_to_rdp_file) {
    MstscEndpoint ep;
    CHECK(rtsc::gui::ResolveEndpoint("", 0, "file.example:3391", ep));
    CHECK(ep.host == "file.example");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3391));

    CHECK(rtsc::gui::ResolveEndpoint("", 0, "file.example", ep));
    CHECK(ep.host == "file.example");
    CHECK_EQ(ep.port, static_cast<uint16_t>(3389));
}

RTSC_TEST(mstsc_endpoint_rejects_missing_or_invalid_sources) {
    MstscEndpoint ep;
    CHECK(!rtsc::gui::ResolveEndpoint("", 0, "", ep));
    CHECK(!rtsc::gui::ResolveEndpoint("", 0, "bad host", ep));
    CHECK(!rtsc::gui::ResolveEndpoint("", 0, "host:0", ep));
}

RTSC_TEST(mstsc_full_address_omits_the_default_port) {
    CHECK(rtsc::gui::FormatFullAddress("server.example", 3389) ==
          "server.example");
    CHECK(rtsc::gui::FormatFullAddress("server.example", 3390) ==
          "server.example:3390");
}

RTSC_TEST(mstsc_full_address_brackets_bare_ipv6) {
    CHECK(rtsc::gui::FormatFullAddress("::1", 3389) == "[::1]");
    CHECK(rtsc::gui::FormatFullAddress("::1", 3390) == "[::1]:3390");
    // Already bracketed input is not bracketed twice.
    CHECK(rtsc::gui::FormatFullAddress("[::1]", 3389) == "[::1]");
}

RTSC_TEST(mstsc_channel_list_honours_redirection_flags) {
    using rtsc::gui::BuildStaticChannelNames;
    const std::vector<std::string> all =
        BuildStaticChannelNames(false, false, true, true);
    CHECK_EQ(all.size(), static_cast<size_t>(3));
    CHECK(all[0] == "rdpdr");
    CHECK(all[1] == "cliprdr");
    CHECK(all[2] == "rdpsnd");

    const std::vector<std::string> no_clipboard =
        BuildStaticChannelNames(false, false, false, true);
    CHECK_EQ(no_clipboard.size(), static_cast<size_t>(2));
    CHECK(no_clipboard[0] == "rdpdr");
    CHECK(no_clipboard[1] == "rdpsnd");

    const std::vector<std::string> no_audio =
        BuildStaticChannelNames(false, false, true, false);
    CHECK_EQ(no_audio.size(), static_cast<size_t>(2));
    CHECK(no_audio[0] == "rdpdr");
    CHECK(no_audio[1] == "cliprdr");

    const std::vector<std::string> neither =
        BuildStaticChannelNames(false, false, false, false);
    CHECK_EQ(neither.size(), static_cast<size_t>(1));
    CHECK(neither[0] == "rdpdr");

    const std::vector<std::string> extras =
        BuildStaticChannelNames(true, true, true, true);
    CHECK_EQ(extras.size(), static_cast<size_t>(5));
    CHECK(extras[3] == "rail");
    CHECK(extras[4] == "drdynvc");

    // The RDPGFX graphics pipeline rides on drdynvc ([MS-RDPEGFX] 1.5.1): a
    // client that supports graphics must advertise drdynvc even when neither
    // USB redirection nor dynamic display resize is requested.
    const std::vector<std::string> gfx_only =
        BuildStaticChannelNames(false, false, false, false, true);
    CHECK_EQ(gfx_only.size(), static_cast<size_t>(2));
    CHECK(gfx_only[0] == "rdpdr");
    CHECK(gfx_only[1] == "drdynvc");

    // Graphics does not change the order of the other channels.
    const std::vector<std::string> gfx_with_rest =
        BuildStaticChannelNames(true, false, true, true, true);
    CHECK_EQ(gfx_with_rest.size(), static_cast<size_t>(5));
    CHECK(gfx_with_rest[0] == "rdpdr");
    CHECK(gfx_with_rest[1] == "cliprdr");
    CHECK(gfx_with_rest[2] == "rdpsnd");
    CHECK(gfx_with_rest[3] == "rail");
    CHECK(gfx_with_rest[4] == "drdynvc");
}

RTSC_TEST(mstsc_connection_request_to_args_keeps_positions) {
    rtsc::gui::ConnectionRequest req;
    req.host = "server.example";
    req.port = 3390;
    req.domain = "CONTOSO";
    req.user = "alice";
    req.password = "secret";
    const std::vector<std::string> args = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(args.size(), 5u);
    CHECK(args[0] == "server.example");
    CHECK(args[1] == "3390");
    CHECK(args[2] == "CONTOSO");
    CHECK(args[3] == "alice");
    CHECK(args[4] == "secret");
}

RTSC_TEST(mstsc_connection_request_tls_insecure_appends_switch) {
    rtsc::gui::ConnectionRequest req;
    req.host = "host";
    req.tls_insecure = true;
    const std::vector<std::string> args = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(args.size(), 6u);
    CHECK(args[5] == "--tls-insecure");

    rtsc::gui::ConnectionRequest off;
    off.host = "host";
    CHECK_EQ(rtsc::gui::ConnectionRequestToArgs(off).size(), 5u);
}

RTSC_TEST(mstsc_connection_request_empty_fields_stay_in_place) {
    rtsc::gui::ConnectionRequest req;
    req.host = "host";
    // domain/user/password all empty: the vector must still be 5 long so a
    // later field cannot shift into an earlier slot.
    const std::vector<std::string> args = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(args.size(), 5u);
    CHECK(args[0] == "host");
    CHECK(args[1] == "3389");  // default port
    CHECK(args[2].empty());
    CHECK(args[3].empty());
    CHECK(args[4].empty());
}

RTSC_TEST(mstsc_connection_request_display_fields) {
    rtsc::gui::ConnectionRequest req;
    req.host = "host";
    req.width = 1920;
    req.height = 1080;
    req.color_bpp = 16;
    const std::vector<std::string> args = rtsc::gui::ConnectionRequestToArgs(req);
    // host port domain user password width height --bpp 16
    CHECK_EQ(args.size(), 9u);
    CHECK(args[5] == "1920");
    CHECK(args[6] == "1080");
    CHECK(args[7] == "--bpp");
    CHECK(args[8] == "16");

    // No geometry and the default colour depth: only the five base slots.
    rtsc::gui::ConnectionRequest plain;
    plain.host = "host";
    CHECK_EQ(rtsc::gui::ConnectionRequestToArgs(plain).size(), 5u);

    // Geometry without a colour override keeps the three extra slots.
    rtsc::gui::ConnectionRequest geo;
    geo.host = "host";
    geo.width = 800;
    geo.height = 600;
    CHECK_EQ(rtsc::gui::ConnectionRequestToArgs(geo).size(), 7u);
}

// An empty colour-depth field must mean "use the default", not "send --bpp 0".
// The dialog clears the field when the operator deletes the digits; emitting
// --bpp 0 then makes the re-entered parser reject the whole connection.
// 32-bit is the session default and must not be emitted as an explicit --bpp:
// a dialog that leaves the colour field empty (or types the default depth)
// keeps the front-end default instead of forcing a redundant switch. A cleared
// colour field flows through as "no preference".
// A .rdp double-click feeds the no-target dialog with the file's full
// address, which may include :port. The dialog host box must not show
// host:3390; the port must be split into its own field so the user sees
// distinct host and port and a changed port is honoured.
RTSC_TEST(mstsc_rdp_full_address_splits_host_and_port) {
    // The no-target dialog is fed from a .rdp file whose full address may be
    // "host:port". It must split that into distinct host/port fields before
    // seeding the dialog, so the port is visible and a changed value sticks.
    // ParseMstscEndpoint is the pure splitter (handles [ipv6]:port too).
    rtsc::gui::MstscEndpoint ep;
    CHECK(rtsc::gui::ParseMstscEndpoint("host:3390", ep));
    CHECK(ep.host == "host");
    CHECK(ep.port == 3390);
}
RTSC_TEST(mstsc_connection_request_default_colour_omits_bpp) {
    rtsc::gui::ConnectionRequest req;
    req.host = "host";
    req.width = 800;
    req.height = 600;
    // color_bpp defaults to 32 in the struct (the "no preference" value).
    const std::vector<std::string> args = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(args.size(), 7u);  // 5 base + width + height
    CHECK(args[5] == "800");
    CHECK(args[6] == "600");
    for (const std::string& a : args) {
        CHECK(a != "--bpp");
    }

    // A non-default depth is still emitted.
    req.color_bpp = 16;
    const std::vector<std::string> args16 =
        rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(args16.size(), 9u);
    CHECK(args16[7] == "--bpp");
    CHECK(args16[8] == "16");
}

RTSC_TEST(mstsc_parse_toggle_value_three_states) {
    bool v = false;
    CHECK(rtsc::gui::ParseToggleValue("true", v));
    CHECK(v);
    CHECK(rtsc::gui::ParseToggleValue("false", v));
    CHECK(!v);
    // Anything else is a usage error, not a silent default.
    CHECK(!rtsc::gui::ParseToggleValue("yes", v));
    CHECK(!rtsc::gui::ParseToggleValue("1", v));
    CHECK(!rtsc::gui::ParseToggleValue("", v));
    // The value is left untouched on failure so a caller's prior state cannot
    // be mistaken for the parsed result.
    v = true;
    CHECK(!rtsc::gui::ParseToggleValue("bogus", v));
    CHECK(v);
}

RTSC_TEST(mstsc_parse_dialog_toggle_three_states) {
    CHECK_EQ(rtsc::gui::ParseDialogToggle("1"), 1);
    CHECK_EQ(rtsc::gui::ParseDialogToggle("0"), 2);
    CHECK_EQ(rtsc::gui::ParseDialogToggle(""), 0);
    // A garbled debug command must never be read as "on".
    CHECK_EQ(rtsc::gui::ParseDialogToggle("yes"), 0);
    CHECK_EQ(rtsc::gui::ParseDialogToggle("true"), 0);
    CHECK_EQ(rtsc::gui::ParseDialogToggle("-1"), 0);
}

RTSC_TEST(mstsc_connection_request_local_resources_emit_explicit_switches) {
    rtsc::gui::ConnectionRequest req;
    req.host = "host";
    // Unset resources emit nothing: the front-end default applies.
    CHECK_EQ(rtsc::gui::ConnectionRequestToArgs(req).size(), 5u);

    req.clipboard = 2;  // explicitly off
    req.audio = 1;      // explicitly on
    const std::vector<std::string> args = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(args.size(), 7u);  // 5 slots + --no-clipboard + --audio=true
    CHECK(args[5] == "--no-clipboard");
    CHECK(args[6] == "--audio=true");

    req.clipboard = 1;  // explicitly on
    const std::vector<std::string> args2 = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(args2.size(), 7u);  // 5 slots + --clipboard=true + --audio=true
    CHECK(args2[5] == "--clipboard=true");
    CHECK(args2[6] == "--audio=true");
}

// The drive / COM / printer redirections the dialog now offers must reach the
// child process as explicit switches. An unset code stays silent (front-end
// default applies); 1 is the on form and 2 the explicit off form that beats
// both the environment variable and the .rdp file.
// The credential-repair dialog hands back three-state resource codes that must
// merge onto defaults already resolved from CLI > env > .rdp. 0 must not
// clobber the default (the user never touched the box), 1 forces the wildcard
// on, 2 forces it off. Dropping this merge made the third dialog row inert.
RTSC_TEST(mstsc_dialog_local_resources_merge_three_state) {
    using rtsc::gui::MergeDialogLocalResources;

    // Unset everywhere: every default survives untouched.
    const auto unset = MergeDialogLocalResources(0, 0, 0, "C,E", true, false);
    CHECK(unset.drive_spec == "C,E");
    CHECK(unset.com_ports);
    CHECK(!unset.printers);

    // Explicit on: drives become the wildcard, both flags on.
    const auto on = MergeDialogLocalResources(1, 1, 1, "", false, false);
    CHECK(on.drive_spec == "ALL");
    CHECK(on.com_ports);
    CHECK(on.printers);

    // Explicit off beats a non-empty default.
    const auto off = MergeDialogLocalResources(2, 2, 2, "C,E", true, true);
    CHECK(off.drive_spec.empty());
    CHECK(!off.com_ports);
    CHECK(!off.printers);

    // Independent fields: only the drive code is set.
    const auto mixed = MergeDialogLocalResources(1, 0, 0, "D", false, true);
    CHECK(mixed.drive_spec == "ALL");
    CHECK(!mixed.com_ports);
    CHECK(mixed.printers);

    // A garbled code (3) is treated as unset, never as on.
    const auto garbled = MergeDialogLocalResources(3, 3, 3, "D", true, false);
    CHECK(garbled.drive_spec == "D");
    CHECK(garbled.com_ports);
    CHECK(!garbled.printers);
}

RTSC_TEST(mstsc_connection_request_emits_usb_whitelist) {
    rtsc::gui::ConnectionRequest req;
    req.host = "host";
    req.usb = 1;
    req.usb_spec = "046D:C52B,04F2:B6D8";
    const std::vector<std::string> on = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK(on.size() >= 6u);
    bool found = false;
    for (const auto& a : on) {
        if (a == "--usb-spec=046D:C52B,04F2:B6D8") found = true;
    }
    CHECK(found);
    // Explicit off suppresses the whitelist.
    req.usb = 2;
    const std::vector<std::string> off = rtsc::gui::ConnectionRequestToArgs(req);
    bool no_usb = false;
    for (const auto& a : off) {
        if (a == "--no-usb") no_usb = true;
    }
    CHECK(no_usb);
}

RTSC_TEST(mstsc_connection_request_emits_drives_com_printer_switches) {
    rtsc::gui::ConnectionRequest req;
    req.host = "host";
    CHECK_EQ(rtsc::gui::ConnectionRequestToArgs(req).size(), 5u);

    req.drives = 1;
    req.com_ports = 1;
    req.printers = 1;
    const std::vector<std::string> on = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(on.size(), 8u);
    CHECK(on[5] == "--drives=ALL");
    CHECK(on[6] == "--redirect-com");
    CHECK(on[7] == "--redirect-printers");

    req.drives = 2;
    req.com_ports = 2;
    req.printers = 2;
    const std::vector<std::string> off = rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(off.size(), 8u);
    CHECK(off[5] == "--no-drives");
    CHECK(off[6] == "--no-redirect-com");
    CHECK(off[7] == "--no-redirect-printers");

    // Each field is independent: one on, one off, one unset.
    req.drives = 1;
    req.com_ports = 2;
    req.printers = 0;
    const std::vector<std::string> mixed =
        rtsc::gui::ConnectionRequestToArgs(req);
    CHECK_EQ(mixed.size(), 7u);
    CHECK(mixed[5] == "--drives=ALL");
    CHECK(mixed[6] == "--no-redirect-com");
}

RTSC_TEST(mstsc_keyboard_hook_maps_to_win_key_mode) {
    using rtsc::gui::KeyboardHookToWinKeyMode;
    using rtsc::ui::WinKeyMode;
    // Microsoft "keyboardhook": 0 local, 1 remote, 2 remote-only-fullscreen,
    // 3 local-only-fullscreen (no exact UI equivalent -> kLocal).
CHECK(KeyboardHookToWinKeyMode(0) == WinKeyMode::kLocal);
    CHECK(KeyboardHookToWinKeyMode(1) == WinKeyMode::kRemote);
    CHECK(KeyboardHookToWinKeyMode(2) == WinKeyMode::kFullscreenOnly);
    CHECK(KeyboardHookToWinKeyMode(3) == WinKeyMode::kLocal);

    CHECK(KeyboardHookToWinKeyMode(4) == WinKeyMode::kFullscreenOnly);
    CHECK(KeyboardHookToWinKeyMode(-1) == WinKeyMode::kFullscreenOnly);
}

RTSC_TEST(mstsc_needs_dynamic_channel_transport_gates_on_any_consumer) {
    using rtsc::gui::NeedsDynamicChannelTransport;
    // Each consumer of the drdynvc channel independently requires the
    // transport, mirroring BuildStaticChannelNames' drdynvc entry.
    CHECK(NeedsDynamicChannelTransport(true, false, false));  // USB gate
    CHECK(NeedsDynamicChannelTransport(false, true, false));  // display resize
    // RDPGFX alone: the transport must exist even without USB redirection or
    // dynamic display resize, otherwise the advertised drdynvc channel
    // (BuildStaticChannelNames graphics=true) has no RdpGfxClient consumer.
    CHECK(NeedsDynamicChannelTransport(false, false, true));
    CHECK(!NeedsDynamicChannelTransport(false, false, false));
    CHECK(NeedsDynamicChannelTransport(true, true, true));
}

// Microphone redirection (RDPEAI, --microphone) rides on the same drdynvc
// transport as USB / display control / RDPGFX. The advertisement predicate and
// the transport gate must stay in lockstep, exactly as they do for graphics:
// a microphone requested but not advertised is silently lost, and a transport
// with no consumer leaves the channel idle.
RTSC_TEST(mstsc_microphone_requires_and_drives_drdynvc) {
    using rtsc::gui::BuildStaticChannelNames;
    using rtsc::gui::NeedsDynamicChannelTransport;

    // Advertised when the operator asked for the microphone, and absent when
    // they did not. No other channel list changes.
    const std::vector<std::string> on =
        BuildStaticChannelNames(false, false, true, true, false, true);
    CHECK(std::find(on.begin(), on.end(), "drdynvc") != on.end());
    CHECK_EQ(on.size(), static_cast<size_t>(4));  // rdpdr cliprdr rdpsnd drdynvc

    const std::vector<std::string> off =
        BuildStaticChannelNames(false, false, true, true, false, false);
    CHECK(std::find(off.begin(), off.end(), "drdynvc") == off.end());
    CHECK_EQ(off.size(), static_cast<size_t>(3));

    // Default (argument omitted) must keep the historical behaviour: no
    // microphone, no extra channel.
    const std::vector<std::string> unset =
        BuildStaticChannelNames(false, false, true, true);
    CHECK(std::find(unset.begin(), unset.end(), "drdynvc") == unset.end());

    // The transport gate agrees with the advertisement in both directions.
    CHECK(NeedsDynamicChannelTransport(false, false, false, true));
    CHECK(!NeedsDynamicChannelTransport(false, false, false, false));
    CHECK(rtsc::gui::kAudioInputChannelName == std::string("drdynvc"));
}

RTSC_TEST(mstsc_camera_drives_the_usb_transport_and_the_device_gate) {
    using rtsc::gui::BuildStaticChannelNames;
    using rtsc::gui::NeedsDynamicChannelTransport;

    // A camera request alone must advertise drdynvc: URBDRC carries the USB
    // device redirection the camera rides on. Before the fix BuildStaticChannelNames
    // ignored the camera, so a --camera-only session never advertised the channel
    // and the camera was silently dropped.
    const std::vector<std::string> on =
        BuildStaticChannelNames(false, false, true, true, false, false, true);
    CHECK(std::find(on.begin(), on.end(), "drdynvc") != on.end());

    // ... and the transport gate must agree, otherwise the channel is announced
    // but never instantiated.
    CHECK(NeedsDynamicChannelTransport(false, false, false, false, true));
    CHECK(!NeedsDynamicChannelTransport(false, false, false, false, false));

    // The default (argument omitted) keeps the historical list.
    const std::vector<std::string> unset =
        BuildStaticChannelNames(false, false, true, true);
    CHECK(std::find(unset.begin(), unset.end(), "drdynvc") == unset.end());
}

RTSC_TEST(mstsc_connection_request_carries_microphone_and_camera) {
    rtsc::gui::ConnectionRequest req;
    req.host = "server.example";
    // The microphone/camera switches were parsed from the command line but
    // ConnectionRequestToArgs dropped them, so a dialog-confirmed connection
    // silently lost both redirections.
    req.microphone = 1;
    req.camera = 2;
    const std::vector<std::string> args =
        rtsc::gui::ConnectionRequestToArgs(req);
    CHECK(std::find(args.begin(), args.end(), "--microphone=true") !=
          args.end());
    CHECK(std::find(args.begin(), args.end(), "--no-camera") != args.end());

    // Unset (0) emits nothing, so the front-end default still applies.
    rtsc::gui::ConnectionRequest unset;
    unset.host = "server.example";
    const std::vector<std::string> bare =
        rtsc::gui::ConnectionRequestToArgs(unset);
    CHECK(std::find(bare.begin(), bare.end(), "--microphone=true") ==
          bare.end());
    CHECK(std::find(bare.begin(), bare.end(), "--no-camera") == bare.end());

    // The explicit off form must reach the parser as well.
    rtsc::gui::ConnectionRequest off;
    off.host = "server.example";
    off.microphone = 2;
    off.camera = 1;
    const std::vector<std::string> both =
        rtsc::gui::ConnectionRequestToArgs(off);
    CHECK(std::find(both.begin(), both.end(), "--no-microphone") != both.end());
    CHECK(std::find(both.begin(), both.end(), "--camera=true") != both.end());
}

// The connection dialog that re-fills missing credentials must channel its
// clipboard/audio/microphone/camera choices into the redirection flags. The
// three-state merge is a pure function so this is checkable without a desktop:
// 0 (unset) keeps the command-line/.rdp default, 1/2 override it in both
// directions.
RTSC_TEST(mstsc_dialog_toggle_merges_into_the_redirect_flag) {
    // Unset keeps the current value, in both directions.
    CHECK(rtsc::gui::ApplyDialogToggle(0, true));
    CHECK(!rtsc::gui::ApplyDialogToggle(0, false));
    // Explicit on overrides both an on and an off default.
    CHECK(rtsc::gui::ApplyDialogToggle(1, false));
    CHECK(rtsc::gui::ApplyDialogToggle(1, true));
    // Explicit off overrides both directions too.
    CHECK(!rtsc::gui::ApplyDialogToggle(2, true));
    CHECK(!rtsc::gui::ApplyDialogToggle(2, false));
}

// The missing-resource note must list every resource type that is absent.
// Each requested-but-absent category must be named, and none may leak into
// the note when the category is fine. This is the text the desktop dialog
// shows when a redirection cannot be satisfied.
RTSC_TEST(mstsc_missing_resources_note_lists_each_absent_category) {
    const std::string all =
        rtsc::gui::MissingResourcesNote(true, true, true, true, true, true);
    CHECK(all.find("audio") != std::string::npos);
    CHECK(all.find("serial") != std::string::npos);
    CHECK(all.find("printers") != std::string::npos);
    CHECK(all.find("usb") != std::string::npos);
    CHECK(all.find("drives") != std::string::npos);
    const std::string serial_only =
        rtsc::gui::MissingResourcesNote(false, true, false, false, false, false);
    CHECK(serial_only.find("serial") != std::string::npos);
    CHECK(serial_only.find("audio") == std::string::npos);
    CHECK(serial_only.find("printers") == std::string::npos);
    CHECK(serial_only.find("usb") == std::string::npos);
    CHECK(serial_only.find("drives") == std::string::npos);
    const std::string drives_only =
        rtsc::gui::MissingResourcesNote(false, false, false, false, true, false);
    CHECK(drives_only.find("drives") != std::string::npos);
    CHECK(drives_only.find("audio") == std::string::npos);
    CHECK(drives_only.find("serial") == std::string::npos);
    CHECK(drives_only.find("usb") == std::string::npos);
    const std::string none =
        rtsc::gui::MissingResourcesNote(false, false, false, false, false, false);
    CHECK(none.empty());
    const std::string usb_none_only =
        rtsc::gui::MissingResourcesNote(false, false, false, false, false, true);
    CHECK(usb_none_only.find("usb") != std::string::npos);
    CHECK(usb_none_only.find("audio") == std::string::npos);
    CHECK(usb_none_only.find("serial") == std::string::npos);
    CHECK(usb_none_only.find("printers") == std::string::npos);
    CHECK(usb_none_only.find("drives") == std::string::npos);

}

int main() { return ::rtsc::test::run_all("rtsc_mstsc_args_tests"); }
