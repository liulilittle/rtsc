// Win32 connection-information dialog (mstsc parity). See the header.

#include "connection_info_dialog_win32.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "rtsc/debug/pending_command_queue.h"

namespace rtsc::gui {
namespace {

using rtsc::client::SessionInfo;

constexpr const wchar_t* kClassName = L"RtscConnInfoDialog";
constexpr const wchar_t* kTitle = L"连接信息";
// The window class keeps WNDCLASS::hbrBackground by pointer and uses it to erase
// any window of that class for the whole process lifetime: the class is
// registered once (a later attempt returns ERROR_CLASS_ALREADY_EXISTS) and never
// unregistered. The brush therefore cannot belong to a dialog instance; a
// function-local static gives it process lifetime.
HBRUSH SharedSurfaceBrush() {
    static HBRUSH brush = CreateSolidBrush(RGB(0x1E, 0x1F, 0x24));
    return brush;
}

// Client-area layout, in 96-DPI pixels. The members below scale to the
// monitor DPI; collapsing the detail groups shrinks the window by that
// many scaled pixels.
// Base (96-DPI) metrics. The members below scale them to the monitor DPI.
constexpr int kClientWidthBase = 460;
constexpr int kFullClientHeightBase = 400;
constexpr int kCollapsedClientHeightBase = 124;
constexpr int kButtonBottomGapBase = 36;
constexpr int kDetailTopBase = 88;
constexpr int kDetailHeightBase = 232;

constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;

// Control ids.
enum : int {
    kIdQuality = 1,
    kIdTimestamp,
    kIdActivity,
    kIdClientVersion,
    kIdLocalOs,
    kIdProtocol,
    kIdRtt,
    kIdBandwidth,
    kIdFrameRate,
    kIdSessionType,
    kIdGatewayName,
    kIdGatewayMethod,
    kIdRemoteComputer,
    kIdToggleDetails,
    kIdOk,
};

std::wstring ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n) - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

class ConnInfoDialog {
 public:
    ~ConnInfoDialog() {
        if (ui_font_ != nullptr) DeleteObject(ui_font_);
    }

    bool Create(void* parent, const std::function<SessionInfo()>& collect) {
        parent_ = reinterpret_cast<HWND>(parent);
        collect_ = collect;
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &ConnInfoDialog::WndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        // Shared application surface (#1E1F24), not the system face colour:
        // the connection, error and help dialogs are all dark, and this one
        // opened as a light system window beside them.
        wc.hbrBackground = SharedSurfaceBrush();
        if (RegisterClassExW(&wc) == 0 &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }

        // The dialog is centred on its parent, so the parent's DPI is the one
        // the user will see it on. Read it before the window exists; there is
        // no cheaper way to size a dialog correctly on a scaled monitor.
        {
            const UINT dpi = parent_ != nullptr ? ::GetDpiForWindow(parent_)
                                                 : ::GetDpiForSystem();
            if (dpi != 0) scale_ = static_cast<int>(dpi);
        }
        RECT r{0, 0, kClientWidthFn(), kFullClientHeightFn()};
        AdjustWindowRect(&r, kStyle, FALSE);
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, kClassName, kTitle, kStyle,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                                r.bottom - r.top, parent_, nullptr, inst, this);
        if (hwnd_ == nullptr) {
            return false;
        }

        ApplyDarkFrame();
        CreateControls();
        ApplyInfo(collect_());
        SetTimer(hwnd_, 1, 1000, nullptr);
        CenterOnParent();
        return true;
    }

    void* native_handle() const { return reinterpret_cast<void*>(hwnd_); }

