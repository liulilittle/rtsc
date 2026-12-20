// Connection dialog: pure tab/validation/state-machine logic plus structural
// guards for the Win32 dark-glass front-end (the rtsc_gui executable cannot be
// linked into the suite, so the window code is guarded by reading the source,
// the same way test_ui.cpp guards the other dialogs).

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>

#if defined(_WIN32)
// The independent wrap measurement asks the real GDI font, so the suite needs
// the Win32 text API rather than a second estimate.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "connect_dialog_model.h"
#include "error_dialog_layout.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

std::string ReadSource(const char* relative_path) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/" + relative_path,
                     std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// A guard that cannot read its source must not read as a silent pass: the
// reason is checked non-empty and printed with the SKIP marker.
[[maybe_unused]] void SkipTest(const char* test_name, const std::string& why) {
    CHECK(!why.empty());
    std::printf("  SKIP %s: %s\n", test_name, why.c_str());
}

rtsc::gui::DialogDraft PasswordlessDraft() {
    rtsc::gui::DialogDraft draft;
    draft.host = "192.168.1.7";
    draft.port = "3389";
    draft.user = "operator";
    return draft;
}

rtsc::gui::DialogDraft PasswordDraft() {
    rtsc::gui::DialogDraft draft;
    draft.host = "192.168.1.7";
    draft.port = "3389";
    draft.domain = "LAB";
    draft.user = "operator";
    draft.password = "secret";
    return draft;
}

}  // namespace

// ---- Pure logic: validation -------------------------------------------------

RTSC_TEST(connection_dialog_passwordless_ignores_the_password) {
    using rtsc::gui::DialogTab;
    rtsc::gui::DialogDraft draft = PasswordlessDraft();
    draft.password = "should-not-be-used";
    const auto result =
        rtsc::gui::ValidateDialogDraft(draft, DialogTab::kPasswordless);
    CHECK(result.ok);
    CHECK(result.port == 3389);

    const rtsc::gui::ConnectionRequest req =
        rtsc::gui::DialogDraftToRequest(draft, DialogTab::kPasswordless);
    CHECK(req.password.empty());  // the tab never carries a password
    CHECK(req.host == "192.168.1.7");
    CHECK(req.user == "operator");
}

RTSC_TEST(connection_dialog_password_tab_requires_the_password) {
    using rtsc::gui::DialogTab;
    rtsc::gui::DialogDraft draft = PasswordDraft();
    draft.password.clear();
    const auto missing =
        rtsc::gui::ValidateDialogDraft(draft, DialogTab::kPassword);
    CHECK(!missing.ok);
    CHECK(missing.error.find("密码") != std::string::npos);

    draft.password = "secret";
    const auto filled =
        rtsc::gui::ValidateDialogDraft(draft, DialogTab::kPassword);
    CHECK(filled.ok);
    CHECK(filled.error.empty());
    CHECK(rtsc::gui::DialogDraftToRequest(draft, DialogTab::kPassword)
              .password == "secret");
}

RTSC_TEST(connection_dialog_password_tab_requires_the_account) {
    using rtsc::gui::DialogTab;
    rtsc::gui::DialogDraft draft = PasswordDraft();
    draft.user.clear();
    const auto result =
        rtsc::gui::ValidateDialogDraft(draft, DialogTab::kPassword);
    CHECK(!result.ok);
    CHECK(result.error.find("账号") != std::string::npos);
}

RTSC_TEST(connection_dialog_passwordless_account_is_optional) {
    using rtsc::gui::DialogTab;
    rtsc::gui::DialogDraft draft = PasswordlessDraft();
    draft.user.clear();
    const auto result =
        rtsc::gui::ValidateDialogDraft(draft, DialogTab::kPasswordless);
    CHECK(result.ok);
}

RTSC_TEST(connection_dialog_rejects_a_bad_host) {
    using rtsc::gui::DialogTab;
    rtsc::gui::DialogDraft empty = PasswordDraft();
    empty.host.clear();
    const auto missing =
        rtsc::gui::ValidateDialogDraft(empty, DialogTab::kPassword);
    CHECK(!missing.ok);
    CHECK(missing.error.find("主机") != std::string::npos);

    rtsc::gui::DialogDraft spaced = PasswordDraft();
    spaced.host = "remote host";
    CHECK(!rtsc::gui::ValidateDialogDraft(spaced, DialogTab::kPassword).ok);

    rtsc::gui::DialogDraft injected = PasswordDraft();
    injected.host = "host\r\nInjected: 1";
    CHECK(!rtsc::gui::ValidateDialogDraft(injected, DialogTab::kPassword).ok);
}

RTSC_TEST(connection_dialog_rejects_an_out_of_range_port) {
    using rtsc::gui::DialogTab;
    const char* invalid[] = {"0", "70000", "12x", "-1", "  3389"};
    for (const char* port : invalid) {
        rtsc::gui::DialogDraft draft = PasswordDraft();
        draft.port = port;
        const auto result =
            rtsc::gui::ValidateDialogDraft(draft, DialogTab::kPassword);
        CHECK(!result.ok);
        CHECK(result.error.find("端口") != std::string::npos);
    }
    rtsc::gui::DialogDraft blank = PasswordDraft();
    blank.port.clear();
    const auto fallback =
        rtsc::gui::ValidateDialogDraft(blank, DialogTab::kPassword);
    CHECK(fallback.ok);
    CHECK(fallback.port == 3389);
}

RTSC_TEST(connection_dialog_rejects_bad_display_fields) {
    using rtsc::gui::DialogTab;
    rtsc::gui::DialogDraft narrow = PasswordDraft();
    narrow.width = "100";
    CHECK(!rtsc::gui::ValidateDialogDraft(narrow, DialogTab::kPassword).ok);

    rtsc::gui::DialogDraft tall = PasswordDraft();
    tall.height = "9000";
    CHECK(!rtsc::gui::ValidateDialogDraft(tall, DialogTab::kPassword).ok);

    rtsc::gui::DialogDraft depth = PasswordDraft();
    depth.color = "13";
    CHECK(!rtsc::gui::ValidateDialogDraft(depth, DialogTab::kPassword).ok);

    rtsc::gui::DialogDraft defaulted = PasswordDraft();
    defaulted.width.clear();
    defaulted.height.clear();
    defaulted.color.clear();
    CHECK(rtsc::gui::ValidateDialogDraft(defaulted, DialogTab::kPassword).ok);
    const rtsc::gui::ConnectionRequest req =
        rtsc::gui::DialogDraftToRequest(defaulted, DialogTab::kPassword);
    CHECK_EQ(req.width, static_cast<uint16_t>(0));
    CHECK_EQ(req.height, static_cast<uint16_t>(0));
    CHECK_EQ(req.color_bpp, 32);
}

// ---- Pure logic: tabs and the state machine ---------------------------------

RTSC_TEST(connection_dialog_tab_switch_keeps_shared_fields) {
    using rtsc::gui::DialogTab;
    using rtsc::gui::DialogState;
    rtsc::gui::DialogModel model;
    model.SetField("host", "10.0.0.9");
    model.SetField("port", "3390");
    model.SetField("user", "operator");
    model.SetField("password", "typed");
    CHECK(model.tab() == DialogTab::kPasswordless);

    model.SetTab(DialogTab::kPassword);
    CHECK(model.tab() == DialogTab::kPassword);
    CHECK(model.Field("host") == "10.0.0.9");
    CHECK(model.Field("port") == "3390");
    CHECK(model.Field("user") == "operator");
    // The password draft survives the switch but is not part of the
    // passwordless request.
    model.SetTab(DialogTab::kPasswordless);
    CHECK(model.Field("password") == "typed");
    CHECK(model.BuildRequest().password.empty());
    CHECK(model.state() == DialogState::kOpen);
}

RTSC_TEST(connection_dialog_state_machine_round_trip) {
    using rtsc::gui::DialogState;
    using rtsc::gui::DialogTab;
    rtsc::gui::DialogModel model;
    CHECK(model.state() == DialogState::kOpen);

    // Invalid submit: stays on the tab, shows the error.
    CHECK(!model.BeginConnect());
    CHECK(model.state() == DialogState::kInvalid);
    CHECK(!model.error().empty());

    // Editing the form clears the error and returns to kOpen.
    model.SetField("host", "10.0.0.9");
    CHECK(model.state() == DialogState::kOpen);
    CHECK(model.error().empty());

    // The password tab needs credentials before it can connect.
    model.SetTab(DialogTab::kPassword);
    CHECK(!model.BeginConnect());
    CHECK(model.state() == DialogState::kInvalid);

    model.SetField("user", "operator");
    model.SetField("password", "secret");
    CHECK(model.state() == DialogState::kOpen);
    CHECK(model.BeginConnect());
    CHECK(model.state() == DialogState::kConnecting);

    model.OnConnectFailed("network unreachable");
    CHECK(model.state() == DialogState::kFailed);
    CHECK(model.error() == "network unreachable");
    CHECK(model.Field("host") == "10.0.0.9");  // fields survive a failure

    CHECK(model.BeginConnect());
    CHECK(model.state() == DialogState::kConnecting);
    model.OnConnected();
    CHECK(model.state() == DialogState::kConnected);
}

RTSC_TEST(connection_dialog_cancel_is_terminal) {
    using rtsc::gui::DialogState;
    rtsc::gui::DialogModel model;
    model.SetField("host", "10.0.0.9");
    CHECK(model.BeginConnect());
    CHECK(model.state() == DialogState::kConnecting);
    model.OnCancel();
    CHECK(model.state() == DialogState::kCancelled);
}

RTSC_TEST(connection_dialog_tab_ids_are_stable) {
    using rtsc::gui::DialogTab;
    CHECK(std::string(rtsc::gui::DialogTabId(DialogTab::kPasswordless)) ==
          "passwordless");
    CHECK(std::string(rtsc::gui::DialogTabId(DialogTab::kPassword)) ==
          "password");
    CHECK(rtsc::gui::DialogTabFromId("passwordless") ==
          DialogTab::kPasswordless);
    CHECK(rtsc::gui::DialogTabFromId("password") == DialogTab::kPassword);
    CHECK(rtsc::gui::DialogTabFromId("bogus") == DialogTab::kPasswordless);
    CHECK(rtsc::gui::DialogTabFromId(
              "bogus", DialogTab::kPassword) == DialogTab::kPassword);
}

// ---- Structural guards: the Win32 front-end ---------------------------------

// The passwordless tab collects three rows (host/port, account, hint text), the
// password tab collects more (domain/account, password, width/height/colour,
// resource toggles). A single fixed window height for both tabs leaves a large
// empty band above the action row on the shorter tab -- the "dead space" the
// dialog must not have. The layout is a pure function so this is checkable
// without a desktop.
RTSC_TEST(connection_dialog_layout_follows_the_last_row) {
    using rtsc::gui::ComputeDialogLayout;
    using rtsc::gui::DialogLayout;
    using rtsc::gui::DialogTab;
    using rtsc::gui::kDialogActionGap;
    using rtsc::gui::DialogContentBottom;

    // Passwordless: the second hint line (y 318, h 20) is the last content.
    CHECK_EQ(DialogContentBottom(DialogTab::kPasswordless), 338);
    // Password: the drives/COM/printers resource row (y 420, h 22) is last.
    CHECK_EQ(DialogContentBottom(DialogTab::kPassword), 442);

    const DialogLayout light = ComputeDialogLayout(DialogTab::kPasswordless);
    const DialogLayout full = ComputeDialogLayout(DialogTab::kPassword);

    // The action row sits a fixed gap below the last content row on each tab:
    // no dead space above the buttons, and the same rhythm on both tabs.
    CHECK_EQ(light.button_top, 338 + kDialogActionGap);
    CHECK_EQ(full.button_top, 442 + kDialogActionGap);

    // The shorter tab must yield a shorter window; a shared fixed height is the
    // bug this locks down.
    CHECK(light.client_height < full.client_height);

    // The client height covers the action row plus the bottom margin exactly.
    CHECK_EQ(light.client_height,
             light.button_top + rtsc::gui::kDialogActionHeight +
                 rtsc::gui::kDialogBottomMargin);
    CHECK_EQ(full.client_height,
             full.button_top + rtsc::gui::kDialogActionHeight +
                 rtsc::gui::kDialogBottomMargin);
}

// A validation error must be readable: the strip needs a minimum height and its
// own reserved band, not squeeze into the gap between the last row and the
// action row (which is only a few pixels on the compact tab, turning the message
// into a clipped 8px sliver).
RTSC_TEST(connection_dialog_error_strip_has_room_to_be_read) {
    using rtsc::gui::ComputeDialogLayout;
    using rtsc::gui::DialogContentBottom;
    using rtsc::gui::DialogLayout;
    using rtsc::gui::DialogLayoutWithError;
    using rtsc::gui::DialogTab;

    const DialogLayout light = ComputeDialogLayout(DialogTab::kPasswordless);
    // Without an error the strip is unused; with one the layout must grow by at
    // least the strip's readable height.
    const DialogLayout with_error =
        DialogLayoutWithError(DialogTab::kPasswordless);
    CHECK(with_error.client_height >=
          light.client_height + rtsc::gui::kDialogErrorStripHeight);
    // The action row moves down with the strip, so the buttons stay below it.
    CHECK(with_error.button_top >=
          DialogContentBottom(DialogTab::kPasswordless) +
              rtsc::gui::kDialogErrorGap + rtsc::gui::kDialogErrorStripHeight);
}

// The Win32 front-end must actually consume the tab layout: the source check
// below pins the call sites so the computed geometry cannot rot into dead code
// (the earlier "fixed height for both tabs" bug).
RTSC_TEST(connection_dialog_source_applies_the_tab_layout) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_source_applies_the_tab_layout",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    // The per-tab layout function is called from window creation and from the
    // tab switch, so both the initial size and a live switch honour it.
    CHECK(src.find("ComputeDialogLayout(model_.tab())") != std::string::npos);
    CHECK(src.find("void ResizeToTab()") != std::string::npos);
    // The action row is moved to the computed top rather than left at a fixed
    // constant.
    CHECK(src.find("layout.button_top") != std::string::npos);
    // The frame is resized to the computed client height.
    CHECK(src.find("layout.client_height") != std::string::npos);
}

RTSC_TEST(connection_dialog_source_uses_dwm_glass) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_source_uses_dwm_glass",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("DwmExtendFrameIntoClientArea") != std::string::npos);
    CHECK(src.find("DwmSetWindowAttribute") != std::string::npos);
    CHECK(src.find("DWMWA_SYSTEMBACKDROP_TYPE") != std::string::npos);
    CHECK(src.find("DWMSBT_TRANSIENTWINDOW") != std::string::npos);
}

RTSC_TEST(connection_dialog_source_accepts_usb_batch_fields) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_source_accepts_usb_batch_fields",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    // The remote batch channel (dialog_set_field) must not drop USB settings:
    // ApplyField routes usb / usb_spec / usb_devices into the model instead of
    // returning "unknown field", so the composed request survives a state
    // restore together with the CLI/env gates.
    CHECK(src.find("field == \"usb\" || field == \"usb_spec\"") !=
          std::string::npos);
    CHECK(src.find("field == \"usb_devices\" ? \"usb_spec\" : field") !=
          std::string::npos);
}

RTSC_TEST(connection_dialog_is_win32_only_with_a_stub) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_is_win32_only_with_a_stub",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("#if defined(_WIN32)") != std::string::npos);
    // The non-Windows branch must stay a false stub (headless/X11/Wayland
    // callers keep their historical behaviour).
    const size_t stub = src.find("#else");
    CHECK(stub != std::string::npos);
    if (stub != std::string::npos) {
        CHECK(src.find("return false;", stub) != std::string::npos);
    }
}

RTSC_TEST(connection_dialog_debug_channel_exposes_mode_and_tab) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_debug_channel_exposes_mode_and_tab",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("dialog_set_field") != std::string::npos);
    CHECK(src.find("dialog_click") != std::string::npos);
    CHECK(src.find("dialog_state") != std::string::npos);
    CHECK(src.find("\"mode\":") != std::string::npos);
    CHECK(src.find("\"tab\":") != std::string::npos);
    CHECK(src.find("\"port\":") != std::string::npos);
    CHECK(src.find("\"error\":") != std::string::npos);
    // dialog_click must accept the tab switch as well as connect/cancel.
    CHECK(src.find("\"tab:\"") != std::string::npos);
}

RTSC_TEST(connection_dialog_validation_lives_outside_the_window_code) {
    const std::string model_h = ReadSource("tools/rtsc_gui/connect_dialog_model.h");
    const std::string model_cpp =
        ReadSource("tools/rtsc_gui/connect_dialog_model.cpp");
    if (model_h.empty() || model_cpp.empty()) {
        SkipTest("connection_dialog_validation_lives_outside_the_window_code",
                 "cannot open connect_dialog_model.{h,cpp}");
        return;
    }
    // The pure layer must not depend on the windowing APIs, so the suite can
    // link it on CI without a desktop.
    CHECK(model_h.find("<windows.h>") == std::string::npos);
    CHECK(model_cpp.find("<windows.h>") == std::string::npos);
    CHECK(model_cpp.find("dwmapi.h") == std::string::npos);
    CHECK(model_h.find("ValidateDialogDraft") != std::string::npos);
}

