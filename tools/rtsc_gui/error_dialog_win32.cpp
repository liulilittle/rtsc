// Dark themed message box. See the header for why the native box is not used.

#include "error_dialog_win32.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

#include <cstdint>
#include <cstdio>
#include <string>

#pragma comment(lib, "dwmapi.lib")

namespace rtsc::gui {
namespace {

// Set once at start-up; read from the UI thread only.
bool g_modal_allowed = true;

constexpr const wchar_t* kClassName = L"RtscErrorDialog";

// The connection dialog's palette, so a failure report belongs to the same
// application instead of looking like a system modal.
constexpr uint32_t kRgbBackground = 0x1E1F24;
constexpr uint32_t kRgbCard = 0x1F1F1F;
constexpr uint32_t kRgbPrimary = 0x2F6FED;
constexpr uint32_t kRgbTextPrimary = 0xF5F5F5;
constexpr uint32_t kRgbTextSecondary = 0xB8B8B8;
constexpr uint32_t kRgbError = 0xE05A5A;
constexpr uint32_t kRgbWarning = 0xE0A33A;

COLORREF PackRgb(uint32_t rgb) {
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

int ScaleMetric(int value, int dpi) {
    if (dpi <= 0) dpi = 96;
    return static_cast<int>((static_cast<int64_t>(value) * dpi + 48) / 96);
}

std::wstring ToWide(const char* utf8) {
    if (utf8 == nullptr || *utf8 == '\0') return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n) - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w.data(), n);
    return w;
}

std::wstring ToWide(const std::string& utf8) {
    return ToWide(utf8.c_str());
}

HFONT CreateUiFont(int height, int weight) {
    return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                       L"Microsoft YaHei UI");
}

// State shared with the window procedure. The dialog is modal, so one
// instance per call is enough; the pointer travels through GWLP_USERDATA.
struct DialogState {
    const char* title = "";
    std::string detail;
    bool warning = false;
    int dpi = 96;
    HFONT title_font = nullptr;
    HFONT body_font = nullptr;
    HFONT button_font = nullptr;
    bool done = false;
};

constexpr int kClientWidth = 460;
constexpr int kPad = 24;
constexpr int kButtonHeight = 34;
constexpr int kButtonWidth = 96;

RECT ButtonRect(const DialogState& st, int client_w, int client_h) {
    RECT r{};
    r.right = client_w - kPad;
    r.left = r.right - ScaleMetric(kButtonWidth, st.dpi);
    r.bottom = client_h - kPad;
    r.top = r.bottom - ScaleMetric(kButtonHeight, st.dpi);
    return r;
}

void ApplyDarkFrame(HWND hwnd) {
    const BOOL dark = TRUE;
    // Best effort: these attributes are missing before Windows 10 1809.
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark,
                          sizeof(dark));
    const int corner = 2 /*DWMWCP_ROUND*/;
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner,
                          sizeof(corner));
}

void PaintDialog(HWND hwnd, HDC dc, DialogState& st) {
    RECT client{};
    GetClientRect(hwnd, &client);
    const int w = client.right;

    HBRUSH background = CreateSolidBrush(PackRgb(kRgbBackground));
    FillRect(dc, &client, background);
    DeleteObject(background);

    // A card holds the text so the panel does not read as one flat slab.
    RECT card{ScaleMetric(kPad, st.dpi), ScaleMetric(kPad, st.dpi),
              w - ScaleMetric(kPad, st.dpi),
              client.bottom - ScaleMetric(kPad + kButtonHeight + kPad, st.dpi)};
    HBRUSH card_brush = CreateSolidBrush(PackRgb(kRgbCard));
    FillRect(dc, &card, card_brush);
    DeleteObject(card_brush);

    SetBkMode(dc, TRANSPARENT);

    // Accent mark: a small rounded bar in the failure colour.
    RECT accent{card.left, card.top, card.left + ScaleMetric(4, st.dpi),
                card.bottom};
    HBRUSH accent_brush =
        CreateSolidBrush(PackRgb(st.warning ? kRgbWarning : kRgbError));
    FillRect(dc, &accent, accent_brush);
    DeleteObject(accent_brush);

    const int text_left = card.left + ScaleMetric(20, st.dpi);
    const int text_right = card.right - ScaleMetric(16, st.dpi);

    RECT title_rect{text_left, card.top + ScaleMetric(14, st.dpi), text_right,
                    card.top + ScaleMetric(42, st.dpi)};
    if (st.title_font != nullptr) {
        HGDIOBJ previous = SelectObject(dc, st.title_font);
        SetTextColor(dc, PackRgb(kRgbTextPrimary));
        DrawTextW(dc, ToWide(st.title).c_str(), -1, &title_rect,
                  DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, previous);
    }

    RECT body_rect{text_left, title_rect.bottom + ScaleMetric(6, st.dpi),
                   text_right, card.bottom - ScaleMetric(12, st.dpi)};
    if (st.body_font != nullptr) {
        HGDIOBJ previous = SelectObject(dc, st.body_font);
        SetTextColor(dc, PackRgb(kRgbTextSecondary));
        DrawTextW(dc, ToWide(st.detail).c_str(), -1, &body_rect,
                  DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL);
        SelectObject(dc, previous);
    }

    // The OK button matches the connection dialog's primary action.
    RECT button = ButtonRect(st, w, client.bottom);
    HBRUSH button_brush = CreateSolidBrush(PackRgb(kRgbPrimary));
    FillRect(dc, &button, button_brush);
    DeleteObject(button_brush);
    if (st.button_font != nullptr) {
        HGDIOBJ previous = SelectObject(dc, st.button_font);
        SetTextColor(dc, PackRgb(kRgbTextPrimary));
        DrawTextW(dc, L"确定", -1, &button,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, previous);
    }
}