    void ApplyDarkFrame() {
        const BOOL dark = TRUE;
        // Best effort: the attribute is missing before Windows 10 1809.
        DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark,
                              sizeof(dark));
        const int corner = 2 /*DWMWP_ROUND*/;
        DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner,
                              sizeof(corner));
    }

    // Modeless: shows the window and returns immediately. The main loop then
    // calls Pump(). This is what keeps the session live (network pump, render,
    // automation commands) while the box is open -- the modal version froze the
    // whole client for exactly as long as the dialog stayed up.
    void Show() {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }

    // Drives one frame of the modeless dialog: dispatch queued messages and
    // answer debug commands. Returns false once the dialog was dismissed; the
    // owner must then Destroy(). Must not block: a frame of network/rendering
    // is waiting behind it.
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

    void SetCommands(rtsc::debug::PendingCommandQueue* commands) {
        commands_ = commands;
    }

    // Answers queued debug commands while the dialog owns the message loop.
    void DrainCommands() {
        if (commands_ == nullptr) return;
        commands_->AnswerAllWith(
            "\"ok\":false,\"error\":\"a modal dialog is open; only dialog "
            "commands are available\"");
    }

 private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        ConnInfoDialog* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<ConnInfoDialog*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<ConnInfoDialog*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self == nullptr) return DefWindowProcW(hwnd, msg, wp, lp);
        return self->Handle(hwnd, msg, wp, lp);
    }

    LRESULT Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_COMMAND:
                if (HandleCommand(LOWORD(wp))) return 0;
                break;
                case WM_DPICHANGED: {
                    // The window moved to a monitor with another scale factor.
                    // Metrics are DPI-scaled at creation, so rebuild them here;
                    // otherwise the dialog keeps the old scale. The visible text
                    // is refreshed right after the rebuild from the collector.
                    const UINT new_dpi = HIWORD(wp);
                    if (new_dpi != 0 && scale_ != static_cast<int>(new_dpi)) {
                        scale_ = static_cast<int>(new_dpi);
                        HWND child = GetWindow(hwnd, GW_CHILD);
                        while (child != nullptr) {
                            HWND next = GetWindow(child, GW_HWNDNEXT);
                            DestroyWindow(child);
                            child = next;
                        }
                        detail_controls_.clear();
                        CreateControls();
                        const UINT cmd = expanded_ ? SW_SHOW : SW_HIDE;
                        for (HWND h : detail_controls_) ShowWindow(h, cmd);
                        ApplyInfo(collect_());
                        // The frame still carries the pixel size computed for the
                        // OLD DPI. Re-apply it from the scaled metrics, otherwise
                        // one collapse/expand after a monitor move leaves the frame
                        // and the button row disagreeing.
                        const int new_h = expanded_ ? kFullClientHeightFn()
                                                   : kCollapsedClientHeightFn();
                        RECT fr{0, 0, kClientWidthFn(), new_h};
                        AdjustWindowRect(&fr, kStyle, FALSE);
                        SetWindowPos(hwnd, nullptr, 0, 0, fr.right - fr.left,
                                     fr.bottom - fr.top,
                                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                    }
                    return DefWindowProcW(hwnd, msg, wp, lp);
                }
            case WM_TIMER:
                // Keep the live fields (frame rate, round-trip, timestamp)
                // current while the dialog is open.
                ApplyInfo(collect_());
                return 0;
            case WM_CTLCOLORSTATIC: {
                // The STATIC controls keep the system text colour, which is
                // black on this light-theme system; on the dark surface that
                // measured 1.28:1. Return the dark brush with a light glyph.
                HDC dc = reinterpret_cast<HDC>(wp);
                SetTextColor(dc, RGB(0xF5, 0xF5, 0xF5));
                SetBkColor(dc, RGB(0x1E, 0x1F, 0x24));
                return reinterpret_cast<LRESULT>(SharedSurfaceBrush());
            }
            case WM_CTLCOLORBTN: {
                // The BS_GROUPBOX section frames are BUTTON controls too; they
                // respond to WM_CTLCOLORBTN (owner-draw push buttons instead use
                // WM_DRAWITEM). Return the dark brush so the frames stay on the
                // #1E1F24 surface instead of the system light button face.
                HDC dc = reinterpret_cast<HDC>(wp);
                SetBkColor(dc, RGB(0x1E, 0x1F, 0x24));
                return reinterpret_cast<LRESULT>(SharedSurfaceBrush());
            }
            case WM_DRAWITEM: {
                // Both buttons are BS_OWNERDRAW so they inherit the dark plate
                // instead of the system light button face. Draw them here.
                const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
                if (dis != nullptr) DrawButton(*dis);
                return TRUE;
            }
            case WM_CLOSE:
                done_ = true;
                DestroyWindow(hwnd_);
                return 0;
            case WM_DESTROY:
                KillTimer(hwnd_, 1);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    bool HandleCommand(int id) {
        switch (id) {
            case kIdOk:
                done_ = true;
                DestroyWindow(hwnd_);
                return true;
            case kIdToggleDetails:
                ToggleDetails();
                return true;
            default:
                return false;
        }
    }

    void ToggleDetails() {
        expanded_ = !expanded_;
        const UINT cmd = expanded_ ? SW_SHOW : SW_HIDE;
        for (HWND h : detail_controls_) ShowWindow(h, cmd);
        const int height = expanded_ ? kFullClientHeightFn() : kCollapsedClientHeightFn();
        RECT r{0, 0, kClientWidthFn(), height};
        AdjustWindowRect(&r, kStyle, FALSE);
        SetWindowPos(hwnd_, nullptr, 0, 0, r.right - r.left, r.bottom - r.top,
                     SWP_NOMOVE | SWP_NOZORDER);
        // The button row moves with the bottom edge so both buttons stay
        // inside the client area when collapsed.
        const int button_y = height - kButtonBottomGapFn();
        // Same scaled margin the control was created with: a raw 8 here moved
        // the button by (Sx(8) - 8) px on every collapse/expand toggle.
        PlaceButton(details_button_, Sx(8), button_y);
        PlaceButton(ok_button_, kClientWidthFn() - Sx(92), button_y);
        SetWindowTextW(details_button_, expanded_ ? L"隐藏详细信息(D)"
                                                  : L"显示详细信息(D)");
        CenterOnParent();
    }

    void PlaceButton(HWND button, int x, int y) {
        SetWindowPos(button, nullptr, x, y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // Draws either button as part of the dark plate: surface-coloured fill, a
    // subtle rounded border, and light text. Pressed/focused states are derived
    // from the item state so the control still reads as a native button.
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
        RoundRect(dc, box.left, box.top, box.right, box.bottom, 6, 6);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(fill);
        DeleteObject(pen);

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0xF5, 0xF5, 0xF5));
        const HGDIOBJ old_font =
            SelectObject(dc, ui_font_ != nullptr ? ui_font_
                                                 : GetStockObject(DEFAULT_GUI_FONT));
        wchar_t label[64] = {};
        GetWindowTextW(dis.hwndItem, label, 64);
        DrawTextW(dc, label, -1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old_font);
        if ((dis.itemState & ODS_FOCUS) != 0) {
            RECT focus = box;
            InflateRect(&focus, -4, -4);
            DrawFocusRect(dc, &focus);
        }
    }

    void CreateControls() {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        // Native STATIC/BUTTON paint their own text, so the stock 96-DPI font
        // would stay small while every metric here is Sx()-scaled. Rebuild the
        // font at the current DPI; the caller destroys the previous children
        // first, so no live window points at the released HFONT.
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
            return c;
        };
        const auto static_ctl = [this, inst, &apply_font](
                                    int id, const wchar_t* text, int x, int y,
                                    int w, int h, bool detail) {
            HWND c = apply_font(CreateWindowExW(
                0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT, x, y, w, h,
                hwnd_,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst,
                nullptr));
            if (detail) detail_controls_.push_back(c);
            return c;
        };
        const auto group = [this, inst, &apply_font](const wchar_t* text, int x,
                                                    int y, int w, int h) {
            HWND c = apply_font(CreateWindowExW(
                0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_GROUPBOX, x, y,
                w, h, hwnd_, nullptr, inst, nullptr));
            detail_controls_.push_back(c);
            return c;
        };

        // Header: quality banner, timestamp, activity id (always visible).
        static_ctl(kIdQuality, L"", Sx(12), Sx(12), Sx(428), Sx(20), false);
        static_ctl(kIdTimestamp, L"", Sx(12), Sx(40), Sx(428), Sx(20), false);
        static_ctl(kIdActivity, L"", Sx(12), Sx(64), Sx(428), Sx(20), false);

        // Client section
        group(L"\u5BA2\u6237\u7AEF", Sx(8), kDetailTopFn(), Sx(428), Sx(56));
        static_ctl(kIdClientVersion, L"", Sx(16), kDetailTopFn() + Sx(18), Sx(412), Sx(20), true);
        static_ctl(kIdLocalOs, L"", Sx(16), kDetailTopFn() + Sx(38), Sx(412), Sx(20), true);

        // Network section
        group(L"\u7F51\u7EDC", Sx(8), kDetailTopFn() + Sx(64), Sx(428), Sx(96));
        static_ctl(kIdProtocol, L"", Sx(16), kDetailTopFn() + Sx(82), Sx(412), Sx(20), true);
        static_ctl(kIdRtt, L"", Sx(16), kDetailTopFn() + Sx(102), Sx(412), Sx(20), true);
        static_ctl(kIdBandwidth, L"", Sx(16), kDetailTopFn() + Sx(122), Sx(412), Sx(20), true);
        static_ctl(kIdFrameRate, L"", Sx(16), kDetailTopFn() + Sx(142), Sx(412), Sx(20), true);

        // Remote computer section
        group(L"\u8FDC\u7A0B\u8BA1\u7B97\u673A", Sx(8), kDetailTopFn() + Sx(168), Sx(428), Sx(76));
        static_ctl(kIdSessionType, L"", Sx(16), kDetailTopFn() + Sx(186), Sx(412), Sx(20), true);
        static_ctl(kIdGatewayName, L"", Sx(16), kDetailTopFn() + Sx(206), Sx(412), Sx(20), true);
        static_ctl(kIdGatewayMethod, L"", Sx(16), kDetailTopFn() + Sx(226), Sx(412), Sx(20), true);
        static_ctl(kIdRemoteComputer, L"", Sx(16), kDetailTopFn() + Sx(246), Sx(412), Sx(20), true);

        details_button_ = apply_font(CreateWindowExW(
            0, L"BUTTON", L"隐藏详细信息(D)",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP, Sx(8),
            kFullClientHeightFn() - kButtonBottomGapFn(), Sx(140), Sx(24), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdToggleDetails)),
            inst, nullptr));
        ok_button_ = apply_font(CreateWindowExW(0, L"BUTTON", L"确定",
                        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                        kClientWidthFn() - Sx(92), kFullClientHeightFn() - kButtonBottomGapFn(), Sx(80),
                        Sx(24), hwnd_,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdOk)),
                        inst, nullptr));
        // An owner-draw button carries no BS_DEFPUSHBUTTON style, so the dialog
        // manager needs the default id set explicitly for Enter to confirm.
        SendMessageW(hwnd_, DM_SETDEFID, kIdOk, 0);
    }

    void ApplyInfo(const SessionInfo& si) {
        SetText(kIdQuality, si.quality);
        SetText(kIdTimestamp, "时间戳(UTC): " + si.timestamp_utc);
        SetText(kIdActivity, "活动 ID: " + si.activity_id);
        SetText(kIdClientVersion, "客户端版本: " + si.client_version);
        SetText(kIdLocalOs, "本地 OS: " + si.local_os);
        SetText(kIdProtocol, "传输协议: " + si.transport_protocol);
        SetText(kIdRtt, "往返时间: " + si.round_trip_time);
        SetText(kIdBandwidth, "可用带宽: " + si.available_bandwidth);
        SetText(kIdFrameRate, "帧速率(FPS): " + si.frame_rate);
        SetText(kIdSessionType, "远程会话类型: " + si.remote_session_type);
        SetText(kIdGatewayName, "网关名称: " + si.gateway_name);
        SetText(kIdGatewayMethod, "网关登录方法: " + si.gateway_logon_method);
        SetText(kIdRemoteComputer, "远程计算机: " + si.remote_computer);
    }

    void SetText(int id, const std::string& text) {
        HWND c = GetDlgItem(hwnd_, id);
        if (c == nullptr) return;
        const std::wstring wide = ToWide(text);
        SetWindowTextW(c, wide.c_str());
    }

    void CenterOnParent() {
        if (parent_ == nullptr) return;
        RECT pr{};
        if (!GetWindowRect(parent_, &pr)) return;
        RECT cr{};
        if (!GetWindowRect(hwnd_, &cr)) return;
        const int w = cr.right - cr.left;
        const int h = cr.bottom - cr.top;
        SetWindowPos(hwnd_, nullptr,
                     pr.left + ((pr.right - pr.left) - w) / 2,
                     pr.top + ((pr.bottom - pr.top) - h) / 2, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER);
    }

    // Per-window DPI. This dialog was laid out in raw 96-DPI pixels while
    // the connection dialog already scaled, so on a scaled monitor it came
    // up visibly cramped next to the rest of the program.
    int Sx(int value) const {
        if (scale_ <= 0) return value;
        return static_cast<int>((static_cast<int64_t>(value) * scale_ + 48) / 96);
    }
    int kClientWidthFn() const { return Sx(kClientWidthBase); }
    int kFullClientHeightFn() const { return Sx(kFullClientHeightBase); }
    int kCollapsedClientHeightFn() const { return Sx(kCollapsedClientHeightBase); }
    int kButtonBottomGapFn() const { return Sx(kButtonBottomGapBase); }
    int kDetailTopFn() const { return Sx(kDetailTopBase); }
    int kDetailHeightFn() const { return Sx(kDetailHeightBase); }
    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;
    HFONT ui_font_ = nullptr;
    int scale_ = 96;
    HWND details_button_ = nullptr;
    HWND ok_button_ = nullptr;
    std::function<SessionInfo()> collect_;
    std::vector<HWND> detail_controls_;
    bool expanded_ = true;
    bool done_ = false;
    rtsc::debug::PendingCommandQueue* commands_ = nullptr;
};

}  // namespace

