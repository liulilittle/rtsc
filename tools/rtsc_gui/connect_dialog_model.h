// Connection dialog model: tabs, validation and the open/invalid/connecting/
// failed state machine, with no windowing dependency.
//
// The Win32 front-end (connect_dialog_win32.cpp) owns the widgets and draws
// them; everything it decides is expressed through this layer so the rules can
// be tested on CI without a desktop. Keep this file free of windows.h/dwmapi.

#pragma once

#include <cstdint>
#include <string>

#include "mstsc_args.h"

namespace rtsc::gui {

// "免密远控" is a UX label only: the tab collects no password and the request
// it builds carries an empty password slot, so the connection path is the same
// standard RDP login (a password is asked for by the peer, not pre-filled).
enum class DialogTab { kPasswordless = 0, kPassword = 1 };

// Stable identifiers for the debug channel ("dialog_click" button "tab:<id>",
// "dialog_state" field "mode"/"tab").
const char* DialogTabId(DialogTab tab);
DialogTab DialogTabFromId(const std::string& id,
                          DialogTab fallback = DialogTab::kPasswordless);

// The tab the dialog opens on: no target yet means the remote-assistance flow
// (免密远控); a known host with missing credentials means filling the login.
DialogTab InitialDialogTab(const ConnectionRequest& initial);

enum class DialogState {
    kOpen,
    kInvalid,
    kConnecting,
    kFailed,
    kConnected,
    kCancelled,
};

// Raw text of every form field. Text (not numbers) so partially typed values
// and the exact validator messages survive a round trip.
struct DialogDraft {
    std::string host;
    std::string port;
    std::string domain;
    std::string user;
    std::string password;
    std::string width;
    std::string height;
    std::string color;
    bool tls_insecure = false;
    int clipboard = 0;  // three-state: 0 unset, 1 on, 2 off
    int audio = 0;
    int microphone = 0;
    int camera = 0;
    int drives = 0;
    int com_ports = 0;
    int printers = 0;
    // USB: 0 unset, 1 on, 2 explicit off. usb_spec holds the VID:PID whitelist
    // string collected from the UI (empty means "ALL" when usb==1).
    int usb = 0;
    std::string usb_spec;
};


struct DialogValidation {
    bool ok = false;
    std::string error;
    uint16_t port = 3389;
};

// Rules: host required and free of CR/LF/NUL/space; port optional (empty means
// 3389) and 1..65535; the password tab requires account and password, the
// passwordless tab requires neither; display fields may be left empty (server
// default) but must be in range when present.
DialogValidation ValidateDialogDraft(const DialogDraft& draft, DialogTab tab);

// Builds the request the front-end turns into positional arguments. The tab
// decides which fields exist: domain/password belong to the password tab only,
// host/port/user are shared. Out-of-range display text degrades to "default"
// because Collect() only runs after validation.
ConnectionRequest DialogDraftToRequest(const DialogDraft& draft, DialogTab tab);

// Extracts the string value of the JSON member `name` from `body`, handling
// JSON escapes. The Win32 dialog's debug channel receives an object produced by
// JsonEscape (see connect_dialog_win32.cpp), so the value can legally contain
// `\"` and `\\`; a parser that stops at the first unescaped quote truncates
// such values. Returns an empty string when the member is absent.
std::string JsonExtractString(const std::string& body, const char* name);

// Form geometry shared by the Win32 front-end and its layout tests. The two
// tabs collect a different number of rows, so the content height (and therefore
// the client height the window is sized to) depends on the tab. Keeping it here
// means the "no dead space under the last row" rule is testable without a
// desktop.
struct DialogLayout {
    // Top of the action row ("连接" / "取消") in client pixels. Derived from the
    // tab's last content row plus a fixed gap, so a tab with fewer rows is
    // shorter instead of leaving a large empty band above the buttons.
    int button_top = 0;
    // Client height the window is sized to for the tab.
    int client_height = 0;
};

// The fixed part above the first field (icon card + title + subtitle + tab bar)
// and the fixed part below the action row (bottom margin).
inline constexpr int kDialogHeaderHeight = 216;  // first field top
inline constexpr int kDialogActionHeight = 44;   // "连接" button height
inline constexpr int kDialogCancelHeight = 32;   // "取消" button height
inline constexpr int kDialogActionGap = 18;      // last row -> action row
inline constexpr int kDialogBottomMargin = 24;   // action row -> client edge
// Reserved band for a validation error. The strip needs a real height: the
// action-row gap alone is a few pixels, which clipped the message into a
// sliver.
inline constexpr int kDialogErrorGap = 6;          // last row -> error strip
inline constexpr int kDialogErrorStripHeight = 26; // readable one-line strip

// Content bottom (exclusive) of the last visible field row for `tab`, in client
// pixels: the passwordless tab ends at the account row (y 254 + h 30), the
// password tab at the resource row (y 368 + h 22).
int DialogContentBottom(DialogTab tab);

// Layout for `tab`: the action row follows the last row by kDialogActionGap and
// the client height covers the action row plus the bottom margin.
DialogLayout ComputeDialogLayout(DialogTab tab);

// Layout when a validation error is shown: the action row is pushed down by the
// reserved error band so the strip has room to be read. With no error the
// caller uses ComputeDialogLayout and the dialog stays compact.
DialogLayout DialogLayoutWithError(DialogTab tab);

class DialogModel {
 public:
    DialogModel();
    explicit DialogModel(const ConnectionRequest& initial);

    void Seed(const ConnectionRequest& initial);

    DialogTab tab() const { return tab_; }
    void SetTab(DialogTab tab);

    // Field names: host, port, domain, user, password, width, height, color
    // (alias bpp), tls, clipboard, audio. Editing while kInvalid returns the
    // machine to kOpen and clears the error. Unknown names are rejected.
    bool SetField(const std::string& name, const std::string& value);
    std::string Field(const std::string& name) const;
    DialogDraft draft() const { return draft_; }

    DialogState state() const { return state_; }
    const std::string& error() const { return error_; }

    // kOpen/kInvalid/kFailed -> kConnecting when the current tab validates,
    // otherwise kInvalid with the validator message.
    bool BeginConnect();
    void OnConnectFailed(const std::string& error);
    void OnConnected();
    void OnCancel();

    ConnectionRequest BuildRequest() const;

 private:
    DialogTab tab_ = DialogTab::kPasswordless;
    DialogDraft draft_;
    DialogState state_ = DialogState::kOpen;
    std::string error_;
};

}  // namespace rtsc::gui
