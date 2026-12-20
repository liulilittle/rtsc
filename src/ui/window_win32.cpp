// Win32 window backend for rtsc::ui::Window.
//
// Compiled only on Windows. It owns a top-level window and one 32-bit DIB
// section that mirrors the RGBA Surface: Present() converts RGBA into the BGRA
// the DIB wants and WM_PAINT BitBlt's it. Native messages are translated into
// the normalised InputEvent shape so the protocol layer never sees a Win32
// type.
//
// The window carries the mstsc-style view menu (13 zoom presets, fullscreen,
// smart sizing, connection information, smart card redirection). The same
// items are reachable two ways, exactly like mstsc:
//   * the top menu bar ("查看"), and
//   * the title-bar system menu (right-click on the title bar), which is the
//     real system menu with the standard items plus ours.
// Both are rebuilt/updated from the ViewMenuState the front-end publishes, so
// the tick marks and the "缩放(Z)(N%)" label always reflect the live view.

#include "rtsc/ui/window.h"
#include "rtsc/ui/connection_bar.h"
#include "rtsc/proto/input.h"
#include "rtsc/clipboard/clipboard.h"
#include "rtsc/clipboard/drop_files.h"
#include "window_win32_d2d.h"
#include "connection_bar_glyphs.h"
#include "menu_tick_glyph.h"
#include "win32_frame_theme.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>

#include <dwmapi.h>

#include <cstring>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Attributes and payload values that the Windows 10 SDK before 22000 does not
// define. The numeric contracts are the documented ones; every
// DwmSetWindowAttribute result is ignored, so an older build keeps the
// default frame instead of failing to start.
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
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND 1
#endif

namespace rtsc::ui {
namespace {

constexpr const wchar_t* kClassName = L"RtscWindowClass";

// Upper bound for a single 32-bpp DIB frame (and for the temporary copy made
// when a resize carries the published frame over). 1 GiB keeps the size_t
// arithmetic well inside range while still covering any realistic surface.
constexpr size_t kMaxDibBytes = 1024u * 1024u * 1024u;

// The main window shares the connection dialog's dark palette (connect_dialog_win32.cpp
// kRgbBackground / kRgbField). 0x1E1F24 is RRGGBB, so the COLORREF form is the
// swapped 0x00BBGGRR and the GDI form passes the components in (r, g, b) order.
constexpr uint32_t kRgbBackground = 0x1E1F24;
constexpr COLORREF kCaptionColor =
    RGB((kRgbBackground >> 16) & 0xFF, (kRgbBackground >> 8) & 0xFF,
        kRgbBackground & 0xFF);
constexpr COLORREF kCaptionTextColor = RGB(0xF5, 0xF5, 0xF5);
constexpr COLORREF kBorderColor = RGB(0x2A, 0x2A, 0x2A);

// Per-window pointer, set with SetWindowLongPtr in WM_NCCREATE.
constexpr const char* kProp = "rtsc_window";

// Deferred fullscreen toggle. A popup menu's WM_COMMAND is dispatched while
// TrackPopupMenu is still on the stack; applying SetMenu(nullptr)+WS_POPUP right
// there re-enters the menu/window message machinery and can end on WM_CLOSE.
// The command is instead posted to this self-message and consumed by a later
// PollEvent iteration, well clear of the popup dispatch stack.
constexpr UINT kDeferredFullscreenToggle = WM_APP + 1;

// Menu command ids. These become InputEvent::kUiCommand values and are never
// forwarded to the server. The zoom presets are kMenuZoomBase + index.
enum : UINT {
    kMenuZoomBase = 1001,
    kMenuFullscreen = 1101,
    kMenuSmartSizing = 1102,
    kMenuConnInfo = 1103,
    kMenuSmartCard = 1104,
    kMenuHelp = 1105,
    kMenuSaveScreenshot = 1106,
    kMenuSaveConnectionFile = 1107,
    kMenuWinKey = 1108,
    kMenuDisconnect = 1109,
};

// Labels for the Windows-key routing cycle (mstsc's "Apply Windows key
// combinations" has the same three choices). Index == WinKeyMode value.
const char* const kWinKeyLabels[] = {
    "Windows 键应用到: 本地 (L)",
    "Windows 键应用到: 远程 (R)",
    "Windows 键应用到: 仅全屏 (F)",
};

// UTF-8 (the codebase's string encoding) to UTF-16.
std::wstring ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n) - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

// Index of the (single) submenu item in `menu`, or -1. Used to retitle the
// "缩放(Z)(N%)" entry when the zoom changes.
int FindPopupIndex(HMENU menu) {
    if (menu == nullptr) return -1;
    const int n = GetMenuItemCount(menu);
    for (int i = 0; i < n; ++i) {
        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_SUBMENU;
        if (GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &mii) &&
            mii.hSubMenu != nullptr) {
            return i;
        }
    }
    return -1;
}

// True when the system menu already carries our items (Windows can reset it on
// a maximize/restore, so this is re-checked before every use).
bool HasSystemItems(HMENU menu) {
    if (menu == nullptr) return false;
    MENUITEMINFOW mii{};
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_ID;
    if (!GetMenuItemInfoW(menu, kMenuConnInfo, MF_BYCOMMAND, &mii)) return false;
    return mii.wID == kMenuConnInfo;
}

// The window icon, drawn rather than loaded from a resource.
//
// Without one the title bar and the taskbar show the generic empty square,
// which is the first thing a user sees. A resource .ico would need an RC step
// in the build; three sizes drawn at run time cost a few dozen lines and stay
// sharp at every DPI because Windows picks the closest size from the list.
//
// The mark is a monitor outline with a filled screen: the session is a remote
// desktop, and it reads at 16x16 where any lettering or gradient turns to mud.
// Colours come from the connection bar (foreground #F5F5F5 on #2C2E36) so the
// icon does not look pasted on against the dark frame.
// Paints the window icon mark into a top-down 32-bpp BGRA buffer of size*size
// pixels. Split out from MakeWindowIcon so the geometry can be asserted directly
// instead of through a title-bar screenshot: the mark is what a user sees, and a
// blank or fully transparent buffer is the defect this function must not have.
void PaintWindowIconPixels(uint32_t* px, int size) {
    if (px == nullptr || size <= 0) return;
    for (int i = 0; i < size * size; ++i) px[i] = 0;  // fully transparent

    // Geometry in fractions of `size`, rounded so a 16px icon still has a
    // 1-pixel bezel instead of collapsing to nothing.
    const int bezel = size >= 32 ? 2 : 1;
    const int left = (size * 15) / 100;
    const int right = size - left;
    const int top = (size * 27) / 100;
    const int bottom = (size * 66) / 100;
    const int stand_top = bottom;
    const int stand_bottom = (size * 79) / 100;
    const int stand_half = size / 10;
    const int centre = size / 2;

    auto put = [&](int x, int y, uint32_t rgb, uint8_t a) {
        if (x < 0 || y < 0 || x >= size || y >= size) return;
        uint32_t& d = px[y * size + x];
        if (a == 255) {
            d = rgb | 0xFF000000u;
            return;
        }
        // Source-over. Destination alpha already accounts for what was painted,
        // so this is exact for the semi-transparent edge this icon does not use
        // today but a rounded corner would.
        const uint32_t dst = d;
        const uint32_t da = (dst >> 24) & 0xFF;
        const uint32_t out_a = static_cast<uint32_t>(a) +
                               (da * (255u - a)) / 255u;
        if (out_a == 0) return;
        auto mix = [&](int shift, uint32_t sc) {
            const uint32_t dc_col = (dst >> shift) & 0xFF;
            const uint32_t num = sc * a * 255u + dc_col * da * (255u - a);
            return (num / out_a / 255u) & 0xFF;
        };
        d = (out_a << 24) | (mix(16, (rgb >> 16) & 0xFF) << 16) |
            (mix(8, (rgb >> 8) & 0xFF) << 8) | mix(0, rgb & 0xFF);
    };

    constexpr uint32_t kFrameColour = 0x00D8DCE6;  // light grey bezel
    constexpr uint32_t kScreenColour = 0x006E8CB4;  // muted blue screen
    // Bezel: the outline of the monitor body.
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            const bool edge = x < left + bezel || x >= right - bezel ||
                              y < top + bezel || y >= bottom - bezel;
            if (edge) put(x, y, kFrameColour, 255);
        }
    }
    // Screen fill, inset from the bezel.
    for (int y = top + bezel; y < bottom - bezel; ++y) {
        for (int x = left + bezel; x < right - bezel; ++x) {
            put(x, y, kScreenColour, 255);
        }
    }
    // Stand: a neck and a foot.
    for (int y = stand_top; y < stand_bottom; ++y) {
        for (int x = centre - stand_half / 2; x <= centre + stand_half / 2; ++x) {
            put(x, y, kFrameColour, 255);
        }
    }
    const int foot_h = size >= 32 ? 2 : 1;
    const int foot_half = (size * 22) / 100;
    for (int y = stand_bottom; y < stand_bottom + foot_h; ++y) {
        for (int x = centre - foot_half; x <= centre + foot_half; ++x) {
            put(x, y, kFrameColour, 255);
        }
    }
}

HICON MakeWindowIcon(int size) {
    if (size <= 0) return nullptr;
    const HDC screen = GetDC(nullptr);
    if (screen == nullptr) return nullptr;
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (dc == nullptr) return nullptr;

    // A 32-bpp top-down DIB: the alpha channel is real, so the icon composites
    // over any title-bar colour instead of showing a black box.
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;  // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    const HBITMAP colour = CreateDIBSection(
        dc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr,
        0);
    if (colour == nullptr || bits == nullptr) {
        if (colour != nullptr) DeleteObject(colour);
        DeleteDC(dc);
        return nullptr;
    }
    const HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    const HGDIOBJ old = SelectObject(dc, colour);
    PaintWindowIconPixels(static_cast<uint32_t*>(bits), size);

    SelectObject(dc, old);
    DeleteDC(dc);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = colour;
    ii.hbmMask = mask;
    const HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colour);
    DeleteObject(mask);
    return icon;
}

// Keys whose set-1 scancode is inherently an 0xE0-prefixed (extended) one.
// A real WM_KEY* carries that in lParam bit24, but synthetic / automation
// messages (lParam scancode field 0) do not, and the virtual key still tells us
// the key is extended. VK_LCONTROL/VK_CONTROL are deliberately absent: 0x1D is
// shared with VK_RCONTROL, which is listed.
//
// VK_NUMLOCK is deliberately absent: NumLock is never extended, and Pause (its
// scancode twin 0x45) is handled on its own two-key path. VK_SNAPSHOT is kept
// because PrintScreen's set-1 scancode (0x37) can be 0xE0-prefixed on some
// keyboards, but that classification is UNVERIFIED against a real machine.
bool IsInherentExtendedVirtualKey(uint32_t vk) {
    switch (vk) {
        case VK_RCONTROL:
        case VK_RMENU:
        case VK_LWIN:
        case VK_RWIN:
        case VK_INSERT:
        case VK_DELETE:
        case VK_HOME:
        case VK_END:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_LEFT:
        case VK_UP:
        case VK_RIGHT:
        case VK_DOWN:
        case VK_SNAPSHOT:  // unverified: may be 0xE0 0x37 or plain 0x37
        case VK_DIVIDE:
            return true;
        default:
            return false;
    }
}

// The connection bar's design dimensions are scaled to physical pixels so the
// strip and its buttons stay a usable size; the remote picture itself is NEVER
// scaled (it must remain 1:1). Defined outside the anonymous namespace (below,
// next to ScaleForDpi) so the test suite can assert the scaling directly.

// Per-window DPI with a safe 96 fallback for hosts/SDKs without GetDpiForWindow.
int WindowDpi(HWND hwnd) {
    const UINT dpi = ::GetDpiForWindow(hwnd);
    return dpi > 0 ? static_cast<int>(dpi) : 96;
}

class Win32Window final : public Window {
 public:
    Win32Window(uint16_t width, uint16_t height)
        : surface_(width, height), bar_(DpiScaledBarConfig(96)) {}
    ~Win32Window() override { Destroy(); }

    bool Start(std::string& why) {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Win32Window::WndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        // RegisterClassEx may fail with ERROR_CLASS_ALREADY_EXISTS on the second
        // window; that is fine.
        if (RegisterClassExW(&wc) == 0 &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            why = "RegisterClassEx failed";
            return false;
        }

        // The top menu bar. It is built before the window so AdjustWindowRect
        // accounts for it in the client size.
        BuildMenus();

        // The client rect is the remote surface and MUST stay 1:1 physical
        // pixels: scaling it would resample the exact remote picture. So the
        // initial width/height are NOT passed through ScaleForDpi. Windows
        // sizes the non-client frame (caption/borders/menu) at the window DPI
        // automatically now that the process is per-monitor aware; only our
        // own chrome (the connection bar) is DPI-scaled explicitly.
        RECT r{0, 0, surface_.width(), surface_.height()};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, menu_ != nullptr);
        hwnd_ = CreateWindowExW(0, kClassName, L"RTSC", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                                r.bottom - r.top, nullptr, menu_, inst, this);
        if (hwnd_ == nullptr) {
            why = "CreateWindowEx failed";
            return false;
        }
        // Without an icon the title bar and the taskbar show the generic empty
        // square. Three sizes are installed so the shell picks a crisp one at
        // any DPI instead of scaling a single bitmap.
        big_icon_ = MakeWindowIcon(32);
        small_icon_ = MakeWindowIcon(16);
        if (big_icon_ != nullptr) {
            SendMessageW(hwnd_, WM_SETICON, ICON_BIG,
                         reinterpret_cast<LPARAM>(big_icon_));
        }
        if (small_icon_ != nullptr) {
            SendMessageW(hwnd_, WM_SETICON, ICON_SMALL,
                         reinterpret_cast<LPARAM>(small_icon_));
        }
        if (big_icon_ != nullptr || small_icon_ != nullptr) {
            // WM_SETICON must also reach the class: a window created without
            // WS_EX_APPWINDOW/CAPTION icons gets the class icon for the taskbar
            // button, and only the per-window one for the title bar.
            SetClassLongPtrW(hwnd_, GCLP_HICON,
                             reinterpret_cast<LONG_PTR>(big_icon_));
            SetClassLongPtrW(hwnd_, GCLP_HICONSM,
                             reinterpret_cast<LONG_PTR>(small_icon_));
        }
        // The window now exists: adopt the monitor DPI for our own chrome (the
        // connection bar). The remote surface keeps its 1:1 pixel contract.
        bar_ = ConnectionBar(DpiScaledBarConfig(WindowDpi(hwnd_)));
        ShowWindow(hwnd_, SW_SHOW);
        // The connection dialog is ownerless, so its teardown cannot hand the
        // foreground back to this process. Without this, the session window can
        // stay behind the previous foreground application and the user's first
        // physical click lands there instead of the remote surface. Best-effort:
        // Windows may refuse when the caller is not allowed to steal focus.
        SetForegroundWindow(hwnd_);
        UpdateWindow(hwnd_);
        // The dark title bar, caption text and border match the connection
        // dialog. Every attribute call is best-effort: Windows 10 builds that
        // do not know an attribute keep the default frame.
        ApplyDarkFrame();
        // Observe local clipboard changes (WM_CLIPBOARDUPDATE) so the CLIPRDR
        // channel can push the new clipboard formats to the server.
        AddClipboardFormatListener(hwnd_);
        // Accept dropped files so WM_DROPFILES reaches this window.
        DragAcceptFiles(hwnd_, TRUE);