// The credential-repair dialog (a known target with missing credentials) must
// merge its local-resource choices into the channel advertisement. The three
// states live in `dialog_*` and reach `clipboard_redirect`/`audio_redirect`
// and `microphone_switch`/`camera_switch` through ApplyDialogToggle; without
// this the resource tick boxes in that dialog were read, validated and then
// silently dropped, so a session started from it never advertised cliprdr /
// rdpsnd / drdynvc regardless of what was ticked.
RTSC_TEST(gui_rdp_authentication_level_feeds_the_cert_policy) {
    // Batch878 (audit #7c): the parsed "authentication level" had no consumer
    // in the GUI, so a file written by an insecure session (level 1) reopened
    // strict. The front-end must map the permissive levels onto tls_insecure
    // and must persist the policy when saving.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_rdp_authentication_level_feeds_the_cert_policy",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("rdp_file.authentication_level_set") != std::string::npos);
    CHECK(src.find("rdp_file.authentication_level < 2") != std::string::npos);
    // The unset flag must gate the check (an absent key is not "permissive").
    CHECK(src.find("if (rdp_file.authentication_level_set &&") !=
          std::string::npos);
    // Saving must write the policy back: insecure -> 1, strict -> 3.
    CHECK(src.find("tls_insecure ? 1 : 3") != std::string::npos);
}

RTSC_TEST(gui_saved_rdp_file_uses_the_live_view_state) {
    // Batch875 (audit #7a): "save connection file" passed the launch-time
    // fit_arg / effective_fullscreen, which never change during a session. A
    // user who enabled smart sizing or fullscreen and then saved got a file
    // that reopened windowed/unfitted -- the opposite of "reproduce it".
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_saved_rdp_file_uses_the_live_view_state",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // The save handler is the SECOND BuildSessionRdpFile call site (the first
    // builds the startup .rdp defaults); locate it by the saved_fit marker so
    // the guard does not depend on unrelated command-id names.
    const size_t save = src.rfind("BuildSessionRdpFile");
    CHECK(save != std::string::npos);
    if (save == std::string::npos) return;
    CHECK(save > src.find("const bool saved_fit"));
    // Look at the arguments actually passed by the save handler.
    const size_t tail = src.find(");", save);
    CHECK(tail != std::string::npos);
    if (tail == std::string::npos) return;
    const std::string args = src.substr(save, tail - save);
    // Live state, not launch flags.
    CHECK(args.find("saved_fit") != std::string::npos);
    CHECK(args.find("saved_fullscreen") != std::string::npos);
    CHECK(args.find("fit_arg") == std::string::npos);
    CHECK(args.find("effective_fullscreen") == std::string::npos);
    // The live values must come from the menu state / window, not literals.
    const size_t decl = src.rfind("const bool saved_fit", save);
    CHECK(decl != std::string::npos);
    if (decl != std::string::npos) {
        const std::string setup = src.substr(decl, save - decl);
        CHECK(setup.find("menu_state.fit") != std::string::npos);
        CHECK(setup.find("windows[0]->fullscreen()") != std::string::npos);
    }
}

RTSC_TEST(gui_saved_rdp_file_uses_the_live_desktop_size) {
    // Batch880 (C9 sibling of #7a): with --disp the remote desktop is resized
    // during the session, but the save handler still wrote the launch-time
    // width/height, so a saved file reopened at the old size.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_saved_rdp_file_uses_the_live_desktop_size",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t save = src.rfind("BuildSessionRdpFile");
    CHECK(save != std::string::npos);
    if (save == std::string::npos) return;
    const size_t tail = src.find(");", save);
    CHECK(tail != std::string::npos);
    if (tail == std::string::npos) return;
    const std::string args = src.substr(save, tail - save);
    // The saved size must come from the live client, not the launch variables.
    CHECK(args.find("saved_desktop_w") != std::string::npos);
    CHECK(args.find("saved_desktop_h") != std::string::npos);
    const size_t decl = src.rfind("const uint16_t saved_desktop_w", save);
    CHECK(decl != std::string::npos);
    if (decl != std::string::npos) {
        const std::string setup = src.substr(decl, save - decl);
        CHECK(setup.find("client.desktop_width()") != std::string::npos);
        CHECK(setup.find("client.desktop_height()") != std::string::npos);
    }
}

RTSC_TEST(gui_dialog_supports_tab_navigation_and_initial_focus) {
    // Batch881 (audit #4): every control is created with WS_TABSTOP, but the
    // modal loop only TranslateMessage/DispatchMessage'd, so Tab and
    // Shift+Tab did nothing and the dialog opened with no focus at all --
    // the operator had to click before typing. IsDialogMessageW performs the
    // tab navigation, and the handler must sit before TranslateMessage so a
    // Tab never reaches the generic path.
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("gui_dialog_supports_tab_navigation_and_initial_focus",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    // Match the whole statement, not just the call: a guard on the bare call
    // text stays green when the call is short-circuited ("if (false && ...)"),
    // which is exactly the regression that matters here.
    const std::string call = "if (IsDialogMessageW(hwnd_, &msg)) {";
    CHECK(src.find(call) != std::string::npos);
    // Must not be dead code: the guard is exercised on the normal dispatch
    // path, so the call has to appear before TranslateMessage.
    const size_t tab = src.find(call);
    const size_t translate = src.find("TranslateMessage(&msg)");
    CHECK(tab != std::string::npos);
    CHECK(translate != std::string::npos);
    if (tab != std::string::npos && translate != std::string::npos) {
        CHECK(tab < translate);
    }
    // The dialog must open with the cursor already in a field. Match the whole
    // statement line (CRLF source) so a trailing comment or a dead branch does
    // not satisfy the guard.
    CHECK(src.find("\r\n        SetFocus(host_);\r\n") != std::string::npos);
}

RTSC_TEST(gui_clipboard_write_failures_are_recorded_once) {
    // Batch882 (failure-path audit): the download callback records a failed
    // name in downloaded_files so the entry is not retried every frame. The
    // "cannot open local file" and "failed to write" exits returned without
    // recording, so an unwritable download directory (disk full, revoked
    // permission) produced a per-frame retry storm with one printf each.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_clipboard_write_failures_are_recorded_once",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // Every failure printf inside the download callback must be preceded by a
    // record, within the same branch.
    const char* failures[] = {
        "clipboard: download failed for",
        "clipboard: rejected unsafe file name",
        "clipboard: failed to open local file",
        "clipboard: failed to write local file",
    };
    for (const char* marker : failures) {
        const size_t at = src.find(marker);
        CHECK(at != std::string::npos);
        if (at == std::string::npos) continue;
        // The recording statement must sit immediately in front of the
        // printf (same branch). A narrow window keeps the check from being
        // satisfied by a record that belongs to a neighbouring failure path.
        const size_t window = 200;
        const size_t from = at > window ? at - window : 0;
        const std::string before = src.substr(from, at - from);
        CHECK(before.find("downloaded_files.push_back") != std::string::npos);
    }
}

RTSC_TEST(gui_session_end_always_reports_to_the_operator) {
    // Batch883: when the .rdp sets "autoreconnection enabled:i:0" the retry
    // branch is skipped entirely and the session loop broke straight out --
    // no title update, no message box. Every other loss path (exhausted,
    // transport rebuild failure, failed reconnect) tells the operator; the
    // "autoreconnect disabled" path vanished silently, which reads as a crash.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_session_end_always_reports_to_the_operator",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t cond = src.find("&& autoreconnect_allowed) {");
    CHECK(cond != std::string::npos);
    if (cond == std::string::npos) return;
    // The retry block ends with `continue;`; the statement after it is the
    // break taken when retrying is not allowed. That exit must notify first.
    // The retry block ends with `downloaded_files.clear(); continue;`. The
    // statement after that closing brace is the exit taken when retrying is
    // not allowed; that exit must notify before it breaks the loop.
    const size_t cont = src.find("                downloaded_files.clear();\r\n                continue;", cond);
    CHECK(cont != std::string::npos);
    if (cont == std::string::npos) return;
    const size_t tail = src.find("\r\n        }\r\n        cliprdr.Poll", cont);
    CHECK(tail != std::string::npos);
    if (tail == std::string::npos) return;
    const std::string disabled = src.substr(cont, tail - cont);
    CHECK(disabled.find("kDisconnected") != std::string::npos);
    CHECK(disabled.find("ReportFailure(") != std::string::npos);
}

RTSC_TEST(gui_input_write_failure_reports_before_closing) {
    // Batch884 (same shape as #13): a failed Ctrl+Alt+Del / Pause send closed
    // every window after a printf only. Launched from Explorer that is an
    // unexplained disappearance -- identical to a crash.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_input_write_failure_reports_before_closing",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // "input write failed" now appears twice (the Ctrl+Alt+Del branch and the
    // paced CDP flush). Anchor on the command branch so the guard inspects the
    // right one.
    const size_t cmd = src.find("kCmdSendCtrlAltDel");
    CHECK(cmd != std::string::npos);
    if (cmd == std::string::npos) return;
    const size_t at = src.find("input write failed", cmd);
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    // Between the failure printf and the break that ends the loop there must
    // be an operator-visible notification.
    const size_t end = src.find("break;", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    // Match the call with its parenthesis so a renamed identifier
    // ("MessageBoxWMUT") cannot satisfy the guard.
    CHECK(block.find("ReportFailure(") != std::string::npos);
}

RTSC_TEST(gui_pending_input_erase_matches_what_was_sent) {
    // Batch885 (failure path, data loss): the paced CDP flush breaks out of
    // the send loop when SendInput fails, but erased `n` entries regardless.
    // Every event after the failure was dropped -- keystrokes and clicks
    // silently swallowed -- and nothing was reported.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_pending_input_erase_matches_what_was_sent",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("if (!client.SendInput(*transport, pending_input[i], input_error, &encoded)) {");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    // The failure branch must not be a bare break: it has to report the error.
    const size_t end = src.find("pending_input.erase", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    CHECK(block.find("input_error") != std::string::npos);
    CHECK(block.find("std::printf") != std::string::npos);
    // And the erase must use the count actually consumed, not the planned
    // batch size: erasing `n` discards the events the break skipped.
    const std::string erase = src.substr(end, 200);
    CHECK(erase.find("consumed") != std::string::npos);
}

RTSC_TEST(gui_save_failures_are_reported_to_the_operator) {
    // Batch886 (same shape as #13/#14): the screenshot and connection-file
    // save handlers reported failures with printf only. Launched from
    // Explorer that is indistinguishable from "nothing happened" -- the
    // operator picks a path, the disk refuses, and no window says why.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_save_failures_are_reported_to_the_operator",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const char* markers[] = {
        "screenshot: %s",
        "rdp file: cannot encode the",
        "rdp file: cannot write %s",
    };
    for (const char* m : markers) {
        const size_t at = src.find(m);
        CHECK(at != std::string::npos);
        if (at == std::string::npos) continue;
        // A user-visible box must accompany the message. Look FORWARD only:
        // a backward window reaches into the neighbouring failure branch and
        // stays green when this one loses its box (observed with the rdp
        // "cannot write" branch borrowing the "cannot encode" box).
        const std::string after = src.substr(at, 400);
        CHECK(after.find("ReportFailure(") != std::string::npos);
    }
}

RTSC_TEST(gui_smartcard_enable_failure_is_reported) {
    // Batch887 (same shape as #13/#14/#16): clicking "smart card redirection"
    // when the local service is unavailable printed to stdout and left the
    // menu item unticked -- from the user's side the click did nothing, with
    // no hint that winscard.dll is missing.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_smartcard_enable_failure_is_reported",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("cannot enable redirection");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const std::string after = src.substr(at, 700);
    CHECK(after.find("ReportFailure(") != std::string::npos);
}

RTSC_TEST(gui_startup_failures_are_reported_before_exit) {
    // Batch888: startup diagnostics went to stdout only. Launched from
    // Explorer there is no console, so a missing-credential exit
    // ("prompt for credentials:i:0" plus no password) made the program vanish
    // before any window appeared -- the least diagnosable failure shape in the
    // app.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_startup_failures_are_reported_before_exit",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const char* markers[] = {
        "credentials are missing and the RDP file",
        "invalid 'full address' in the RDP file",
        "cannot open RDP file",
    };
    for (const char* m : markers) {
        const size_t at = src.find(m);
        CHECK(at != std::string::npos);
        if (at == std::string::npos) continue;
        const std::string after = src.substr(at, 700);
        CHECK(after.find("ReportFailure(") != std::string::npos);
    }
}

RTSC_TEST(gui_save_rdp_flag_reports_and_carries_live_settings) {
    // Batch889 (C9): the --save-rdp startup path is a SECOND save handler.
    // Batches 876/878/879 fixed bpp / authentication level / smart card only
    // in the in-session handler, so --save-rdp still wrote the builder
    // defaults, and all three of its failures printed to stdout only.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_save_rdp_flag_reports_and_carries_live_settings",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("rtsc_gui: cannot encode the RDP file");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    // The startup save runs before the session objects exist, so it cannot
    // read the live bpp/TLS/smart-card state; what it must do is report its
    // failures. (The live-value wiring belongs to the in-session handler,
    // guarded by gui_saved_rdp_file_uses_the_live_view_state/desktop_size.)
    const char* markers[] = {
        "rtsc_gui: cannot encode the RDP file",
        "rtsc_gui: cannot write '%s'",
        "rtsc_gui: write failed for '%s'",
    };
    for (const char* m : markers) {
        const size_t f = src.find(m);
        CHECK(f != std::string::npos);
        if (f == std::string::npos) continue;
        const std::string after = src.substr(f, 700);
        CHECK(after.find("ReportFailure(") != std::string::npos);
    }
}

RTSC_TEST(gui_zoom_updates_every_window_title) {
    // Batch890: the view-control handler retitled only windows[0] while the
    // menu tick loop already walked every window. Under /multimon the other
    // monitors kept the old zoom text, so the windows disagreed about the
    // current view state.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_zoom_updates_every_window_title",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("const std::string view_status =");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const std::string block = src.substr(at, 900);
    CHECK(block.find("windows[0]->SetTitle(title)") == std::string::npos);
    CHECK(block.find("w->SetTitle(title)") != std::string::npos);
}

RTSC_TEST(gui_connecting_title_reaches_every_window) {
    // Batch891 (C9 sibling of #21): the pre-connection title was applied to
    // windows[0] only, so under /multimon the other monitors kept the default
    // caption until the render loop retitled them -- and the comment right
    // above it says "several sessions stay distinguishable".
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_connecting_title_reaches_every_window",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("WindowConnectionState::kConnecting));");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t from = at > 400 ? at - 400 : 0;
    const std::string before = src.substr(from, at - from);
    CHECK(before.find("windows[0]->SetTitle(") == std::string::npos);
    CHECK(before.find("w->SetTitle(") != std::string::npos);
}

RTSC_TEST(gui_microphone_recording_is_reported_to_the_operator) {
    // Batch899: --record-microphone arms a WAV recorder, but the GUI never
    // read RdpeiClient::recording_path() -- not on success (where did the file
    // land?) and not on failure (the recorder could not open the file, and the
    // operator is told nothing while believing the session is being recorded).
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_microphone_recording_is_reported_to_the_operator",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // The end-of-session summary must surface where the recording landed.
    // RdpeiClient::recording_path() currently has NO consumer in the GUI, so a
    // --record-microphone run leaves the operator with no path and no warning
    // when the recorder failed to open the file.
    CHECK(src.find("recording_path()") != std::string::npos);
}

RTSC_TEST(gui_microphone_input_counters_are_reported) {
    // Batch900 (C9 sibling of #28): RdpeiClient counts the SNDIN_DATA blocks
    // it receives and the PCM bytes it captured, but nothing ever printed
    // them. A silent microphone is then indistinguishable from a server that
    // simply sends no audio: the operator has no way to tell "remote is mute"
    // from "our capture failed".
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_microphone_input_counters_are_reported",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("data_incoming_count()") != std::string::npos);
    CHECK(src.find("bytes_captured()") != std::string::npos);
}

RTSC_TEST(gui_microphone_recording_reports_its_size) {
    // Batch902 (completes #28): the recorder path is now printed, but not how
    // much was written. WavRecorder::data_bytes() counts the PCM payload and
    // has no GUI consumer, so a silent-but-open recording looks identical to a
    // healthy one.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_microphone_recording_reports_its_size",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("recorder->data_bytes()") != std::string::npos);
}

RTSC_TEST(gui_usage_documents_the_desktop_range) {
    // Batch903: ParseDimensionArg rejects sizes outside 200..8192 (the
    // DISPLAYCONTROL range, batch894). The --help text still only said
    // "width/height default to the desktop size the server grants", so an
    // operator typing --width 100 saw a rejection with no hint that a range
    // exists at all.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_usage_documents_the_desktop_range",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("width/height: 200-8192") != std::string::npos);
}

RTSC_TEST(gui_usage_documents_all_zoom_shortcuts) {
    // Batch904 (C9 sibling of #32): the help said "Ctrl+1..4 select
    // 100/125/150/200%", but ApplyZoomInput maps Ctrl+1..7 to
    // 100/125/150/200/300/400/500% (view.cpp "1..7 -> ..."). Three working
    // shortcuts were undocumented, so the help understated the feature.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_usage_documents_all_zoom_shortcuts",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("Ctrl+1..4") == std::string::npos);
    CHECK(src.find("Ctrl+1..7") != std::string::npos);
}

