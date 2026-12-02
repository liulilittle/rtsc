// Win32 connection dialog (mstsc parity, dark glass, two tabs). See the header.

#include "connect_dialog_win32.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <dwmapi.h>
#include <uxtheme.h>
#include <windows.h>
#include <windowsx.h>

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

#include "connect_dialog_model.h"
#include "rtsc/debug/pending_command_queue.h"

// Attributes and payload values that the Windows 10 SDK before 22000 does not
// define. The numeric contracts are the documented ones; a failed
// DwmSetWindowAttribute is ignored by the caller.
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMSBT_TRANSIENTWINDOW
#define DWMSBT_TRANSIENTWINDOW 3
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace rtsc::gui {
namespace {

constexpr const wchar_t* kClassName = L"RtscConnectDialog";
constexpr const wchar_t* kTitle = L"连接到远程电脑";

constexpr int kClientWidth = 480;
// The window height is per-tab now: the two tabs collect a different number of
// rows, so a single fixed height left a large empty band above the action row on
// the shorter tab. ComputeDialogLayout (connect_dialog_model.h) owns the rule so
// the geometry is testable without a desktop; this is only the initial tab's
// value. kClientHeight stays as the tallest tab so Resize() only ever grows.
constexpr int kClientHeight = 556;

enum : int {
    kIdHost = 100,
    kIdPort,
    kIdDomain,
    kIdUser,
    kIdPassword,
    kIdWidth,
    kIdHeight,
    kIdColorDepth,
    kIdTlsInsecure,
    kIdClipboard,
    kIdAudio,
    kIdMicrophone,
    kIdCamera,
    kIdDrives,
    kIdCom,
    kIdPrinters,
    kIdConnect,
    kIdCancel,
    kIdTabPasswordless,
    kIdTabPassword,
};

// Palette as 0xRRGGBB; PackRgb turns it into the 0x00BBGGRR COLORREF.
constexpr uint32_t kRgbBackground = 0x1E1F24;
constexpr uint32_t kRgbCard = 0x1F1F1F;
constexpr uint32_t kRgbField = 0x2A2A2A;
constexpr uint32_t kRgbFieldBorder = 0x3A3A3A;
constexpr uint32_t kRgbPrimary = 0x2F6FED;
constexpr uint32_t kRgbPrimaryPressed = 0x2559C4;
constexpr uint32_t kRgbTextPrimary = 0xF5F5F5;
constexpr uint32_t kRgbTextSecondary = 0xA0A0A0;
// Toggle boundary. The field palette is tuned for a plate that sits on a field
// row and reads as a filled box; reused as a check-box outline it measured
// 1.15:1 (fill) and 1.45:1 (border) against kRgbBackground, far below the 3.0:1
// WCAG minimum for a control boundary. #6B6B6B is the first step that reaches
// 3.1:1, so an unchecked box is visible at any DPI without shouting.
constexpr uint32_t kRgbCheckBorder = 0x6B6B6B;
constexpr uint32_t kRgbErrorFill = 0x3A1F1F;
constexpr uint32_t kRgbErrorBorder = 0x7A2E2E;
constexpr uint32_t kRgbErrorText = 0xFF8A8A;

constexpr COLORREF PackRgb(uint32_t rgb) {
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

struct FieldBox {
    int x;
    int y;
    int w;
    int h;
};

// Form geometry (client pixels). The shared rows are the same widgets on both
// tabs, so switching tabs cannot lose a typed host/port/account.
constexpr FieldBox kHostBox{24, 216, 272, 30};
constexpr FieldBox kPortBox{304, 216, 152, 30};
constexpr FieldBox kDomainBox{24, 254, 208, 30};
constexpr FieldBox kUserBox{240, 254, 216, 30};
constexpr FieldBox kPasswordlessUserBox{24, 254, 432, 30};
constexpr FieldBox kPasswordBox{24, 292, 432, 30};
constexpr FieldBox kWidthBox{24, 330, 136, 30};
constexpr FieldBox kHeightBox{168, 330, 136, 30};
constexpr FieldBox kColorBox{312, 330, 144, 30};
// Resource toggles form a three-column grid on a 144-pixel pitch: the usable
// content width is 432 (24..456), so the column origins are 24 / 168 / 312. The
// first version placed these by eye at 24/196/304 and 24/224 and 24/148/272,
// which measured as three different origins per row on a 150% display, and the
// block read as scattered check boxes instead of one group.
constexpr FieldBox kTlsBox{24, 368, 144, 22};
constexpr FieldBox kClipboardBox{168, 368, 144, 22};
constexpr FieldBox kAudioBox{312, 368, 144, 22};
constexpr FieldBox kMicrophoneBox{24, 394, 144, 22};
constexpr FieldBox kCameraBox{168, 394, 144, 22};
// The toggles are the same width, so the label of each item starts at the same
// offset and the three columns read as columns.
constexpr FieldBox kDrivesBox{24, 420, 144, 22};
constexpr FieldBox kComBox{168, 420, 144, 22};
constexpr FieldBox kPrintersBox{312, 420, 144, 22};
constexpr FieldBox kConnectBox{24, 452, 304, 44};
constexpr FieldBox kCancelBox{336, 438, 120, 32};
constexpr int kTabTop = 164;
constexpr int kTabHeight = 40;

std::wstring ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n) - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string FromWide(HWND edit) {
    const int n = GetWindowTextLengthW(edit);
    if (n <= 0) return std::string();
    std::wstring w(static_cast<size_t>(n), L'\0');
    GetWindowTextW(edit, w.data(), n + 1);
    const int u = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0,
                                      nullptr, nullptr);
    if (u <= 0) return std::string();
    std::string s(static_cast<size_t>(u) - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), u, nullptr, nullptr);
    return s;
}

const char* StateId(DialogState state) {
    switch (state) {
        case DialogState::kOpen:
            return "open";
        case DialogState::kInvalid:
            return "invalid";
        case DialogState::kConnecting:
            return "connecting";
        case DialogState::kFailed:
            return "failed";
        case DialogState::kConnected:
            return "connected";
        case DialogState::kCancelled:
            return "cancelled";
    }
    return "open";
}

class ConnectDialog {
 public:
    ~ConnectDialog() {
        const HGDIOBJ objects[] = {title_font_, body_font_, semibold_font_, field_font_,
                                   background_brush_, card_brush_,
                                   field_brush_, border_pen_, focus_pen_,
                                   error_brush_, error_pen_};
        for (HGDIOBJ object : objects) {
            if (object != nullptr) DeleteObject(object);
        }
    }