        // The title-bar system menu is the real one, extended with our items.
        BuildSystemMenu();

        HDC screen = GetDC(nullptr);
        mem_dc_ = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        if (mem_dc_ == nullptr) {
            why = "CreateCompatibleDC failed";
            return false;
        }
        // Batch942-R16: the connection bar's brushes are created once and
        // deleted in Destroy(). They used to be created and deleted on every
        // paint, i.e. two GDI objects per frame for the session's lifetime.
        bar_background_ = CreateSolidBrush(RGB(0x1E, 0x1F, 0x24));
        // The resting plate stays quiet: the glyph is already 12:1 on it, so
        // the control is identifiable without a loud box, and brightening the
        // plate turned the strip into a row of blocks. What was missing is the
        // state change: WCAG requires 3:1 between a control and its hover
        // state, and the bar had no hover state at all.
        //
        // The hover tone has a second job: the glyph is drawn in #EBEBEB on
        // whatever plate is current, so a plate bright enough to satisfy the
        // 3:1 state change can bury the glyph. #8C8C8C did exactly that --
        // 4.27:1 against the resting plate but only 2.82:1 under the glyph,
        // below WCAG 1.4.11's 3:1 for non-text UI: hovering made the icon
        // harder to see than leaving it alone. #828282 is the brightest value
        // that keeps the glyph at or above 3:1 (3.22:1) while still moving
        // 3.74:1 away from the resting plate.
        bar_button_fill_ = CreateSolidBrush(RGB(0x2A, 0x2A, 0x2A));
        bar_button_hover_ = CreateSolidBrush(RGB(0x82, 0x82, 0x82));
        if (bar_background_ == nullptr || bar_button_fill_ == nullptr) {
            why = "CreateSolidBrush failed";
            return false;
        }
        CreateBarFont();
        RecreateBitmap();
        if (front_bitmap_ == nullptr || front_bits_ == nullptr) {
            why = "CreateDIBSection failed";
            return false;
        }
        // The DIB starts zeroed, exactly like the surface it mirrors.
        dib_is_current_ = true;
        // RTSC_RENDER selects the presenter: "d2d" opts into the Direct2D
        // presenter, everything else keeps the GDI DIB. A presenter that
        // cannot start leaves the GDI path in place.
        renderer_ = win32::RendererFromEnvironment();
        if (renderer_ == win32::Renderer::kD2d) {
            auto presenter = std::make_unique<win32::D2dPresenter>();
            if (presenter->Initialize(hwnd_, surface_.width(),
                                      surface_.height())) {
                presenter_ = std::move(presenter);
                // From now on the presenter owns the pixels; the GDI DIB goes
                // stale until a conversion re-establishes it (batch942-A-3).
                dib_is_current_ = false;
            } else {
                renderer_ = win32::Renderer::kGdi;
            }
        }
        if (presenter_ != nullptr) CreateConnectionBarDib();
        return true;
    }

    Surface& surface() override { return surface_; }

    // Records whether the session paints its own pointer. WM_SETCURSOR reads it:
    // clearing the system arrow is only correct while the remote sprite is
    // actually on screen (see HideLocalCursorForHit).
    void SetRemoteCursorDrawn(bool drawn) override {
        remote_cursor_drawn_ = drawn;
    }

    void Resize(uint16_t width, uint16_t height) override {
        if (width == 0 || height == 0) return;
        // Surface clamps at kMaxSurfacePixels (8192x8192 pixels); accepting a
        // larger frame here would make Surface silently collapse to 0x0 while
        // this window carried on with zero-sized DIBs and painted nothing.
        const uint64_t pixels = static_cast<uint64_t>(width) * height;
        if (pixels == 0 || pixels > kMaxSurfacePixels) return;
        if (width == surface_.width() && height == surface_.height()) return;
        surface_ = Surface(width, height);
        // Surface refuses out-of-range dimensions by returning an empty buffer;
        // never hand the presenter a frame the surface did not adopt.
        if (surface_.width() == 0 || surface_.height() == 0) return;
        RecreateBitmap();
        if (presenter_ != nullptr) {
            presenter_->Resize(width, height);
            CreateConnectionBarDib();
        } else {
            // RecreateBitmap carried the published frame into the new DIB, so
            // the GDI DIB is still the current session frame.
            dib_is_current_ = true;
        }
    }

    void SetTitle(const std::string& title) override {
        if (hwnd_ == nullptr) return;
        const std::wstring wide = ToWide(title);
        SetWindowTextW(hwnd_, wide.c_str());
    }

    void SetViewMenuState(const ViewMenuState& state) override {
        view_state_ = state;
        UpdateMenuState();
    }

    void SetClipboardChangeCallback(std::function<void()> callback) override {
        clipboard_callback_ = std::move(callback);
    }

    void SetClipboard(rtsc::clipboard::Clipboard* clipboard) override {
        clipboard_ = clipboard;
    }

    void SetFullscreen(bool on) override {
        if (hwnd_ == nullptr || on == fullscreen_) return;
        if (on) {
            GetWindowRect(hwnd_, &saved_rect_);
            saved_style_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
            // Borderless, menu-less, covering the monitor the window is on.
            SetMenu(hwnd_, nullptr);
            SetWindowLongPtrW(hwnd_, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            RECT area{};
            if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST),
                                &mi) != 0) {
                area = mi.rcMonitor;
            } else {
                SetRect(&area, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                        GetSystemMetrics(SM_CYSCREEN));
            }
            SetWindowPos(hwnd_, HWND_TOP, area.left, area.top,
                         area.right - area.left, area.bottom - area.top,
                         SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
        } else {
            SetWindowLongPtrW(hwnd_, GWL_STYLE, saved_style_);
            if (menu_ != nullptr) {
                SetMenu(hwnd_, menu_);
                DrawMenuBar(hwnd_);
            }
            SetWindowPos(hwnd_, nullptr, saved_rect_.left, saved_rect_.top,
                         saved_rect_.right - saved_rect_.left,
                         saved_rect_.bottom - saved_rect_.top,
                         SWP_FRAMECHANGED | SWP_NOZORDER);
        }
        fullscreen_ = on;
        bar_.SetFullscreen(on, ConnectionBar::Clock::now());
        // The style swap crosses the windowed/fullscreen corner boundary.
        ApplyDarkFrame();
    }

    bool fullscreen() const override { return fullscreen_; }

    // Queue the toggle on a self-message so the SetMenu(nullptr)/WS_POPUP swap
    // happens on a later message-pump iteration, never inside the TrackPopupMenu
    // WM_COMMAND dispatch stack that can otherwise fall through to WM_CLOSE.
    void RequestFullscreenToggle() override {
        if (hwnd_ == nullptr) return;
        PostMessageW(hwnd_, kDeferredFullscreenToggle, 0, 0);
    }

    // Called from PollEvent after the message pump has drained. Returns the
    // number of posted requests accumulated since the last pump and resets the
    // count to zero, so N requests dispatched in one frame produce N toggles;
    // the front-end applies one toggle per returned request and refreshes the
    // shared menu state / view. A plain bool would coalesce two rapid F11s
    // into one toggle and strand the window in fullscreen (D-1).
    int PumpFullscreenToggleRequest() override {
        const int count = fullscreen_toggle_count_;
        fullscreen_toggle_count_ = 0;
        return count;
    }

    // Requests the dark title bar, the dialog's caption and border colours and
    // Windows 11 rounded corners (square while maximized or fullscreen). Every
    // DwmSetWindowAttribute result is ignored on purpose: a build that predates
    // an attribute keeps its default frame, exactly like the connection
    // dialog's ApplyDarkGlass().
    void ApplyDarkFrame() {
        if (hwnd_ == nullptr) return;
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark,
                              sizeof(dark));
        DwmSetWindowAttribute(hwnd_, DWMWA_CAPTION_COLOR, &kCaptionColor,
                              sizeof(kCaptionColor));
        DwmSetWindowAttribute(hwnd_, DWMWA_TEXT_COLOR, &kCaptionTextColor,
                              sizeof(kCaptionTextColor));
        DwmSetWindowAttribute(hwnd_, DWMWA_BORDER_COLOR, &kBorderColor,
                              sizeof(kBorderColor));
        // IsZoomed is the maximized state; fullscreen_ is the borderless
        // fullscreen the View menu toggles. Either one owns the monitor edge.
        const int corner = UseRoundedCorners(IsZoomed(hwnd_) != 0, fullscreen_)
                               ? DWMWCP_ROUND
                               : DWMWCP_DONOTROUND;
        DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner,
                              sizeof(corner));
    }

    bool connection_bar_visible() const override { return bar_.visible(); }

    void SetWinKeyMode(WinKeyMode mode) override { win_key_mode_ = mode; }
    WinKeyMode win_key_mode() const override { return win_key_mode_; }

    void* native_handle() const override {
        return reinterpret_cast<void*>(hwnd_);
    }

    void Present() override {
        PresentRect(0, 0, surface_.width(), surface_.height());
        EndFrame();
    }

    // batch942-V2: the Direct2D target waits for the display refresh inside
    // EndDraw, and the render loop stages one PresentRect per dirty region (up
    // to eight). Presenting per region would wait eight refreshes for a single
    // frame, so the D2D upload is staged in PresentRect and the one present of
    // the frame happens here. The GDI path already presented inside
    // PresentRect (it only invalidates), so it has nothing to flush.
    void EndFrame() override {
        if (presenter_ == nullptr) return;
        if (presenter_->Draw()) return;
        // A failed present drops the presenter; this frame is finished on the
        // GDI DIB, which must be rebuilt first because it was not maintained
        // while the presenter owned the pixels.
        presenter_.reset();
        ConvertWholeSurfaceToDib();
        RECT full{};
        full.left = 0;
        full.top = 0;
        full.right = static_cast<LONG>(dib_width_);
        full.bottom = static_cast<LONG>(dib_height_);
        SelectObject(mem_dc_, front_bitmap_);
        InvalidateRect(hwnd_, &full, FALSE);
    }

    void PresentRect(int x, int y, int w, int h) override {
        if (hwnd_ == nullptr || front_bits_ == nullptr) return;
        // Clip to the DIB, not to the surface. RecreateBitmap() can fail
        // (huge size, allocation failure) and returns without publishing a new
        // bitmap, while Resize() has already assigned the larger surface_.
        // Clipping against surface_ would then write past the end of the old,
        // smaller published buffer.
        const int dib_w = static_cast<int>(dib_width_);
        const int dib_h = static_cast<int>(dib_height_);
        const int x0 = x > 0 ? x : 0;
        const int y0 = y > 0 ? y : 0;
        const int x1 = (x + w) < dib_w ? (x + w) : dib_w;
        const int y1 = (y + h) < dib_h ? (y + h) : dib_h;
        if (x0 >= x1 || y0 >= y1) return;

        if (presenter_ != nullptr) {
            // The Direct2D presenter uploads the dirty span into its persistent
            // bitmap; the frame is presented once in EndFrame. A failure
            // (including an unrecoverable device loss) drops the presenter for
            // the rest of the session; this frame is then finished by the GDI
            // DIB below.
            if (presenter_->Present(surface_, x0, y0, x1 - x0, y1 - y0)) {
                return;
            }
            presenter_.reset();
            // The GDI DIB was not maintained while the presenter owned the
            // pixels, so the fallback rebuilds the WHOLE surface, not just this
            // frame's dirty span; otherwise the window shows the bytes
            // RecreateBitmap() left there (typically black).
            ConvertWholeSurfaceToDib();
            RECT full{};
            full.left = 0;
            full.top = 0;
            full.right = dib_w;
            full.bottom = dib_h;
            SelectObject(mem_dc_, front_bitmap_);
            InvalidateRect(hwnd_, &full, FALSE);
            ++present_count_;
            return;
        }

        // Surface is RGBA; the DIB wants BGRA. RgbaToBgra swaps bytes 0 and 2
        // of each pixel (SSSE3 pshufb where the CPU has it, a 64-bit
        // mask-and-shift pair otherwise) so a full-screen 1280x1024 conversion
        // measures ~0.13-0.15 ms on the SSSE3 path and ~0.35 ms on the
        // fallback, against ~0.9-1.2 ms for the old per-byte loop.
        // Batch942-A-1: convert straight into the DIB WM_PAINT blits. Only the
        // dirty rows are converted (the DIB is top-down, so row `y` starts at
        // y * width), but every previously published row is already in this
        // same buffer, so a WM_PAINT covering an older region always reads a
        // complete frame. There is no front/back swap: with the old swap the
        // buffer WM_PAINT read alternated between two generations and any
        // repaint wider than the last dirty span rolled earlier frames back to
        // the background (probe P2/P3/P5). PresentRect never pumps messages, so
        // no paint can observe a half-converted row.
        //
        // batch966: the destination stride is the published DIB's, the SOURCE
        // stride is the live surface's. The two differ whenever RecreateBitmap()
        // failed after Resize() already adopted a new surface size: the DIB then
        // keeps its old geometry while surface_ is the new one. Using the DIB
        // width for both skewed every source row (a grown surface read rows at
        // the old pitch, a shrunken one read past the end of its buffer).
        const size_t dst_row_bytes = static_cast<size_t>(dib_w) * 4;
        const size_t src_row_bytes =
            static_cast<size_t>(surface_.width()) * 4;
        for (int row = y0; row < y1; ++row) {
            RgbaToBgra(static_cast<uint8_t*>(front_bits_) +
                           static_cast<size_t>(row) * dst_row_bytes +
                           static_cast<size_t>(x0) * 4,
                       surface_.data() +
                           static_cast<size_t>(row) * src_row_bytes +
                           static_cast<size_t>(x0) * 4,
                       static_cast<size_t>(x1 - x0));
        }
        dib_is_current_ = true;
        RECT r{};
        r.left = x0;
        r.top = y0;
        r.right = x1;
        r.bottom = y1;
        // The DC must hold the published bitmap before the paint it is about
        // to request reads it.
        SelectObject(mem_dc_, front_bitmap_);
        InvalidateRect(hwnd_, &r, FALSE);
        // No UpdateWindow here: it sends WM_PAINT synchronously and waits for
        // it, which blocks the render loop on every frame (D20). The window's
        // own message pump paints the invalidated region on the next iteration.
        ++present_count_;
    }

    bool PollEvent(InputEvent& out) override {
        MSG msg;
        while (PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                closed_ = true;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        // The connection bar's auto-hide runs on the poll cycle, which the
        // render loop drives. Repaint the strip when visibility changed. The
        // pointer position travels with the tick: a still pointer emits no
        // WM_MOUSEMOVE, and without it the bar hid under a cursor resting on
        // one of its buttons.
        const bool was_visible = bar_.visible();
        bar_.Tick(have_mouse_pos_ ? last_mouse_x_ : -1,
                  have_mouse_pos_ ? last_mouse_y_ : -1, surface_.width(),
                  ConnectionBar::Clock::now());
        if (was_visible != bar_.visible()) {
            // A hidden bar has no button under the pointer; keeping the last
            // hovered slot would light a button the moment the bar returned.
            bar_hover_button_ = ConnectionBarButton::kNone;
            InvalidateBar();
        }
        if (events_.empty()) return false;
        out = events_.front();
        events_.pop_front();
        return true;
    }

    void Close() override {
        ReleaseHeldKeys();
        ReleaseHeldButtons();
        fullscreen_toggle_count_ = 0;
        if (hwnd_ != nullptr) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        closed_ = true;
    }
    bool closed() const override { return closed_; }
    const char* backend_name() const override { return "win32"; }
    void PushEventForTest(const InputEvent& event) override {
        events_.push_back(event);
    }

    // Called from the static WndProc. Returns true when the message is fully
    // handled, so WndProc must not also call DefWindowProc for it.
    bool OnNativeMessage(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case kDeferredFullscreenToggle:
                ++fullscreen_toggle_count_;
                return true;
            case WM_MEASUREITEM:
                MeasureOwnedItem(hwnd_,
                                 reinterpret_cast<MEASUREITEMSTRUCT*>(lp));
                return true;
            case WM_DRAWITEM:
                DrawOwnedItem(hwnd_,
                              reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
                return true;
            case WM_CLOSE:
                // Attribution log: a fullscreen menu click that exits the
                // process leaves no dump (graceful PostQuitMessage). Print the
                // message source and window state so a real click can be
                // correlated with a console capture. Kept in all builds: one
                // line per window close, negligible cost.
                std::printf("win32: WM_CLOSE hwnd=%p wp=%llu lp=%lld "
                            "fullscreen=%d bar_visible=%d\n",
                            reinterpret_cast<void*>(hwnd_),
                            static_cast<unsigned long long>(wp),
                            static_cast<long long>(lp), fullscreen_ ? 1 : 0,
                            bar_.visible() ? 1 : 0);
                ReleaseHeldKeys();
                ReleaseHeldButtons();
                fullscreen_toggle_count_ = 0;
                closed_ = true;
                // DefWindowProc below destroys the window; drop the handle now
                // so the destructor's Destroy() does not re-issue
                // RemoveClipboardFormatListener/DestroyWindow on the destroyed
                // HWND (the WndProc continues with its own `hwnd` parameter).
                hwnd_ = nullptr;
                PostQuitMessage(0);
                return false;  // DefWindowProc destroys the window
            case WM_KILLFOCUS:
                ReleaseHeldKeys();
                ReleaseHeldButtons();
                return false;
            case WM_ACTIVATE:
                // WA_INACTIVE is the observable focus-loss path for backends
                // that get WM_ACTIVATE without a WM_KILLFOCUS. Both the held
                // keys and the held mouse buttons are released so the remote
                // does not keep them latched.
                if (LOWORD(wp) == WA_INACTIVE) {
                    ReleaseHeldKeys();
                    ReleaseHeldButtons();
                }
                return false;
            case WM_DPICHANGED: {
                // The window moved to a monitor with a different DPI. Rescale
                // only our own chrome (connection bar); the remote picture
                // stays 1:1. The suggested rect is Windows' own resized window
                // box, which keeps the frame legible at the new DPI.
                const int new_dpi = LOWORD(wp);
                const bool was_fullscreen = fullscreen_;
                const bool was_pinned = bar_.pinned();
                bar_ = ConnectionBar(DpiScaledBarConfig(new_dpi));
                // Batch942-U6: the glyph font follows the same DPI-scaled bar
                // geometry, so a monitor change must rebuild it too.
                CreateBarFont();
                // Reassemble the state the new object lost: the DPI change must
                // not drop the pin preference or leave the bar unaware that the
                // window is still fullscreen (else the top-edge reveal never
                // fires again).
                if (was_pinned) {
                    bar_.SetPinned(true, ConnectionBar::Clock::now());
                }
                if (was_fullscreen) {
                    bar_.SetFullscreen(true, ConnectionBar::Clock::now());
                }
                const RECT* suggested = reinterpret_cast<const RECT*>(lp);
                if (suggested != nullptr) {
                    SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                                 suggested->right - suggested->left,
                                 suggested->bottom - suggested->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                if (presenter_ != nullptr) CreateConnectionBarDib();
                InvalidateBar();
                return false;
            }
            case WM_SIZE: {
                const int w = LOWORD(lp);
                const int h = HIWORD(lp);
                if (w > 0 && h > 0) {
                    Resize(static_cast<uint16_t>(w), static_cast<uint16_t>(h));
                }
                // A maximize/restore can keep the client size, so WM_SIZE alone
                // is not enough; this covers the common transition and
                // WM_WINDOWPOSCHANGED covers the rest.
                ApplyDarkFrame();
                return false;
            }
            case WM_WINDOWPOSCHANGED: {
                // Fires for every maximize/restore/fullscreen transition,
                // including the ones that leave WM_SIZE without a size change.
                ApplyDarkFrame();
                return false;
            }
            case WM_SETCURSOR: {
                // The remote pointer is part of the composited surface, so the
                // system arrow would draw a second pointer over it. Over the
                // remote picture the cursor is cleared; the non-client frame
                // and our own connection-bar strip keep the class arrow.
                POINT pt{};
                bool over_bar = false;
                if (bar_.visible() && GetCursorPos(&pt) &&
                    ScreenToClient(hwnd_, &pt)) {
                    const int w = surface_.width();
                    over_bar = pt.x >= 0 && pt.x < w && pt.y >= 0 &&
                               pt.y < bar_.height();
                }
                if (HideLocalCursorForHit(LOWORD(lp), over_bar,
                                           remote_cursor_drawn_)) {
                    SetCursor(nullptr);
                    return true;
                }
                return false;
            }
            case WM_CONTEXTMENU: {
                // Right-click on the title bar (any non-client area) opens the
                // system menu with our items; a client-area right-click keeps
                // the default behaviour.
                POINT pt{};
                BOOL have_pt = FALSE;
                if (lp == -1) {
                    // lParam == -1 means "no position": use the cursor.
                    have_pt = GetCursorPos(&pt);
                } else {
                    pt.x = GET_X_LPARAM(lp);
                    pt.y = GET_Y_LPARAM(lp);
                    have_pt = TRUE;
                }
                if (!have_pt) return false;
                const LRESULT hit =
                    SendMessageW(hwnd_, WM_NCHITTEST, 0,
                                 static_cast<LPARAM>(MAKELONG(
                                     static_cast<SHORT>(pt.x),
                                     static_cast<SHORT>(pt.y))));
                if (hit == HTCLIENT) return false;
                BuildSystemMenu();
                if (sys_menu_ != nullptr) {
                    TrackPopupMenuEx(sys_menu_,
                                     TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x,
                                     pt.y, hwnd_, nullptr);
                }
                return true;
            }
            case WM_COMMAND:
            case WM_SYSCOMMAND: {
                const UINT raw = static_cast<UINT>(wp);
                if (HandleCommand(raw)) return true;
                if (msg == WM_SYSCOMMAND && HandleCommand(raw & 0xFFF0)) {
                    return true;
                }
                return false;  // SC_* goes to DefWindowProc
            }
            case WM_KEYDOWN:
            case WM_KEYUP:
            case WM_SYSKEYDOWN:
            case WM_SYSKEYUP: {
                // The fast-path keyboard event carries the set-1 scancode
                // ([MS-RDPBCGR] 2.2.8.1.2.2), never the virtual-key code; see
                // TranslateWin32KeyMessage for the AltGr handling.
                const uint32_t vk = static_cast<uint32_t>(wp);
                // Pause/Break is the CTRL(EXTENDED1)+NUMLOCK sequence, never a
                // bare 0x45 (that is NumLock's scancode). Raise the UI command
                // once per press; the front-end sends EncodePauseKey().
                if (vk == VK_PAUSE) {
                    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
                        if (!pause_down_) {
                            pause_down_ = true;
                            PushCommand(kCmdSendPause);
                        }
                    } else {
                        pause_down_ = false;
                    }
                    return true;
                }
                // ESC while fullscreen returns to windowed. The menu is
                // removed in fullscreen, so the connection-bar restore button
                // and this key are the only exit paths. The key is consumed
                // locally: the remote never sees the ESC that ended our own
                // fullscreen transition.
                if (vk == VK_ESCAPE && fullscreen_ &&
                    (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)) {
                    PushCommand(kCmdToggleFullscreen);
                    return true;
                }
                // F11 is the mstsc fullscreen toggle. It must never reach the
                // remote (the remote would see a bare F11 keypress), so it is
                // consumed and raised as the same command the View menu item
                // and the restore button use. Both directions work: F11 enters
                // windowed fullscreen and leaves it again.
                if (vk == VK_F11 &&
                    (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)) {
                    PushCommand(kCmdToggleFullscreen);
                    return true;
                }
                // Alt+Tab (and Alt+Shift+Tab) follows the same policy as the
                // Windows key: kLocal and windowed kFullscreenOnly leave the
                // chord to the local shell (returning false lets DefWindowProc
                // run the local task switch); kRemote and fullscreen
                // kFullscreenOnly forward it to the remote.
                const bool alt_tab =
                    vk == VK_TAB && ((lp & (1LL << 29)) != 0);
                if (alt_tab && !ForwardWinKey(win_key_mode_, fullscreen_)) {
                    return false;
                }
                // Toggle keys change the keyboard LED state on key-down only.
                // The server must be told the new state with a sync event so
                // its own NumLock/CapsLock tracking matches the client's.
                if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
                    uint8_t toggle = 0;
                    if (vk == VK_NUMLOCK) toggle |= proto::kSyncNumLock;
                    if (vk == VK_CAPITAL) toggle |= proto::kSyncCapsLock;
                    if (vk == VK_SCROLL) toggle |= proto::kSyncScrollLock;
                    if (toggle != 0) {
                        InputEvent e;
                        e.kind = InputEvent::Kind::kSync;
                        e.sync_flags = toggle;
                        events_.push_back(e);
                    }
                }
                // kLocal keeps the Windows key for the local shell. Return
                // false so DefWindowProc still sees the message; it is never
                // forwarded to the remote. kFullscreenOnly forwards only while
                // the window is fullscreen (mstsc "Apply Windows key
                // combinations: only when using the full screen").
                const bool win_key = vk == VK_LWIN || vk == VK_RWIN;
                if (win_key && !ForwardWinKey(win_key_mode_, fullscreen_)) {
                    return false;
                }
                const KeyTranslation key = TranslateWin32KeyMessage(
                    static_cast<uint32_t>(msg), vk,
                    static_cast<uint32_t>(lp), nullptr, win_key_mode_,
                    fullscreen_);
                switch (key_state_.Process(key)) {
                    case Win32KeyAction::kForward: {
                        InputEvent e;
                        e.kind = InputEvent::Kind::kKey;
                        e.scancode = key.scancode;
                        e.key_release = key.release;
                        e.key_extended = key.extended;
                        events_.push_back(e);
                        break;
                    }
                    case Win32KeyAction::kSendCtrlAltDel:
                        PushCommand(kCmdSendCtrlAltDel);
                        break;
                    case Win32KeyAction::kIgnore:
                        break;
                }
                // Alt+F4 stays local: TranslateWin32KeyMessage never forwards
                // it, and returning false lets DefWindowProc turn the message
                // into WM_CLOSE, exactly like mstsc. Every other system key
                // (right Alt, Alt+Space, Alt+<key>) is consumed here after
                // being forwarded so the local menu bar does not also react.
                const bool alt_f4 = vk == VK_F4 && ((lp & (1LL << 29)) != 0);
                return !alt_f4;
            }
            case WM_MOUSELEAVE: {
                // The pointer left the client area, so the position the window
                // remembers describes nothing (batch973). Leaving through the
                // top edge put that coordinate inside the strip, and the bar's
                // Tick treated it as a resting pointer for the rest of the
                // session: the auto-hide timer never expired and the strip sat
                // on top of the remote picture. A lit hover slot must go too --
                // the render loop only repaints the strip when this state
                // changes, so leaving it set would keep a button highlighted
                // with no pointer over it.
                have_mouse_pos_ = false;
                if (bar_hover_button_ != ConnectionBarButton::kNone) {
                    bar_hover_button_ = ConnectionBarButton::kNone;
                    if (bar_.visible()) InvalidateBar();
                }
                return true;
            }
            case WM_MOUSEMOVE: {
                const int mx = GET_X_LPARAM(lp);
                const int my = GET_Y_LPARAM(lp);
                last_mouse_x_ = mx;
                last_mouse_y_ = my;
                have_mouse_pos_ = true;
                // Ask for the leave notification (batch973). Windows sends
                // WM_MOUSELEAVE only after the window requests it, and the
                // request is consumed by the first leave, so it is re-armed on
                // every move. Without it the remembered position outlived the
                // pointer: leaving through the TOP edge -- the reveal gesture --
                // left a coordinate inside the strip, and Tick read that as "the
                // pointer is resting on the bar" forever, refreshing the
                // auto-hide timer on every poll so the strip never hid.
                TRACKMOUSEEVENT tracking{};
                tracking.cbSize = sizeof(tracking);
                tracking.dwFlags = TME_LEAVE;
                tracking.hwndTrack = hwnd_;
                TrackMouseEvent(&tracking);
                // The fullscreen connection bar reveals at the top edge and
                // keeps itself up while the pointer is over it. A pointer over
                // the bar is not forwarded to the remote desktop: it is our
                // overlay, not part of the remote surface.
                const bool bar_was_visible = bar_.visible();
                bar_.OnMouseMove(mx, my, ConnectionBar::Clock::now());
                // batch963: the reveal itself changes the strip's pixels. The
                // pointer reaching the top edge makes the bar visible, and the
                // strip must be painted over the remote picture that is on
                // screen right now. The hover comparison below cannot see it:
                // a pointer over blank strip is kNone before and after, so the
                // bar became visible while nothing asked for a repaint.
                if (!bar_was_visible && bar_.visible()) {
                    bar_hover_button_ = ConnectionBarButton::kNone;
                    InvalidateBar();
                }
                // While a button this window forwarded is held, the pointer
                // belongs to the remote: SetCapture keeps delivering the moves
                // here, and swallowing the ones that cross the strip froze a
                // remote window being dragged towards the top edge (it stopped
                // following the pointer, then jumped when the release arrived
                // at a strip coordinate).
                const bool remote_drag = held_buttons_ != 0;
                // batch972: a press the strip consumed owns the moves too. The
                // server never saw that down, so forwarding a move for it would
                // move the remote pointer as a side effect of pressing our own
                // chrome.
                if (bar_held_buttons_ != 0) return true;
                // Only a change of the hovered button changes the strip's
                // pixels. Repainting the whole strip on every move made a drag
                // inside the remote picture (which streams mouse moves at the
                // input rate) re-fill the strip dozens of times per second on
                // top of the drag's own updates -- visible flicker.
                if (!remote_drag && bar_.visible() && my >= 0 &&
                    my < bar_.height()) {
                    const ConnectionBarButton hovered =
                        bar_.HitTest(mx, my, surface_.width());
                    if (hovered != bar_hover_button_) {
                        bar_hover_button_ = hovered;
                        InvalidateBar();
                    }
                    return true;
                }
                if (bar_hover_button_ != ConnectionBarButton::kNone) {
                    bar_hover_button_ = ConnectionBarButton::kNone;
                    if (bar_.visible()) InvalidateBar();
                }

                InputEvent e;
                e.kind = InputEvent::Kind::kMouseMove;
                // lParam position is signed 16-bit; at the left/upper screen
                // edge it can go negative and LOWORD/HIWORD wrap it to ~65535.
                e.x = static_cast<uint16_t>(mx < 0 ? 0 : mx);
                e.y = static_cast<uint16_t>(my < 0 ? 0 : my);
                events_.push_back(e);
                return true;
            }
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_XBUTTONDOWN:
            case WM_XBUTTONUP: {
                // Same signed-position handling as WM_MOUSEMOVE.
                const int bx = GET_X_LPARAM(lp);
                const int by = GET_Y_LPARAM(lp);
                last_mouse_x_ = bx;
                last_mouse_y_ = by;
                have_mouse_pos_ = true;
                // Button number and direction are needed before the bar
                // branches: the forwarded-release test below keys off both.
                uint8_t button = 0;
                if (msg == WM_XBUTTONDOWN || msg == WM_XBUTTONUP) {
                    // GET_XBUTTON_WPARAM is 1 for X1 and 2 for X2.
                    button = static_cast<uint8_t>(3 + GET_XBUTTON_WPARAM(wp));
                } else {
                    button = (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP)
                                 ? 1
                                 : (msg == WM_RBUTTONDOWN ||
                                    msg == WM_RBUTTONUP)
                                       ? 2
                                       : 3;
                }
                const bool down = (msg == WM_LBUTTONDOWN ||
                                   msg == WM_RBUTTONDOWN ||
                                   msg == WM_MBUTTONDOWN ||
                                   msg == WM_XBUTTONDOWN);
                // A click on the fullscreen connection bar belongs to the
                // overlay: run its button action and never forward it. A
                // RELEASE of a button this window already forwarded does not:
                // the remote saw the press and must see the release, or its
                // window keeps the button latched and the drag never ends. The
                // press that is still held says it started in the picture, not
                // on the strip.
                const uint32_t bit = 1u << button;
                const bool release_of_forwarded =
                    !down && (held_buttons_ & bit) != 0;
                // batch972: the strip swallowed the PRESS, so it owns the whole
                // gesture. The press is not in held_buttons_ (the server never
                // saw it), so without this mask a release that lands back in the
                // picture -- press the bar, slide off it, let go over the remote
                // desktop -- was forwarded as a button-up whose button-down the
                // server never received. That unbalances its button state and
                // cancels whatever drag it thought was live.
                const bool release_of_bar_press =
                    !down && (bar_held_buttons_ & bit) != 0;
                if (release_of_bar_press) {
                    bar_held_buttons_ &= ~bit;
                    if (held_buttons_ == 0 && bar_held_buttons_ == 0) {
                        ReleaseCapture();
                    }
                    return true;
                }
                if (!release_of_forwarded && bar_.visible() && by >= 0 &&
                    by < bar_.height()) {
                    // Capture the gesture while the strip owns it: without it a
                    // release outside the client area never arrives, the mask
                    // below would stay set, and the next genuine press in the
                    // picture would have its release swallowed instead.
                    if (down) {
                        if (held_buttons_ == 0 && bar_held_buttons_ == 0) {
                            SetCapture(hwnd_);
                        }
                        bar_held_buttons_ |= bit;
                    } else {
                        bar_held_buttons_ &= ~bit;
                        if (held_buttons_ == 0 && bar_held_buttons_ == 0) {
                            ReleaseCapture();
                        }
                    }
                    if (msg == WM_LBUTTONDOWN) {
                        const ConnectionBarButton hit =
                            bar_.HitTest(bx, by, surface_.width());
                        switch (hit) {
                            case ConnectionBarButton::kPin:
                                bar_.SetPinned(!bar_.pinned(),
                                               ConnectionBar::Clock::now());
                                // The pin icon (◎/○) is drawn from
                                // bar_.pinned(); without a repaint the button
                                // keeps showing the pre-click state until the
                                // next frame or pointer move.
                                InvalidateBar();
                                break;
                            case ConnectionBarButton::kRestore:
                                // Return to windowed: the connection bar owns
                                // the only exit path while fullscreen (the menu
                                // is hidden), so the restore button re-raises
                                // the same command the menu item would.
                                PushCommand(kCmdToggleFullscreen);
                                break;
                            case ConnectionBarButton::kMinimize:
                                ShowWindow(hwnd_, SW_MINIMIZE);
                                break;
                            case ConnectionBarButton::kClose:
                                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                                break;
                            case ConnectionBarButton::kNone:
                                // Clicking the bar background only restarts
                                // the auto-hide timer.
                                bar_.OnActivity(ConnectionBar::Clock::now());
                                break;
                        }
                    }
                    return true;
                }
                InputEvent e;
                e.kind = InputEvent::Kind::kMouseButton;
                e.x = static_cast<uint16_t>(bx < 0 ? 0 : bx);
                e.y = static_cast<uint16_t>(by < 0 ? 0 : by);
                e.button = button;
                e.button_down = down;
                // Track the held buttons in a bitmask and derive the capture
                // lifetime from it: the first press installs SetCapture so a
                // drag that leaves the window still delivers the release, and
                // the last release drops it. A release that is lost (capture
                // stolen, see WM_CAPTURECHANGED) never strands the counter: the
                // mask is cleared and the missing up synthesised there.
                if (down) {
                    if (held_buttons_ == 0) SetCapture(hwnd_);
                    held_buttons_ |= bit;
                } else {
                    held_buttons_ &= ~bit;
                    if (held_buttons_ == 0) ReleaseCapture();
                }
                events_.push_back(e);
                return true;
            }
            case WM_CAPTURECHANGED: {
                // The window lost the mouse capture (it was stolen by another
                // window, or released earlier). Any button that is still held
                // has lost its natural release message, so synthesise the ups
                // and clear the set; the next press re-arms SetCapture. A
                // normal ReleaseCapture at the last real up already cleared the
                // mask, so nothing is emitted here in the common case.
                ReleaseHeldButtons();
                return false;  // DefWindowProc keeps the bookkeeping
            }
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL: {
                // Sub-notch mice report deltas of a fraction of WHEEL_DELTA
                // (120); the old integer division truncated 40/120 to 0 and
                // silently dropped the scroll. The raw delta is accumulated per
                // axis and an event is emitted only whenever a whole notch
                // crosses, carrying the sign; a delta that does not reach a
                // notch produces no event at all.
                const int raw_delta = GET_WHEEL_DELTA_WPARAM(wp);
                int& accum =
                    (msg == WM_MOUSEHWHEEL) ? wheel_accum_h_ : wheel_accum_v_;
                accum += raw_delta;
                const int steps = accum / WHEEL_DELTA;
                if (steps == 0) return true;
                accum -= steps * WHEEL_DELTA;
                InputEvent e;
                e.kind = InputEvent::Kind::kMouseWheel;
                const int16_t capped =
                    static_cast<int16_t>(steps > 32767 ? 32767
                                          : steps < -32768 ? -32768 : steps);
                e.wheel_delta = capped;
                e.horizontal = (msg == WM_MOUSEHWHEEL);
                // The pointer position has to travel with the wheel event: the
                // remote decides where to scroll from it. WM_MOUSEWHEEL carries
                // *screen* coordinates in lParam, unlike the other mouse
                // messages (reading them from wParam always yielded (0,0)).
                POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                if (::ScreenToClient(hwnd_, &pt)) {
                    e.x = static_cast<uint16_t>(pt.x < 0 ? 0 : pt.x);
                    e.y = static_cast<uint16_t>(pt.y < 0 ? 0 : pt.y);
                    last_mouse_x_ = pt.x;
                    last_mouse_y_ = pt.y;
                    have_mouse_pos_ = true;
                }
                events_.push_back(e);
                return true;
            }
            case WM_CLIPBOARDUPDATE: {
                if (clipboard_callback_) clipboard_callback_();
                return true;
            }
            case WM_DROPFILES: {
                // A local drag-and-drop arrived: serialize the dropped file list
                // as CF_HDROP bytes, publish them to the local clipboard, then
                // raise the clipboard-change callback so cliprdr advertises the
                // file-list format to the remote session. The CF_HDROP handle is
                // owned by the clipboard once SetClipboardData succeeds; we must
                // not GlobalFree it. DragFinish releases the HDROP itself.
                const HDROP drop = reinterpret_cast<HDROP>(wp);
                const UINT count =
                    DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
                std::vector<std::u16string> paths;
                paths.reserve(static_cast<size_t>(count));
                for (UINT i = 0; i < count; ++i) {
                    const int n = DragQueryFileW(drop, i, nullptr, 0);
                    if (n <= 0) continue;
                    std::wstring wide(static_cast<size_t>(n), L'\0');
                    const int got =
                        DragQueryFileW(drop, i, &wide[0],
                                       static_cast<UINT>(wide.size() + 1));
                    if (got <= 0) continue;
                    wide.resize(static_cast<size_t>(got));
                    paths.emplace_back(wide.begin(), wide.end());
                }
                const std::vector<uint8_t> hdrop = rtsc::clipboard::MakeHdropBytes(paths);
                bool wrote = false;
                if (!hdrop.empty()) {
                    if (clipboard_ != nullptr) {
                        wrote = clipboard_->write(rtsc::clipboard::kCfHdrop, hdrop);
                    }
                    if (wrote) {
                        if (clipboard_callback_) clipboard_callback_();
                    } else {
                        // Another process can hold the clipboard open, and
                        // GlobalAlloc/SetClipboardData can both fail. Nothing
                        // was published, so the remote side will never see the
                        // drop; without this box the drag looked like it worked.
                        MessageBoxW(
                            hwnd_,
                            L"RTSC: the dropped files could not be shared with "
                            L"the session. Another application may be holding "
                            L"the clipboard open, or the clipboard rejected the "
                            L"write. Try the drag again.",
                            L"RTSC: file drop not shared",
                            MB_OK | MB_ICONWARNING);
                    }
                }
                DragFinish(drop);
                return true;
            }
            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd_, &ps);
                // Batch942-A-4: a failing Repaint must not leave this message
                // unpainted. The presenter is dropped and the same WM_PAINT
                // finishes on the GDI DIB instead of waiting for the next one
                // (the old `else if` never ran after a failure).
                bool painted = false;
                if (presenter_ != nullptr) {
                    // batch942-V4: stage the picture only. Repaint() would
                    // present, and this arm presents once at the end (after the
                    // bar overlay is staged), so using it here waited twice for
                    // the display refresh per WM_PAINT.
                    painted = presenter_->RepaintStaged(surface_);
                    if (!painted) presenter_.reset();
                }
                if (!painted && mem_dc_ != nullptr) {
                    // The DIB is only maintained by the GDI path. If the
                    // presenter owned the pixels, rebuild the complete frame
                    // first so this fallback shows the current session, not
                    // the bytes left at creation time.
                    if (!dib_is_current_) ConvertWholeSurfaceToDib();
                    // Paint only the update region Windows computed for this
                    // message. The DIB is a complete frame, so a partial
                    // invalidation can be answered with a matching
                    // sub-rectangle of it; blitting all of it for a
                    // caret-sized update was the remaining flicker source.
                    // An empty update region (some messages carry one) falls
                    // back to the whole surface.
                    RECT rc = ps.rcPaint;
                    if (rc.right <= rc.left || rc.bottom <= rc.top) {
                        rc.left = 0;
                        rc.top = 0;
                        rc.right = surface_.width();
                        rc.bottom = surface_.height();
                    }
                    // Re-select the published bitmap before reading it (the
                    // DC may hold whatever RecreateBitmap last left there).
                    SelectObject(mem_dc_, front_bitmap_);
                    BitBlt(dc, rc.left, rc.top, rc.right - rc.left,
                           rc.bottom - rc.top, mem_dc_, rc.left, rc.top,
                           SRCCOPY);
                }
                if (presenter_ != nullptr) {
                    // batch942-V3: stage the bar overlay into the same frame,
                    // then present exactly once for this WM_PAINT. Repaint()
                    // above staged the picture into the persistent bitmap; the
                    // bar only stages the overlay. Presenting once here is what
                    // keeps a bar animation from paying one refresh wait for
                    // the picture and another for the strip.
                    const bool repaint_ok = painted;
                    PaintConnectionBarToDib();
                    if (!presenter_->Draw()) {
                        presenter_.reset();
                        ConvertWholeSurfaceToDib();
                        RECT full{};
                        full.left = 0;
                        full.top = 0;
                        full.right = static_cast<LONG>(dib_width_);
                        full.bottom = static_cast<LONG>(dib_height_);
                        SelectObject(mem_dc_, front_bitmap_);
                        InvalidateRect(hwnd_, &full, FALSE);
                    }
                    (void)repaint_ok;
                } else {
                    PaintConnectionBar(dc);
                }
                EndPaint(hwnd_, &ps);
                return false;
            }
            default:
                return false;
        }
    }

    size_t present_count() const { return present_count_; }

 private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Win32Window* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<Win32Window*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<Win32Window*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self != nullptr && self->OnNativeMessage(msg, wp, lp)) {
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // The 13 zoom presets, with the current one ticked.
    HMENU BuildZoomPopup() {
        HMENU z = CreatePopupMenu();
        if (z == nullptr) return nullptr;
        for (int i = 0; i < kZoomPresetCount; ++i) {
            zoom_preset_items_.push_back(AppendOwnedItem(
                z, kMenuZoomBase + static_cast<UINT>(i),
                ToWide(ZoomPresetLabel(i))));
        }
        return z;
    }

    // Appends the zoom popup and the view commands to `menu`.
    //
    // This runs twice: once for the menu bar (BuildMenus) and once for the
    // title-bar system menu (BuildSystemMenu). Each copy owns its own
    // MenuItem records, so every role keeps a COLLECTION and this function
    // appends to it. It used to assign one pointer per role, which made the
    // second call steal the first call's records: UpdateMenuState then only
    // reached the system-menu copy, and the bar kept its build-time label and
    // its zero ticks (measured on a live session: state.zoom 1.75 while the bar
    // still read the 100% text, smart_card true with an empty check column).
    void AppendViewCommands(HMENU menu, HMENU zoom) {
        if (menu == nullptr) return;
        MenuItem* zoom_label = NewMenuItem(
            ToWide(std::string("缩放(Z)(") +
                   ZoomMenuText(view_state_.zoom, view_state_.fit) + ")"));
        zoom_labels_.push_back(zoom_label);
        AppendMenuW(menu, MF_POPUP | MF_OWNERDRAW,
                    reinterpret_cast<UINT_PTR>(zoom),
                    reinterpret_cast<LPCWSTR>(zoom_label));
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        fullscreen_items_.push_back(
            AppendOwnedItem(menu, kMenuFullscreen, L"全屏(F)"));
        smart_sizing_items_.push_back(
            AppendOwnedItem(menu, kMenuSmartSizing, L"智能调整大小(A)"));
        AppendOwnedItem(menu, kMenuConnInfo, L"连接信息(C)");
        AppendOwnedItem(menu, kMenuSaveScreenshot, L"保存截图(S)...");
        AppendOwnedItem(menu, kMenuSaveConnectionFile, L"保存连接文件(C)...");
        smart_card_items_.push_back(
            AppendOwnedItem(menu, kMenuSmartCard, L"重定向智能卡(D)"));
        win_key_items_.push_back(AppendOwnedItem(
            menu, kMenuWinKey,
            ToWide(kWinKeyLabels[static_cast<size_t>(win_key_mode_)])));
    }

    void BuildMenus() {
        HMENU menu = CreateMenu();
        HMENU connection = CreatePopupMenu();
        HMENU view = CreatePopupMenu();
        HMENU zoom = BuildZoomPopup();
        if (menu == nullptr || connection == nullptr || view == nullptr ||
            zoom == nullptr)
            return;
        // 连接(&C)：置于查看(&V)之前，mstsc 风格的三项。
        AppendOwnedItem(connection, kMenuConnInfo, L"连接信息(&I)...");
        AppendOwnedItem(connection, kMenuSaveConnectionFile,
                    L"保存连接文件(&S)...");
        AppendMenuW(connection, MF_SEPARATOR, 0, nullptr);
        AppendOwnedItem(connection, kMenuDisconnect, L"断开(&D)");
        AppendOwnedPopup(menu, connection,
                    L"连接(&C)");
        AppendViewCommands(view, zoom);
        AppendOwnedPopup(menu, view,
                    L"查看(&V)");
        // 帮助(&H)顶级菜单（系统菜单里的帮助项保留，不冲突）。
        HMENU help = CreatePopupMenu();
        if (help != nullptr) {
            AppendOwnedItem(help, kMenuHelp, L"关于(&A)...");
            AppendOwnedPopup(menu, help,
                        L"帮助(&H)");
        }
        menu_ = menu;
        view_menu_ = view;
        connection_menu_ = connection;
        help_menu_ = help;
        zoom_menu_top_ = zoom;
        ApplyMenuTheme(menu);
        ApplyMenuTheme(connection);
        ApplyMenuTheme(view);
        ApplyMenuTheme(zoom);
        if (help != nullptr) ApplyMenuTheme(help);
    }

    // Tints every popup with the dark strip colour so the menu matches the
    // session chrome. The item glyphs, however, stay in COLOR_MENUTEXT, which
    // on this machine reads 0x000000 against COLOR_MENU 0xF0F0F0 (measured).
    // Black on #1E1F24 is 1.28:1 against a 4.5:1 text minimum, so a tinted
    // popup with system glyphs is unreadable.
    //
    // SetWindowTheme(hwnd_, L"DarkMode_Explorer") does NOT fix that here: this
    // system runs AppsUseLightTheme=1 (measured in HKCU), and dark control
    // drawing requires the process to opt in through the undocumented uxtheme
    // SetPreferredAppMode entry point, which this client never calls. Verified
    // by OpenThemeData(hwnd, "DarkMode_Explorer") returning null for the window
    // while "DarkMode_Explorer::Menu" resolves, i.e. the theme name is known
    // but the dark rendering path is not enabled.
    //
    // So the popup keeps the system background: a readable menu on a light
    // theme beats a themed menu whose labels cannot be read. The window frame,
    // the caption and the connection bar stay dark; the popup is the only
    // surface left on the system palette, and that is deliberate.
    // The bar and its popups are owner-drawn. Measured on this machine a plain
    // menu bar renders #FFFFFF between a #202020 caption and the #1E1F24
    // surface, with COLOR_MENUTEXT (black) glyphs, so tinting alone would leave
    // 1.28:1 labels. Two probes ruled out the theme route: uxtheme's
    // SetPreferredAppMode (dark menus) left the bar white in both modes, and
    // MIM_BACKGROUND with ordinary MF_STRING items left it white as well; only
    // an owner-drawn bar painted #1E1F24 with light labels. Owner-draw is
    // therefore the mechanism: it plates the strip, sizes each item, and paints
    // the label -- and the tick, which an owner-drawn item otherwise loses.
    static constexpr COLORREF MenuSurface() { return RGB(0x1E, 0x1F, 0x24); }
    static constexpr COLORREF MenuText() { return RGB(0xF5, 0xF5, 0xF5); }
    static constexpr COLORREF MenuDisabledText() {
        return RGB(0x8A, 0x8C, 0x94);
    }
    // The row under the pointer. WCAG 1.4.11 asks for 3:1 between a control and
    // its state, and the #2C2E36 this used to be measured 1.22:1 against the
    // #1E1F24 plate -- a pointer moving down the menu had no visible feedback
    // at all. #666E80 clears that bar at 3.22:1 while still holding the label
    // at 4.69:1, which is the other half of the same problem: an accent chosen
    // only for the 3:1 state change can wash out #F5F5F5 text (batch1003 hit
    // exactly that on the connection bar). The band that satisfies both at once
    // is narrow -- luminance 0.1415 to 0.1640 -- and this tone sits inside it.
    static constexpr COLORREF MenuHot() { return RGB(0x66, 0x6E, 0x80); }

    // One owner-drawn entry. The HMENU stores this pointer as its item data, so
    // the record must not move: unique_ptr keeps each one at a stable address.
    struct MenuItem {
        std::wstring label;
        UINT id = 0;
        bool checkable = false;
        bool checked = false;
    };

    static HBRUSH MenuPlateBrush() {
        // A menu keeps the HBRUSH by pointer for as long as the HMENU lives, so
        // it must outlive any single window.
        static HBRUSH brush = CreateSolidBrush(MenuSurface());
        return brush;
    }

    void ApplyMenuTheme(HMENU menu) {
        if (menu == nullptr) return;
        MENUINFO mi{};
        mi.cbSize = sizeof(mi);
        mi.fMask = MIM_BACKGROUND | MIM_APPLYTOSUBMENUS;
        mi.hbrBack = MenuPlateBrush();
        SetMenuInfo(menu, &mi);
    }

    MenuItem* NewMenuItem(const std::wstring& label) {
        menu_items_.push_back(std::make_unique<MenuItem>());
        MenuItem* item = menu_items_.back().get();
        item->label = label;
        return item;
    }

    // Rewrites every native-drawn item of `menu` as an owner-drawn one, keeping
    // its id, caption and enabled state. ApplyMenuTheme forces the popup
    // background to #1E1F24 through MIM_BACKGROUND, but a NATIVE item keeps
    // COLOR_MENUTEXT -- black on this light-theme desktop -- so it is
    // unreadable, while the owner-drawn items beside it render #F5F5F5. The
    // system menu is the popup this matters for: Windows builds 还原/移动/大小/
    // 最小化/最大化 before this client can, so they arrive native and share a
    // popup with our owner-drawn 查看 block.
    void MakeNativeItemsOwnerDrawn(HMENU menu) {
        if (menu == nullptr) return;
        const int count = GetMenuItemCount(menu);
        for (int i = 0; i < count; ++i) {
            MENUITEMINFOW info{};
            info.cbSize = sizeof(info);
            info.fMask = MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU | MIIM_STATE;
            if (!GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &info)) {
                continue;
            }
            if ((info.fType & MFT_SEPARATOR) != 0) continue;
            if ((info.fType & MFT_OWNERDRAW) != 0) continue;  // already ours
            if (info.hSubMenu != nullptr) continue;  // popups are owner-drawn
            wchar_t text[192] = {};
            MENUITEMINFOW get{};
            get.cbSize = sizeof(get);
            get.fMask = MIIM_STRING;
            get.dwTypeData = text;
            get.cch = static_cast<UINT>(sizeof(text) / sizeof(text[0]) - 1);
            if (!GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &get)) {
                continue;
            }
            MenuItem* item = NewMenuItem(text);
            item->id = info.wID;
            UINT flags = MF_BYPOSITION | MF_OWNERDRAW | MF_STRING;
            if ((info.fState & MFS_GRAYED) != 0) flags |= MF_GRAYED;
            if ((info.fState & MFS_DISABLED) != 0) flags |= MF_DISABLED;
            if ((info.fState & MFS_CHECKED) != 0) flags |= MF_CHECKED;
            // A failed rewrite leaves the item native: one unreadable caption is
            // better than a command that disappeared from the menu.
            ModifyMenuW(menu, static_cast<UINT>(i), flags, info.wID,
                        reinterpret_cast<LPCWSTR>(item));
        }
    }

    MenuItem* AppendOwnedItem(HMENU menu, UINT id, const std::wstring& label) {
        MenuItem* item = NewMenuItem(label);
        item->id = id;
        if (menu != nullptr) {
            AppendMenuW(menu, MF_STRING | MF_OWNERDRAW,
                        static_cast<UINT_PTR>(id),
                        reinterpret_cast<LPCWSTR>(item));
        }
        return item;
    }

    MenuItem* AppendOwnedPopup(HMENU menu, HMENU submenu,
                               const std::wstring& label) {
        MenuItem* item = NewMenuItem(label);
        if (menu != nullptr) {
            AppendMenuW(menu, MF_POPUP | MF_OWNERDRAW,
                        reinterpret_cast<UINT_PTR>(submenu),
                        reinterpret_cast<LPCWSTR>(item));
        }
        return item;
    }

    static HFONT MenuFont() {
        return static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }

    // Width Windows adds to every owner-drawn item before WM_MEASUREITEM is
    // even delivered, so that a check mark column exists. Measured 17 px at
    // 96 DPI on this machine (SM_CXMENUCHECK). The item's own margin must be
    // expressed on TOP of this, not next to it, or the padding is paid twice:
    // the menu bar ended up with 72 px between two 49 px labels.
    static int SystemCheckWidth() {
        const int w = GetSystemMetrics(SM_CXMENUCHECK);
        return w > 0 ? w : 0;
    }
    // Distance from the item's left edge to the label, including the check
    // column Windows reserves. One metric for both measuring and drawing so the
    // two cannot drift apart.
    static int LabelInset(int dpi) {
        return SystemCheckWidth() + ScaleForDpi(6, dpi);
    }

    static void MeasureOwnedItem(HWND hwnd, MEASUREITEMSTRUCT* mis) {
        if (mis == nullptr || mis->CtlType != ODT_MENU) return;
        const MenuItem* item = reinterpret_cast<const MenuItem*>(mis->itemData);
        const wchar_t* text = item != nullptr ? item->label.c_str() : L"";
        HDC dc = GetDC(hwnd);
        SIZE sz{};
        if (dc != nullptr) {
            const HGDIOBJ old_font = SelectObject(dc, MenuFont());
            GetTextExtentPoint32W(dc, text, static_cast<int>(wcslen(text)), &sz);
            SelectObject(dc, old_font);
            ReleaseDC(hwnd, dc);
        }
        const int dpi = hwnd != nullptr ? WindowDpi(hwnd) : 96;
        // Windows adds SystemCheckWidth() to whatever is reported here, so the
        // reported width is the label plus the trailing margin only; subtracting
        // the check column keeps the total at "label + one margin".
        const int trailing = ScaleForDpi(14, dpi);
        int width = static_cast<int>(sz.cx) + LabelInset(dpi) + trailing -
                    SystemCheckWidth();
        if (width < 0) width = static_cast<int>(sz.cx);
        mis->itemWidth = static_cast<UINT>(width);
        mis->itemHeight = static_cast<UINT>(sz.cy + ScaleForDpi(10, dpi));
    }

    static void DrawOwnedItem(HWND hwnd, const DRAWITEMSTRUCT* dis) {
        if (dis == nullptr || dis->CtlType != ODT_MENU) return;
        const MenuItem* item = reinterpret_cast<const MenuItem*>(dis->itemData);
        RECT r = dis->rcItem;
        const bool selected = (dis->itemState & ODS_SELECTED) != 0;
        const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
        HBRUSH bg = CreateSolidBrush(selected ? MenuHot() : MenuSurface());
        FillRect(dis->hDC, &r, bg);
        DeleteObject(bg);
        if (item == nullptr) return;
        const int dpi = hwnd != nullptr ? WindowDpi(hwnd) : 96;
        SetBkMode(dis->hDC, TRANSPARENT);
        SetTextColor(dis->hDC, disabled ? MenuDisabledText() : MenuText());
        const HGDIOBJ old_font = SelectObject(dis->hDC, MenuFont());
        RECT text_rect = r;
        text_rect.left += LabelInset(dpi);
        if (item->checked) {
            // The tick sits inside the column Windows reserved for it, so it
            // starts at the item's left edge rather than at an invented inset.
            RECT tick = r;
            tick.right = text_rect.left;
            DrawTextW(dis->hDC, rtsc::ui::kMenuTickGlyph, -1, &tick,
                      DT_SINGLELINE | DT_VCENTER | DT_LEFT);
        }
        DrawTextW(dis->hDC, item->label.c_str(), -1, &text_rect,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT);
        SelectObject(dis->hDC, old_font);
    }

    void BuildSystemMenu() {
        if (hwnd_ == nullptr) return;
        HMENU sys = GetSystemMenu(hwnd_, FALSE);
        if (sys == nullptr) return;
        if (!HasSystemItems(sys)) {
            // Reorder: the standard items keep their system labels, then our
            // items, then 关闭(C) last (mstsc puts it at the bottom).
            RemoveMenu(sys, SC_CLOSE, MF_BYCOMMAND);
            AppendMenuW(sys, MF_STRING, kMenuHelp, L"帮助(H)");
            AppendMenuW(sys, MF_SEPARATOR, 0, nullptr);
            zoom_menu_sys_ = BuildZoomPopup();
            AppendViewCommands(sys, zoom_menu_sys_);
            AppendMenuW(sys, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(sys, MF_STRING, SC_CLOSE, L"关闭(C)");
        }
        // Windows owns the standard commands (还原/移动/大小/最小化/最大化) and
        // builds them native. They share this popup with the owner-drawn block
        // below, and ApplyMenuTheme forces the plate dark while a native item
        // keeps COLOR_MENUTEXT, so without this rewrite half the popup is
        // invisible on a light-theme desktop.
        MakeNativeItemsOwnerDrawn(sys);
        sys_menu_ = sys;
        ApplyMenuTheme(sys);
        UpdateMenuState();
    }

    // Retitles the "缩放(Z)(N%)" entries and re-ticks the checkable items.
    void UpdateMenuState() {
        const int current = ZoomPresetIndex(view_state_.zoom);
        const bool tick_zoom = !view_state_.fit;
        // CheckMenuItem has no visible effect on an owner-drawn item and
        // SetMenuItemInfo cannot retitle one, so both the label and the tick
        // live in the item records and the bar is then asked to redraw.
        //
        // Every role is a collection because the menu bar and the system menu
        // each hold their own copy of these commands; a single pointer per role
        // updated whichever copy was appended last and left the other stale.
        const std::wstring zoom_text = ToWide(
            std::string("缩放(Z)(") +
            ZoomMenuText(view_state_.zoom, view_state_.fit) + ")");
        for (MenuItem* item : zoom_labels_) {
            if (item != nullptr) item->label = zoom_text;
        }
        for (MenuItem* item : fullscreen_items_) {
            if (item != nullptr) item->checked = view_state_.fullscreen;
        }
        for (MenuItem* item : smart_sizing_items_) {
            if (item != nullptr) item->checked = view_state_.fit;
        }
        for (MenuItem* item : smart_card_items_) {
            if (item != nullptr) item->checked = view_state_.smart_card;
        }
        const std::wstring win_key_text =
            ToWide(kWinKeyLabels[static_cast<size_t>(win_key_mode_)]);
        for (MenuItem* item : win_key_items_) {
            if (item != nullptr) item->label = win_key_text;
        }
        for (MenuItem* item : zoom_preset_items_) {
            if (item == nullptr) continue;
            const int index =
                static_cast<int>(item->id) - static_cast<int>(kMenuZoomBase);
            item->checked = tick_zoom && index == current;
        }
        if (hwnd_ != nullptr) DrawMenuBar(hwnd_);
    }

    bool HandleCommand(UINT id) {
        if (id >= kMenuZoomBase &&
            id < kMenuZoomBase + static_cast<UINT>(kZoomPresetCount)) {
            PushCommand(static_cast<uint8_t>(kCmdZoomPresetFirst +
                                             (id - kMenuZoomBase)));
            return true;
        }
        switch (id) {
            case kMenuFullscreen:
                PushCommand(kCmdToggleFullscreen);
                return true;
            case kMenuSmartSizing:
                PushCommand(kCmdToggleSmartSizing);
                return true;
            case kMenuConnInfo:
                PushCommand(kCmdConnectionInfo);
                return true;
            case kMenuSaveScreenshot:
                PushCommand(kCmdSaveScreenshot);
                return true;
            case kMenuSaveConnectionFile:
                PushCommand(kCmdSaveConnectionFile);
                return true;
            case kMenuSmartCard:
                PushCommand(kCmdToggleSmartCard);
                return true;
            case kMenuWinKey:
                // Cycle local -> remote -> fullscreen-only. The item is a
                // state cycle, not a toggle, so the command carries the new
                // mode; main.cpp applies it to the window.
                PushCommand(kCmdCycleWinKey);
                return true;
            case kMenuHelp:
                PushCommand(kCmdHelp);
                return true;
            case kMenuDisconnect:
                // 断开=结束会话：把命令交给前端，由前端关闭本会话的全部
                // 窗口（多屏下点任一窗口的"断开"应关掉所有监视器窗口，而
                // 不是只关当前这一扇）。
                PushCommand(kCmdDisconnect);
                return true;
            default:
                return false;
        }
    }

    void PushCommand(uint8_t command) {
        InputEvent e;
        e.kind = InputEvent::Kind::kUiCommand;
        e.command = command;
        events_.push_back(e);
    }

    // Releases every key still forwarded-down. Called on the observable focus
    // loss / close paths so the remote does not keep Ctrl/Alt/Shift/Win latched
    // (the shell eats WM_KEYUP for the Windows key, so its up may never
    // arrive). Engineering implementation keyed off focus messages; the mstsc
    // trigger timing is not claimed to be identical.
    void ReleaseHeldKeys() {
        for (const InputEvent& e : key_state_.ReleaseAll()) {
            events_.push_back(e);
        }
        // The Pause press latch is keyed off a down/up pair like any other key:
        // focus loss may eat the up (WM_KEYUP never arrives after WM_KILLFOCUS),
        // so without this reset the next Pause after refocus would be swallowed
        // and the Pause command lost.
        pause_down_ = false;
    }

    // Releases every mouse button still held (synthesising the missing up) and
    // clears the capture. Called on focus loss / close / WM_CAPTURECHANGED so a
    // drag that never delivered its release cannot leave the remote latched.
    //
    // A button whose press the connection-bar overlay consumed is NOT
    // synthesised as an up (batch972): the server never saw its down, so sending
    // one would be the same phantom release the mask exists to prevent. Its bit
    // is still cleared, or the gesture would outlive the capture it belonged to.
    void ReleaseHeldButtons() {
        const bool was_held = held_buttons_ != 0 || bar_held_buttons_ != 0;
        for (uint8_t b = 1; b <= 5; ++b) {
            if ((held_buttons_ & (1u << b)) == 0) continue;
            InputEvent e;
            e.kind = InputEvent::Kind::kMouseButton;
            e.button = b;
            e.button_down = false;
            e.x = static_cast<uint16_t>(last_mouse_x_ < 0 ? 0 : last_mouse_x_);
            e.y = static_cast<uint16_t>(last_mouse_y_ < 0 ? 0 : last_mouse_y_);
            events_.push_back(e);
        }
        held_buttons_ = 0;
        bar_held_buttons_ = 0;
        if (was_held && hwnd_ != nullptr &&
            ::GetCapture() == hwnd_) {
            ::ReleaseCapture();
        }
    }

    void Destroy() {
        if (presenter_ != nullptr) {
            presenter_->Shutdown();
            presenter_.reset();
        }
        if (bar_bitmap_ != nullptr) {
            DeleteObject(bar_bitmap_);
            bar_bitmap_ = nullptr;
            bar_bits_ = nullptr;
        }
        if (bar_dc_ != nullptr) {
            DeleteDC(bar_dc_);
            bar_dc_ = nullptr;
        }
        if (front_bitmap_ != nullptr) {
            DeleteObject(front_bitmap_);
            front_bitmap_ = nullptr;
            front_bits_ = nullptr;
        }
        if (mem_dc_ != nullptr) {
            DeleteDC(mem_dc_);
            mem_dc_ = nullptr;
        }
        if (hwnd_ != nullptr) {
            RemoveClipboardFormatListener(hwnd_);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        // The class icon outlives the window, so clear it before the handles go:
        // a dangling GCLP_HICON is what makes the NEXT window in this process
        // paint a stale or destroyed icon.
        if (big_icon_ != nullptr) {
            DestroyIcon(big_icon_);
            big_icon_ = nullptr;
        }
        if (small_icon_ != nullptr) {
            DestroyIcon(small_icon_);
            small_icon_ = nullptr;
        }
        if (menu_ != nullptr) {
            DestroyMenu(menu_);
            menu_ = nullptr;
        }
        // Batch942-R16: the bar brushes live for the window's lifetime.
        if (bar_background_ != nullptr) {
            DeleteObject(bar_background_);
            bar_background_ = nullptr;
        }
        if (bar_button_fill_ != nullptr) {
            DeleteObject(bar_button_fill_);
            bar_button_fill_ = nullptr;
        }
        if (bar_button_hover_ != nullptr) {
            DeleteObject(bar_button_hover_);
            bar_button_hover_ = nullptr;
        }
        // Batch942-U6: the glyph font follows the window's lifetime.
        if (bar_font_ != nullptr) {
            DeleteObject(bar_font_);
            bar_font_ = nullptr;
        }
    }

    // Batch942-U6: the bar glyphs must scale with the same DPI-scaled geometry
    // as the strip and buttons. The font is created once per DPI (Start and
    // WM_DPICHANGED) and deleted in Destroy: a per-paint CreateFontW would
    // reintroduce the per-frame GDI churn R16 removed.
    void CreateBarFont() {
        if (bar_font_ != nullptr) {
            DeleteObject(bar_font_);
            bar_font_ = nullptr;
        }
        // Height follows the button edge (never a literal), so the glyphs fill
        // the DPI-scaled buttons instead of floating in oversized boxes.
        const int glyph_height = bar_.button_size() * 3 / 5;
        if (glyph_height <= 0) return;
        bar_font_ = CreateFontW(-glyph_height, 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                                FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_DONTCARE,
                                L"Microsoft YaHei UI");
    }

    // Repaints the fullscreen connection bar strip (or the surface rows it
    // covered, after it hides).
    void InvalidateBar() {
        if (hwnd_ == nullptr) return;
        RECT r{};
        r.left = 0;
        r.top = 0;
        r.right = surface_.width();
        r.bottom = bar_.height();
        InvalidateRect(hwnd_, &r, FALSE);
    }

    // Draws the connection bar over the client area. The bar is a client-side
    // overlay (mstsc's fullscreen bar): a dark strip with the three buttons.
    void PaintConnectionBar(HDC dc) {
        if (!bar_.visible()) return;
        const int w = surface_.width();
        const int h = bar_.height();
        if (w <= 0 || h <= 0) return;
        if (bar_background_ == nullptr || bar_button_fill_ == nullptr) return;
        // RGB(0x1E, 0x1F, 0x24) is the dialog's kRgbBackground (0x1E1F24 as
        // 0xRRGGBB, so the components are r=0x1E, g=0x1F, b=0x24). The brush
        // is a persistent member: creating and deleting one per paint cost two
        // GDI objects on every frame (batch942-R16).
        RECT strip{0, 0, w, h};
        FillRect(dc, &strip, bar_background_);

        // Batch942-U6: the glyphs used the system default font while the strip,
        // buttons and margins were all DPI-scaled, so on a 150%/200% display the
        // buttons grew and the glyphs stayed small and blurry. The font is a
        // persistent DPI-scaled member (created in Start, replaced on
        // WM_DPICHANGED, deleted in Destroy) because selecting a font per paint
        // would reintroduce the per-frame GDI churn R16 removed.
        HGDIOBJ previous_font = nullptr;
        if (bar_font_ != nullptr) previous_font = SelectObject(dc, bar_font_);

        const auto paint_button = [&](ConnectionBarButton button,
                                      const wchar_t* glyph) {
            const ConnectionBar::ButtonRect r =
                bar_.ButtonRectFor(button, w);
            if (r.w <= 0 || r.h <= 0) return;
            RECT br{r.x, r.y, r.x + r.w, r.y + r.h};
            // The hovered button is drawn in the brighter tone so the pointer
            // gets an answer; everything else stays on the resting plate.
            HBRUSH fill = bar_button_fill_;
            if (button == bar_hover_button_ && bar_button_hover_ != nullptr) {
                fill = bar_button_hover_;
            }
            FillRect(dc, &br, fill);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(235, 235, 235));
            DrawTextW(dc, glyph, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        };
        // Pinned shows a filled pin, unpinned an outline. Every glyph comes from
        // connection_bar_glyphs.h, which the suite checks against the real GDI
        // face: the previous set used three code points Microsoft YaHei UI does
        // not carry (U+25C9, U+21F1, U+2715), so those three buttons rendered as
        // empty tofu boxes.
        paint_button(ConnectionBarButton::kPin,
                     bar_.pinned() ? rtsc::ui::kBarGlyphPinOn
                                   : rtsc::ui::kBarGlyphPinOff);
        paint_button(ConnectionBarButton::kRestore, rtsc::ui::kBarGlyphRestore);
        paint_button(ConnectionBarButton::kMinimize,
                     rtsc::ui::kBarGlyphMinimize);
        paint_button(ConnectionBarButton::kClose, rtsc::ui::kBarGlyphClose);

        if (previous_font != nullptr) SelectObject(dc, previous_font);
    }

    // Recreates the 32-bit top-down DIB at the current surface size. Called at
    // startup and on every Resize so the published buffer always matches the
    // client area.
    //
    // The old frame is carried into the new buffer, so a resize never publishes
    // an uninitialised frame. Order matters: the old geometry is captured
    // first, the new DIB is allocated while the old one is still alive, the
    // bytes are copied, and only then is the old handle released.
    void RecreateBitmap() {
        const bool had_front = front_bitmap_ != nullptr && front_bits_ != nullptr;
        const int old_width = static_cast<int>(dib_width_);
        const int old_height = static_cast<int>(dib_height_);
        if (mem_dc_ == nullptr) return;

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = surface_.width();
        bi.bmiHeader.biHeight = -surface_.height();  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        void* new_front_bits = nullptr;
        HBITMAP new_front =
            CreateDIBSection(mem_dc_, &bi, DIB_RGB_COLORS, &new_front_bits, nullptr, 0);
        if (new_front == nullptr || new_front_bits == nullptr) {
            if (new_front != nullptr) DeleteObject(new_front);
            return;
        }

        // Batch942-L-1: SelectObject(dc, nullptr) does not deselect anything
        // (probe P9: the DC still holds the old bitmap, so DeleteObject lands
        // in the delayed-delete path for a selected bitmap). The old frame is
        // captured FIRST so the copy below never reads a buffer that was just
        // freed: deselection makes the delete release the DIB bits immediately.
        const uint8_t* old_front =
            had_front ? static_cast<const uint8_t*>(front_bits_) : nullptr;
        if (had_front) {
            // Row by row: the old and new buffers generally have different
            // strides, so one contiguous copy would read past the source and
            // pack rows wrongly. The copied extent is the smaller of the two
            // geometries.
            const int copy_w =
                old_width < surface_.width() ? old_width : surface_.width();
            const int copy_h =
                old_height < surface_.height() ? old_height : surface_.height();
            const size_t src_row = static_cast<size_t>(old_width) * 4u;
            const size_t dst_row = static_cast<size_t>(surface_.width()) * 4u;
            const size_t copy_row =
                (copy_w > 0) ? static_cast<size_t>(copy_w) * 4u : 0u;
            const bool copy_ok =
                old_width > 0 && old_height > 0 && copy_row > 0 && copy_h > 0 &&
                src_row <= kMaxDibBytes && dst_row <= kMaxDibBytes &&
                src_row * static_cast<size_t>(old_height) <= kMaxDibBytes &&
                dst_row * static_cast<size_t>(copy_h) <= dst_row *
                    static_cast<size_t>(surface_.height());
            if (copy_ok) {
                for (int y = 0; y < copy_h; ++y) {
                    const size_t dst = static_cast<size_t>(y) * dst_row;
                    const size_t s = static_cast<size_t>(y) * src_row;
                    std::memcpy(static_cast<uint8_t*>(new_front_bits) + dst,
                                old_front + s, copy_row);
                }
            }
        }

        if (mem_dc_stock_ != nullptr) SelectObject(mem_dc_, mem_dc_stock_);
        if (front_bitmap_ != nullptr) DeleteObject(front_bitmap_);

        dib_width_ = surface_.width();
        dib_height_ = surface_.height();

        if (!had_front) {
            // No prior content: start from a zeroed frame rather than leaving
            // the allocation uninitialised.
            const size_t bytes = static_cast<size_t>(surface_.width()) *
                                 static_cast<size_t>(surface_.height()) * 4u;
            if (bytes > 0 && bytes <= kMaxDibBytes) {
                std::memset(new_front_bits, 0, bytes);
            }
        }

        front_bitmap_ = new_front;
        front_bits_ = new_front_bits;
        mem_dc_stock_ = SelectObject(mem_dc_, front_bitmap_);
    }

    // Recreates the overlay DIB the Direct2D presenter composites over the
    // remote picture. It is exactly the connection bar's strip, so the bar is
    // still drawn by the GDI code in PaintConnectionBar; only the destination
    // changes from the window DC to this DIB.
    void CreateConnectionBarDib() {
        if (bar_dc_ == nullptr) {
            bar_dc_ = CreateCompatibleDC(nullptr);
            if (bar_dc_ == nullptr) return;
        }
        // Batch942-L-1: deselect explicitly before deleting; a bitmap still
        // selected into a DC lands in the delayed-delete path (probe P9).
        if (bar_bitmap_ != nullptr) {
            if (bar_dc_stock_ != nullptr) SelectObject(bar_dc_, bar_dc_stock_);
            DeleteObject(bar_bitmap_);
            bar_bitmap_ = nullptr;
            bar_bits_ = nullptr;
        }
        const int w = surface_.width();
        const int h = bar_.height();
        if (w <= 0 || h <= 0) return;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        bar_bitmap_ = CreateDIBSection(bar_dc_, &bi, DIB_RGB_COLORS, &bar_bits_,
                                       nullptr, 0);
        if (bar_bitmap_ != nullptr) {
            bar_dc_stock_ = SelectObject(bar_dc_, bar_bitmap_);
        }
    }

    // Paints the bar strip into the overlay DIB and hands it to the presenter.
    // Hiding the bar clears the overlay instead, so the remote picture shows
    // through the strip again.
    //
    // batch942-V3: staging only. The presenter now waits for the display
    // refresh on every present, so this function must not present: the
    // WM_PAINT arm draws the picture and the bar and presents once at the end.
    // Presenting here as well would make every bar repaint (auto-hide, hover,
    // pin) wait a second refresh for the same visible frame.
    void PaintConnectionBarToDib() {
        if (presenter_ == nullptr) return;
        if (!bar_.visible() || bar_bits_ == nullptr) {
            if (bar_overlay_visible_) {
                if (presenter_->Compose(nullptr, 0, 0)) {
                    bar_overlay_visible_ = false;
                }
            }
            return;
        }
        const int w = surface_.width();
        const int h = bar_.height();
        if (w <= 0 || h <= 0) return;
        // Clear first so the whole strip starts from the same colour the direct
        // GDI path paints (RGB(0x1E, 0x1F, 0x24), not BLACK_BRUSH: the two
        // paint paths must produce identical pixels for the same bar state.
        // The brush is persistent (batch942-R16).
        if (bar_background_ == nullptr) return;
        RECT strip{0, 0, w, h};
        FillRect(bar_dc_, &strip, bar_background_);
        PaintConnectionBar(bar_dc_);
        GdiFlush();
        if (presenter_->Compose(static_cast<const uint8_t*>(bar_bits_), w, h)) {
            bar_overlay_visible_ = true;
        }
    }

    // Batch942-A-3/-A-4: converts the WHOLE surface into the DIB. Used when the
    // GDI is taking over from a presenter that owned the pixels (the DIB was
    // never maintained while the presenter was alive, so a partial conversion
    // would leave stale bytes around the frame).
    void ConvertWholeSurfaceToDib() {
        if (front_bits_ == nullptr || mem_dc_ == nullptr) return;
        const int dib_w = static_cast<int>(dib_width_);
        const int dib_h = static_cast<int>(dib_height_);
        const int w = surface_.width() < dib_w ? surface_.width() : dib_w;
        const int h = surface_.height() < dib_h ? surface_.height() : dib_h;
        if (w <= 0 || h <= 0) return;
        const size_t row_bytes = static_cast<size_t>(dib_w) * 4;
        const size_t src_row = static_cast<size_t>(surface_.width()) * 4;
        for (int row = 0; row < h; ++row) {
            RgbaToBgra(static_cast<uint8_t*>(front_bits_) +
                           static_cast<size_t>(row) * row_bytes,
                       surface_.data() + static_cast<size_t>(row) * src_row,
                       static_cast<size_t>(w));
        }
        dib_is_current_ = true;
    }

    Surface surface_;
    HWND hwnd_ = nullptr;
    HDC mem_dc_ = nullptr;
    // The stock bitmap mem_dc_ held before the first DIB was selected into it.
    // Re-selecting it is how the DIBs are genuinely deselected before deletion
    // (SelectObject(dc, nullptr) is a no-op; batch942-L-1).
    HGDIOBJ mem_dc_stock_ = nullptr;
    HGDIOBJ bar_dc_stock_ = nullptr;
    // One complete-frame DIB: PresentRect converts the dirty rows straight into
    // it and WM_PAINT blits it. There is no second buffer: after A-1 removed
    // the publish swap a back DIB would never be read, and it was removed as
    // dead memory (batch942-P1).
    HBITMAP front_bitmap_ = nullptr;
    void* front_bits_ = nullptr;
    // Title-bar and taskbar icons, drawn by MakeWindowIcon. Owned here so they
    // can be destroyed in Destroy(); the window does not own them (WM_SETICON
    // and GCLP_* only borrow the handle).
    HICON big_icon_ = nullptr;
    HICON small_icon_ = nullptr;
    // True while front_bits_ holds the current session's frame. Cleared when a
    // Direct2D presenter owns the pixels, so the GDI fallback knows to rebuild
    // the whole frame instead of blitting stale bytes.
    bool dib_is_current_ = false;
    // Geometry the two DIBs were actually created with. The surface can already
    // have been replaced by the time RecreateBitmap carries a frame over, so the
    // old extent must be remembered rather than re-read from the surface.
    int dib_width_ = 0;
    int dib_height_ = 0;
    win32::Renderer renderer_ = win32::Renderer::kGdi;
    std::unique_ptr<win32::D2dPresenter> presenter_;
    HDC bar_dc_ = nullptr;
    HBITMAP bar_bitmap_ = nullptr;
    void* bar_bits_ = nullptr;
    // Persistent bar brushes (batch942-R16): created in Start, deleted in
    // Destroy. They used to be created and deleted on every paint.
    HBRUSH bar_background_ = nullptr;
    HBRUSH bar_button_fill_ = nullptr;
    HBRUSH bar_button_hover_ = nullptr;
    // Which bar button the pointer is over. Stored, not recomputed in the paint:
    // the paint runs in a later message than the move that set it.
    ConnectionBarButton bar_hover_button_ = ConnectionBarButton::kNone;
    HFONT bar_font_ = nullptr;
    bool bar_overlay_visible_ = false;
    std::deque<InputEvent> events_;
    bool closed_ = false;
    size_t present_count_ = 0;

    // Owns every MenuItem an owner-drawn entry points at. The HMENU stores the
    // pointer as its item data, so each record must stay put: unique_ptr keeps
    // a stable address while the vector grows.
    std::vector<std::unique_ptr<MenuItem>> menu_items_;
    // Live records UpdateMenuState retitles or ticks. The zoom popup is built
    // twice (bar and system menu), so its presets are listed once and each
    // record's tick follows the view state wherever it is shown.
    //
    // The view commands below are COLLECTIONS for the same reason: the bar's
    // 查看 popup and the system menu's block are separate HMENUs with separate
    // records, and a single pointer per role could only ever track one of them
    // (AppendViewCommands appended both, so the last call won and the bar went
    // stale).
    std::vector<MenuItem*> zoom_labels_;
    std::vector<MenuItem*> fullscreen_items_;
    std::vector<MenuItem*> smart_sizing_items_;
    std::vector<MenuItem*> smart_card_items_;
    std::vector<MenuItem*> win_key_items_;
    std::vector<MenuItem*> zoom_preset_items_;

    HMENU menu_ = nullptr;         // top menu bar
    HMENU view_menu_ = nullptr;    // the "查看" popup
    HMENU connection_menu_ = nullptr;  // the "连接(&C)" popup
    HMENU help_menu_ = nullptr;    // the "帮助(&H)" popup
    HMENU zoom_menu_top_ = nullptr;
    HMENU zoom_menu_sys_ = nullptr;
    HMENU sys_menu_ = nullptr;     // the real system menu, extended
    ViewMenuState view_state_;
    std::function<void()> clipboard_callback_;
    rtsc::clipboard::Clipboard* clipboard_ = nullptr;
    WinKeyMode win_key_mode_ = WinKeyMode::kFullscreenOnly;
    Win32KeyState key_state_;
    // Which mouse buttons are currently held (bit N == button N, 1..5). The
    // capture lifetime is derived from it: the first press installs SetCapture
    // so a drag out of the window still delivers the release, the last release
    // drops it, and WM_CAPTURECHANGED / focus loss clear it and synthesise the
    // missing ups (a lost release used to leave the counter permanently > 0).
    uint32_t held_buttons_ = 0;
    // Buttons whose press the connection-bar overlay consumed (batch972). They
    // are deliberately NOT in held_buttons_: the server never saw their down, so
    // a release must never be forwarded for them. Kept as a second mask so the
    // capture lifetime and the synthesised ups still know a gesture is live.
    uint32_t bar_held_buttons_ = 0;
    // Last known pointer position in signed client coordinates, plus whether a
    // mouse message has reported one yet. The initial (0,0) lies inside the
    // connection-bar strip, so an unset position must never read as "the
    // pointer is resting on the bar" -- that would keep the bar up forever on a
    // window the pointer has not entered.
    int last_mouse_x_ = 0;
    int last_mouse_y_ = 0;
    bool have_mouse_pos_ = false;
    // True while the session composites its own pointer into the surface.
    // WM_SETCURSOR only hides the system arrow while it does; otherwise the
    // client area would have no cursor at all (SetCursor(nullptr) removes it).
    bool remote_cursor_drawn_ = true;
    // Residual wheel deltas for sub-notch mice (a delta of 40 is a third of a
    // WHEEL_DELTA notch); an event leaves only the remainder here.
    int wheel_accum_v_ = 0;
    int wheel_accum_h_ = 0;
    bool pause_down_ = false;
    bool fullscreen_ = false;
    // Incremented once per dispatched kDeferredFullscreenToggle self-message;
    // drained to zero by PumpFullscreenToggleRequest from the main loop, off
    // the popup stack. A count (not a bool) keeps N same-frame requests as N
    // separate toggles; Close() resets it so none leak into a new session.
    int fullscreen_toggle_count_ = 0;
    ConnectionBar bar_;
    RECT saved_rect_{};
    LONG_PTR saved_style_ = 0;
};

}  // namespace