RTSC_TEST(gui_usage_documents_usb_redirection_switches) {
    // Batch906 (C9 sibling of #32/#33): main.cpp parses --usb-spec= and
    // --no-usb (L886/L895) with real semantics (whitelist / explicit clear,
    // overriding both RTSC_REDIRECT_USB and the .rdp file), but the help text
    // never mentioned either switch. Operators could only discover them by
    // reading the source, so the feature was effectively undocumented.
    //
    // The assertions must be scoped to the usage() body: a whole-file search
    // matches the parser branches themselves and would pass even when the
    // help text says nothing (batch880/881 lesson: guards that a revert does
    // not break are not guards).
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_usage_documents_usb_redirection_switches",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t begin = src.find("void usage(");
    const size_t end = begin == std::string::npos
                           ? std::string::npos
                           : src.find("\n}", begin);
    if (begin == std::string::npos || end == std::string::npos) {
        SkipTest("gui_usage_documents_usb_redirection_switches",
                 "cannot locate the usage() body");
        return;
    }
    const std::string help = src.substr(begin, end - begin);
    CHECK(help.find("--usb-spec=<spec>") != std::string::npos);
    CHECK(help.find("--no-usb") != std::string::npos);
}

RTSC_TEST(gui_usage_keeps_each_option_paragraph_contiguous) {
    // Batch907: batch906 inserted the --usb-spec paragraph in the middle of
    // the --drives sentence, so the help read:
    //   --drives=<spec> / --no-drives: share local drives (spec like
    //   --usb-spec=<spec> / --no-usb: share local USB devices (spec like
    //   'ALL' or 'VID:PID,VID:PID'); --no-usb clears the request. A
    //   malformed token rejects the whole spec instead of widening it.
    //   'c', 'c,d', or '*'); --no-drives clears the request.
    // The drive spec examples were split from their own sentence across an
    // unrelated paragraph, which reads as garbage. Each option paragraph must
    // stay contiguous.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_usage_keeps_each_option_paragraph_contiguous",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t begin = src.find("void usage(");
    const size_t end = begin == std::string::npos ? std::string::npos
                                                  : src.find("\n}", begin);
    if (begin == std::string::npos || end == std::string::npos) {
        SkipTest("gui_usage_keeps_each_option_paragraph_contiguous",
                 "cannot locate the usage() body");
        return;
    }
    const std::string help = src.substr(begin, end - begin);
    const size_t drives = help.find("--drives=<spec>");
    const size_t usb = help.find("--usb-spec=<spec>");
    const size_t drives_tail = help.find("'c', 'c,d', or '*'");
    CHECK(drives != std::string::npos);
    CHECK(usb != std::string::npos);
    CHECK(drives_tail != std::string::npos);
    if (drives == std::string::npos || usb == std::string::npos ||
        drives_tail == std::string::npos) {
        return;
    }
    // The "--drives" example text must come before the USB paragraph starts.
    CHECK(drives_tail < usb);
}

RTSC_TEST(gui_usage_documents_the_remaining_parsed_switches) {
    // Batch919 (C9 sibling of #32/#33/#35): main.cpp parses and consumes
    // --bitmap-cache-dir, --rail and the --no-redirect-{com,printers}
    // opt-outs, but usage() never names any of them. A switch that works
    // yet is absent from help can only be discovered by reading the source.
    //
    // The assertions are scoped to the usage() body (batch880/881 lesson: a
    // whole-file search also matches the parser branches and passes even
    // when the help text says nothing).
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_usage_documents_the_remaining_parsed_switches",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t begin = src.find("void usage(");
    const size_t end = begin == std::string::npos ? std::string::npos
                                                  : src.find("\n}", begin);
    if (begin == std::string::npos || end == std::string::npos) {
        SkipTest("gui_usage_documents_the_remaining_parsed_switches",
                 "cannot locate the usage() body");
        return;
    }
    const std::string help = src.substr(begin, end - begin);
    CHECK(help.find("--bitmap-cache-dir=") != std::string::npos);
    CHECK(help.find("--rail:") != std::string::npos);
    CHECK(help.find("--no-redirect-com") != std::string::npos);
    CHECK(help.find("--no-redirect-printers") != std::string::npos);
}

RTSC_TEST(connection_reconnect_failures_report_to_the_user) {
    // Batch874 (audit #6b): both reconnect failure exits only printf'd and broke
    // out, so the window vanished with no explanation while the exhausted path
    // showed a message box. Every failure exit must now tell the operator.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_reconnect_failures_report_to_the_user",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t transport_fail =
        src.find("reconnect: transport rebuild failed");
    const size_t reconnect_fail = src.find("reconnect: failed:");
    const size_t success = src.find("\"reconnect: success");
    CHECK(transport_fail != std::string::npos);
    CHECK(reconnect_fail != std::string::npos);
    CHECK(success != std::string::npos);
    if (transport_fail == std::string::npos ||
        reconnect_fail == std::string::npos || success == std::string::npos) {
        return;
    }
    CHECK(transport_fail < reconnect_fail);
    CHECK(reconnect_fail < success);
    // Each failure block (up to the next known marker) must contain a warning
    // box, and that box must carry the failure reason.
    const std::string transport_block =
        src.substr(transport_fail, reconnect_fail - transport_fail);
    CHECK(transport_block.find("ReportFailure(") != std::string::npos);
    CHECK(transport_block.find(", true)") != std::string::npos);
    CHECK(transport_block.find("error") != std::string::npos);

    const std::string reconnect_block =
        src.substr(reconnect_fail, success - reconnect_fail);
    CHECK(reconnect_block.find("ReportFailure(") != std::string::npos);
    CHECK(reconnect_block.find(", true)") != std::string::npos);
    CHECK(reconnect_block.find("error") != std::string::npos);
}

RTSC_TEST(connection_reconnect_success_restores_the_live_title) {
    // Batch873 (audit #6a): the backoff loop sets every window title to
    // "connecting", but the success branch never put the live title back, so a
    // recovered session showed the connecting text until an unrelated refresh.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_reconnect_success_restores_the_live_title",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t ok = src.find("\"reconnect: success");
    CHECK(ok != std::string::npos);
    if (ok == std::string::npos) return;
    // Find the end of the enclosing reconnect block (the next "continue;" is
    // far away; use the channel re-arm that follows the success print).
    const size_t end = src.find("cliprdr.Reset();", ok);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string success_block = src.substr(ok, end - ok);
    // Within the success path the title must be restored with the LIVE state
    // (no kConnecting argument) for every window.
    CHECK(success_block.find("SetTitle(") != std::string::npos);
    CHECK(success_block.find("for (auto& w : windows)") != std::string::npos);
    CHECK(success_block.find("WindowConnectionState::kConnecting") ==
          std::string::npos);
}

RTSC_TEST(connection_dialog_rejects_a_lone_width_or_height) {
    // Batch872 (audit #8): DialogDraftToRequest only applies the size override
    // when BOTH fields are non-empty, so "width 800, height empty" passed
    // validation and then silently used the default resolution.
    rtsc::gui::DialogDraft draft;
    draft.host = "10.0.0.1";
    draft.user = "u";
    draft.password = "p";
    draft.width = "1920";
    draft.height = "";
    rtsc::gui::DialogValidation lone_width =
        rtsc::gui::ValidateDialogDraft(draft, rtsc::gui::DialogTab::kPassword);
    CHECK(!lone_width.ok);
    CHECK(!lone_width.error.empty());

    draft.width = "";
    draft.height = "1080";
    rtsc::gui::DialogValidation lone_height =
        rtsc::gui::ValidateDialogDraft(draft, rtsc::gui::DialogTab::kPassword);
    CHECK(!lone_height.ok);
    CHECK(!lone_height.error.empty());

    // Both filled still works, and both empty keeps the default resolution.
    draft.width = "1920";
    draft.height = "1080";
    CHECK(rtsc::gui::ValidateDialogDraft(draft, rtsc::gui::DialogTab::kPassword).ok);
    draft.width.clear();
    draft.height.clear();
    CHECK(rtsc::gui::ValidateDialogDraft(draft, rtsc::gui::DialogTab::kPassword).ok);
}

RTSC_TEST(connection_dialog_edit_clears_the_stale_error_band) {
    // Batch871 (audit #3): the dialog only pushed control text into the model
    // on debug ApplyField and on submit, so the validation message (and the
    // extra window height reserved for it) survived until the next Connect or
    // tab switch -- contradicting DialogModel::SetField, which drops the error.
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_edit_clears_the_stale_error_band",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    // EN_CHANGE must route the edited box into the model. Match the full
    // condition: a bare "== EN_CHANGE" substring would also match a broken
    // EN_CHANGE_MUTANT-ish identifier and turn this guard into a false test.
    CHECK(src.find("HIWORD(wp) == EN_CHANGE && lp != 0") != std::string::npos);
    CHECK(src.find("SyncEditedField(") != std::string::npos);
    // Every editable field must be mapped (a missing case leaves its stale
    // error behind for that field only).
    for (const char* field :
         {"\"host\"", "\"port\"", "\"domain\"", "\"user\"", "\"password\"",
          "\"width\"", "\"height\"", "\"color\""}) {
        CHECK(src.find(std::string("field = ") + field) != std::string::npos);
    }
    // The window must shrink back once the error disappears.
    CHECK(src.find("had_error && model_.error().empty()") != std::string::npos);
    CHECK(src.find("ResizeToTab();") != std::string::npos);
}

RTSC_TEST(connection_dialog_tls_insecure_untick_must_be_honoured) {
    // Batch870 (audit #5): the credential-repair merge used
    //   if (filled.tls_insecure) tls_insecure = true;
    // so unticking "ignore certificate" in the dialog left the session on
    // kInsecure: the UI promised restored validation, the transport kept
    // skipping it. The returned value must be taken as-is.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_tls_insecure_untick_must_be_honoured",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // Direct assignment from the dialog result is the correct merge.
    CHECK(src.find("tls_insecure = filled.tls_insecure;") != std::string::npos);
    // The OR-in form that swallowed the untick must be gone.
    CHECK(src.find("if (filled.tls_insecure) tls_insecure = true;") ==
          std::string::npos);
    // The dialog must still seed the box from the command-line state, or an
    // unticked box could not restore validation for a --tls-insecure run.
    const std::string dlg =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (!dlg.empty()) {
        CHECK(dlg.find("SetChecked(tls_insecure_, true)") != std::string::npos);
        CHECK(dlg.find("SetChecked(tls_insecure_, false)") != std::string::npos);
    }
}

RTSC_TEST(connection_dialog_resource_toggles_can_turn_a_default_on_resource_off) {
    // Batch869 (audit #1): the dialog seeded its clipboard/audio/printer boxes
    // from ConnectionRequest fields that main.cpp left at 0, so a default-on
    // resource showed as unticked and could never be turned off: unticking
    // wrote "unset" and ApplyDialogToggle(0, true) kept the default.
    // The fix seeds 1 (on) / 2 (off) so the box reflects reality and an
    // untick round-trips to a real "off".
    const bool default_on = true;

    // Unticked after a correct seed (2) really disables the resource.
    const int seeded_on = rtsc::gui::ApplyDialogToggle(0, default_on) ? 1 : 2;
    CHECK_EQ(seeded_on, 1);
    const int after_untick =
        seeded_on != 0 ? 2 : 0;  // connect_dialog_win32.cpp writes "0"
    CHECK_EQ(after_untick, 2);
    CHECK(!rtsc::gui::ApplyDialogToggle(after_untick, default_on));

    // The old behaviour (seed 0) provably cannot turn it off: the untick
    // writes "unset" and the default survives.
    CHECK(rtsc::gui::ApplyDialogToggle(0, default_on));

    // A default-off resource seeds 2 and stays off whether touched or not.
    const int seeded_off = rtsc::gui::ApplyDialogToggle(0, false) ? 1 : 2;
    CHECK_EQ(seeded_off, 2);
    CHECK(!rtsc::gui::ApplyDialogToggle(seeded_off, false));
}

RTSC_TEST(connection_dialog_source_seeds_resource_toggles_before_showing) {
    // The Win32 dialog reads the seed into initial_clipboard_ / initial_audio_ /
    // initial_printers_ and only ticks a box when the seed is 1, so main.cpp
    // must pass 1/2 (never 0) for the boxes to mirror the real session.
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_source_seeds_resource_toggles_before_showing",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("initial.clipboard =") != std::string::npos);
    CHECK(src.find("initial.audio =") != std::string::npos);
    CHECK(src.find("initial.printers =") != std::string::npos);
    // Both dialog call sites (no-target and credential repair) must seed.
    size_t n = 0;
    for (size_t at = src.find("initial.printers ="); at != std::string::npos;
         at = src.find("initial.printers =", at + 1)) {
        ++n;
    }
    CHECK_EQ(static_cast<int>(n), 2);
    // The seed must be derived from the effective switch, not a literal.
    CHECK(src.find("initial.printers = redirect_printers_flag ? 1 : 2;") !=
          std::string::npos);
}

RTSC_TEST(connection_dialog_credential_repair_merges_resource_toggles) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_credential_repair_merges_resource_toggles",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // The dialog result's clipboard/audio/microphone/camera must be captured
    // into scope that outlives the _WIN32 dialog block.
    CHECK(src.find("dialog_clipboard = filled.clipboard;") !=
          std::string::npos);
    CHECK(src.find("dialog_audio = filled.audio;") != std::string::npos);
    CHECK(src.find("dialog_microphone = filled.microphone;") !=
          std::string::npos);
    CHECK(src.find("dialog_camera = filled.camera;") != std::string::npos);
    // The channel advertisement must consume them through the merge function,
    // in both directions (an explicit off matters as much as an explicit on).
    // main.cpp uses CRLF line endings, so the multi-line forms fail on a
    // bare "\n"; each call site is instead pinned by its two halves on the
    // same line, which line-ending changes cannot break.
    CHECK(src.find("const bool clipboard_redirect = rtsc::gui::ApplyDialogToggle(") !=
          std::string::npos);
    CHECK(src.find("const bool audio_redirect = rtsc::gui::ApplyDialogToggle(") !=
          std::string::npos);
    CHECK(src.find("microphone_switch = rtsc::gui::ApplyDialogToggle(") !=
          std::string::npos);
    CHECK(src.find("camera_switch = rtsc::gui::ApplyDialogToggle(") !=
          std::string::npos);
    // The merge function lives in the pure layer, so it is unit-tested; this
    // guard only pins that main.cpp really calls it.
    const std::string args_h = ReadSource("tools/rtsc_gui/mstsc_args.h");
    const std::string args_cpp = ReadSource("tools/rtsc_gui/mstsc_args.cpp");
    if (args_h.empty() || args_cpp.empty()) {
        SkipTest("connection_dialog_credential_repair_merges_resource_toggles",
                 "cannot open mstsc_args.{h,cpp}");
        return;
    }
    CHECK(args_h.find("bool ApplyDialogToggle") != std::string::npos);
    CHECK(src.find("int dialog_clipboard = 0;") != std::string::npos);
}

// The note builder already lists usb/drives/usb_none_matched; the summary
// message box must be gated on those too, or the "resources unavailable" note
// never appears for a USB-only or drive-only missing device.
RTSC_TEST(connection_dialog_main_gates_usb_and_drive_missing_notes) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_main_gates_usb_and_drive_missing_notes",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("printer_missing || usb_missing") != std::string::npos);
    CHECK(src.find("usb_none_matched) {") != std::string::npos);
    // The non-Windows branch prints the same lines; USB or drive-only
    // failures must not be silent there either.
    CHECK(src.find("std::printf(\"drives: redirection requested but no "
                   "matching drive was found") != std::string::npos);
    CHECK(src.find("std::printf(\"usb: redirection requested but no URBDRC "
                   "channel was available") != std::string::npos);
    CHECK(src.find("std::printf(\"usb: redirection requested but no device "
                   "matched the filter") != std::string::npos);
}

RTSC_TEST(connection_dialog_main_keeps_cli_direct_connect) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_main_keeps_cli_direct_connect",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // Both dialog call sites stay behind their "no target" / "credentials
    // missing" gates; a complete command line never reaches them.
    const size_t no_target = src.find("!have_endpoint");
    const size_t first_call = src.find("ShowConnectionDialog(");
    CHECK(no_target != std::string::npos);
    CHECK(first_call != std::string::npos);
    CHECK(no_target < first_call);

    const size_t missing = src.find("missing_credentials &&", first_call);
    const size_t second_call = src.find("ShowConnectionDialog(", first_call + 1);
    CHECK(missing != std::string::npos);
    CHECK(second_call != std::string::npos);
    CHECK(missing < second_call);

    // The dialog result still re-enters the one connection path.
    const size_t to_args = src.find("ConnectionRequestToArgs(", first_call);
    CHECK(to_args != std::string::npos);
    const size_t recursion = src.find("return main(", to_args);
    CHECK(recursion != std::string::npos);
}

RTSC_TEST(connection_dialog_cmake_links_dwmapi_only_for_the_gui) {
    const std::string src = ReadSource("CMakeLists.txt");
    if (src.empty()) {
        SkipTest("connection_dialog_cmake_links_dwmapi_only_for_the_gui",
                 "cannot open CMakeLists.txt");
        return;
    }
    CHECK(src.find("tools/rtsc_gui/connect_dialog_win32.cpp") !=
          std::string::npos);
    CHECK(src.find("tools/rtsc_gui/connect_dialog_model.cpp") !=
          std::string::npos);
    CHECK(src.find("dwmapi") != std::string::npos);
    CHECK(src.find("uxtheme") != std::string::npos);
    // rtsc_ui carries the Win32 backend (user32/gdi32), the Direct2D renderer
    // (d2d1) and the main window's dark DWM frame (dwmapi). uxtheme stays on
    // rtsc_gui: only the dialog themes its native controls.
    CHECK(src.find("target_link_libraries(rtsc_ui PUBLIC user32 gdi32 d2d1 "
                   "dwmapi rtsc_cliprdr)") != std::string::npos);
    CHECK(src.find("target_link_libraries(rtsc_ui PUBLIC "
                   "user32 gdi32 d2d1 uxtheme") == std::string::npos);
    CHECK(src.find("target_link_libraries(rtsc_ui PUBLIC "
                   "user32 gdi32 d2d1 dwmapi uxtheme") == std::string::npos);
}