    bool Create(void* parent, const ConnectionRequest& initial,
                ConnectionRequest& out,
                rtsc::debug::PendingCommandQueue* commands) {
        parent_ = reinterpret_cast<HWND>(parent);
        out_ = &out;
        commands_ = commands;
initial_clipboard_ = initial.clipboard;
    initial_audio_ = initial.audio;
    initial_microphone_ = initial.microphone;
    initial_camera_ = initial.camera;
    initial_drives_ = initial.drives;
    initial_com_ = initial.com_ports;
    initial_printers_ = initial.printers;
        model_.Seed(initial);

        CreateGdiObjects();

        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.cbWndExtra = 0;
        wc.lpfnWndProc = &ConnectDialog::WndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        // The dark brush, not nullptr. WM_PAINT owns the surface, but a Hide or
        // SetWindowPos during a tab switch makes Windows erase the exposed
        // parent pixels before that paint runs; with no brush the framework
        // used the default white and the whole dialog flashed.
        wc.hbrBackground = background_brush_;
        if (RegisterClassExW(&wc) == 0 &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }

        // Per-monitor aware font scaling needs a matching control-scale. Read the
        // target DPI before the window exists (parent monitor or system default)
        // so the initial frame size is right; the post-create correction (line
        // below) re-reads it against the real HWND.
        scale_ = GetDpiForWindowSafe(parent_);
        RECT r{0, 0, Sx(kClientWidth), Sx(kClientHeight)};
        AdjustWindowRect(&r, kStyle, FALSE);
        hwnd_ = CreateWindowExW(0, kClassName, kTitle, kStyle, CW_USEDEFAULT,
                                CW_USEDEFAULT, r.right - r.left,
                                r.bottom - r.top, parent_, nullptr, inst, this);
        if (hwnd_ == nullptr) return false;
        scale_ = GetDpiForWindowSafe(hwnd_);

        ApplyDarkGlass();
        CreateControls();
        UpdateTabVisibility();
        ResizeToTab();
        CenterOnParent();
        return true;
    }