// Public seam for the icon geometry: the anonymous namespace above owns the
// drawing, and a test must be able to assert the pixels without a title-bar
// screenshot (WGC captures the composited frame, where a 16px mark is a few
// JPEG-blurred pixels). Forwards straight to the internal painter.
void PaintWindowIconPixelsForTest(uint32_t* bgra_top_down, int size) {
    PaintWindowIconPixels(bgra_top_down, size);
}

bool Win32KeyState::IsDown(uint8_t scancode, bool extended) const {
    for (const DownKey& key : down_) {
        if (key.scancode == scancode && key.extended == extended) return true;
    }
    return false;
}

Win32KeyAction Win32KeyState::Process(const KeyTranslation& key) {
    if (!key.forward) return Win32KeyAction::kIgnore;

    // Ctrl+Alt+End -> SAS is a PRODUCT REQUIREMENT, not mstsc evidence (there
    // is no binary proof of mstsc's Ctrl+Alt+End mapping). The End key is
    // swallowed for the whole chord so the remote never sees a bare End
    // scancode; the SAS command is raised only once, on a fresh press.
    const bool ctrl_down = IsDown(kWin32ScancodeCtrl, false) ||
                           IsDown(kWin32ScancodeCtrl, true);
    const bool alt_down = IsDown(kWin32ScancodeAlt, false) ||
                          IsDown(kWin32ScancodeAlt, true);
    if (key.scancode == kWin32ScancodeEnd && key.extended) {
        // The End was tracked as forwarded-down (pre-pressed before the chord):
        // swallowing its release would leak it into down_ and emit a phantom
        // key-up on focus loss. Remove the tracking record and forward the up
        // so the remote (which already saw the End down) sees the release too.
        const bool end_was_tracked = IsDown(kWin32ScancodeEnd, true);
        if (sas_end_held_) {
            if (key.release) {
                sas_end_held_ = false;
                if (end_was_tracked) {
                    for (auto it = down_.begin(); it != down_.end(); ++it) {
                        if (it->scancode == kWin32ScancodeEnd && it->extended) {
                            down_.erase(it);
                            break;
                        }
                    }
                    return Win32KeyAction::kForward;
                }
            }
            return Win32KeyAction::kIgnore;
        }
        // A held End auto-repeats while Ctrl+Alt is held: the repeat is NOT a
        // new SAS press, so it must not raise the command again (and must be
        // forwarded like any other auto-repeat). Only a truly new End down --
        // one not already tracked -- raises the SAS.
        if (!key.release && ctrl_down && alt_down && !end_was_tracked) {
            sas_end_held_ = true;
            return Win32KeyAction::kSendCtrlAltDel;
        }
    }

    if (key.release) {
        for (auto it = down_.begin(); it != down_.end(); ++it) {
            if (it->scancode == key.scancode && it->extended == key.extended) {
                down_.erase(it);
                break;
            }
        }
    } else if (!IsDown(key.scancode, key.extended)) {
        down_.push_back({key.scancode, key.extended});
    }
    return Win32KeyAction::kForward;
}