LRESULT CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<DialogState*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_CREATE: {
            ApplyDarkFrame(hwnd);
            return TRUE;
        }
        case WM_ERASEBKGND:
            return 1;  // the paint fills everything; no flash of the class brush
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (st != nullptr) PaintDialog(hwnd, dc, *st);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            // Only the button is interactive; the arrow is enough.
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return 0;
        }
        case WM_LBUTTONUP: {
            if (st == nullptr) break;
            RECT client{};
            GetClientRect(hwnd, &client);
            RECT button = ButtonRect(*st, client.right, client.bottom);
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (PtInRect(&button, pt)) {
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_SPACE) {
                if (st != nullptr) {
                    st->done = true;
                    DestroyWindow(hwnd);
                }
                return 0;
            }
            break;
        case WM_CLOSE:
            if (st != nullptr) st->done = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

void SetModalReportsAllowed(bool allowed) { g_modal_allowed = allowed; }

bool ModalReportsAllowed() { return g_modal_allowed; }

void ReportFailure(const char* title, const std::string& detail,
                   bool warning) {
    if (title == nullptr) title = "RTSC";
    std::printf("%s: %s\n", title, detail.c_str());
    if (!g_modal_allowed) return;
    ShowThemedMessage(title, detail, warning);
}

void ShowThemedMessage(const char* title, const std::string& detail,
                       bool warning) {
    DialogState st;
    st.title = title != nullptr ? title : "";
    st.detail = detail;
    st.warning = warning;

    const UINT dpi = GetDpiForSystem();
    st.dpi = static_cast<int>(dpi != 0 ? dpi : 96);

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &DialogProc;
    wc.hInstance = inst;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    if (RegisterClassExW(&wc) == 0 &&
        GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return;
    }

    // Height follows the text: a wrapped detail line is worth ~20 px, and the
    // card must grow rather than clip. The estimate is deliberately generous.
    const int line = ScaleMetric(18, st.dpi);
    int lines = 1;
    for (char c : detail) {
        if (c == '\n') ++lines;
    }
    lines += static_cast<int>(detail.size() / 52);
    const int card_height = ScaleMetric(28, st.dpi) + line * (lines + 1);
    const int client_w = ScaleMetric(kClientWidth, st.dpi);
    const int client_h = ScaleMetric(kPad, st.dpi) * 2 + card_height +
                         ScaleMetric(kButtonHeight, st.dpi) +
                         ScaleMetric(16, st.dpi);

    st.title_font = CreateUiFont(-ScaleMetric(17, st.dpi), FW_SEMIBOLD);
    st.body_font = CreateUiFont(-ScaleMetric(14, st.dpi), FW_NORMAL);
    st.button_font = CreateUiFont(-ScaleMetric(14, st.dpi), FW_NORMAL);

    RECT wr{0, 0, client_w, client_h};
    AdjustWindowRectEx(&wr, WS_CAPTION | WS_SYSMENU | WS_POPUP, FALSE,
                       WS_EX_DLGMODALFRAME);

    // Centre on the work area of the monitor that has the foreground window.
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    const int win_w = wr.right - wr.left;
    const int win_h = wr.bottom - wr.top;
    const int x = area.left + ((area.right - area.left) - win_w) / 2;
    const int y = area.top + ((area.bottom - area.top) - win_h) / 2;

    HWND hwnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, kClassName, L"RTSC",
        WS_CAPTION | WS_SYSMENU | WS_POPUP, x, y, win_w, win_h, nullptr,
        nullptr, inst, &st);
    if (hwnd == nullptr) {
        if (st.title_font != nullptr) DeleteObject(st.title_font);
        if (st.body_font != nullptr) DeleteObject(st.body_font);
        if (st.button_font != nullptr) DeleteObject(st.button_font);
        return;
    }

    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    UpdateWindow(hwnd);

    // Modal message loop: the dialog owns the thread until it is dismissed.
    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    if (st.title_font != nullptr) DeleteObject(st.title_font);
    if (st.body_font != nullptr) DeleteObject(st.body_font);
    if (st.button_font != nullptr) DeleteObject(st.button_font);
}

}  // namespace rtsc::gui

#else  // !_WIN32

#include <cstdio>

namespace rtsc::gui {
namespace {
bool g_modal_allowed = true;
}

void SetModalReportsAllowed(bool allowed) { g_modal_allowed = allowed; }
bool ModalReportsAllowed() { return g_modal_allowed; }

void ShowThemedMessage(const char* title, const std::string& detail,
                       bool warning) {
    (void)title;
    (void)detail;
    (void)warning;
}

void ReportFailure(const char* title, const std::string& detail,
                   bool warning) {
    (void)warning;
    std::printf("%s: %s\n", title != nullptr ? title : "RTSC", detail.c_str());
}

}  // namespace rtsc::gui

#endif  // _WIN32

