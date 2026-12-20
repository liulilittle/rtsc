// Win32 help/about dialog. See the header for scope and the no-mstsc-claim note.

#include "help_dialog_win32.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <dwmapi.h>

#include <cstdint>
#include <string>

#include "rtsc/debug/pending_command_queue.h"

namespace rtsc::gui {
namespace {

constexpr const wchar_t* kClassName = L"RtscHelpDialog";
constexpr const wchar_t* kTitle = L"关于 RTSC";

// The window class keeps WNDCLASS::hbrBackground by pointer and uses it to erase
// any window of that class for the whole process lifetime: the class is
// registered once (a later attempt returns ERROR_CLASS_ALREADY_EXISTS) and never
// unregistered. The brush therefore cannot belong to a dialog instance; a
// function-local static gives it process lifetime.
HBRUSH SharedSurfaceBrush() {
    static HBRUSH brush = CreateSolidBrush(RGB(0x1E, 0x1F, 0x24));
    return brush;
}

// Scales a 96-DPI metric to the monitor DPI. Rounded, with a 96 floor so a
// host that cannot report DPI still lays the dialog out at the base size.
int ScaleMetric(int value, int dpi) {
    if (dpi <= 0) dpi = 96;
    return static_cast<int>((static_cast<int64_t>(value) * dpi + 48) / 96);
}

// The DPI the dialog should lay itself out at: the parent window when there is
// one (the dialog is centred on it), otherwise the system DPI.
int DialogDpi(HWND parent) {
    const UINT dpi =
        parent != nullptr ? ::GetDpiForWindow(parent) : ::GetDpiForSystem();
    return static_cast<int>(dpi != 0 ? dpi : 96);
}

constexpr int kClientWidth = 420;
constexpr int kBaseClientHeight = 176;
constexpr int kMargin = 16;

enum : int {
    kIdTitle = 1,
    kIdVersion,
    kIdPurpose,
    kIdNotice,
    kIdOk,
};

// The text is ASCII-only on purpose: it goes through MultiByteToWideChar with
// CP_UTF8 above, and keeping the literals ASCII removes any dependence on the
// compilation unit's encoding.
constexpr const char* kPurposeText =
    "RTSC \u662F\u5BF9\u8FDC\u7A0B\u684C\u9762\u534F\u8BAE\u5BA2\u6237\u7AEF\u7684 C++ \u91CD\u5199\u5B9E\u73B0\u3002";
constexpr const char* kNoticeText =
    "\u5F53\u524D\u6784\u5EFA\u672A\u5305\u542B\u5E2E\u52A9\u5185\u5BB9\u3002";

std::wstring ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n) - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

class HelpDialog {
 public:
    ~HelpDialog() {
        if (ui_font_ != nullptr) DeleteObject(ui_font_);
        if (title_font_ != nullptr) DeleteObject(title_font_);
    }

    bool Create(void* parent, const char* version) {
        parent_ = reinterpret_cast<HWND>(parent);
        version_ = version != nullptr ? version : "";

        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &HelpDialog::WndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        // The application's dialogs share one surface. The connection and error
        // dialogs paint #1E1F24 themselves; leaving this class on
        // COLOR_BTNFACE made Help the one dialog that opened as a light system
        // window next to a dark session. A real brush (not COLOR_*+1) is what
        // an erase outside WM_PAINT uses.
        wc.hbrBackground = SharedSurfaceBrush();
        if (RegisterClassExW(&wc) == 0 &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }

        // Per-window DPI. The connection dialog scales every metric through
        // Sx(); this dialog still used raw 96-DPI pixels, so on a scaled
        // monitor the box and its text came up visibly cramped.
        scale_ = DialogDpi(parent_);
        RECT r{0, 0, Sx(kClientWidth), Sx(kBaseClientHeight)};
        AdjustWindowRect(&r, kStyle, FALSE);
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, kClassName, kTitle, kStyle,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                                r.bottom - r.top, parent_, nullptr, inst, this);
        if (hwnd_ == nullptr) return false;
        ApplyDarkFrame();