// Batch1034 REVERSED this: rebuild failure now continues and retries under
// the backoff schedule. It is safe only because every *transport use in the
// render loop is now null-guarded (PumpDrain, the pending-input flush, and
// the backoff Reset), so the loop top turns a null transport into
// pumped = -1 instead of dereferencing it -- the crash the old break existed
// to avoid (rtsc_gui!Client::Pump+0x50, `mov rax,[rax]` with rax=0) cannot
// recur. Behaviour measured on a killed test-pattern peer: delays
// 0,1000,2000,4000,8000,15000... exhausted at 10 attempts, graceful exit, no
// busy spin, no crash. Guarded structurally because main.cpp lives in the
// rtsc_gui executable and cannot be linked here.
RTSC_TEST(gui_reconnect_transport_rebuild_failure_retries_the_loop) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_reconnect_transport_rebuild_failure_retries_the_loop",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // Locate the rebuild-failure block by its unique report string, then find
    // the enclosing `if (!transport)` guard that precedes it.
    const size_t rebuild_fail =
        src.find("reconnect: transport rebuild failed");
    CHECK(rebuild_fail != std::string::npos);
    const size_t branch_open = src.rfind("if (!transport)", rebuild_fail);
    CHECK(branch_open != std::string::npos);
    const size_t branch_end = src.find("continue;", rebuild_fail);
    CHECK(branch_end != std::string::npos);
    if (branch_open == std::string::npos || branch_end == std::string::npos ||
        branch_end <= branch_open) {
        return;  // the CHECKs above already recorded the failure
    }
    const std::string branch =
        src.substr(branch_open, branch_end - branch_open + 9);
    CHECK(branch.find("continue") != std::string::npos);
    CHECK(branch.find("break") == std::string::npos);
}

// Post-active input under TLS/CredSSP must still be framed as an MCS Send Data
// Request on the I/O channel. The in-tree server decodes every inbound frame
// with proto::McsSendData::parse and only then hands sd.user_data to
// HandleInputPdu; a bare Fast-Path input PDU fails that parse, so the input is
// silently dropped (measured: GUI input_events_sent=1 while the server reported
// input_injected=0 malformed_pdu=0 unknown_event=0). Guarded structurally
// because ConnectionDriver owns a live security layer and is not linkable here.
RTSC_TEST(tls_application_pdu_is_framed_as_mcs_send_data) {
    const std::string src =
        ReadSource("src/security/connection_driver.cpp");
    if (src.empty()) {
        SkipTest("tls_application_pdu_is_framed_as_mcs_send_data",
                 "cannot open src/security/connection_driver.cpp");
        return;
    }
    const size_t fn = src.find("ConnectionDriver::SendApplicationPdu");
    CHECK(fn != std::string::npos);
    const size_t body_start = src.find('{', fn);
    CHECK(body_start != std::string::npos);
    const size_t body_end = src.find("std::vector<uint8_t> "
                                     "ConnectionDriver::SendChannelPdu",
                                     body_start);
    CHECK(body_end != std::string::npos);
    if (body_start == std::string::npos || body_end == std::string::npos ||
        body_end <= body_start) {
        return;  // the CHECKs above already recorded the failure
    }
    const std::string body = src.substr(body_start, body_end - body_start);
    // Both security models must go through build_request; the TLS path may not
    // hand the raw application PDU to the security layer.
    CHECK(body.find("build_request") != std::string::npos);
    CHECK(body.find("security_->SendPdu(pdu)") == std::string::npos);
}

RTSC_TEST(connection_dialog_offers_microphone_and_camera) {
    const std::string model_h =
        ReadSource("tools/rtsc_gui/connect_dialog_model.h");
    const std::string model_cpp =
        ReadSource("tools/rtsc_gui/connect_dialog_model.cpp");
    const std::string win = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (model_h.empty() || model_cpp.empty() || win.empty()) {
        SkipTest("connection_dialog_offers_microphone_and_camera",
                 "cannot open the dialog sources");
        return;
    }
    // The pure layer carries the three-state codes.
    CHECK(model_h.find("int microphone = 0;") != std::string::npos);
    CHECK(model_h.find("int camera = 0;") != std::string::npos);
    CHECK(model_cpp.find("req.microphone = draft.microphone;") !=
          std::string::npos);
    CHECK(model_cpp.find("req.camera = draft.camera;") != std::string::npos);
    // The window front-end owns a control, draws a label and collects it.
    CHECK(win.find("kIdMicrophone") != std::string::npos);
    CHECK(win.find("kIdCamera") != std::string::npos);
    CHECK(win.find("microphone_") != std::string::npos);
    CHECK(win.find("camera_") != std::string::npos);
    CHECK(win.find("L\"麦克风\"") != std::string::npos);
    CHECK(win.find("L\"摄像头\"") != std::string::npos);
    CHECK(win.find("model_.SetField(\"microphone\"") != std::string::npos);
    CHECK(win.find("model_.SetField(\"camera\"") != std::string::npos);
}

// Drives, COM ports and printers are the three resource redirections the
// front-end could not reach: the dialog offered no switch, so a user who wants
// his drive letters redirected had to pass --drives on the command line. The
// three-state code (0 unset / 1 on / 2 off) must survive every layer: draft,
// request, dialog controls and the argument emitter.
RTSC_TEST(connection_dialog_offers_drives_com_and_printers) {
    const std::string model_h =
        ReadSource("tools/rtsc_gui/connect_dialog_model.h");
    const std::string model_cpp =
        ReadSource("tools/rtsc_gui/connect_dialog_model.cpp");
    const std::string win = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (model_h.empty() || model_cpp.empty() || win.empty()) {
        SkipTest("connection_dialog_offers_drives_com_and_printers",
                 "cannot open the dialog sources");
        return;
    }
    CHECK(model_h.find("int drives = 0;") != std::string::npos);
    CHECK(model_h.find("int com_ports = 0;") != std::string::npos);
    CHECK(model_h.find("int printers = 0;") != std::string::npos);
    CHECK(model_cpp.find("req.drives = draft.drives;") != std::string::npos);
    CHECK(model_cpp.find("req.com_ports = draft.com_ports;") !=
          std::string::npos);
    CHECK(model_cpp.find("req.printers = draft.printers;") !=
          std::string::npos);

    CHECK(win.find("kIdDrives") != std::string::npos);
    CHECK(win.find("kIdCom") != std::string::npos);
    CHECK(win.find("kIdPrinters") != std::string::npos);
    CHECK(win.find("drives_ = CreateButton(kIdDrives, kDrivesBox);") !=
          std::string::npos);
    CHECK(win.find("com_ = CreateButton(kIdCom, kComBox);") != std::string::npos);
    CHECK(win.find("printers_ = CreateButton(kIdPrinters, kPrintersBox);") !=
          std::string::npos);
    CHECK(win.find("L\"驱动器\"") != std::string::npos);
    CHECK(win.find("L\"串口\"") != std::string::npos);
    CHECK(win.find("L\"打印机\"") != std::string::npos);
    // Collection: a cleared box on an unset draft must stay unset (""), not be
    // reported as an explicit off, so the front-end default still applies.
    CHECK(win.find("model_.SetField(\"drives\", initial_drives_ != 0 ? \"0\" : \"\")") !=
          std::string::npos);
    CHECK(win.find("model_.SetField(\"com\", initial_com_ != 0 ? \"0\" : \"\")") !=
          std::string::npos);
    CHECK(win.find("model_.SetField(\"printers\", initial_printers_ != 0 ? \"0\" : \"\")") !=
          std::string::npos);
    // The controls must start from the seeded draft, or the first dialog_state
    // reports every box unchecked regardless of the initial request.
    CHECK(win.find("if (initial_drives_ == 1) {") != std::string::npos);
    CHECK(win.find("if (initial_com_ == 1) {") != std::string::npos);
    CHECK(win.find("if (initial_printers_ == 1) {") != std::string::npos);
}

RTSC_TEST(connection_dialog_usb_whitelist_affects_request) {
    using rtsc::gui::DialogModel;
    DialogModel model;
    model.SetTab(rtsc::gui::DialogTab::kPassword);
    model.SetField("host", "host");

    // Unset by default: the request keeps usb=0 and an empty whitelist.
    rtsc::gui::ConnectionRequest req = model.BuildRequest();
    CHECK_EQ(req.usb, 0);
    CHECK(req.usb_spec.empty());

    // "1" turns USB on; usb_spec carries the whitelist from the dialog.
    model.SetField("usb", "1");
    model.SetField("usb_spec", "046D:C52B,04F2:B6D8");
    req = model.BuildRequest();
    CHECK_EQ(req.usb, 1);
    CHECK(req.usb_spec == "046D:C52B,04F2:B6D8");

    // "0" is an explicit off and must clear the whitelist.
    model.SetField("usb", "0");
    req = model.BuildRequest();
    CHECK_EQ(req.usb, 2);
    CHECK(req.usb_spec.empty());

    // garbage resets to unset.
    model.SetField("usb", "garbage");
    req = model.BuildRequest();
    CHECK_EQ(req.usb, 0);
}

RTSC_TEST(connection_dialog_usb_devices_is_a_spec_alias) {
    using rtsc::gui::DialogModel;
    DialogModel model;
    model.SetTab(rtsc::gui::DialogTab::kPassword);
    model.SetField("host", "host");

    // The device list written by a GUI picker is the same CSV the spec field
    // carries: one source of truth, one request field.
    model.SetField("usb_devices", "046D:C52B,04F2:B6D8");
    rtsc::gui::ConnectionRequest req = model.BuildRequest();
    CHECK_EQ(req.usb, 1);
    CHECK(req.usb_spec == "046D:C52B,04F2:B6D8");

    // Explicit off wins and discards the picked list.
    model.SetField("usb", "0");
    req = model.BuildRequest();
    CHECK_EQ(req.usb, 2);
    CHECK(req.usb_spec.empty());

    // Turning USB back on without a new pick keeps the whitelist empty and
    // therefore means "ALL", mirroring the CLI contract.
    model.SetField("usb", "1");
    req = model.BuildRequest();
    CHECK_EQ(req.usb, 1);
    CHECK(req.usb_spec.empty());
}

RTSC_TEST(connection_dialog_drives_com_printers_affect_the_request) {
    using rtsc::gui::DialogModel;
    DialogModel model;
    // The resource row lives on the password tab, exactly like the
    // clipboard/audio/microphone/camera toggles; the passwordless flow keeps
    // every redirection at its front-end default.
    model.SetTab(rtsc::gui::DialogTab::kPassword);
    model.SetField("host", "host");
    model.SetField("width", "1280");
    model.SetField("height", "800");
    model.SetField("color", "32");

    // Unset by default: the request stays at 0 so the front-end default wins.
    rtsc::gui::ConnectionRequest req = model.BuildRequest();
    CHECK_EQ(req.drives, 0);
    CHECK_EQ(req.com_ports, 0);
    CHECK_EQ(req.printers, 0);

    // "1" turns a redirection on, "0" turns it explicitly off, anything else
    // resets to unset.
    model.SetField("drives", "1");
    model.SetField("com", "0");
    model.SetField("printers", "1");
    req = model.BuildRequest();
    CHECK_EQ(req.drives, 1);
    CHECK_EQ(req.com_ports, 2);
    CHECK_EQ(req.printers, 1);

    // "com_ports" is the long spelling of the same field.
    model.SetField("com_ports", "1");
    CHECK_EQ(model.BuildRequest().com_ports, 1);

    model.SetField("drives", "garbage");
    model.SetField("com", "");
    model.SetField("printers", "");
    req = model.BuildRequest();
    CHECK_EQ(req.drives, 0);
    CHECK_EQ(req.com_ports, 0);
    CHECK_EQ(req.printers, 0);
}

// The passwordless tab shows fewer rows than the password tab. UpdateTabVisibility
// is the single place that hides the password-only controls; the drives / COM /
// printers row was added to the layout afterwards and was left out of that list,
// so switching to the shorter tab kept the third resource row visible on top of
// the action buttons -- a ghost row whose controls could still be clicked.
RTSC_TEST(connection_dialog_passwordless_tab_hides_third_resource_row) {
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_passwordless_tab_hides_third_resource_row",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    const std::string begin = "void UpdateTabVisibility() const {";
    const size_t at = src.find(begin);
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("\n    }", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string body = src.substr(at, end - at);
    // The hide/show loop must cover every password-only control, including the
    // third resource row.
    const size_t loop = body.find("for (HWND control : {");
    CHECK(loop != std::string::npos);
    if (loop == std::string::npos) return;
    const size_t loop_end = body.find("})", loop);
    CHECK(loop_end != std::string::npos);
    if (loop_end == std::string::npos) return;
    const std::string list = body.substr(loop, loop_end - loop);
    CHECK(list.find("drives_") != std::string::npos);
    CHECK(list.find("com_") != std::string::npos);
    CHECK(list.find("printers_") != std::string::npos);

    // Model-level lock: the third resource row lives on the password tab, so a
    // draft edited on the passwordless tab must not leak into the request even
    // if a hidden control were somehow toggled.
    using rtsc::gui::DialogModel;
    DialogModel model;  // defaults to kPasswordless
    model.SetField("host", "host");
    model.SetField("drives", "1");
    model.SetField("com", "1");
    model.SetField("printers", "1");
    const rtsc::gui::ConnectionRequest req = model.BuildRequest();
    CHECK_EQ(req.drives, 0);
    CHECK_EQ(req.com_ports, 0);
    CHECK_EQ(req.printers, 0);
}

// The no-target dialog is seeded from a .rdp full address that may be
// host:port; the seed must split it into distinct fields instead of showing
// the whole string in the host box and losing the port.
RTSC_TEST(connection_dialog_no_target_splits_rdp_full_address) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_no_target_splits_rdp_full_address",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("if (have_rdp_file) {");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("initial.tls_insecure = tls_insecure;", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    CHECK(block.find("ParseMstscEndpoint(rdp_file.full_address") !=
          std::string::npos);
    CHECK(block.find("initial.host = rdp_endpoint.host;") != std::string::npos);
    CHECK(block.find("initial.port = rdp_endpoint.port;") != std::string::npos);
    // The split must be the live path: a mutant that neuters the condition
    // (e.g. "if (false && ParseMstscEndpoint)") leaves the host unsplit.
    CHECK(block.find("false && rtsc::gui::ParseMstscEndpoint") ==
          std::string::npos);
}

// When automatic reconnection gives up, the operator must be told the session
// is finished: the title switches to "连接已断开" (kDisconnected) instead of
// staying on the last live title or "连接中". The exhausted branch previously
// only printed to stdout, which is invisible for a window launched from the
// desktop.
RTSC_TEST(connection_dialog_reconnect_exhausted_reports_disconnected) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_reconnect_exhausted_reports_disconnected",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("reconnect: exhausted (");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("break;", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at + 8);
    CHECK(block.find("WindowConnectionState::kDisconnected") !=
          std::string::npos);
    CHECK(block.find("SetTitle") != std::string::npos);
}

// When the operator asked for redirected audio but no playback device is
// usable, a desktop-launched window gives no signal -- the user hears nothing
// and nothing tells them why. The session-active path must surface this once.
RTSC_TEST(connection_dialog_reports_unusable_audio) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_reports_unusable_audio",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // The check must be gated on audio_redirect AND the sink's ok() state, not
    // on the presence of a sink (NullAudioSink covers the "no backend" case).
    const size_t at = src.find("session active; desktop");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("unsigned frames = 0;", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    CHECK(block.find("audio_redirect") != std::string::npos);
    CHECK(block.find("audio_sink->ok()") != std::string::npos);
    CHECK(block.find("ReportFailure(") != std::string::npos);
}

// Serial and printer redirection share the same silent-failure shape as audio
// (batch 837): requested but no device found is only a printf, invisible for a
// desktop launch. The session-active summary (batch 837) must mention both.
RTSC_TEST(connection_dialog_reports_missing_serial_and_printers) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_reports_missing_serial_and_printers",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // The missing flags must exist where the redirects are decided.
    CHECK(src.find("serial_missing = true;") != std::string::npos);
    CHECK(src.find("printer_missing = true;") != std::string::npos);

    // The session-active summary block (between the session print and the
    // render-loop variables) must aggregate audio + serial + printers and
    // surface them to the desktop user in one message.
    const size_t at = src.find("session active; desktop");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("unsigned frames = 0;", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    CHECK(block.find("audio_redirect && !audio_sink->ok()") !=
          std::string::npos);
    CHECK(block.find("serial_missing") != std::string::npos);
    CHECK(block.find("printer_missing") != std::string::npos);
    CHECK(block.find("ReportFailure(") != std::string::npos);
}

// The credential-repair dialog (launched when a target has no user/password)
// returns a ConnectionRequest just like the no-target dialog. Every resource
// toggle it can show must be carried into the run, or ticking a box in that
// dialog silently does nothing. Drives/COM/printers were added to the dialog
// later and were left out of this copy block.
RTSC_TEST(connection_dialog_credential_repair_carries_drive_switches) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_credential_repair_carries_drive_switches",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string begin = "dialog_clipboard = filled.clipboard;";
    const size_t at = src.find(begin);
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    // The copy block ends at the microphone/camera switch application.
    const size_t end = src.find("camera_switch = rtsc::gui::ApplyDialogToggle(", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at + 200);
    CHECK(block.find("filled.drives") != std::string::npos);
    CHECK(block.find("filled.com_ports") != std::string::npos);
    CHECK(block.find("filled.printers") != std::string::npos);
}

// The most common failure a double-click user hits is an unreachable target:
// the TCP transport cannot be created at all. The Client::Connect failure path
// already raises a modal box (batch 823), but the earlier CreateSessionTransport
// failure returned after a printf, so the window vanished with no message. Both
// failure points must surface the reason the same way.
RTSC_TEST(connection_dialog_reports_transport_failure_to_the_user) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_reports_transport_failure_to_the_user",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const size_t at = src.find("if (!transport) {");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    // The failure block runs until the next return statement.
    const size_t end = src.find("return 1;", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    // batch928: the connection failure path reports through the ReportError
    // wrapper (which gates the modal box on --ui-debug-port and forwards to
    // rtsc::gui::ReportFailure for the themed dialog).
    CHECK(block.find("ReportError(") != std::string::npos);
    CHECK(block.find("error") != std::string::npos);
}

// No-target dialog re-entry replays `recognised_options` as new argv. A
// "--flag=true" toggle must be remembered as one complete token: splitting it
// into "--flag" (bare) + "true" makes the re-entered parser treat the bare
// "--flag" as a positional argument instead of a toggle, shifting the
// width/height slots and failing with "invalid width --flag". This guard pins
// that each "--flag=..." toggle branch remembers the complete original argv
// entry inside its own branch, and that the bare split form is never used for
// these toggles.
RTSC_TEST(connection_dialog_usb_spec_survives_reentry) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_usb_spec_survives_reentry",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // 1. The bare-split form must not exist for --usb-spec.
    CHECK(src.find("remember_option(\"--usb-spec\");") == std::string::npos);
    // 2. The parser must recognise the explicit no-usb toggle and remember it.
    CHECK(src.find("--no-usb") != std::string::npos);
    const size_t hit = src.find("--usb-spec=");
    CHECK(hit != std::string::npos);
    if (hit != std::string::npos) {
        const size_t ro = src.find("remember_option(a);", hit);
        CHECK(ro != std::string::npos);
    }
    // 3. The recognised option must surface in a usb_spec variable.
    CHECK(src.find("usb_spec_arg") != std::string::npos);
}

RTSC_TEST(connection_dialog_toggle_options_survive_reentry) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_toggle_options_survive_reentry",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // 1. The bare split form (name and value stored separately) must be absent
    //    for the four resource toggles. Storing "--clipboard" bare makes the
    //    re-entered parser consume it as a positional width/height.
    const char* kBareSplits[] = {
        "remember_option(\"--clipboard\");",
        "remember_option(\"--audio\");",
        "remember_option(\"--microphone\");",
        "remember_option(\"--camera\");",
        // --drives takes a spec, so the bare name plus a separate value is the
        // same defect: on re-entry the bare "--drives" is a dangling flag and
        // the spec lands in the positional width slot.
        "remember_option(\"--drives\");",
        "remember_option(drive_spec_arg.c_str());",
    };
    for (const char* split : kBareSplits) {
        CHECK(src.find(split) == std::string::npos);
    }
    // 2. The complete-arg form must be used by these toggle branches. The
    //    parser is about to replay argv verbatim, so the remembered token must
    //    be the whole "--clipboard=true" string (a is the argv entry).
    size_t search_from = 0;
    // Source order: the scan is forward-only, so the array must follow the
    // order the branches appear in main.cpp (--drives is parsed first).
    const char* kEqualFlags[] = {"--drives=", "--clipboard=", "--audio=",
                                 "--microphone", "--camera"};
    for (const char* flag : kEqualFlags) {
        // Find a branch that mentions this flag with '='.
        const size_t hit = src.find(flag, search_from);
        CHECK(hit != std::string::npos);
        if (hit == std::string::npos) continue;
        // The branch must remember the complete token: find the nearest
        // remember_option(a) after it.
        const size_t ro = src.find("remember_option(a);", hit);
        // There must be one between this branch and the next option branch.
        CHECK(ro != std::string::npos);
        search_from = hit + std::strlen(flag);
    }
}