void* OpenConnectionInfoDialog(
    void* parent, const std::function<rtsc::client::SessionInfo()>& collect,
    rtsc::debug::PendingCommandQueue* commands) {
    ConnInfoDialog* dlg = new ConnInfoDialog();
    if (!dlg->Create(parent, collect)) {
        delete dlg;
        return nullptr;
    }
    dlg->SetCommands(commands);
    dlg->Show();
    return dlg->native_handle();
}

bool PumpConnectionInfoDialog(void* handle) {
    if (handle == nullptr) return false;
    ConnInfoDialog* self = nullptr;
    // The WM_NCCREATE handler stored the instance in GWLP_USERDATA; a valid
    // dialog handle always has it. Read it back through the window so the same
    // lookup the WndProc uses cannot disagree.
    const HWND hwnd = static_cast<HWND>(handle);
    self = reinterpret_cast<ConnInfoDialog*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self == nullptr) return false;
    return self->Pump();
}

void CloseConnectionInfoDialog(void* handle) {
    if (handle == nullptr) return;
    ConnInfoDialog* self = nullptr;
    const HWND hwnd = static_cast<HWND>(handle);
    self = reinterpret_cast<ConnInfoDialog*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self == nullptr) return;
    // The window may already be gone (WM_CLOSE destroyed it): only destroy
    // again while it still exists, then release the instance. The WM_DESTROY
    // handler kills the refresh timer, so no repaint touches self after this.
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    delete self;
}

}  // namespace rtsc::gui

#endif  // _WIN32