        // The frame is created from a base height estimate; CreateControls
        // measures each line block, and ResizeToContent grows the window to the
        // layout those measurements produce. Without this call the measured
        // heights are discarded and the taller text is clipped by the frame.
        CreateControls();
        ResizeToContent();
        CenterOnParent();
        return true;
    }

    // Makes the dialog visible. Non-blocking: the caller keeps pumping the
    // session loop and calls Pump() to drive this dialog's messages.
    void Show() {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }

    // Drives this dialog once: dispatches its queued window messages and
    // answers the debug command queue. Returns true while the dialog is still
    // open, false once it was dismissed (the caller then calls Close()).
    bool Pump() {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (IsDialogMessageW(hwnd_, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        DrainCommands();
        return !done_;
    }

    void Close() {
        if (hwnd_ != nullptr) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        done_ = true;
        if (parent_ != nullptr) {
            SetForegroundWindow(parent_);
        }
    }

    void SetCommands(rtsc::debug::PendingCommandQueue* commands) {
        commands_ = commands;
    }

 private:
    // Answers queued debug commands. While the dialog is up the pump inside
    // this code answers the queue directly; a command that reaches this
    // handler is refused explicitly instead of silently timing out.
    void DrainCommands() {
        if (commands_ == nullptr) return;
        commands_->AnswerAllWith(
            "\"ok\":false,\"error\":\"a modal dialog is open; only dialog "
            "commands are available\"");
    }

 private:
    static constexpr DWORD kStyle =
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        HelpDialog* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<HelpDialog*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<HelpDialog*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self == nullptr) return DefWindowProcW(hwnd, msg, wp, lp);
        // DefWindowProc must receive the HWND this call was given, never the
        // member: during WM_NCCREATE the member is still null, and
        // DefWindowProcW(nullptr, WM_NCCREATE, ...) returns FALSE, which aborts
        // window creation (that exact bug shipped in the connection-info dialog
        // and was fixed in batch 85).
        return self->Handle(hwnd, msg, wp, lp);
    }