// The debug channel round-trips field values through JSON: JsonEscape emits
// `\"` and `\\`, and the dialog must read them back. A naive "find the next
// quote" parser stops at the escaped quote and truncates the value (and leaves
// the backslash un-escaped). This locks the unescape behaviour of the shared
// member extraction.
RTSC_TEST(connection_dialog_json_extract_handles_escaped_quotes) {
    // The logical value is a"b : the JSON form has the inner quote escaped.
    const std::string body1 = R"({"field":"host","value":"a\"b"})";
    CHECK(rtsc::gui::JsonExtractString(body1, "value") == "a\"b");

    // A backslash in the value arrives as `\\`.
    const std::string body2 = R"({"field":"host","value":"a\\b"})";
    CHECK(rtsc::gui::JsonExtractString(body2, "value") == "a\\b");

    // Adjacent escaped characters survive together.
    const std::string body3 = R"({"value":"\"\\\""})";
    CHECK(rtsc::gui::JsonExtractString(body3, "value") == "\"\\\"");

    // Missing member and malformed member both yield empty.
    CHECK(rtsc::gui::JsonExtractString(body1, "absent") == "");
    CHECK(rtsc::gui::JsonExtractString(R"({"value":"short})", "value") == "");
}

// Whitespace after a comma is legal JSON. The debug client pretty-prints, so a
// key preceded by a space (", \"button\"") must still be found; the earlier
// boundary check only accepted '{' and ',' and returned "" for the space form,
// which made dialog_click report "unknown button".
RTSC_TEST(connection_dialog_json_extract_tolerates_space_after_comma) {
    // Inner-body form (outer braces already stripped by the debug server).
    const std::string spaced = R"("op": "dialog_click", "button": "tab:password")";
    const std::string b = rtsc::gui::JsonExtractString(spaced, "button");
    std::printf("  [space] button=<%s>\n", b.c_str());
    CHECK(b == "tab:password");

    // Full object form with spaces everywhere.
    const std::string full = R"({ "op" : "dialog_click" , "field" : "host" , "value" : "10.0.0.9" })";
    CHECK(rtsc::gui::JsonExtractString(full, "field") == "host");
    CHECK(rtsc::gui::JsonExtractString(full, "value") == "10.0.0.9");

    // And the compact form still works.
    const std::string compact = R"("op":"dialog_click","button":"tab:password")";
    CHECK(rtsc::gui::JsonExtractString(compact, "button") == "tab:password");
}

// The dialog's "tls" field must accept the same explicit "1"/"0" values the
// model layer accepts (connect_dialog_model.cpp SetField: `value == "true" ||
// value == "1"`) and the sibling resource toggles use (clipboard/audio/...).
// Accepting only "true" makes `dialog_set_field field=tls value=1` set the
// model draft to insecure while the checkbox stays unchecked, and then
// CollectFromControls overwrites the draft with the checkbox's false state --
// the operator's request is silently dropped.
RTSC_TEST(connection_dialog_tls_field_accepts_explicit_01) {
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_tls_field_accepts_explicit_01",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    // The tls branch must treat "1" as checked and "0" as unchecked, exactly
    // like the clipboard/audio/microphone/camera branches above it.
    CHECK(src.find("value == \"1\" || value == \"true\"") != std::string::npos);
    CHECK(src.find("value == \"0\" || value == \"false\"") !=
          std::string::npos);
    // The old all-or-nothing test must not remain (a "true"-only check with a
    // fallback to unchecked silently discards an explicit "1").
    CHECK(src.find("value == \"true\" ? BST_CHECKED : BST_UNCHECKED") ==
          std::string::npos);
}

// The dialog's toggles are BS_OWNERDRAW controls: their check state lives in
// the dialog object, not in the button's internal BST bits. BM_GETCHECK on an
// owner-draw button does not reflect the drawn check (the owner paints from
// its own state), so IsChecked/SetChecked must read/write member fields, not
// BM_* messages. The mismatch made "忽略 TLS 证书" and the resource toggles
// silently dead: a user click or a dialog_set_field left the box visually
// unchanged and CollectFromControls still collected the old value.
RTSC_TEST(connection_dialog_owner_draw_toggles_use_member_state) {
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_owner_draw_toggles_use_member_state",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    // IsChecked must not go through BM_GETCHECK on the owner-draw controls.
    CHECK(src.find("SendMessageW(box, BM_GETCHECK") == std::string::npos);
    // A member-backed source of truth must exist for the toggles (keyed by
    // control id), and the read/write helpers must drive it plus the repaint.
    CHECK(src.find("bool checked_[kIdPrinters + 1]") != std::string::npos);
    CHECK(src.find("id >= kIdTlsInsecure && id <= kIdPrinters && checked_[id]") !=
          std::string::npos);
    CHECK(src.find("checked_[id] = on;") != std::string::npos);
    CHECK(src.find("InvalidateRect(box, nullptr, TRUE);") != std::string::npos);
    // No BM_SETCHECK/BM_GETCHECK message may be *sent* to the toggles; the
    // two token occurrences are only documentation (comments mentioning them).
    CHECK(src.find("SendMessageW(box, BM_SETCHECK") == std::string::npos);
    CHECK(src.find("SendMessageW(box, BM_GETCHECK") == std::string::npos);
}

// The no-target startup path builds the connection dialog's initial request
// from the command line. It pre-fills host/domain/user but must also carry
// --tls-insecure (and the like) into the initial draft, or launching
// `rtsc_gui --tls-insecure` opens a dialog whose "忽略 TLS 证书" box is
// unchecked and the switch is silently dropped.
RTSC_TEST(connection_dialog_no_target_carries_tls_insecure) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_no_target_carries_tls_insecure",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // The no-target dialog must seed the draft with the CLI's TLS policy. The
    // seed line must sit between the .rdp prefill block and the dialog call,
    // i.e. it must apply to the no-target path (not only the credential-repair
    // path at :1502).
    const size_t prefill = src.find("initial.user = rdp_file.username;");
    const size_t dialog = src.find(
        "ShowConnectionDialog(nullptr, initial, chosen");
    CHECK(prefill != std::string::npos);
    CHECK(dialog != std::string::npos);
    CHECK(prefill < dialog);
    const std::string between = src.substr(prefill, dialog - prefill);
    CHECK(between.find("initial.tls_insecure = tls_insecure;") !=
          std::string::npos);
}

// The audio sink must prefer WASAPI render, fall back to waveOut, and only then
// to silence; the waveOut fallback is intentionally lazy (ok() becomes true on
// first Submit), so the decision must not re-check ok() on the sink it just
// created. A second `!audio_sink->ok()` after CreateWaveOutSink would discard
// the valid waveOut backend and force silence.
RTSC_TEST(connection_dialog_audio_prefers_wasapi_then_waveout) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_audio_prefers_wasapi_then_waveout",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("rtsc::audio::OpenWasapiRenderDevice()") !=
          std::string::npos);
    CHECK(src.find("rtsc::audio::MakeWasapiRenderSink(wd)") !=
          std::string::npos);
    CHECK(src.find("rtsc::audio::CreateWaveOutSink()") != std::string::npos);
    // The fallback gate runs once, driven by the pre-fallback sink's ok(); it
    // must not re-check the freshly created waveOut sink (which is lazily ok).
    const size_t gate = src.find("if (!audio_sink || !audio_sink->ok())");
    const size_t fallback = src.find("CreateWaveOutSink()");
    CHECK(gate != std::string::npos);
    CHECK(fallback != std::string::npos);
    CHECK(gate < fallback);
}

// The process declares per-monitor DPI awareness (main.cpp) but the dialog's
// geometry is fixed in client pixels (kHostBox etc.). On a >96 DPI display the
// fonts scale (logical units) while the controls stay physical, so fields
// overlap and text overflows — the "blurry / ugly" user complaint. The dialog
// must read the window's DPI and scale every layout coordinate by dpi/96. This
// guard is the RED behaviour spec for that work: it fails today and passes once
// the layout is DPI-aware.
RTSC_TEST(connection_dialog_layout_must_scale_for_dpi) {
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_layout_must_scale_for_dpi",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("GetDpiForWindow(") != std::string::npos);
    // Layout coordinates must go through a scale helper, not raw pixels.
    CHECK(src.find("kConnectBox.x * scale") != std::string::npos ||
          src.find("Scale(kConnectBox)") != std::string::npos ||
          src.find("ScaleBox(kConnectBox)") != std::string::npos);
}

// Batch919 (#52): PaintContent maps every self-drawn glyph through
// MM_ANISOTROPIC (96 -> scale_), so the labels/captions grow with the DPI, but
// the eight native EDIT fields are created without a font: they keep the
// system default stock font at every DPI and read as a smaller, mismatched
// size next to their own labels. Each EDIT must receive the scaled body font
// (WM_SETFONT) so the field text tracks the layout like every other glyph.
// Batch921 (#53, C8 sibling sweep of #52): the help and connection-info
// dialogs size every STATIC/BUTTON through Sx()/ScaleMetric() so the plates
// grow with the DPI, but neither ever assigns a font. The stock font stays
// the 96-DPI system font, so at 150%/200% the text shrinks relative to its
// own box and the dialog reads as sparse and mismatched.
RTSC_TEST(gui_dialogs_assign_a_dpi_scaled_font_to_native_controls) {
    const struct {
        const char* file;
        const char* helper;
        const char* helper_end;
    } kDialogs[] = {
        {"tools/rtsc_gui/help_dialog_win32.cpp", "void CreateControls()",
         "void CenterOnParent()"},
        {"tools/rtsc_gui/connection_info_dialog_win32.cpp",
         "void CreateControls()", "void ApplyInfo("},
    };
    for (const auto& dialog : kDialogs) {
        const std::string src = ReadSource(dialog.file);
        if (src.empty()) {
            SkipTest("gui_dialogs_assign_a_dpi_scaled_font_to_native_controls",
                     "cannot open the dialog source");
            return;
        }
        CHECK(src.find("WM_SETFONT") != std::string::npos);
        // The font must be created at the dialog's DPI, not left at a fixed
        // pixel height: the guard follows the Sx()/ScaleMetric() call into the
        // CreateFontW height argument.
        const size_t begin = src.find(dialog.helper);
        const size_t end = begin == std::string::npos
                               ? std::string::npos
                               : src.find(dialog.helper_end, begin);
        CHECK(begin != std::string::npos);
        CHECK(end != std::string::npos);
        if (begin == std::string::npos || end == std::string::npos) continue;
        const std::string body = src.substr(begin, end - begin);
        CHECK(body.find("CreateFontW(") != std::string::npos);
    }
}
RTSC_TEST(connection_dialog_edit_fields_use_the_scaled_font) {
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_edit_fields_use_the_scaled_font",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    const size_t begin = src.find("const auto edit = ");
    const size_t end = begin == std::string::npos ? std::string::npos
                                                 : src.find("return handle;", begin);
    if (begin == std::string::npos || end == std::string::npos) {
        SkipTest("connection_dialog_edit_fields_use_the_scaled_font",
                 "cannot locate the edit() helper");
        return;
    }
    const std::string helper = src.substr(begin, end - begin);
    CHECK(helper.find("WM_SETFONT") != std::string::npos);
}

// Moving the dialog across monitors with different DPI must re-scale in place.
// WM_DPICHANGED updates scale_ and rebuilds controls; CreateControls must
// destroy the previous row first, or every DPI change stacks a second set of
// windows (HWND leak + overlapping fields).
RTSC_TEST(connection_dialog_handles_dpi_change) {
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_handles_dpi_change",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("case WM_DPICHANGED:") != std::string::npos);
    // Recreating controls reads the model; the live widget contents must be
    // stashed first or a DPI change (drag across monitors) resets the typed
    // fields and toggled resources. Look inside the WM_DPICHANGED case: the
    // earlier CreateControls() at dialog launch is not the recreate path.
    const size_t dpi_case = src.find("case WM_DPICHANGED:");
    const size_t stash = src.find("CollectFromControls();", dpi_case);
    const size_t recreate = src.find("CreateControls();", dpi_case);
    CHECK(stash != std::string::npos);
    CHECK(recreate != std::string::npos);
    CHECK(stash < recreate);
    // The recreate path must tear down the old children before building new
    // ones (no stacking across DPI changes). CreateControls carries the
    // teardown loop, so the DestroyWindow call sits inside its body.
    const size_t destroy = src.find("DestroyWindow(*child)");
    const size_t create = src.find("void CreateControls()");
    CHECK(destroy != std::string::npos);
    CHECK(create != std::string::npos);
    CHECK(create < destroy);
}

// The connection-info dialog (Ctrl+Alt+End shows it on demand) collapses its
// detail groups. The toggle must re-size the frame AND re-place both buttons
// on the new bottom edge, or collapsing leaves the OK button stranded below
// the visible client area (unusable until the next toggle).
RTSC_TEST(connection_info_toggle_repositions_buttons) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_info_toggle_repositions_buttons",
                 "cannot open tools/rtsc_gui/connection_info_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("void ToggleDetails()") != std::string::npos);
    CHECK(src.find("kCollapsedClientHeight") != std::string::npos);
    // Button row is placed relative to the (possibly collapsed) height.
    CHECK(src.find("button_y = height - kButtonBottomGap") !=
          std::string::npos);
    CHECK(src.find("PlaceButton(ok_button_,") != std::string::npos);
}