std::vector<InputEvent> Win32KeyState::ReleaseAll() {
    // Newest first (LIFO): the key pressed last is released first, which keeps
    // modifier combinations consistent while unwinding.
    std::vector<InputEvent> out;
    out.reserve(down_.size());
    for (auto it = down_.rbegin(); it != down_.rend(); ++it) {
        InputEvent e;
        e.kind = InputEvent::Kind::kKey;
        e.scancode = it->scancode;
        e.key_release = true;
        e.key_extended = it->extended;
        out.push_back(e);
    }
    down_.clear();
    sas_end_held_ = false;
    return out;
}

KeyTranslation TranslateWin32KeyMessage(uint32_t msg, uint32_t vk,
                                        uint32_t lparam,
                                        uint32_t (*vk_to_scancode)(uint32_t),
                                        WinKeyMode win_key_mode,
                                        bool fullscreen) {
    KeyTranslation out;

    // Only the four keyboard transitions are keys. Anything else (WM_CHAR,
    // WM_MOUSEMOVE, ...) must never be treated as a key-down.
    if (msg != kWin32WmKeyDown && msg != kWin32WmKeyUp &&
        msg != kWin32WmSysKeyDown && msg != kWin32WmSysKeyUp) {
        return out;
    }
    out.release = (msg == kWin32WmKeyUp || msg == kWin32WmSysKeyUp);
    bool extended = (lparam & (1u << 24)) != 0;

    // AltGr: Windows injects a pseudo Ctrl for AltGr (VK_CONTROL/VK_LCONTROL
    // with the extended bit). Drop it, otherwise every AltGr chord arrives as
    // Ctrl+Alt+key. A real right Ctrl reports VK_RCONTROL and is untouched.
    if (extended && (vk == VK_CONTROL || vk == VK_LCONTROL)) return out;

    // Right Alt: VK_RMENU, or VK_MENU carrying the extended bit (Windows uses
    // either depending on the message path), arrives as WM_SYSKEY*. Forward it
    // as set-1 scancode 0x38 + extended so the remote sees a real AltGr.
    if (vk == VK_RMENU || (vk == VK_MENU && extended)) {
        out.forward = true;
        out.scancode = 0x38;
        out.extended = true;
        return out;
    }

    // Alt+F4 (lParam bit 29 = context code) closes the local session window,
    // exactly like mstsc. It is never also forwarded, or the remote window
    // would close too.
    if (vk == VK_F4 && (lparam & (1u << 29)) != 0) return out;

    // Bits 16..23 of lParam hold the set-1 scancode of a real message ('A' is
    // VK 0x41 but scancode 0x1E; sending the VK as a scancode types another key
    // remotely, e.g. 0x41 is F7). VK-only synthetic messages (automation) carry
    // 0 there and fall back to the layout mapping.
    uint32_t scancode = (lparam >> 16) & 0xFF;
    const bool scancode_in_lparam = scancode != 0;
    if (scancode == 0) {
        // VK_PROCESSKEY (0xE5) is an IME marker with no key of its own. With no
        // scancode in lParam there is nothing real to send; mapping 0xE5 would
        // produce garbage. (When lParam does carry a scancode, that is used as
        // usual: an IME still reports the physical key there.)
        if (vk == VK_PROCESSKEY) return out;
        scancode = (vk_to_scancode != nullptr)
                       ? vk_to_scancode(vk)
                       : static_cast<uint32_t>(
                             MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        scancode &= 0xFF;
    }
    // No mapping: drop the event rather than forward scancode 0, which is not a
    // key and would type garbage on the remote.
    if (scancode == 0) return out;

    // A real message's bit24 is authoritative: the set-1 scancode cannot tell
    // numpad-off Home (0x47, not extended) from the nav-cluster Home
    // (0xE0 0x47, extended), and NumLock (0x45) is never extended. Only
    // synthetic / automation messages (lParam scancode field 0) fall back to
    // the virtual-key table, which lists keys whose scancode is inherently
    // 0xE0-prefixed.
    if (!scancode_in_lparam &&
        (IsInherentExtendedVirtualKey(vk) || scancode == 0x5B ||
         scancode == 0x5C)) {
        extended = true;
    }

    // Windows key policy. kRemote always forwards; kLocal keeps LWIN/RWIN for
    // the local shell; kFullscreenOnly forwards only while fullscreen.
    if ((scancode == 0x5B || scancode == 0x5C) &&
        !ForwardWinKey(win_key_mode, fullscreen)) {
        return out;
    }

    out.forward = true;
    out.scancode = static_cast<uint8_t>(scancode);
    out.extended = extended;
    return out;
}

std::unique_ptr<Window> CreateWin32Window(uint16_t width, uint16_t height,
                                          std::string& why) {
    auto w = std::make_unique<Win32Window>(width, height);
    if (!w->Start(why)) return nullptr;
    return w;
}

bool UseRoundedCorners(bool maximized, bool fullscreen) {
    // Only a restored, windowed frame has corners to round: a maximized or
    // borderless-fullscreen window owns the whole monitor edge.
    return !maximized && !fullscreen;
}

bool HideLocalCursorForHit(int hit_code, bool over_connection_bar,
                           bool remote_cursor_drawn) {
    // HTCLIENT == 1; spelled literally because win32_frame_theme.h stays
    // windows.h-free. The connection bar is our own chrome drawn inside the
    // client rect, so it keeps the system arrow like the non-client frame.
    //
    // Hiding the system arrow is only correct while the session paints its own
    // pointer. SetCursor(NULL) removes the cursor from the screen, so doing it
    // when the remote sprite is hidden (TS_PTR_NULL_ATTR) or not sent yet leaves
    // the picture with no cursor at all.
    constexpr int kHtClient = 1;
    return hit_code == kHtClient && !over_connection_bar &&
           remote_cursor_drawn;
}

int ScaleForDpi(int value, int dpi) {
    if (value <= 0) return value;
    if (dpi <= 0) dpi = 96;
    // Round-half-up: add half the divisor before truncating. The 64-bit
    // intermediate prevents value*dpi from overflowing int near INT_MAX.
    const int64_t scaled =
        (static_cast<int64_t>(value) * dpi + 96 / 2) / 96;
    return scaled > INT_MAX ? INT_MAX : static_cast<int>(scaled);
}

ConnectionBarConfig DpiScaledBarConfig(int window_dpi) {
    ConnectionBarConfig cfg;
    cfg.height = ScaleForDpi(cfg.height, window_dpi);
    cfg.reveal_zone = ScaleForDpi(cfg.reveal_zone, window_dpi);
    cfg.button_size = ScaleForDpi(cfg.button_size, window_dpi);
    cfg.button_margin = ScaleForDpi(cfg.button_margin, window_dpi);
    return cfg;
}

int UnscaleForDpi(int value, int dpi) {    if (value <= 0) return value;
    if (dpi <= 0) dpi = 96;
    // Inverse of ScaleForDpi with the same guards: (value*96 + dpi/2)/dpi.
    const int64_t unscaled =
        (static_cast<int64_t>(value) * 96 + dpi / 2) / dpi;
    return unscaled > INT_MAX ? INT_MAX : static_cast<int>(unscaled);
}

}  // namespace rtsc::ui

#endif  // _WIN32