    void RunModal() {
        if (parent_ != nullptr) EnableWindow(parent_, FALSE);
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
        MSG msg;
        while (!done_) {
            // PeekMessageW (not GetMessageW) so the loop keeps running when
            // there is no window message: the debug queue is drained every
            // iteration, which is what makes the dialog drivable from the
            // CDP-style channel without a window message to wake it.
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE &&
                    IsChild(hwnd_, msg.hwnd)) {
                    Cancel();
                    continue;
                }
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
                    IsChild(hwnd_, msg.hwnd)) {
                    RequestConnect();
                    continue;
                }
                // Tab / Shift+Tab navigation and the default-button routing
                // only happen inside IsDialogMessageW; without it every
                // WS_TABSTOP control was unreachable from the keyboard.
                if (IsDialogMessageW(hwnd_, &msg)) {
                    continue;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            DrainCommands();
            if (!done_) Sleep(10);  // yield: the modal loop must not spin the CPU
        }
        if (parent_ != nullptr) {
            EnableWindow(parent_, TRUE);
            SetForegroundWindow(parent_);
        }
    }

    // Applies one queued dialog command per iteration. The queue is the same
    // one the render loop uses; the dialog owns it while it is modal.
    void DrainCommands() {
        if (commands_ == nullptr) return;
        rtsc::debug::PendingCommand cmd;
        while (commands_->Pop(cmd)) {
            const std::string reply = HandleCommand(cmd.body);
            commands_->AnswerTo(cmd, reply);
        }
    }

    // Handles "dialog_set_field", "dialog_click" and "dialog_state". Returns
    // the JSON reply body (no enclosing braces). Unknown ops are reported, not
    // ignored.
    std::string HandleCommand(const std::string& body) {
        std::string op;
        // Minimal field extraction: the body is a JSON object produced by the
        // debug client, so a quoted "op" is always present.
        const size_t op_pos = body.find("\"op\"");
        if (op_pos == std::string::npos) {
            return R"("ok":false,"error":"dialog command missing op)";
        }
        const size_t colon = body.find(':', op_pos);
        const size_t quote =
            body.find('"', colon == std::string::npos ? op_pos : colon);
        const size_t end = quote == std::string::npos
                               ? std::string::npos
                               : body.find('"', quote + 1);
        if (quote != std::string::npos && end != std::string::npos) {
            op = body.substr(quote + 1, end - quote - 1);
        }
        if (op == "dialog_set_field") {
            std::string field = ExtractString(body, "field");
            if (field.empty()) {
                return R"("ok":false,"error":"missing field)";
            }
            const std::string value = ExtractString(body, "value");
            if (!ApplyField(field, value)) {
                return R"("ok":false,"error":"unknown field)";
            }
            return R"("ok":true)";
        }
        if (op == "dialog_click") {
            const std::string button = ExtractString(body, "button");
            if (button == "connect") {
                RequestConnect();
                if (done_) return R"("ok":true)";
                std::string reply = R"("ok":false,"state":")";
                reply += StateId(model_.state());
                reply += R"(","error":")" + JsonEscape(model_.error()) +
                         "\"";
                return reply;
            }
            if (button == "cancel") {
                Cancel();
                return R"("ok":true)";
            }
            if (button.rfind("tab:", 0) == 0) {
                const std::string id = button.substr(4);
                if (id != "passwordless" && id != "password" &&
                    id != "免密远控" && id != "密码校验") {
                    return R"("ok":false,"error":"unknown tab)";
                }
                SwitchTab(DialogTabFromId(id, model_.tab()));
                return R"("ok":true)";
            }
            return R"("ok":false,"error":"unknown button)";
        }
        if (op == "dialog_state") {
            std::string r = R"("ok":true,"open":true)";
            r += R"(,"state":")" + std::string(StateId(model_.state())) + R"(")";
            r += R"(,"mode":")" + std::string(DialogTabId(model_.tab())) + R"(")";
            r += R"(,"tab":")" + std::string(DialogTabId(model_.tab())) + R"(")";
            r += R"(,"host":")" + JsonEscape(FromWide(host_)) + R"(")";
            r += R"(,"port":")" + JsonEscape(FromWide(port_)) + R"(")";
            r += R"(,"domain":")" + JsonEscape(FromWide(domain_)) + R"(")";
            r += R"(,"user":")" + JsonEscape(FromWide(user_)) + R"(")";
            r += R"(,"error":")" + JsonEscape(model_.error()) + R"(")";
            r += ",\"tls_insecure\":" +
                 std::string(IsChecked(tls_insecure_) ? "true" : "false");
            r += ",\"clipboard\":" +
                 std::string(IsChecked(clipboard_) ? "1" : "0");
            r += ",\"audio\":" + std::string(IsChecked(audio_) ? "1" : "0");
            r += ",\"microphone\":" +
                 std::string(IsChecked(microphone_) ? "1" : "0");
            r += ",\"camera\":" + std::string(IsChecked(camera_) ? "1" : "0");
            r += ",\"drives\":" +
                 std::string(IsChecked(drives_) ? "1" : "0");
            r += ",\"com\":" + std::string(IsChecked(com_) ? "1" : "0");
            r += ",\"printers\":" +
                 std::string(IsChecked(printers_) ? "1" : "0");
            return r;
        }
        return R"("ok":false,"error":"unknown dialog op)";
    }

    // Delegate to the pure parser: the debug channel round-trips values
    // through JSON escapes (JsonEscape below), so a value that contains a
    // quote or backslash must survive the trip instead of being truncated
    // at the first escaped quote.
    static std::string ExtractString(const std::string& body,
                                     const char* name) {
        return rtsc::gui::JsonExtractString(body, name);
    }

    static std::string JsonEscape(const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '"' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    }

    // Mirrors one field into its control and into the model. Returns false for
    // an unknown name so the debug channel reports it.
    bool ApplyField(const std::string& field, const std::string& value) {
        const std::wstring wide = ToWide(value);
        if (field == "tab" || field == "mode") {
            SwitchTab(DialogTabFromId(value, model_.tab()));
            return true;
        }
        if (field == "host") {
            SetWindowTextW(host_, wide.c_str());
        } else if (field == "port") {
            SetWindowTextW(port_, wide.c_str());
        } else if (field == "domain") {
            SetWindowTextW(domain_, wide.c_str());
        } else if (field == "user") {
            SetWindowTextW(user_, wide.c_str());
        } else if (field == "password") {
            SetWindowTextW(password_, wide.c_str());
        } else if (field == "width") {
            SetWindowTextW(width_, wide.c_str());
        } else if (field == "height") {
            SetWindowTextW(height_, wide.c_str());
        } else if (field == "color" || field == "bpp") {
            SetWindowTextW(color_depth_, wide.c_str());
        } else if (field == "tls") {
            // The model layer accepts "true" or "1" (connect_dialog_model.cpp
            // SetField); the checkbox must accept the same explicit values so
            // `tls=1` does not leave the model draft insecure while the box
            // stays unchecked (CollectFromControls would then overwrite the
            // draft back to verbose verification). A garbled value leaves the
            // box alone, mirroring the resource toggles below.
            if (value == "1" || value == "true") {
                SetChecked(tls_insecure_, true);
            } else if (value == "0" || value == "false") {
                SetChecked(tls_insecure_, false);
            }
        } else if (field == "clipboard" || field == "audio" ||
                   field == "microphone" || field == "camera" ||
                   field == "drives" || field == "com" ||
                   field == "com_ports" || field == "printers") {
            HWND box = field == "clipboard"
                           ? clipboard_
                           : (field == "audio"
                                  ? audio_
                                  : (field == "microphone"
                                         ? microphone_
                                         : (field == "camera"
                                                ? camera_
                                                : (field == "drives"
                                                       ? drives_
                                                       : (field == "printers"
                                                              ? printers_
                                                              : com_)))));
            // An explicit "0" is the dialog's own off state; anything else
            // (including a garbled debug value) leaves the box alone, so it
            // can never silently enable or disable a resource.
            if (value == "1") {
                SetChecked(box, true);
            } else if (value == "0") {
                SetChecked(box, false);
            }
            InvalidateRect(box, nullptr, TRUE);
        } else if (field == "usb" || field == "usb_spec" ||
                   field == "usb_devices") {
            // The USB whitelist has no checkbox or text field in this window
            // yet; the model still owns the state so remote batch settings
            // compose with the CLI/env gates instead of being dropped.
            const std::string normalized =
                field == "usb_devices" ? "usb_spec" : field;
            model_.SetField(normalized, value);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        } else {
            return false;
        }
        model_.SetField(field == "bpp" ? "color" : field, value);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

    // True when the dialog was closed without confirming (Cancel, Esc, the
    // close button). The front-end uses this to distinguish "no target" from
    // "the user cancelled".
    bool Cancelled() const { return cancelled_; }

 private:
    // DPI-aware layout helpers: scale built-in 96-DPI client pixels to the
    // window's current DPI. scale_ == 96 keeps every value unchanged.
    int Sx(int v) const { return v * scale_ / 96; }
    FieldBox ScaleBox(const FieldBox& b) const {
        return FieldBox{Sx(b.x), Sx(b.y), Sx(b.w), Sx(b.h)};
    }
    static int GetDpiForWindowSafe(HWND w) {
        const UINT dpi = (w != nullptr) ? ::GetDpiForWindow(w) : 0;
        return static_cast<int>(dpi != 0 ? dpi : ::GetDpiForSystem());
    }

    static constexpr DWORD kStyle =
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        ConnectDialog* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<ConnectDialog*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<ConnectDialog*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self == nullptr) return DefWindowProcW(hwnd, msg, wp, lp);
        // DefWindowProc must receive the HWND this call was given, never the
        // member: during WM_NCCREATE the member is still null, and
        // DefWindowProcW(nullptr, WM_NCCREATE, ...) returns FALSE, which aborts
        // window creation.
        return self->Handle(hwnd, msg, wp, lp);
    }

    LRESULT Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_COMMAND: {
                const int id = LOWORD(wp);
                if (id == kIdConnect) {
                    RequestConnect();
                    return 0;
                }
                if (id == kIdCancel) {
                    Cancel();
                    return 0;
                }
                if (id == kIdTabPasswordless || id == kIdTabPassword) {
                    SwitchTab(id == kIdTabPassword ? DialogTab::kPassword
                                                   : DialogTab::kPasswordless);
                    return 0;
                }
                if (id == kIdTlsInsecure || id == kIdClipboard ||
                    id == kIdAudio || id == kIdMicrophone ||
                    id == kIdCamera || id == kIdDrives ||
                    id == kIdCom || id == kIdPrinters) {
                    HWND box = reinterpret_cast<HWND>(lp);
                    SetChecked(box, !IsChecked(box));
                    InvalidateRect(box, nullptr, TRUE);
                    return 0;
                }
                if (HIWORD(wp) == EN_CHANGE && lp != 0) {
                    // Typing must clear a stale validation error: the model
                    // drops its message on SetField, and the window has to
                    // shrink back when the error band disappears (otherwise
                    // the red strip and the extra height lingered until the
                    // next Connect/tab switch).
                    SyncEditedField(reinterpret_cast<HWND>(lp));
                    return 0;
                }
                if (HIWORD(wp) == EN_SETFOCUS && lp != 0) {
                    focused_field_ = static_cast<int>(GetDlgCtrlID(
                        reinterpret_cast<HWND>(lp)));
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (HIWORD(wp) == EN_KILLFOCUS) {
                    focused_field_ = 0;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                break;
            }
            case WM_CLOSE:
                Cancel();
                return 0;
            case WM_ERASEBKGND:
                return 1;  // WM_PAINT owns the surface
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(hwnd, &ps);
                PaintContent(dc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_DRAWITEM: {
                const auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
                if (dis != nullptr) DrawControl(*dis);
                return TRUE;
            }
            case WM_CTLCOLOREDIT: {
                HDC dc = reinterpret_cast<HDC>(wp);
                SetTextColor(dc, PackRgb(kRgbTextPrimary));
                SetBkColor(dc, PackRgb(kRgbField));
                return reinterpret_cast<LRESULT>(field_brush_);
            }
            case WM_DPICHANGED: {
                // The window moved to a monitor with a different DPI; re-scale
                // every control and the frame, and let the system reposition
                // per the suggested rect in lParam.
                const UINT new_dpi = HIWORD(wp);
                if (new_dpi != 0 && scale_ != static_cast<int>(new_dpi)) {
                    // Rebuild loses the live widget contents, so stash the
                    // current fields+toggles into the model first (a user who
                    // typed host/checked resources right before dragging across
                    // monitors would otherwise watch the form reset).
                    CollectFromControls();
                    scale_ = static_cast<int>(new_dpi);
                    CreateControls();
                    UpdateTabVisibility();
                    ResizeToTab();
                }
                if (lp != 0) {
                    const RECT* rc = reinterpret_cast<const RECT*>(lp);
                    SetWindowPos(hwnd, nullptr, rc->left, rc->top,
                                 rc->right - rc->left, rc->bottom - rc->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                return 0;
            }
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // ---- window chrome ----------------------------------------------------

    void ApplyDarkGlass() {
        MARGINS margins{1, 1, 1, 1};

        // The dark/caption/corner/backdrop attributes are the glass request;
        // each call is best-effort, so an older Windows build silently keeps
        // the painted dark surface. A one-pixel frame extension leaves the
        // client area opaque.
        DwmExtendFrameIntoClientArea(hwnd_, &margins);

        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark,
                              sizeof(dark));
        const COLORREF caption = PackRgb(kRgbBackground);
        DwmSetWindowAttribute(hwnd_, DWMWA_CAPTION_COLOR, &caption,
                              sizeof(caption));
        const COLORREF caption_text = PackRgb(kRgbTextPrimary);
        DwmSetWindowAttribute(hwnd_, DWMWA_TEXT_COLOR, &caption_text,
                              sizeof(caption_text));
        int corner = DWMWCP_ROUND;  // Windows 11 rounded frame
        DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner,
                              sizeof(corner));
        int backdrop = DWMSBT_TRANSIENTWINDOW;  // Acrylic, Windows 11 22621+
        DwmSetWindowAttribute(hwnd_, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop,
                              sizeof(backdrop));
        SetWindowTheme(hwnd_, L"DarkMode_Explorer", nullptr);
    }

    void CenterOnParent() {
        RECT target{};
        RECT wr{};
        if (parent_ != nullptr && GetWindowRect(parent_, &target)) {
            // centre over the owner window
        } else {
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &target, 0);
        }
        if (!GetWindowRect(hwnd_, &wr)) return;
        const int w = wr.right - wr.left;
        const int h = wr.bottom - wr.top;
        SetWindowPos(hwnd_, nullptr,
                     target.left + ((target.right - target.left) - w) / 2,
                     target.top + ((target.bottom - target.top) - h) / 2, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // ---- GDI resources and painting ---------------------------------------

    void CreateGdiObjects() {
        title_font_ = CreateUiFont(-22, FW_SEMIBOLD);
        semibold_font_ = CreateUiFont(-15, FW_SEMIBOLD);
        body_font_ = CreateUiFont(-14, FW_NORMAL);
        background_brush_ = CreateSolidBrush(PackRgb(kRgbBackground));
        card_brush_ = CreateSolidBrush(PackRgb(kRgbCard));
        field_brush_ = CreateSolidBrush(PackRgb(kRgbField));
        border_pen_ = CreatePen(PS_SOLID, 1, PackRgb(kRgbFieldBorder));
        focus_pen_ = CreatePen(PS_SOLID, 2, PackRgb(kRgbPrimary));
        check_pen_ = CreatePen(PS_SOLID, 1, PackRgb(kRgbCheckBorder));
        error_brush_ = CreateSolidBrush(PackRgb(kRgbErrorFill));
        error_pen_ = CreatePen(PS_SOLID, 1, PackRgb(kRgbErrorBorder));
    }

    static HFONT CreateUiFont(int height, int weight) {
        return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    }

    void Fill(HDC dc, const RECT& rect, COLORREF color) const {
        HBRUSH brush = CreateSolidBrush(color);
        FillRect(dc, &rect, brush);
        DeleteObject(brush);
    }

    void RoundPanel(HDC dc, const RECT& rect, int radius, HBRUSH fill,
                    HPEN border) const {
        const HGDIOBJ old_brush = SelectObject(dc, fill);
        const HGDIOBJ old_pen = SelectObject(dc, border);
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius,
                  radius);
        SelectObject(dc, old_pen);
        SelectObject(dc, old_brush);
    }

    void DrawTextLine(HDC dc, const wchar_t* text, HFONT font, COLORREF color,
                      int x, int y, int w, int h, UINT flags) const {
        const HGDIOBJ old_font = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, color);
        RECT rc{x, y, x + w, y + h};
        DrawTextW(dc, text, -1, &rc, flags | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old_font);
    }

    void PaintContent(HDC dc) const {
        // Scale the drawing surface like the controls: every coordinate in the
        // paint code is authored in 96-DPI client pixels, and GDI maps them to
        // the window's actual DPI via an anisotropic mapping. Without this the
        // glyphs (logical units) scale but the plates/fields stay physical, so
        // a >96 DPI display overlaps text onto the next field.
        const int saved = SaveDC(dc);
        SetMapMode(dc, MM_ANISOTROPIC);
        SetWindowExtEx(dc, 96, 96, nullptr);
        SetViewportExtEx(dc, scale_, scale_, nullptr);
        // The client rect is physical; under the mapping the largest authored
        // area (the tallest tab) covers everything the window can show.
        RECT full{0, 0, kClientWidth, kClientHeight};
        FillRect(dc, &full, background_brush_);

        // Icon card: rounded 80x80 plate with a monitor glyph.
        RECT card{200, 20, 280, 100};
        RoundPanel(dc, card, 32, card_brush_, border_pen_);
        RECT screen{218, 40, 262, 70};
        RoundPanel(dc, screen, 6, field_brush_, border_pen_);  // display
        HGDIOBJ old_pen = SelectObject(dc, border_pen_);
        MoveToEx(dc, 240, 70, nullptr);
        LineTo(dc, 240, 78);
        MoveToEx(dc, 226, 80, nullptr);
        LineTo(dc, 254, 80);
        SelectObject(dc, old_pen);

        DrawTextLine(dc, L"连接到远程电脑", title_font_,
                     PackRgb(kRgbTextPrimary), 24, 108, 432, 24,
                     DT_CENTER | DT_VCENTER);
        DrawTextLine(dc, L"选择校验方式并填写目标主机", body_font_,
                     PackRgb(kRgbTextSecondary), 24, 134, 432, 18,
                     DT_CENTER | DT_VCENTER);

        // Field plates behind the (borderless) edit controls.
        // The EDIT controls are borderless and empty until typed, so the field
        // caption is painted inside its plate; a labelled control is not
        // confused with a hint that only exists in newer common controls.
        DrawFieldPlate(dc, kHostBox, kIdHost, L"主机");
        DrawFieldPlate(dc, kPortBox, kIdPort, L"端口");
        DrawFieldPlate(dc, kUserBox, kIdUser, L"账号");
        if (model_.tab() == DialogTab::kPassword) {
            DrawFieldPlate(dc, kDomainBox, kIdDomain, L"域");
            DrawFieldPlate(dc, kPasswordBox, kIdPassword, L"密码");
            DrawFieldPlate(dc, kWidthBox, kIdWidth, L"宽度");
            DrawFieldPlate(dc, kHeightBox, kIdHeight, L"高度");
            DrawFieldPlate(dc, kColorBox, kIdColorDepth, L"色深");
        } else {
            // The passwordless tab keeps the optional account row full width
            // and explains that the peer asks for the password at login.
            DrawFieldPlate(dc, kPasswordlessUserBox, kIdUser, L"账号");
            DrawTextLine(dc, L"连接时远端将要求登录，本机无需保存密码。",
                         body_font_, PackRgb(kRgbTextPrimary), 24, 296, 432,
                         20, DT_LEFT | DT_VCENTER);
            DrawTextLine(dc, L"账号可留空，登录时再输入。", body_font_,
                         PackRgb(kRgbTextSecondary), 24, 318, 432, 20,
                         DT_LEFT | DT_VCENTER);
        }

        if (!model_.error().empty()) {
            // The error strip owns its reserved band between the last content
            // row and the action row (DialogLayoutWithError). Using the action
            // gap as the strip height clipped the message into a sliver.
            const int strip_top =
                DialogContentBottom(model_.tab()) + kDialogErrorGap;
            const int strip_bottom = strip_top + kDialogErrorStripHeight;
            const std::wstring message = ToWide(model_.error());
            RECT strip{24, strip_top, 456, strip_bottom};
            RoundPanel(dc, strip, 12, error_brush_, error_pen_);
            DrawTextLine(dc, message.c_str(), body_font_,
                         PackRgb(kRgbErrorText), 36, strip_top, 408,
                         strip_bottom - strip_top, DT_LEFT | DT_VCENTER);
        }
        RestoreDC(dc, saved);
    }

    void DrawFieldPlate(HDC dc, const FieldBox& box, int id,
                        const wchar_t* caption) const {
        RECT rect{box.x, box.y, box.x + box.w, box.y + box.h};
        const bool focused = focused_field_ == id;
        RoundPanel(dc, rect, 12, field_brush_,
                   focused ? focus_pen_ : border_pen_);
        DrawTextLine(dc, caption, body_font_, PackRgb(kRgbTextSecondary),
                     box.x + 10, box.y, box.w - 12, box.h,
                     DT_LEFT | DT_VCENTER);
    }

    void DrawControl(const DRAWITEMSTRUCT& dis) const {
        HDC dc = dis.hDC;
        FillRect(dc, &dis.rcItem, background_brush_);
        switch (dis.CtlID) {
            case kIdConnect: {
                const COLORREF fill =
                    (dis.itemState & ODS_SELECTED) != 0
                        ? PackRgb(kRgbPrimaryPressed)
                        : PackRgb(kRgbPrimary);
                const HGDIOBJ old_brush =
                    SelectObject(dc, CreateSolidBrush(fill));
                const HGDIOBJ old_pen =
                    SelectObject(dc, GetStockObject(NULL_PEN));
                RoundRect(dc, dis.rcItem.left, dis.rcItem.top,
                          dis.rcItem.right, dis.rcItem.bottom, 20, 20);
                DeleteObject(SelectObject(dc, old_brush));
                SelectObject(dc, old_pen);
                DrawTextLine(dc, L"连接", semibold_font_,
                             PackRgb(kRgbTextPrimary), dis.rcItem.left,
                             dis.rcItem.top,
                             dis.rcItem.right - dis.rcItem.left,
                             dis.rcItem.bottom - dis.rcItem.top,
                             DT_CENTER | DT_VCENTER);
                break;
            }
            case kIdCancel:
                DrawTextLine(dc, L"取消", body_font_,
                             PackRgb(kRgbTextSecondary), dis.rcItem.left,
                             dis.rcItem.top,
                             dis.rcItem.right - dis.rcItem.left,
                             dis.rcItem.bottom - dis.rcItem.top,
                             DT_CENTER | DT_VCENTER);
                break;
            case kIdTabPasswordless:
            case kIdTabPassword: {
                const bool selected =
                    (dis.CtlID == kIdTabPassword) ==
                    (model_.tab() == DialogTab::kPassword);
                DrawTextLine(dc, dis.CtlID == kIdTabPassword ? L"密码校验"
                                                            : L"免密远控",
                             selected ? semibold_font_ : body_font_,
                             PackRgb(selected ? kRgbTextPrimary
                                              : kRgbTextSecondary),
                             dis.rcItem.left, dis.rcItem.top,
                             dis.rcItem.right - dis.rcItem.left,
                             dis.rcItem.bottom - dis.rcItem.top,
                             DT_CENTER | DT_VCENTER);
                if (selected) {
                    RECT underline{dis.rcItem.left + 8,
                                   dis.rcItem.bottom - 2,
                                   dis.rcItem.right - 8, dis.rcItem.bottom};
                    Fill(dc, underline, PackRgb(kRgbPrimary));
                }
                break;
            }
            case kIdTlsInsecure:
            case kIdClipboard:
            case kIdAudio:
            case kIdMicrophone:
            case kIdCamera:
            case kIdDrives:
            case kIdCom:
            case kIdPrinters: {
                RECT box{dis.rcItem.left + 1,
                         dis.rcItem.top + (dis.rcItem.bottom -
                                           dis.rcItem.top - 16) /
                                             2,
                         dis.rcItem.left + 17,
                         dis.rcItem.top + (dis.rcItem.bottom -
                                           dis.rcItem.top - 16) /
                                             2 +
                             16};
                // The unchecked state is only legible if the boundary clears
                // the WCAG 3:1 control-outline minimum; the field border
                // (#3A3A3A) measured 1.45:1 on the dialog background.
                RoundPanel(dc, box, 6, field_brush_, check_pen_);
                const bool checked = IsChecked(dis.hwndItem);
                if (checked) {
                    RECT inner{box.left + 3, box.top + 3, box.right - 3,
                               box.bottom - 3};
                    HBRUSH accent = CreateSolidBrush(PackRgb(kRgbPrimary));
                    RoundPanel(dc, inner, 4, accent,
                               static_cast<HPEN>(GetStockObject(NULL_PEN)));
                    DeleteObject(accent);
                }
                const wchar_t* label =
                    dis.CtlID == kIdTlsInsecure
                        ? L"忽略 TLS 证书"
                        : (dis.CtlID == kIdClipboard
                               ? L"剪贴板"
                               : (dis.CtlID == kIdAudio
                                      ? L"音频"
                                      : (dis.CtlID == kIdMicrophone
                                             ? L"麦克风"
                                             : (dis.CtlID == kIdCamera
                                                    ? L"摄像头"
                                                    : (dis.CtlID == kIdDrives
                                                           ? L"驱动器"
                                                           : (dis.CtlID ==
                                                                      kIdCom
                                                                  ? L"串口"
                                                                  : L"打印机"))))));
                DrawTextLine(dc, label, body_font_,
                             PackRgb(checked ? kRgbTextPrimary
                                             : kRgbTextSecondary),
                             box.right + 8, dis.rcItem.top,
                             dis.rcItem.right - box.right - 8,
                             dis.rcItem.bottom - dis.rcItem.top,
                             DT_LEFT | DT_VCENTER);
                if ((dis.itemState & ODS_FOCUS) != 0) {
                    DrawFocusRect(dc, &dis.rcItem);
                }
                break;
            }
            default:
                break;
        }
    }

    // ---- controls ---------------------------------------------------------

    void CreateControls() {
        HINSTANCE inst = GetModuleHandleW(nullptr);

        // Recreate path (WM_DPICHANGED): destroy any previous child controls so
        // a scale change rebuilds the dialog instead of stacking a second row.
        for (HWND* child : {&host_, &port_, &domain_, &user_, &password_,
                            &width_, &height_, &color_depth_, &tls_insecure_,
                            &clipboard_, &audio_, &microphone_, &camera_,
                            &drives_, &com_, &printers_, &tab_passwordless_,
                            &tab_password_, &connect_, &cancel_}) {
            if (*child != nullptr) {
                DestroyWindow(*child);
                *child = nullptr;
            }
        }

        // The native EDIT paints its own text, so it never passes through the
        // MM_ANISOTROPIC mapping WM_PAINT uses. Rebuild its font at the
        // current DPI or the field text stays at the 96-DPI size. Releasing it
        // after the old children are destroyed keeps no window pointing at a
        // deleted HFONT.
        if (field_font_ != nullptr) {
            DeleteObject(field_font_);
            field_font_ = nullptr;
        }
        field_font_ = CreateUiFont(Sx(-14), FW_NORMAL);

        const auto edit = [this, inst](int id, const FieldBox& box,
                                       const std::wstring& value,
                                       const wchar_t* cue, DWORD extra) {
            // Inset so the rounded plate drawn by WM_PAINT stays visible.
            const FieldBox sb = ScaleBox(box);
            HWND handle = CreateWindowExW(
                0, L"EDIT", value.c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extra,
                sb.x + Sx(64), sb.y + Sx(4), sb.w - Sx(72), sb.h - Sx(8), hwnd_,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst,
                nullptr);
            // An empty theme strips the themed EDIT frame so the rounded
            // field plate drawn by WM_PAINT stays the only border.
            SetWindowTheme(handle, L"", L"");
            // The stock font never follows the DPI, while every other glyph in
            // this dialog is mapped through scale_ (MM_ANISOTROPIC). Assign the
            // scaled field font so the text matches its label at any DPI.
            SendMessageW(handle, WM_SETFONT,
                         reinterpret_cast<WPARAM>(field_font_), TRUE);
            SendMessageW(handle, EM_SETCUEBANNER, TRUE,
                         reinterpret_cast<LPARAM>(cue));
            return handle;
        };

        host_ = edit(kIdHost, kHostBox, ToWide(model_.Field("host")),
                     L"主机地址（必填）", 0);
        port_ = edit(kIdPort, kPortBox, ToWide(model_.Field("port")),
                     L"端口 3389", 0);
        domain_ = edit(kIdDomain, kDomainBox, ToWide(model_.Field("domain")),
                       L"域（可选）", 0);
        user_ = edit(kIdUser, kUserBox, ToWide(model_.Field("user")),
                     L"账号（可选）", 0);
        password_ = edit(kIdPassword, kPasswordBox,
                         ToWide(model_.Field("password")), L"密码", ES_PASSWORD);
        width_ = edit(kIdWidth, kWidthBox, ToWide(model_.Field("width")),
                      L"宽度", 0);
        height_ = edit(kIdHeight, kHeightBox, ToWide(model_.Field("height")),
                       L"高度", 0);
        color_depth_ = edit(kIdColorDepth, kColorBox,
                            ToWide(model_.Field("color")), L"色深", 0);

        tls_insecure_ = CreateButton(kIdTlsInsecure, kTlsBox);
        clipboard_ = CreateButton(kIdClipboard, kClipboardBox);
        audio_ = CreateButton(kIdAudio, kAudioBox);
        microphone_ = CreateButton(kIdMicrophone, kMicrophoneBox);
        camera_ = CreateButton(kIdCamera, kCameraBox);
        drives_ = CreateButton(kIdDrives, kDrivesBox);
        com_ = CreateButton(kIdCom, kComBox);
        printers_ = CreateButton(kIdPrinters, kPrintersBox);
        if (initial_clipboard_ == 1) {
            SetChecked(clipboard_, true);
        }
        if (initial_audio_ == 1) {
            SetChecked(audio_, true);
        }
        if (initial_microphone_ == 1) {
            SetChecked(microphone_, true);
        }
        if (initial_camera_ == 1) {
            SetChecked(camera_, true);
        }
        if (initial_drives_ == 1) {
            SetChecked(drives_, true);
        }
        if (initial_com_ == 1) {
            SetChecked(com_, true);
        }
        if (initial_printers_ == 1) {
            SetChecked(printers_, true);
        }
        if (model_.Field("tls") == "true") {
            SetChecked(tls_insecure_, true);
        }

        // The tab bar and the two action buttons are owner-drawn so the dark
        // palette and the blue primary button do not depend on the system
        // visual-style colours.
        tab_passwordless_ = CreateButton(
            kIdTabPasswordless, FieldBox{24, kTabTop, 216, kTabHeight});
        tab_password_ = CreateButton(
            kIdTabPassword, FieldBox{240, kTabTop, 216, kTabHeight});
        connect_ = CreateButton(kIdConnect, kConnectBox);
        cancel_ = CreateButton(kIdCancel, kCancelBox);

        // Open with the caret already in the host field: the dialog used to
        // appear with no focus, so the first keystroke went nowhere until the
        // operator clicked a control.
        SetFocus(host_);
    }

    HWND CreateButton(int id, const FieldBox& box) {
        const FieldBox sb = ScaleBox(box);
        HWND button = CreateWindowExW(
            0, L"BUTTON", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, sb.x, sb.y,
            sb.w, sb.h, hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        return button;
    }

    // The toggles are BS_OWNERDRAW: the button does not keep its own check
    // state (there is no box to draw natively), so BM_GETCHECK/BM_SETCHECK are
    // dead ends. The check state lives in checked_[] indexed by control id;
    // the owner draws the check from that state, and every read/write path
    // (click flip, dialog_set_field, dialog_state, CollectFromControls) goes
    // through it, keeping them consistent.
    bool IsChecked(HWND box) const {
        const int id = (box == nullptr) ? 0 : GetDlgCtrlID(box);
        return id >= kIdTlsInsecure && id <= kIdPrinters && checked_[id];
    }
    void SetChecked(HWND box, bool on) {
        const int id = (box == nullptr) ? 0 : GetDlgCtrlID(box);
        if (id < kIdTlsInsecure || id > kIdPrinters) return;
        checked_[id] = on;
        if (box != nullptr) InvalidateRect(box, nullptr, TRUE);
    }

    void SwitchTab(DialogTab tab) {
        model_.SetTab(tab);
        // Freeze the window before the layout moves children. UpdateTabVisibility
        // hides the password-only controls and re-places the shared user field;
        // each of those exposes parent pixels that Windows erases immediately,
        // and a per-step repaint would show a flash between the old and new
        // forms. WM_SETREDRAW(FALSE) suppresses that, and one RedrawWindow after
        // the layout publishes the finished frame in a single pass.
        SendMessageW(hwnd_, WM_SETREDRAW, FALSE, 0);
        UpdateTabVisibility();
        ResizeToTab();
        SendMessageW(hwnd_, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(hwnd_, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW |
                         RDW_ALLCHILDREN);
    }

    // Sizes the window and places the action row for the current tab. The
    // action row follows the tab's last content row (ComputeDialogLayout), so
    // the shorter passwordless tab shrinks instead of showing a dead band. A
    // visible validation error reserves its own readable band (the action-row
    // gap alone clipped the message to a sliver).
    void ResizeToTab() {
        const bool show_error = !model_.error().empty();
        const DialogLayout layout = show_error
                                        ? DialogLayoutWithError(model_.tab())
                                        : ComputeDialogLayout(model_.tab());
        // Move the action row to the tab's computed top. The caption of the
        // "取消" button sits vertically centred in a shorter box, so keep its
        // top on the same baseline as the primary button.
        const FieldBox connect_scale = ScaleBox(kConnectBox);
        const int scale_button_top = Sx(layout.button_top);
        SetWindowPos(connect_, nullptr, connect_scale.x, scale_button_top,
                     connect_scale.w, connect_scale.h, SWP_NOZORDER);
        const FieldBox cancel_scale = ScaleBox(kCancelBox);
        const int cancel_top =
            scale_button_top + (Sx(kDialogActionHeight) - Sx(kDialogCancelHeight)) / 2;
        SetWindowPos(cancel_, nullptr, cancel_scale.x, cancel_top,
                     cancel_scale.w, cancel_scale.h, SWP_NOZORDER);
        // Resize the frame, keeping its top-left corner where it is.
        RECT r{0, 0, Sx(kClientWidth), Sx(layout.client_height)};
        AdjustWindowRect(&r, kStyle, FALSE);
        SetWindowPos(hwnd_, nullptr, 0, 0, r.right - r.left, r.bottom - r.top,
                     SWP_NOMOVE | SWP_NOZORDER);
        InvalidateRect(hwnd_, nullptr, TRUE);
    }

    void UpdateTabVisibility() const {
        const int password_show =
            model_.tab() == DialogTab::kPassword ? SW_SHOW : SW_HIDE;
        for (HWND control : {domain_, password_, width_, height_, color_depth_,
                             tls_insecure_, clipboard_, audio_, microphone_,
                             camera_, drives_, com_, printers_}) {
            if (control != nullptr) ShowWindow(control, password_show);
        }
        // The account row is shared but spans the full width on the
        // passwordless tab, where no domain field sits next to it.
        const FieldBox& user_box = model_.tab() == DialogTab::kPassword
                                       ? kUserBox
                                       : kPasswordlessUserBox;
        const FieldBox sb = ScaleBox(user_box);
        SetWindowPos(user_, nullptr, sb.x + Sx(64), sb.y + Sx(4),
                     sb.w - Sx(72), sb.h - Sx(8), SWP_NOZORDER);
        SendMessageW(user_, EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(
                         model_.tab() == DialogTab::kPassword
                             ? L"账号（必填）"
                             : L"账号（可选）"));
        InvalidateRect(tab_passwordless_, nullptr, TRUE);
        InvalidateRect(tab_password_, nullptr, TRUE);
    }

    // Feeds one edited text control into the model so a stale validation
    // message is dropped as soon as the user changes the offending field, then
    // restores the tab's compact height when that message disappears.
    void SyncEditedField(HWND box) {
        const int id = GetDlgCtrlID(box);
        const char* field = nullptr;
        switch (id) {
            case kIdHost:
                field = "host";
                break;
            case kIdPort:
                field = "port";
                break;
            case kIdDomain:
                field = "domain";
                break;
            case kIdUser:
                field = "user";
                break;
            case kIdPassword:
                field = "password";
                break;
            case kIdWidth:
                field = "width";
                break;
            case kIdHeight:
                field = "height";
                break;
            case kIdColorDepth:
                field = "color";
                break;
            default:
                return;
        }
        const bool had_error = !model_.error().empty();
        model_.SetField(field, FromWide(box));
        if (had_error && model_.error().empty()) ResizeToTab();
    }

    // Reads every control into the model. The three-state resource codes keep
    // their historical meaning: 0 = unset (front-end default), 1 = on, 2 = off.
    void CollectFromControls() {
        model_.SetField("host", FromWide(host_));
        model_.SetField("port", FromWide(port_));
        model_.SetField("domain", FromWide(domain_));
        model_.SetField("user", FromWide(user_));
        model_.SetField("password", FromWide(password_));
        model_.SetField("width", FromWide(width_));
        model_.SetField("height", FromWide(height_));
        model_.SetField("color", FromWide(color_depth_));
        model_.SetField("tls", IsChecked(tls_insecure_) ? "true" : "false");
        if (IsChecked(clipboard_)) {
            model_.SetField("clipboard", "1");
        } else {
            model_.SetField("clipboard", initial_clipboard_ != 0 ? "0" : "");
        }
        if (IsChecked(audio_)) {
            model_.SetField("audio", "1");
        } else {
            model_.SetField("audio", initial_audio_ != 0 ? "0" : "");
        }
        if (IsChecked(microphone_)) {
            model_.SetField("microphone", "1");
        } else {
            model_.SetField("microphone", initial_microphone_ != 0 ? "0" : "");
        }
        if (IsChecked(camera_)) {
            model_.SetField("camera", "1");
        } else {
            model_.SetField("camera", initial_camera_ != 0 ? "0" : "");
        }
        if (IsChecked(drives_)) {
            model_.SetField("drives", "1");
        } else {
            model_.SetField("drives", initial_drives_ != 0 ? "0" : "");
        }
        if (IsChecked(com_)) {
            model_.SetField("com", "1");
        } else {
            model_.SetField("com", initial_com_ != 0 ? "0" : "");
        }
        if (IsChecked(printers_)) {
            model_.SetField("printers", "1");
        } else {
            model_.SetField("printers", initial_printers_ != 0 ? "0" : "");
        }
    }

    void RequestConnect() {
        CollectFromControls();
        if (!model_.BeginConnect()) {
            // Reserve the error band before repainting: the failed validation is
            // the only reason the strip appears, and squeezing it into the
            // action-row gap clipped the message to a sliver.
            ResizeToTab();
            // Erase=TRUE alone never repaints the window background (WM_ERASEBKGND is
            // answered above without painting), so the field plates behind the
            // transparent edits would keep stale pixels.
            RedrawWindow(hwnd_, nullptr, nullptr,
                         RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW |
                             RDW_ALLCHILDREN);
            UpdateWindow(hwnd_);
            return;
        }
        if (out_ != nullptr) *out_ = model_.BuildRequest();
        done_ = true;
        DestroyWindow(hwnd_);
    }

    void Cancel() {
        cancelled_ = true;
        done_ = true;
        DestroyWindow(hwnd_);
    }

    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;
    // Owner-draw toggle state, keyed by control id (kIdTlsInsecure..kIdPrinters).
    bool checked_[kIdPrinters + 1] = {};
    HWND host_ = nullptr;
    HWND port_ = nullptr;
    HWND domain_ = nullptr;
    HWND user_ = nullptr;
    HWND password_ = nullptr;
    HWND width_ = nullptr;
    HWND height_ = nullptr;
    HWND color_depth_ = nullptr;
    HWND tls_insecure_ = nullptr;
    HWND clipboard_ = nullptr;
    HWND audio_ = nullptr;
    HWND microphone_ = nullptr;
    HWND camera_ = nullptr;
    HWND drives_ = nullptr;
    HWND com_ = nullptr;
    HWND printers_ = nullptr;
    HWND tab_passwordless_ = nullptr;
    HWND tab_password_ = nullptr;
    HWND connect_ = nullptr;
    HWND cancel_ = nullptr;
    // Three-state seeds: 0 = unset (no preference), 1 = on, 2 = off. The
    // dialog keeps an unset code so the front-end default applies.
    int initial_clipboard_ = 0;
    int initial_audio_ = 0;
    int initial_microphone_ = 0;
    int initial_camera_ = 0;
    int initial_drives_ = 0;
    int initial_com_ = 0;
    int initial_printers_ = 0;
    int focused_field_ = 0;
    ConnectionRequest* out_ = nullptr;
    rtsc::debug::PendingCommandQueue* commands_ = nullptr;
    DialogModel model_;
    HFONT title_font_ = nullptr;
    HFONT body_font_ = nullptr;
    HFONT semibold_font_ = nullptr;
    HFONT field_font_ = nullptr;
    HBRUSH background_brush_ = nullptr;
    HBRUSH card_brush_ = nullptr;
    HBRUSH field_brush_ = nullptr;
    HBRUSH error_brush_ = nullptr;
    HPEN border_pen_ = nullptr;
    HPEN focus_pen_ = nullptr;
    HPEN check_pen_ = nullptr;
    HPEN error_pen_ = nullptr;
    bool done_ = false;
    bool cancelled_ = false;
    // DPI scale denominator: layout is authored in 96-DPI client pixels; every
    // coordinate (fields, buttons, drawing) is multiplied by scale_ / 96 so a
    // per-monitor-aware process does not leave controls behind the scaled fonts.
    int scale_ = 96;
};

}  // namespace

bool ShowConnectionDialog(void* parent, const ConnectionRequest& initial,
                          ConnectionRequest& out,
                          rtsc::debug::PendingCommandQueue* commands) {
    ConnectDialog dlg;
    if (!dlg.Create(parent, initial, out, commands)) return false;
    dlg.RunModal();
    // The dialog only reports success when the user confirmed; cancellation
    // leaves `out` untouched so the caller can distinguish the two.
    return !dlg.Cancelled();
}

}  // namespace rtsc::gui

#else  // !_WIN32

namespace rtsc::gui {
bool ShowConnectionDialog(void* /*parent*/, const ConnectionRequest& /*initial*/,
                          ConnectionRequest& /*out*/,
                          rtsc::debug::PendingCommandQueue* /*commands*/) {
    return false;
}
}  // namespace rtsc::gui

#endif  // _WIN32