    LRESULT Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_COMMAND:
                if (LOWORD(wp) == kIdOk) {
                    done_ = true;
                    DestroyWindow(hwnd);
                    return 0;
                }
                break;
            case WM_DRAWITEM: {
                // The OK button is BS_OWNERDRAW. A stock BUTTON paints the
                // system light face (#EDECEA measured) inside the #1E1F24
                // plate, and WM_CTLCOLORBTN cannot change that: a themed push
                // button draws its own face. Drawing it here is what makes the
                // only control on the dialog belong to the surface.
                const auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
                if (dis != nullptr && dis->CtlID == kIdOk) {
                    DrawButton(*dis);
                    return TRUE;
                }
                break;
            }
            case WM_DPICHANGED: {
                // The window moved to a monitor with a different scale factor.
                // The metrics are DPI-scaled at creation, so they must be
                // recomputed here or the dialog keeps the old scale and looks
                // wrong next to the window it was opened from. Every control
                // is destroyed and rebuilt; the dialog owns no editable state,
                // so nothing has to be preserved.
                const UINT new_dpi = HIWORD(wp);
                if (new_dpi != 0 && scale_ != static_cast<int>(new_dpi)) {
                    scale_ = static_cast<int>(new_dpi);
                    HWND child = GetWindow(hwnd, GW_CHILD);
                    while (child != nullptr) {
                        HWND next = GetWindow(child, GW_HWNDNEXT);
                        DestroyWindow(child);
                        child = next;
                    }
                    CreateControls();
                }
                // Let the system adopt the suggested frame rect, then re-fit
                // the client height: the suggested rect is a scaled copy of the
                // old one, and the measured text may need a different height.
                DefWindowProcW(hwnd, msg, wp, lp);
                ResizeToContent();
                return 0;
            }
            case WM_CTLCOLORSTATIC: {
                // The STATIC controls keep the system text colour, which is
                // black on this light-theme system (COLOR_MENUTEXT measured
                // 0x000000); on the #1E1F24 surface that is 1.28:1. Return the
                // dark brush and set a light glyph colour.
                HDC dc = reinterpret_cast<HDC>(wp);
                SetTextColor(dc, RGB(0xF5, 0xF5, 0xF5));
                SetBkColor(dc, RGB(0x1E, 0x1F, 0x24));
                return reinterpret_cast<LRESULT>(SharedSurfaceBrush());
            }
            case WM_CLOSE:
                done_ = true;
                DestroyWindow(hwnd);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // Draws the OK button as part of the plate: surface background, a subtle
    // rounded border, and light text. Pressed and focused states are derived
    // from the item state so the control still reads as a button.
    void DrawButton(const DRAWITEMSTRUCT& dis) const {
        HDC dc = dis.hDC;
        FillRect(dc, &dis.rcItem, SharedSurfaceBrush());
        const bool pressed = (dis.itemState & ODS_SELECTED) != 0;
        RECT box = dis.rcItem;
        InflateRect(&box, -1, -1);
        HBRUSH fill = CreateSolidBrush(
            pressed ? RGB(0x33, 0x36, 0x40) : RGB(0x2A, 0x2C, 0x34));
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(0x55, 0x59, 0x63));
        const HGDIOBJ old_brush = SelectObject(dc, fill);
        const HGDIOBJ old_pen = SelectObject(dc, pen);
        RoundRect(dc, box.left, box.top, box.right, box.bottom, 8, 8);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(fill);
        DeleteObject(pen);

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0xF5, 0xF5, 0xF5));
        const HGDIOBJ old_font =
            SelectObject(dc, ui_font_ != nullptr ? ui_font_ : GetStockObject(DEFAULT_GUI_FONT));
        wchar_t label[] = L"确定";
        DrawTextW(dc, label, -1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old_font);
        if ((dis.itemState & ODS_FOCUS) != 0) {
            RECT focus = box;
            InflateRect(&focus, -4, -4);
            DrawFocusRect(dc, &focus);
        }
    }

    // The height a single STATIC needs for this text at this width. Measuring
    // is the only reliable way: the purpose line wraps to two lines in its
    // column (42 px measured against a 20 px box), so a fixed height clips it,
    // and a bigger fixed constant clips again at another DPI or font.
    int MeasuredHeight(const std::wstring& text, int width, HFONT font) const {
        if (text.empty() || width <= 0) return Sx(20);
        HDC dc = GetDC(hwnd_);
        if (dc == nullptr) return Sx(20);
        const HGDIOBJ old_font =
            SelectObject(dc, font != nullptr ? font : GetStockObject(DEFAULT_GUI_FONT));
        RECT r{0, 0, width, 0};
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r,
                  DT_LEFT | DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
        SelectObject(dc, old_font);
        ReleaseDC(hwnd_, dc);
        const int h = r.bottom - r.top;
        return h > 0 ? h : Sx(20);
    }

    void CreateControls() {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        // The native STATIC/BUTTON paint their own text and never pass through
        // the dialog metrics, so the stock 96-DPI font would stay small while
        // the boxes grow. Rebuild the font at the current DPI every time the
        // controls are (re)created; children are destroyed before this runs.
        if (ui_font_ != nullptr) DeleteObject(ui_font_);
        ui_font_ = CreateFontW(-Sx(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
        if (title_font_ != nullptr) DeleteObject(title_font_);
        title_font_ = CreateFontW(-Sx(22), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE,
                                 FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_DONTCARE,
                                 L"Microsoft YaHei UI");
        const auto apply_font = [this](HWND c, HFONT font) {
            if (c != nullptr && font != nullptr) {
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            }
        };
        // Places one measured line block and returns the y after it.
        const auto text = [this, inst, &apply_font](int id, const std::wstring& s,
                                                    HFONT font, int x, int y,
                                                    int w) {
            const int height = MeasuredHeight(s, w, font);
            HWND c = CreateWindowExW(
                0, L"STATIC", s.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, x, y,
                w, height, hwnd_,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
            apply_font(c, font);
            return y + height;
        };

        const int margin = Sx(kMargin);
        const int text_w = Sx(kClientWidth) - 2 * margin;
        int y = Sx(14);
        y = text(kIdTitle, L"RTSC", title_font_, margin, y, text_w);
        y += Sx(4);
        y = text(kIdVersion, ToWide(version_), ui_font_, margin, y, text_w);
        y += Sx(12);
        y = text(kIdPurpose, ToWide(kPurposeText), ui_font_, margin, y, text_w);
        y += Sx(10);
        y = text(kIdNotice, ToWide(kNoticeText), ui_font_, margin, y, text_w);

        const int button_w = Sx(84);
        const int button_h = Sx(30);
        button_y_ = y + Sx(20);
        HWND ok = CreateWindowExW(
            0, L"BUTTON", L"确定",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            Sx(kClientWidth) - margin - button_w, button_y_, button_w, button_h,
            hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdOk)), inst,
            nullptr);
        apply_font(ok, ui_font_);
        // Enter must still activate the only button: the dialog manager looks
        // this up by id, and an owner-drawn button carries no default-button
        // style of its own.
        SendMessageW(hwnd_, DM_SETDEFID, kIdOk, 0);
        content_height_ = button_y_ + button_h + Sx(16);
    }

    // Grows (or shrinks) the window so the client area is exactly the measured
    // content height. Without this the measured layout would be clipped by the
    // window created from the base constant.
    void ResizeToContent() {
        if (hwnd_ == nullptr || content_height_ <= 0) return;
        RECT r{0, 0, Sx(kClientWidth), content_height_};
        AdjustWindowRect(&r, kStyle, FALSE);
        SetWindowPos(hwnd_, nullptr, 0, 0, r.right - r.left, r.bottom - r.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        CenterOnParent();
    }

    void ApplyDarkFrame() {
        const BOOL dark = TRUE;
        // Best effort: the attribute is missing before Windows 10 1809.
        DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark,
                              sizeof(dark));
        const int corner = 2 /*DWMWP_ROUND*/;
        DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner,
                              sizeof(corner));
    }

    void CenterOnParent() {
        RECT pr{};
        RECT wr{};
        if (parent_ != nullptr && GetWindowRect(parent_, &pr) &&
            GetWindowRect(hwnd_, &wr)) {
            const int w = wr.right - wr.left;
            const int h = wr.bottom - wr.top;
            SetWindowPos(hwnd_, nullptr,
                         pr.left + ((pr.right - pr.left) - w) / 2,
                         pr.top + ((pr.bottom - pr.top) - h) / 2, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER);
        }
    }

    int Sx(int value) const { return ScaleMetric(value, scale_); }

    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;
    HFONT ui_font_ = nullptr;
    HFONT title_font_ = nullptr;
    int scale_ = 96;
    int button_y_ = 0;
    int content_height_ = 0;
    std::string version_;
    bool done_ = false;
    rtsc::debug::PendingCommandQueue* commands_ = nullptr;
};

}  // namespace

void* OpenHelpDialog(void* parent, const char* version,
                     rtsc::debug::PendingCommandQueue* commands) {
    auto* dlg = new HelpDialog();
    if (dlg == nullptr) return nullptr;
    if (!dlg->Create(parent, version)) {
        delete dlg;
        return nullptr;
    }
    dlg->SetCommands(commands);
    dlg->Show();
    return dlg;
}

bool PumpHelpDialog(void* handle) {
    if (handle == nullptr) return false;
    auto* dlg = static_cast<HelpDialog*>(handle);
    return dlg->Pump();
}

void CloseHelpDialog(void* handle) {
    if (handle == nullptr) return;
    auto* dlg = static_cast<HelpDialog*>(handle);
    dlg->Close();
    delete dlg;
}

}  // namespace rtsc::gui

#else  // !_WIN32

namespace rtsc::gui {
void* OpenHelpDialog(void* /*parent*/, const char* /*version*/,
                     rtsc::debug::PendingCommandQueue* /*commands*/) {
    return nullptr;
}
bool PumpHelpDialog(void* /*handle*/) { return false; }
void CloseHelpDialog(void* /*handle*/) {}
}  // namespace rtsc::gui

#endif  // _WIN32