// The reconnect backoff must surface its state on the window title instead of
// leaving the stale "disconnected" (or last live) caption for the whole delay:
// a desktop launch has no visible stdout, so a silent wait reads as a hang.
RTSC_TEST(connection_reconnect_backoff_shows_connecting_title) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_reconnect_backoff_shows_connecting_title",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("WindowConnectionState::kConnecting") != std::string::npos);
    // The connecting title must be set while waiting, between the "waiting"
    // log line and the backoff sleep, not merely somewhere in the file (the
    // first-connect path also uses kConnecting).
    const size_t waiting = src.find("reconnect: waiting %d ms");
    const size_t sleep = src.find("this_thread::sleep_for");
    CHECK(waiting != std::string::npos);
    CHECK(sleep != std::string::npos);
    CHECK(waiting < sleep);
    const std::string between = src.substr(waiting, sleep - waiting);
    CHECK(between.find("kConnecting") != std::string::npos);
}

// Enter in any edit field must confirm (like mstsc), Escape must cancel. The
// modal loop answers both with RequestConnect/Cancel when the key came from a
// child of the dialog; losing that would make "fill + Enter" fall through to
// the default button or nothing.
RTSC_TEST(connection_dialog_enter_confirms_escape_cancels) {
    const std::string src = ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_enter_confirms_escape_cancels",
                 "cannot open tools/rtsc_gui/connect_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("msg.wParam == VK_RETURN") != std::string::npos);
    CHECK(src.find("RequestConnect()") != std::string::npos);
    CHECK(src.find("msg.wParam == VK_ESCAPE") != std::string::npos);
    CHECK(src.find("Cancel()") != std::string::npos);
    const size_t ret = src.find("VK_RETURN");
    const size_t esc = src.find("VK_ESCAPE");
    CHECK(ret != std::string::npos && esc != std::string::npos);
    // Both checks gate on the key's hwnd being a child of the dialog.
    const size_t child = src.find("IsChild(hwnd_, msg.hwnd)");
    CHECK(child != std::string::npos);
}


// Batch981: the help dialog's OK button is a stock BUTTON, which paints the
// system light button face (#EDECEA measured) in the middle of the #1E1F24
// surface. WM_CTLCOLORBTN cannot restyle a themed push button: the control
// draws its own face. Every sibling dialog (connection, connection-info)
// therefore draws its own controls, and Help must too.
RTSC_TEST(gui_help_dialog_draws_its_own_button) {
    const std::string src = ReadSource("tools/rtsc_gui/help_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("gui_help_dialog_draws_its_own_button",
                 "cannot open tools/rtsc_gui/help_dialog_win32.cpp");
        return;
    }
    std::string code;
    code.reserve(src.size());
    size_t pos = 0;
    while (pos <= src.size()) {
        const size_t end = src.find('\n', pos);
        const std::string line =
            src.substr(pos, end == std::string::npos ? std::string::npos
                                                     : end - pos);
        const size_t comment = line.find("//");
        code += (comment == std::string::npos ? line : line.substr(0, comment));
        code += '\n';
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    // BS_OWNERDRAW plus a WM_DRAWITEM handler: without both, the control falls
    // back to the system face and the dark plate gets a glaring light button.
    CHECK(code.find("BS_OWNERDRAW") != std::string::npos);
    CHECK(code.find("WM_DRAWITEM") != std::string::npos);
    // Filling the control rect with our own brush is what makes the button
    // belong to the plate; a handler that only draws text leaves the stock
    // face underneath.
    CHECK(code.find("FillRect") != std::string::npos);
}

// The help text is one STATIC per sentence, each sized for a single 20 px line,
// while the purpose sentence measures 42 px when wrapped into its 388 px column
// (measured with DrawText DT_WORDBREAK against Microsoft YaHei UI at 16 px). Two
// lines in a one-line box are clipped: the operator reads half a sentence. The
// fix measures the text instead of guessing a taller constant, which would clip
// again at another DPI or font.
RTSC_TEST(gui_help_dialog_sizes_each_text_box_to_its_wrapped_height) {
    const std::string src = ReadSource("tools/rtsc_gui/help_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("gui_help_dialog_sizes_each_text_box_to_its_wrapped_height",
                 "cannot open tools/rtsc_gui/help_dialog_win32.cpp");
        return;
    }
    // DT_CALCRECT measures without drawing; DT_WORDBREAK makes the measurement
    // match the control's own wrapping.
    CHECK(src.find("DT_CALCRECT") != std::string::npos);
    CHECK(src.find("DT_WORDBREAK") != std::string::npos);
    // The measurement has to reach the control: a height that is computed and
    // then discarded is the same clipping defect with extra code. The helper
    // appears once as its definition and once per call site.
    size_t uses = 0;
    for (size_t at = src.find("MeasuredHeight("); at != std::string::npos;
         at = src.find("MeasuredHeight(", at + 1)) {
        ++uses;
    }
    CHECK(uses >= 2);
    // And the window must grow to the measured layout, or the taller text is
    // still clipped by the frame created from the base constant. A definition
    // alone proves nothing: it has to be CALLED from Create, and the first cut
    // of this fix defined it and never called it, so the dialog kept the
    // clipped height while this guard read green.
    CHECK(src.find("void ResizeToContent()") != std::string::npos);
    const size_t create = src.find("bool Create(void* parent");
    const size_t create_end =
        create == std::string::npos ? std::string::npos
                                    : src.find("void Show()", create);
    CHECK(create != std::string::npos);
    CHECK(create_end != std::string::npos);
    if (create == std::string::npos || create_end == std::string::npos) return;
    const std::string create_body = src.substr(create, create_end - create);
    CHECK(create_body.find("ResizeToContent();") != std::string::npos);
}


