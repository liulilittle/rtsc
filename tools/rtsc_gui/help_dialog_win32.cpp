// Win32 help/about dialog. See the header for scope and the no-mstsc-claim note.

#include "help_dialog_win32.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <dwmapi.h>

#include <cstdint>
#include <string>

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
constexpr int kFullClientHeight = 176;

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
    "A C++ reimplementation of the Remote Desktop Protocol client.";
constexpr const char* kNoticeText =
    "Help content is not bundled with this build.";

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
        RECT r{0, 0, ScaleMetric(kClientWidth, scale_), ScaleMetric(kFullClientHeight, scale_)};
        AdjustWindowRect(&r, kStyle, FALSE);
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, kClassName, kTitle, kStyle,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                                r.bottom - r.top, parent_, nullptr, inst, this);
        if (hwnd_ == nullptr) return false;
        ApplyDarkFrame();

        CreateControls();
        CenterOnParent();
        return true;
    }

    void RunModal() {
        if (parent_ != nullptr) EnableWindow(parent_, FALSE);
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (IsDialogMessageW(hwnd_, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (done_) break;
        }
        if (parent_ != nullptr) {
            EnableWindow(parent_, TRUE);
            SetForegroundWindow(parent_);
        }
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
                // Let the system adopt the suggested frame rect.
                return DefWindowProcW(hwnd, msg, wp, lp);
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
            case WM_CTLCOLORBTN: {
                // Only the surround is ours; the button glyph stays dark so it
                // contrasts with the light system button face.
                HDC dc = reinterpret_cast<HDC>(wp);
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
        const auto apply_font = [this](HWND c) {
            if (c != nullptr && ui_font_ != nullptr) {
                SendMessageW(c, WM_SETFONT,
                             reinterpret_cast<WPARAM>(ui_font_), TRUE);
            }
        };
        const auto text = [this, inst, &apply_font](int id, const std::wstring& s,
                                                   int x, int y, int w, int h,
                                                   DWORD extra) {
            HWND c = CreateWindowExW(0, L"STATIC", s.c_str(),
                                     WS_CHILD | WS_VISIBLE | SS_LEFT | extra, x,
                                     y, w, h, hwnd_,
                                     reinterpret_cast<HMENU>(
                                         static_cast<INT_PTR>(id)),
                                     inst, nullptr);
            apply_font(c);
        };

        text(kIdTitle, L"RTSC", Sx(16), Sx(14), Sx(388), Sx(24), SS_LEFT);
        text(kIdVersion, ToWide(version_), Sx(16), Sx(42), Sx(388), Sx(20), SS_LEFT);
        text(kIdPurpose, ToWide(kPurposeText), Sx(16), Sx(70), Sx(388), Sx(20), SS_LEFT);
        text(kIdNotice, ToWide(kNoticeText), Sx(16), Sx(94), Sx(388), Sx(20), SS_LEFT);

        HWND ok = CreateWindowExW(
            0, L"BUTTON", L"确定",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, Sx(330),
            Sx(130), Sx(74), Sx(28), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdOk)), inst, nullptr);
        apply_font(ok);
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
    int scale_ = 96;
    std::string version_;
    bool done_ = false;
};

}  // namespace

void ShowHelpDialog(void* parent, const char* version) {
    HelpDialog dlg;
    if (!dlg.Create(parent, version)) return;
    dlg.RunModal();
}

}  // namespace rtsc::gui

#else  // !_WIN32

namespace rtsc::gui {
void ShowHelpDialog(void* /*parent*/, const char* /*version*/) {}
}  // namespace rtsc::gui

#endif  // _WIN32