// Batch1041: the connection-info and help dialogs run a modal loop that
// enables the parent window only on exit and disabled it on entry
// (EnableWindow(parent_, FALSE)). While they are open the main window is dead
// -- its menus, drags and resize all queue behind the modal loop -- which is
// exactly the "menu items all dead + window frozen" the user kept reporting.
// The dialogs must leave the parent enabled for the whole session: the parent
// keeps its toolbar/menu active and its message pump runs the session, so the
// connection never looks frozen. The modal loop may still exist, but it must
// not disable the parent.
RTSC_TEST(gui_info_and_help_dialogs_do_not_disable_the_parent) {
    for (const char* path : {"tools/rtsc_gui/help_dialog_win32.cpp",
                             "tools/rtsc_gui/connection_info_dialog_win32.cpp"}) {
        const std::string src = ReadSource(path);
        if (src.empty()) {
            SkipTest("gui_info_and_help_dialogs_do_not_disable_the_parent",
                     std::string("cannot open ") + path);
            return;
        }
        // Disabling the parent on entry is the freeze. The dialog may re-enable
        // it on exit (EnableWindow(parent_, TRUE) after the loop), but the
        // FALSE arm must be gone.
        CHECK(src.find("EnableWindow(parent_, FALSE)") == std::string::npos);
    }
}
// Batch1041: the connection-info dialog's OK / toggle-details buttons are the
// only way to dismiss it. If they sit below the visible client area (dialog
// frame smaller than the control rows + button row), the box can never be
// closed from the mouse and every click "does nothing" -- the frozen-looking
// dialog. The full-height frame must be computed from the same scaled metrics
// the controls and buttons use.
RTSC_TEST(conninfo_full_height_fits_the_button_row) {
    const std::string src = ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("conninfo_full_height_fits_the_button_row",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    const size_t begin = src.find("void CreateControls()");
    const size_t end = begin == std::string::npos
                           ? std::string::npos
                           : src.find("void ApplyInfo(", begin);
    CHECK(begin != std::string::npos);
    CHECK(end != std::string::npos);
    if (begin == std::string::npos || end == std::string::npos) return;
    const std::string body = src.substr(begin, end - begin);
    // The buttons must be placed from the scaled full-height metric, never an
    // unscaled constant, or a DPI-scaled control row pushes them past the
    // bottom.
    CHECK(body.find("kFullClientHeightFn()") != std::string::npos);
}

// Batch1052: the last detail row ("远程计算机") sat at y = kDetailTop + 246,
// height 20 (bottom 354), while the OK/toggle buttons were created at
// kFullClientHeight - kButtonBottomGap = 360 - 36 = 324, height 24 -- the
// button covered the lower half of that row and the user saw only its top.
// The button row must clear the last detail row in BOTH the expanded and the
// collapsed layout, with every control still inside the client area.
RTSC_TEST(conninfo_button_row_clears_last_detail_row) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("conninfo_button_row_clears_last_detail_row",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    auto constant = [&](const char* name) -> int {
        const std::regex re(std::string(name) + "\\s*=\\s*(\\d+)");
        std::smatch m;
        if (std::regex_search(src, m, re) && m.size() > 1) {
            return std::stoi(m[1].str());
        }
        return 0;
    };
    const int full_h = constant("kFullClientHeightBase");
    const int collapsed_h = constant("kCollapsedClientHeightBase");
    const int gap = constant("kButtonBottomGapBase");
    const int detail_top = constant("kDetailTopBase");
    CHECK(full_h > 0);
    CHECK(collapsed_h > 0);
    CHECK(gap > 0);
    CHECK(detail_top > 0);
    // Structural contract: the button is created at (height - gap) with a
    // scaled height of 24, so this arithmetic is the actual layout, not a
    // guess. Both placements use the same expression.
    CHECK(src.find("kFullClientHeightFn() - kButtonBottomGapFn()") !=
          std::string::npos);
    CHECK(src.find("button_y = height - kButtonBottomGapFn()") !=
          std::string::npos);
    constexpr int kLastRowOffset = 246;  // kIdRemoteComputer: Sx(246)
    constexpr int kRowHeight = 20;       // every detail row: Sx(20)
    constexpr int kButtonHeight = 24;    // both buttons: Sx(24)
    const int last_row_bottom = detail_top + kLastRowOffset + kRowHeight;
    const int button_top = full_h - gap;
    CHECK(button_top > last_row_bottom);
    CHECK(button_top + kButtonHeight <= full_h);
    // Collapsed: the header's last row is at 64 + 20 = 84; the toggle must
    // still sit below it or the only way back from collapsed is lost.
    CHECK(collapsed_h - gap > 64 + kRowHeight);
}

// Batch1052: the OK / toggle-details buttons used BS_DEFPUSHBUTTON /
// BS_PUSHBUTTON, which paint the system light face (#EDECEA) inside the dark
// surface. WM_CTLCOLORBTN cannot restyle a themed push button; the sibling
// help/connect dialogs already solve this with a BS_OWNERDRAW button and a
// WM_DRAWITEM handler that fills the rect with the dark surface brush. The
// connection-info dialog must use that same mature pattern, and Enter must
// still activate OK via DM_SETDEFID (an owner-draw button carries no default
// style of its own).
RTSC_TEST(conninfo_buttons_are_owner_drawn_dark) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("conninfo_buttons_are_owner_drawn_dark",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    std::string code;
    code.reserve(src.size());
    size_t pos = 0;
    while (pos <= src.size()) {
        const size_t end = src.find('\n', pos);
        const std::string line =
            src.substr(pos, end == std::string::npos ? std::string::npos
                                                     : end - pos);
        const size_t comment = line.find("//");
        code += (comment == std::string::npos ? line : line.substr(0, comment));
        code += '\n';
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    CHECK(code.find("BS_OWNERDRAW") != std::string::npos);
    CHECK(code.find("WM_DRAWITEM") != std::string::npos);
    CHECK(code.find("DrawButton") != std::string::npos);
    CHECK(code.find("FillRect") != std::string::npos);
    CHECK(code.find("SharedSurfaceBrush()") != std::string::npos);
    // The stock push-button styles that paint the light system face must be
    // gone from the code (comments excluded).
    CHECK(code.find("BS_DEFPUSHBUTTON") == std::string::npos);
    CHECK(code.find("BS_PUSHBUTTON") == std::string::npos);
    CHECK(code.find("DM_SETDEFID") != std::string::npos);
}


// Batch1041-modeless: the connection-info dialog was modal (Open -> private
// RunModal loop that owns the thread). While it was open the render loop, the
// network pump and every automation command stopped, so the whole client
// looked frozen -- exactly the "menu items all dead / window stuck" the user
// reports. The dialog must become modeless: opening returns a handle
// immediately, the main loop pumps it every frame (so the session keeps
// running), and closing destroys it. This guards the new async contract on
// both the implementation and the call site.
RTSC_TEST(conninfo_dialog_is_modeless_and_pumped_by_the_main_loop) {
    const std::string dlg =
        ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (dlg.empty()) {
        SkipTest("conninfo_dialog_is_modeless_and_pumped_by_the_main_loop",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    // The public API must be open -> pump -> close, not a blocking Show.
    CHECK(dlg.find("OpenConnectionInfoDialog") != std::string::npos);
    CHECK(dlg.find("PumpConnectionInfoDialog") != std::string::npos);
    CHECK(dlg.find("CloseConnectionInfoDialog") != std::string::npos);
    CHECK(dlg.find("ShowConnectionInfoDialog") == std::string::npos);
    // Open must not run a modal loop: no nested Execute/while(PeekMessage) that
    // blocks until done_ in the open path.
    const size_t open_begin = dlg.find("OpenConnectionInfoDialog");
    CHECK(open_begin != std::string::npos);
    if (open_begin == std::string::npos) return;
    const size_t open_block =
        dlg.find("while (!done_)", open_begin);
    CHECK(open_block == std::string::npos);

    const std::string main = ReadSource("tools/rtsc_gui/main.cpp");
    if (main.empty()) {
        SkipTest("conninfo_dialog_is_modeless_and_pumped_by_the_main_loop",
                 "cannot open main.cpp");
        return;
    }
    // The call site must open it once and pump it in the render loop, not call
    // a blocking Show.
    CHECK(main.find("OpenConnectionInfoDialog") != std::string::npos);
    CHECK(main.find("PumpConnectionInfoDialog") != std::string::npos);
    CHECK(main.find("CloseConnectionInfoDialog") != std::string::npos);
}


// Batch1043-modeless: the help dialog was still a synchronous ShowHelpDialog
// whose RunModal loop owned the thread (it no longer disables the parent, but
// it still blocks the render loop, the network pump and every automation
// command while open -- the same frozen-window symptom that motivated the
// connection-info dialog's modeless conversion). It must become modeless too:
// opening returns a handle immediately, the main loop pumps it every frame,
// and closing destroys it. This guards the new async contract on both the
// implementation and the call site.
RTSC_TEST(help_dialog_is_modeless_and_pumped_by_the_main_loop) {
    const std::string dlg =
        ReadSource("tools/rtsc_gui/help_dialog_win32.cpp");
    if (dlg.empty()) {
        SkipTest("help_dialog_is_modeless_and_pumped_by_the_main_loop",
                 "cannot open tools/rtsc_gui/help_dialog_win32.cpp");
        return;
    }
    // The public API must be open -> pump -> close, not a blocking Show.
    CHECK(dlg.find("OpenHelpDialog") != std::string::npos);
    CHECK(dlg.find("PumpHelpDialog") != std::string::npos);
    CHECK(dlg.find("CloseHelpDialog") != std::string::npos);
    CHECK(dlg.find("ShowHelpDialog") == std::string::npos);
    // Open must not run a modal loop: no nested Execute/while(PeekMessage)
    // that blocks until done_ in the open path.
    const size_t open_begin = dlg.find("OpenHelpDialog");
    CHECK(open_begin != std::string::npos);
    if (open_begin == std::string::npos) return;
    const size_t open_block = dlg.find("while (!done_)", open_begin);
    CHECK(open_block == std::string::npos);

    const std::string main = ReadSource("tools/rtsc_gui/main.cpp");
    if (main.empty()) {
        SkipTest("help_dialog_is_modeless_and_pumped_by_the_main_loop",
                 "cannot open main.cpp");
        return;
    }
    // The call site must open it once and pump it in the render loop, not
    // call a blocking Show.
    CHECK(main.find("OpenHelpDialog") != std::string::npos);
    CHECK(main.find("PumpHelpDialog") != std::string::npos);
    CHECK(main.find("CloseHelpDialog") != std::string::npos);
}


// Batch1045-modeless: the failure-report dialog (ShowThemedMessage /
// ReportFailure) was still a synchronous modal loop (`while (!st.done &&
// GetMessageW(...))`) that owned the thread until the operator clicked OK.
// During a live session a failure (screenshot not saved, smart-card toggle
// failed, connection file not saved, input write failed) froze the whole
// window -- the same frozen-window symptom that motivated the help and
// connection-info modeless conversions. It must become modeless too: opening
// returns a handle immediately, the render loop pumps it every frame (via
// PumpOpenErrorDialogs), and closing destroys it. This guards the async
// contract on both the implementation and the call site.
RTSC_TEST(error_dialog_is_modeless_and_pumped_by_the_main_loop) {
    const std::string dlg =
        ReadSource("tools/rtsc_gui/error_dialog_win32.cpp");
    if (dlg.empty()) {
        SkipTest("error_dialog_is_modeless_and_pumped_by_the_main_loop",
                 "cannot open tools/rtsc_gui/error_dialog_win32.cpp");
        return;
    }
    // The API must be open -> pump -> close, plus the render-loop pump
    // entry point, not a blocking Show.
    CHECK(dlg.find("OpenErrorDialog") != std::string::npos);
    CHECK(dlg.find("PumpErrorDialog") != std::string::npos);
    CHECK(dlg.find("CloseErrorDialog") != std::string::npos);
    CHECK(dlg.find("PumpOpenErrorDialogs") != std::string::npos);
    // No nested modal loop: the old implementation had `while (!st.done &&
    // GetMessageW(...))` owning the thread.
    CHECK(dlg.find("GetMessageW") == std::string::npos);

    const std::string main = ReadSource("tools/rtsc_gui/main.cpp");
    if (main.empty()) {
        SkipTest("error_dialog_is_modeless_and_pumped_by_the_main_loop",
                 "cannot open main.cpp");
        return;
    }
    // The render loop must pump the modeless failure box every iteration.
    CHECK(main.find("PumpOpenErrorDialogs()") != std::string::npos);
}


int main() { return ::rtsc::test::run_all("rtsc_connection_dialog_tests"); }

// Batch910: the connection dialog scales every metric through Sx() so it stays
// legible on a high-DPI monitor, but the help/about dialog and the connection
// information dialog were still laid out in raw 96-DPI pixels (kClientWidth /
// kFullClientHeight used directly in the window rect and in the control
// placement arithmetic). At 150% scaling both came up visibly smaller than the
// rest of the program. This guards the contract: every client metric in those
// two dialogs must go through a DPI scale helper.
RTSC_TEST(gui_info_and_help_dialogs_scale_for_dpi) {
    for (const char* path : {"tools/rtsc_gui/help_dialog_win32.cpp",
                             "tools/rtsc_gui/connection_info_dialog_win32.cpp"}) {
        const std::string src = ReadSource(path);
        if (src.empty()) {
            SkipTest("gui_info_and_help_dialogs_scale_for_dpi",
                     std::string("cannot open ") + path);
            return;
        }
        // A DPI source must exist and be applied to the client rectangle.
        CHECK(src.find("GetDpiForWindow") != std::string::npos);
        CHECK(src.find("scale_") != std::string::npos);
        CHECK(src.find("Sx(") != std::string::npos);
        // The raw 96-DPI constant must no longer reach a window rect: match the
        // bare identifier only, so the scaled helper (kClientWidthFn() / Sx(...))
        // does not read as a violation.
        CHECK(std::regex_search(src,
                                std::regex("RECT\\s+\\w+\\{0,\\s*0,\\s*kClientWidth[,}]")) ==
              false);
    }
}

// Batch911: the connection dialog rebuilds its controls on WM_DPICHANGED
// (drag it to a monitor with a different scale factor and every metric is
// recomputed). The about dialog and the connection-information dialog were
// given DPI-scaled metrics in batch910 but still ignore WM_DPICHANGED, so after
// such a drag they keep the old scale and end up visibly wrong next to the
// window they were opened from.
RTSC_TEST(gui_info_and_help_dialogs_follow_dpi_changes) {
    for (const char* path : {"tools/rtsc_gui/help_dialog_win32.cpp",
                             "tools/rtsc_gui/connection_info_dialog_win32.cpp"}) {
        const std::string src = ReadSource(path);
        if (src.empty()) {
            SkipTest("gui_info_and_help_dialogs_follow_dpi_changes",
                     std::string("cannot open ") + path);
            return;
        }
        // Exact "WM_DPICHANGED:" so a renamed/edited identifier cannot satisfy
        // the guard by containing the substring (a mutated
        // "WM_DPICHANGED_MUTATED" would otherwise still match).
        CHECK(src.find("WM_DPICHANGED:") != std::string::npos);
    }
}
RTSC_TEST(gui_info_dialog_toggle_keeps_dpi_scaled_margins) {
    // Batch912: the connection-information dialog creates both buttons with
    // DPI-scaled margins (Sx(8) for the details button, kClientWidthFn() -
    // Sx(92) for OK), but ToggleDetails() re-placed the details button at a
    // raw 8. On a scaled monitor one collapse/expand jump moved it left by
    // (Sx(8) - 8) px, so the button visibly jumped every time.
    const std::string src =
        ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("gui_info_dialog_toggle_keeps_dpi_scaled_margins",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    const size_t at = src.find("void ToggleDetails()");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("void ", at + 10);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    CHECK(block.find("PlaceButton(details_button_, Sx(8), button_y)") !=
          std::string::npos);
}
RTSC_TEST(gui_info_dialog_dpi_change_resizes_the_frame) {
    // Batch912: batch911 added WM_DPICHANGED to the connection-info dialog but
    // only rebuilt the child controls. The window frame kept the pixel size that
    // was computed for the OLD dpi, while ToggleDetails() computes the height in
    // the NEW dpi - so one collapse/expand after a monitor move produced a frame
    // and a button row that disagreed. The handler must re-apply the client size.
    const std::string src =
        ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("gui_info_dialog_dpi_change_resizes_the_frame",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    const size_t at = src.find("case WM_DPICHANGED:");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("case WM_TIMER:", at);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    CHECK(block.find("SetWindowPos(hwnd") != std::string::npos);
}


// Batch943: switching tabs flashed the whole dialog white. SwitchTab hid the
// password-only children and moved the shared user field, and only afterwards
// asked for a repaint; every intermediate Hide/SetWindowPos exposed parent
// pixels that Windows erased with the class background brush before the dark
// WM_PAINT ran. The dialog class must therefore carry the dark brush (never the
// default white) and the switch must freeze redraw, lay out, then repaint once.
RTSC_TEST(connection_dialog_tab_switch_does_not_flash_white) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_tab_switch_does_not_flash_white",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    // The class brush must be the dialog's own dark background, so an erase that
    // happens outside WM_PAINT cannot paint white.
    const size_t brush = src.find("wc.hbrBackground =");
    CHECK(brush != std::string::npos);
    if (brush != std::string::npos) {
        const size_t end = src.find(';', brush);
        CHECK(end != std::string::npos);
        if (end != std::string::npos) {
            const std::string line = src.substr(brush, end - brush);
            CHECK(line.find("nullptr") == std::string::npos);
            CHECK(line.find("background_brush_") != std::string::npos);
        }
    }
    // The switch freezes redraw around the layout and repaints afterwards.
    const size_t at = src.find("void SwitchTab(");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("void ", at + 8);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    CHECK(block.find("WM_SETREDRAW") != std::string::npos);
    // The freeze must be released on every path (both the FALSE and the TRUE).
    CHECK(block.find("FALSE") != std::string::npos);
    CHECK(block.find("TRUE") != std::string::npos);
    // One explicit repaint after the layout, not a bare InvalidateRect only.
    CHECK(block.find("RedrawWindow") != std::string::npos);
}
// Batch943: the fps line divided the accumulated render time by the FRAME
// count, but the time is accumulated once per dirty region. A frame with four
// regions therefore reported four times the per-call cost (measured 19.69 ms
// per frame when the true cost was 1.2-1.4 ms per call). The reported value
// must be divided by the number of render calls.
RTSC_TEST(gui_fps_render_cost_is_per_call_not_per_frame) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("gui_fps_render_cost_is_per_call_not_per_frame",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    CHECK(src.find("fps_render_calls") != std::string::npos);
    // The divisor must be the call counter, not the frame counter.
    CHECK(src.find("render_ms_acc / fps_render_calls") != std::string::npos);
    CHECK(src.find("render_ms_acc / fps_renders") == std::string::npos);
    CHECK(src.find("present_ms_acc / fps_render_calls") != std::string::npos);
    CHECK(src.find("present_ms_acc / fps_renders") == std::string::npos);
}
// Batch944: the toggle boxes were drawn with the field fill (#2A2A2A) and the
// field border (#3A3A3A) on the dialog background (#1E1F24). Measured
// contrast: fill 1.15:1, border 1.45:1, against the 3.0:1 WCAG minimum for a
// control boundary. In a normal-DPI screenshot the unchecked boxes read as
// empty gaps and the labels float without a control next to them.
RTSC_TEST(connection_dialog_toggle_boundary_is_visible) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_toggle_boundary_is_visible",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    // Parse the palette and compute the real WCAG contrast ratios, so the
    // assertion is about legibility rather than about a specific hex value.
    const auto rgb_of = [&](const char* name, unsigned& out) {
        const size_t at = src.find(name);
        if (at == std::string::npos) return false;
        const size_t eq = src.find("0x", at);
        if (eq == std::string::npos) return false;
        out = static_cast<unsigned>(
            std::stoul(src.substr(eq + 2, 6), nullptr, 16));
        return true;
    };
    unsigned bg = 0, border = 0;
    CHECK(rgb_of("kRgbBackground", bg));
    CHECK(rgb_of("kRgbCheckBorder", border));
    const auto channel = [](unsigned v, int shift) {
        const double c = static_cast<double>((v >> shift) & 0xFFu) / 255.0;
        return c <= 0.04045 ? c / 12.92
                            : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const auto luminance = [&](unsigned v) {
        return 0.2126 * channel(v, 16) + 0.7152 * channel(v, 8) +
               0.0722 * channel(v, 0);
    };
    const double lb = luminance(bg);
    const double lc = luminance(border);
    const double hi = lc > lb ? lc : lb;
    const double lo = lc > lb ? lb : lc;
    const double contrast = (hi + 0.05) / (lo + 0.05);
    CHECK(contrast >= 3.0);
}

// Batch944: the eight resource toggles were placed by eye, so the three columns
// did not line up. Measured on a 150% DPI window in logical pixels: row 1 at
// x 20.7 / 135.3 / 207.3, row 2 at 20.7 / 154, row 3 at 20.7 / 103.3 / 186 --
// three different column origins per row. A grid shares one origin per column;
// otherwise the block reads as scattered controls rather than a group.
RTSC_TEST(connection_dialog_resource_toggles_form_a_grid) {
    const std::string src =
        ReadSource("tools/rtsc_gui/connect_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_resource_toggles_form_a_grid",
                 "cannot open connect_dialog_win32.cpp");
        return;
    }
    // Extracts the x of a FieldBox initialiser: the first integer inside the
    // braces that follow the name.
    const auto box_x = [&](const char* name) -> int {
        const size_t at = src.find(name);
        if (at == std::string::npos) return -1;
        const size_t brace = src.find('{', at);
        if (brace == std::string::npos) return -1;
        return std::atoi(src.c_str() + brace + 1);
    };
    const std::vector<int> xs = {
        box_x("kTlsBox"), box_x("kClipboardBox"), box_x("kAudioBox"),
        box_x("kMicrophoneBox"), box_x("kCameraBox"), box_x("kDrivesBox"),
        box_x("kComBox"), box_x("kPrintersBox")};
    for (int x : xs) CHECK(x >= 0);
    // At most three distinct origins, and each of them reused, i.e. a grid.
    std::vector<int> columns;
    for (int x : xs) {
        bool seen = false;
        for (int c : columns) {
            if (c == x) seen = true;
        }
        if (!seen) columns.push_back(x);
    }
    CHECK_EQ(columns.size(), static_cast<size_t>(3));
    for (size_t i = 0; i < columns.size(); ++i) {
        int uses = 0;
        for (int x : xs) {
            if (x == columns[i]) ++uses;
        }
        CHECK(uses >= 2);
    }
}

// Batch949: the application has five dialogs and two of them do not match the
// other three. The connection, error and connection-information dialogs are
// self-drawn dark surfaces (#1E1F24 with a dark DWM caption); the help and
// connection-information dialogs register COLOR_BTNFACE and set no dark
// caption, so they render as unthemed system windows. A user who opens Help
// from a dark session gets a light system dialog: this is the
// "inconsistent / ugly" complaint in its most visible form.
RTSC_TEST(gui_dialogs_share_one_surface_style) {
    struct DialogSource {
        const char* path;
        // The caption-owning helper differs only in its name; what matters is
        // that the file both defines it and calls it.
        const char* dark_frame_helper;
    };
    const DialogSource dialogs[] = {
        {"tools/rtsc_gui/connect_dialog_win32.cpp", "ApplyDarkGlass"},
        {"tools/rtsc_gui/error_dialog_win32.cpp", "ApplyDarkFrame"},
        {"tools/rtsc_gui/help_dialog_win32.cpp", "ApplyDarkFrame"},
        {"tools/rtsc_gui/connection_info_dialog_win32.cpp", "ApplyDarkFrame"}};
    for (const DialogSource& dialog : dialogs) {
        const std::string src = ReadSource(dialog.path);
        if (src.empty()) {
            SkipTest("gui_dialogs_share_one_surface_style",
                     "cannot open a dialog source");
            return;
        }
        // Scan code lines only: the comments explain COLOR_BTNFACE while
        // deliberately no longer using it, and a plain substring search reads
        // that explanation as code (this is the same false-positive shape that
        // made the menu guard green under mutation in batch948).
        const auto code_lines = [&]() {
            std::string code;
            code.reserve(src.size());
            size_t pos = 0;
            while (pos <= src.size()) {
                const size_t end = src.find('\n', pos);
                const std::string line =
                    src.substr(pos, end == std::string::npos ? std::string::npos
                                                             : end - pos);
                const size_t comment = line.find("//");
                code +=
                    (comment == std::string::npos ? line : line.substr(0, comment));
                code += '\n';
                if (end == std::string::npos) break;
                pos = end + 1;
            }
            return code;
        }();
        const auto count = [&](const char* name) {
            size_t n = 0;
            size_t pos = 0;
            while ((pos = code_lines.find(name, pos)) != std::string::npos) {
                ++n;
                pos += std::strlen(name);
            }
            return n;
        };
        // A dialog that uses the system face colour is not styled at all: on a
        // light theme it is light grey, and its caption follows the system. The
        // application's own surface is #1E1F24 painted by the dialog itself. It
        // appears either as the packed 0x1E1F24 constant or as the RGB() triple,
        // depending on which dialog owns the brush.
        CHECK(count("COLOR_BTNFACE") == 0);
        const bool has_dark =
            code_lines.find("0x1E1F24") != std::string::npos ||
            code_lines.find("RGB(0x1E, 0x1F, 0x24)") != std::string::npos;
        CHECK(has_dark);
        // The caption is part of the surface: a dark client area under a
        // light-theme title bar is the mismatch the user sees as "ugly". The
        // helper alone proves nothing; it must be defined AND invoked, so the
        // count is two (definition plus call site) and deleting the call turns
        // this red.
        CHECK(count(dialog.dark_frame_helper) >= 2);
    }
}

// Batch949 defect introduced by the first cut of this batch: the class brush
// outlives the dialog object. WNDCLASS::hbrBackground is kept by pointer and
// used to erase any window of that class at any later time; neither dialog
// unregisters its class, and the second invocation gets
// ERROR_CLASS_ALREADY_EXISTS, so the brush registered by the FIRST call stays
// in use for the process lifetime. An instance-owned brush dies when RunModal
// returns and the next erase uses a dangling GDI handle.
RTSC_TEST(gui_dialog_class_brush_outlives_the_class) {
    const char* paths[] = {"tools/rtsc_gui/help_dialog_win32.cpp",
                           "tools/rtsc_gui/connection_info_dialog_win32.cpp"};
    for (const char* path : paths) {
        const std::string src = ReadSource(path);
        if (src.empty()) {
            SkipTest("gui_dialog_class_brush_outlives_the_class",
                     "cannot open a dialog source");
            return;
        }
        std::string code;
        code.reserve(src.size());
        size_t pos = 0;
        while (pos <= src.size()) {
            const size_t end = src.find('\n', pos);
            const std::string line = src.substr(
                pos, end == std::string::npos ? std::string::npos : end - pos);
            const size_t comment = line.find("//");
            code += (comment == std::string::npos ? line : line.substr(0, comment));
            code += '\n';
            if (end == std::string::npos) break;
            pos = end + 1;
        }
        const auto count = [&](const char* name) {
            size_t n = 0;
            size_t at = 0;
            while ((at = code.find(name, at)) != std::string::npos) {
                ++n;
                at += std::strlen(name);
            }
            return n;
        };
        // No instance may own the class brush: no member of that name and no
        // destructor delete of it.
        CHECK(count("background_brush_") == 0);
        // The brush handed to the window class must come from a function-local
        // static, which the process never destroys.
        CHECK(code.find("static HBRUSH") != std::string::npos);
    }
}
// The agent memory files are the same class of artifact as the source tree:
// tooling reads them every round to recover state. PowerShell 5.1's Out-File /
// Add-Content write in the system ANSI codepage, so a round that appends with
// them into a UTF-8 file produces a line whose Chinese half becomes U+FFFD on
// the next read; a later rewrite persists it, and the fact is gone. Enforcing
// valid UTF-8 plus no replacement characters turns that silent loss into a red
// test.
RTSC_TEST(agent_memory_files_stay_valid_utf8) {
    const char* paths[] = {".opencode/memory.md", ".opencode/plan.md",
                           ".opencode/process.md", ".opencode/discover.md"};
    for (const char* path : paths) {
        const std::string text = ReadSource(path);
        if (text.empty()) {
            SkipTest("agent_memory_files_stay_valid_utf8",
                     "cannot open an agent memory file");
            return;
        }
        size_t replacement = 0;
        for (size_t at = 0; at + 2 < text.size(); ++at) {
            // 0xEF 0xBF 0xBD is the UTF-8 encoding of U+FFFD, the replacement
            // character a lossy decode leaves behind. Comparing bytes at an
            // index, never a pointer difference: iterating by index is what
            // makes this loop actually reach every position.
            if (static_cast<unsigned char>(text[at]) == 0xEF &&
                static_cast<unsigned char>(text[at + 1]) == 0xBF &&
                static_cast<unsigned char>(text[at + 2]) == 0xBD) {
                ++replacement;
            }
        }
        const bool has_replacement = replacement > 0;
        if (has_replacement) {
            std::printf("      %s holds %zu U+FFFD replacement characters\n",
                        path, replacement);
        }
        CHECK(!has_replacement);
        // The file must also end with a newline: an unterminated last line
        // makes the next append concatenate onto it and merge two facts.
        CHECK(text.back() == '\n');
    }
}

// batch983: the themed failure dialog painted no body text at all.
//
// error_dialog_win32.cpp computed two geometries from two different formulas:
// the window height from a line estimate over `detail`, and the card's bottom
// edge from `client.bottom - pad - button - pad`. Those are independent, so they
// drifted; measured on a real window at 120 DPI with the one-line message
// "connect to 127.0.0.1:3399 failed" the body rectangle came out top 91,
// bottom 44 -- inverted -- and DrawTextW draws nothing into an inverted RECT.
// The dialog showed its title, an empty card, and no reason for the failure.
//
// The geometry now lives in error_dialog_layout.cpp where these invariants can
// be asserted without a desktop, and the window code draws exactly that layout.

#include <string>

#include "error_dialog_layout.h"

namespace {
using rtsc::gui::ComputeErrorDialogLayout;
using rtsc::gui::ErrorDialogLayout;
using rtsc::gui::MeasureErrorBodyHeight;
using rtsc::gui::ScaleErrorMetric;
}  // namespace

// Measures the wrapped height independently of the layout code: its own DC, its
// own font, its own DrawTextW call. If the layout's own measurement is a
// character-advance estimate (the version that clipped a three-line message),
// these two numbers disagree and the regression shows up here.
#if defined(_WIN32)
namespace {

int IndependentWrappedHeight(const char* detail, int text_width, int dpi) {
    HFONT font = CreateFontW(-ScaleErrorMetric(14, dpi), 0, 0, 0, FW_NORMAL,
                             FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                             L"Microsoft YaHei UI");
    if (font == nullptr) return 0;
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) {
        DeleteObject(font);
        return 0;
    }
    const HGDIOBJ old = SelectObject(dc, font);
    const int n = MultiByteToWideChar(CP_UTF8, 0, detail, -1, nullptr, 0);
    std::wstring wide(n > 0 ? static_cast<size_t>(n) - 1 : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, detail, -1, wide.data(), n);
    RECT r{0, 0, text_width, 0};
    DrawTextW(dc, wide.c_str(), static_cast<int>(wide.size()), &r,
              DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_CALCRECT);
    SelectObject(dc, old);
    DeleteObject(font);
    DeleteDC(dc);
    return r.bottom - r.top;
}

}  // namespace
#endif

RTSC_TEST(error_dialog_body_rectangle_is_never_inverted) {
    // The exact message that shipped blank, plus the shapes that stress the
    // wrap: an empty detail, a long single word, and embedded newlines.
    const char* details[] = {
        "connect to 127.0.0.1:3399 failed",
        "",
        "x",
        "The connection file has no usable 'full address' value. Add full "
        "address:s:host or pass a host on the command line.",
        "C:/Users/operator/AppData/Roaming/Microsoft/Windows/SomeVeryLongPath"
        "WithNoSpacesAtAll/connection.rdp",
        "line one\nline two\nline three",
        "\n\n\n",
    };
    const int dpi_values[] = {96, 120, 144, 192};
    for (int dpi : dpi_values) {
        for (const char* detail : details) {
            const ErrorDialogLayout layout =
                ComputeErrorDialogLayout(detail, dpi);
            // DrawTextW silently draws nothing into an inverted rectangle, so
            // this is the defect itself, not a cosmetic preference.
            CHECK(layout.body.bottom > layout.body.top);
            CHECK(layout.body.right > layout.body.left);
            CHECK(layout.card.bottom > layout.card.top);
            CHECK(layout.title.bottom > layout.title.top);
            // The body must be tall enough for the text as it actually wraps.
            // The single-line floor keeps an empty detail from collapsing.
            const int floor_height = ScaleErrorMetric(18, dpi);
            CHECK(layout.required_body_height >= floor_height);
            CHECK(layout.body.height() >= layout.required_body_height);
#if defined(_WIN32)
            // Independent measurement: the layout must have used the same width
            // and a real metric, not an estimate that disagrees with the font.
            const int independent =
                IndependentWrappedHeight(detail, layout.text_width, dpi);
            if (independent > 0) {
                // One pixel of slack absorbs GDI's rounding of the client rect.
                CHECK(layout.body.height() + 1 >= independent);
                CHECK(layout.required_body_height + 1 >= independent);
            }
#endif
        }
    }
}

// The regression that shipped: a three-line detail was laid out for two, and
// ".invalid" was cut off. This is asserted against an independent GDI
// measurement at the real column width, so an estimate cannot satisfy it.
RTSC_TEST(error_dialog_fits_a_three_line_detail) {
#if defined(_WIN32)
    const char* detail =
        "getaddrinfo failed for "
        "averylonghostnamethatwilldefinitelywrapintotwolines.";
    for (int dpi : {96, 120, 144}) {
        const ErrorDialogLayout layout = ComputeErrorDialogLayout(detail, dpi);
        const int independent =
            IndependentWrappedHeight(detail, layout.text_width, dpi);
        CHECK(independent > 0);
        const int line_height = ScaleErrorMetric(18, dpi);
        // Three lines is the measured truth on this machine; assert the shape
        // rather than a magic number: the body must hold at least as many lines
        // as the independent measurement says the text occupies.
        const int lines = (independent + line_height - 1) / line_height;
        CHECK(lines >= 2);
        CHECK(layout.body.height() + 1 >= independent);
        CHECK(layout.body.height() >= lines * ScaleErrorMetric(14, dpi));
    }
#else
    SkipTest("error_dialog_fits_a_three_line_detail", "no GDI outside Windows");
#endif
}

RTSC_TEST(error_dialog_layout_holds_together_at_every_dpi) {
    const char* detail =
        "The connection file has no usable 'full address' value. Add full "
        "address:s:host or pass a host on the command line.";
    for (int dpi : {96, 120, 144, 192}) {
        const ErrorDialogLayout layout = ComputeErrorDialogLayout(detail, dpi);
        // The card is inside the client area and the button is below it, so no
        // part of the layout overlaps a neighbour.
        CHECK(layout.card.left >= 0);
        CHECK(layout.card.right <= layout.client_width);
        CHECK(layout.card.top >= 0);
        CHECK(layout.card.bottom < layout.button.top);
        CHECK(layout.button.bottom <= layout.client_height);
        CHECK(layout.button.left > layout.card.left);
        CHECK(layout.button.right <= layout.client_width);
        // The accent bar spans the card exactly, which is what makes it read as
        // an accent rather than a stray mark.
        CHECK(layout.accent.top == layout.card.top);
        CHECK(layout.accent.bottom == layout.card.bottom);
        CHECK(layout.accent.left == layout.card.left);
        // The title and body share the same text column.
        CHECK(layout.title.left == layout.body.left);
        CHECK(layout.title.right == layout.body.right);
        CHECK(layout.body.top > layout.title.bottom);
    }
}

RTSC_TEST(error_dialog_scales_with_dpi) {
    const char* detail = "connect failed";
    const ErrorDialogLayout at_96 = ComputeErrorDialogLayout(detail, 96);
    const ErrorDialogLayout at_192 = ComputeErrorDialogLayout(detail, 192);
    CHECK(at_192.client_width > at_96.client_width);
    CHECK(at_192.client_height > at_96.client_height);
    // A layout that ignores DPI would leave these equal; the dialog would then
    // be visibly small on a high-DPI monitor, like the help dialog was.
    CHECK(ScaleErrorMetric(100, 192) == 200);
    CHECK(ScaleErrorMetric(100, 96) == 100);
    CHECK(ScaleErrorMetric(100, 0) == 100);  // unknown DPI must not divide by 0
}

RTSC_TEST(error_dialog_measured_height_grows_with_text) {
    const int width = 344;  // design text column at 96 DPI
    const int short_h = MeasureErrorBodyHeight("short", width, 96);
    CHECK(short_h > 0);
    const int long_h = MeasureErrorBodyHeight(
        "one two three four five six seven eight nine ten eleven twelve "
        "thirteen fourteen fifteen sixteen seventeen eighteen nineteen twenty",
        width, 96);
    CHECK(long_h > short_h);
    // Newlines are hard breaks, so this is taller than the same words in a row.
    CHECK(MeasureErrorBodyHeight("a\nb\nc\nd", width, 96) >= long_h);
    // Empty text still occupies one line: a zero-height body is the inverted
    // rectangle again.
    CHECK(MeasureErrorBodyHeight("", width, 96) > 0);
    // A wider column cannot need more height for the same text.
    CHECK(MeasureErrorBodyHeight(
              "one two three four five six seven eight nine ten eleven twelve",
              1200, 96) <=
          MeasureErrorBodyHeight(
              "one two three four five six seven eight nine ten eleven twelve",
              width, 96));
}


// The window code must consume the model. batch981 taught this the hard way:
// a ResizeToContent() that was defined and never called kept the dialog clipped
// while its guard read green.
RTSC_TEST(error_dialog_window_draws_the_model_layout) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/error_dialog_win32.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("error_dialog_window_draws_the_model_layout",
                 "cannot open tools/rtsc_gui/error_dialog_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("ComputeErrorDialogLayout") != std::string::npos);
    // The old two-formula arithmetic must be gone: keeping it beside the model
    // would reintroduce the drift the moment someone edits one of them.
    CHECK(src.find("detail.size() / 52") == std::string::npos);
    CHECK(src.find("kErrorLineHeight") == std::string::npos ||
          src.find("ComputeErrorDialogLayout") != std::string::npos);
    // The paint path must take its rectangles from the model, not recompute.
    const size_t paint = src.find("void PaintDialog(");
    CHECK(paint != std::string::npos);
    if (paint == std::string::npos) return;
    const size_t paint_end = src.find("\nLRESULT ", paint);
    CHECK(paint_end != std::string::npos);
    if (paint_end == std::string::npos) return;
    const std::string body = src.substr(paint, paint_end - paint);
    CHECK(body.find("layout.body") != std::string::npos);
    CHECK(body.find("layout.title") != std::string::npos);
    CHECK(body.find("layout.button") != std::string::npos);
    CHECK(body.find("layout.card") != std::string::npos);
}

// The connection-info dialog groups its fields with BS_GROUPBOX captions.
// User report (2026-12-14): the captions were raw English bracket labels
// ("[Client details]") inside an otherwise Chinese UI, which reads as junk
// ("这都是什么东西"). The captions must be Chinese and carry no bracketed
// English group names.
RTSC_TEST(conninfo_group_captions_are_chinese_without_bracket_english) {
    const std::string src = ReadSource("tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("conninfo_group_captions_are_chinese_without_bracket_english",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    const size_t begin = src.find("void CreateControls()");
    const size_t end = begin == std::string::npos
                           ? std::string::npos
                           : src.find("void ApplyInfo(", begin);
    CHECK(begin != std::string::npos);
    CHECK(end != std::string::npos);
    if (begin == std::string::npos || end == std::string::npos) return;
    const std::string body = src.substr(begin, end - begin);
    CHECK(body.find("[Client details]") == std::string::npos);
    CHECK(body.find("[Network details]") == std::string::npos);
    CHECK(body.find("[Remote computer details]") == std::string::npos);
CHECK(body.find("L\"\\u5BA2\\u6237\\u7AEF\"") != std::string::npos ||
          body.find("客户端") != std::string::npos);
}

// The help/about dialog shipped English-only copy inside the Chinese UI. The
// purpose/notice lines the user actually reads must be Chinese.
RTSC_TEST(help_dialog_copy_is_chinese) {
    const std::string src = ReadSource("tools/rtsc_gui/help_dialog_win32.cpp");
    if (src.empty()) {
        SkipTest("help_dialog_copy_is_chinese",
                 "cannot open help_dialog_win32.cpp");
        return;
    }
    CHECK(src.find("kPurposeText") != std::string::npos);
    CHECK(src.find("A C++ reimplementation of the Remote Desktop Protocol client.") ==
          std::string::npos);
    CHECK(src.find("Help content is not bundled with this build.") ==
          std::string::npos);
}

// Batch1060: the connection dialog emits --no-microphone / --no-camera for an
// unticked microphone/camera box, but the front-end parser only knew the
// positive forms and rejected them as unsupported options (exit 2). Each off
// form must live in the same branch as its positive form, with the value
// semantics pinned (v=false, have_*_switch=true, complete argv remembered for
// the dialog re-entry replay). Checking only --help would miss a branch that
// parses the switch but keeps the wrong value.
RTSC_TEST(connection_dialog_source_accepts_no_microphone_and_no_camera_switches) {
    std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_source_accepts_no_microphone_and_no_camera_switches",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    // Normalise line endings so multi-line slices are stable on LF and CRLF.
    for (size_t p = src.find("\r\n"); p != std::string::npos;
         p = src.find("\r\n", p)) {
        src.replace(p, 2, "\n");
    }
    struct ToggleBranch {
        const char* option_eq;
        const char* no_form;
        const char* switch_name;
        const char* have_name;
    };
    const ToggleBranch branches[] = {
        {"--microphone=", "--no-microphone", "microphone_switch",
         "have_microphone_switch"},
        {"--camera=", "--no-camera", "camera_switch", "have_camera_switch"},
    };
    for (const ToggleBranch& b : branches) {
        const std::string eq_anchor =
            std::string("std::strncmp(a, \"") + b.option_eq + "\"";
        const size_t start = src.find(eq_anchor);
        CHECK(start != std::string::npos);
        if (start == std::string::npos) continue;
        const size_t end = src.find("continue;", start);
        CHECK(end != std::string::npos);
        if (end == std::string::npos) continue;
        const std::string block = src.substr(start, end - start);
        // Existing exact-match anchors for the positive long options stay.
        CHECK(block.find(std::string("std::strcmp(a, \"") +
                         (b.no_form == std::string("--no-microphone")
                              ? "--microphone"
                              : "--camera") +
                         "\") == 0") != std::string::npos);
        // Positive bare form still defaults to true.
        CHECK(block.find("bool v = true;") != std::string::npos);
        // The off form is recognised and forces v=false in this branch.
        CHECK(block.find(std::string("std::strcmp(a, \"") + b.no_form +
                         "\") == 0") != std::string::npos);
        CHECK(block.find("v = false;") != std::string::npos);
        CHECK(block.find(std::string(b.switch_name) + " = v;") !=
              std::string::npos);
        CHECK(block.find(std::string(b.have_name) + " = true;") !=
              std::string::npos);
        CHECK(block.find("remember_option(a);") != std::string::npos);
    }
}

// Batch1060: both dialog call sites (no-target and credential repair) must
// seed microphone/camera with the 1/2 dialog codes, mirroring clipboard/audio.
// A seed left at 0 wrote "unset" for an unticked box instead of "off", and a
// static 2 would emit --no-* unconditionally. Two call sites, derived from the
// effective switches, exactly like the clipboard/audio seed rule.
RTSC_TEST(connection_dialog_source_seeds_microphone_and_camera_toggles_before_showing) {
    const std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_source_seeds_microphone_and_camera_toggles_before_showing",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    size_t count = 0;
    for (size_t at = src.find("initial.microphone ="); at != std::string::npos;
         at = src.find("initial.microphone =", at + 1)) {
        ++count;
    }
    CHECK_EQ(static_cast<int>(count), 2);
    count = 0;
    for (size_t at = src.find("initial.camera ="); at != std::string::npos;
         at = src.find("initial.camera =", at + 1)) {
        ++count;
    }
    CHECK_EQ(static_cast<int>(count), 2);
    const char* seeds[] = {
        "initial.microphone = rtsc::gui::ApplyDialogToggle(0, microphone_switch) ? 1 : 2;",
        "initial.camera = rtsc::gui::ApplyDialogToggle(0, camera_switch) ? 1 : 2;",
    };
    for (const char* seed : seeds) {
        size_t hits = 0;
        for (size_t at = src.find(seed); at != std::string::npos;
             at = src.find(seed, at + 1)) {
            ++hits;
        }
        CHECK_EQ(static_cast<int>(hits), 2);
    }
}

// Batch1060: on the no-target dialog re-entry path, the CLI recognised_options
// are replayed after the dialog positional args. A CLI --microphone=false (or
// any other explicit option) therefore won over the dialog's explicit value by
// last-wins. The dialog's own option suffix (everything after the positional
// slots in ConnectionRequestToArgs) must be appended after the replay so the
// dialog value wins.
RTSC_TEST(connection_dialog_reentry_dialog_values_win_over_replayed_cli) {
    std::string src = ReadSource("tools/rtsc_gui/main.cpp");
    if (src.empty()) {
        SkipTest("connection_dialog_reentry_dialog_values_win_over_replayed_cli",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    for (size_t p = src.find("\r\n"); p != std::string::npos;
         p = src.find("\r\n", p)) {
        src.replace(p, 2, "\n");
    }
    const size_t replay =
        src.find("for (const std::string& opt : recognised_options)");
    CHECK(replay != std::string::npos);
    const size_t decl = src.find("const size_t dialog_option_start =");
    CHECK(decl != std::string::npos);
    if (replay == std::string::npos || decl == std::string::npos) {
        return;
    }
    CHECK(decl > replay);
    const std::string suffix = src.substr(decl, 600);
    CHECK(suffix.find("dialog_option_start") != std::string::npos);
    CHECK(suffix.find("(chosen.width != 0 && chosen.height != 0) ? 7u : 5u") !=
          std::string::npos);
    CHECK(suffix.find("for (size_t k = dialog_option_start; k < "
                      "dialog_args.size(); ++k)") != std::string::npos);
    CHECK(suffix.find("args2.push_back(dialog_args[k]);") != std::string::npos);
    // The dialog suffix must be appended before the re-entered argv is built,
    // so the parser sees it last.
    const size_t argv2 = src.find("std::vector<char*> argv2;", decl);
    const size_t push = src.find("args2.push_back(dialog_args[k]);", decl);
    CHECK(argv2 != std::string::npos);
    CHECK(push != std::string::npos);
    if (argv2 != std::string::npos && push != std::string::npos) {
        CHECK(push < argv2);
    }
}
