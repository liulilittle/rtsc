// UI window abstraction.
//
// The RDP client needs three things from a windowing system: a surface to draw
// into, a way to present it, and a stream of keyboard/mouse events. This header
// keeps those three behind one interface so the protocol/graphics layers never
// touch a platform API. A headless backend is always available (tests, CI);
// Win32 / X11 / Wayland backends plug in behind the same interface.

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/ui/surface.h"

// windows.h defines an object-like CreateWindow macro, which would rewrite the
// factory declared below (and every call to it) into CreateWindowA/W. Undefine
// it here so the platform-neutral name survives regardless of include order.
#ifdef CreateWindow
#undef CreateWindow
#endif

namespace rtsc::clipboard {
class Clipboard;
}  // namespace rtsc::clipboard

namespace rtsc::ui {

// The zoom presets offered by the View menu and the title-bar system menu:
// 50% .. 500% in 25% steps, with 50% and 75% first, matching mstsc's list.
// This is the single source of truth: the window uses it to label and tick its
// menu items and the view layer uses it to map a menu command to a zoom factor.
inline constexpr int kZoomPresetCount = 13;
inline constexpr double kZoomPresetValues[kZoomPresetCount] = {
    0.50, 0.75, 1.00, 1.25, 1.50, 1.75, 2.00,
    2.50, 3.00, 3.50, 4.00, 4.50, 5.00,
};

// The number of zoom presets. A function rather than a bare constant so a test
// can assert on it without tripping C4127 (constant condition) under /WX.
inline int ZoomPresetCount() { return kZoomPresetCount; }

// The zoom factor (1.0 == 1:1) of preset `index` (0 .. kZoomPresetCount-1).
// index 0 is 50%, index 2 is 100%, index 12 is 500%.
inline double ZoomPresetZoom(int index) {
    if (index < 0 || index >= kZoomPresetCount) return 1.0;
    return kZoomPresetValues[index];
}

// The menu label of preset `index`, e.g. "50%".
inline const char* ZoomPresetLabel(int index) {
    static const char* const kLabels[kZoomPresetCount] = {
        "50%",  "75%",  "100%", "125%", "150%", "175%", "200%",
        "250%", "300%", "350%", "400%", "450%", "500%",
    };
    if (index < 0 || index >= kZoomPresetCount) return "100%";
    return kLabels[index];
}

// The zoom label for the View menu's "缩放" submenu title. Unlike the
// preset tick marks, this reflects the actual state: an exact percentage for
// a preset or wheel-zoomed zoom, and "fit" while fit mode is active. It must
// agree with ZoomStatusText so the menu and the window title never drift.
// Lives in the ui layer (not rtsc::client) so the window can label its menu
// without linking the client library.
inline std::string ZoomMenuText(double zoom, bool fit) {
    if (fit) return "fit";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.0f%%", zoom * 100.0);
    return std::string(buf);
}

// The preset nearest to `zoom`, or -1 when the zoom is not on a preset (a
// wheel-driven value, or fit mode). Used to tick the menu item that matches
// the current zoom.
inline int ZoomPresetIndex(double zoom) {
    for (int i = 0; i < kZoomPresetCount; ++i) {
        if (std::fabs(zoom - kZoomPresetValues[i]) < 1e-9) return i;
    }
    return -1;
}

// Client-side UI command ids carried by InputEvent::kUiCommand. The window
// backend turns its menu items into these; they are never forwarded to the
// server. kCmdZoomPresetFirst..kCmdZoomPresetLast address the zoom presets by
// index (0 .. kZoomPresetCount-1).
constexpr uint8_t kCmdZoomPresetFirst = 1;
constexpr uint8_t kCmdZoomPresetLast = 13;
constexpr uint8_t kCmdFit = 14;              // fit the remote desktop to the window
constexpr uint8_t kCmdToggleSmartSizing = 15;  // same as fit, as a menu toggle
constexpr uint8_t kCmdToggleFullscreen = 16;
constexpr uint8_t kCmdConnectionInfo = 17;
constexpr uint8_t kCmdToggleSmartCard = 18;
// Send the Secure Attention Sequence (Ctrl+Alt+Del) to the remote session.
// PRODUCT REQUIREMENT, NOT mstsc EVIDENCE: the window backend raises this from
// Ctrl+Alt+End so the protocol layer can send EncodeCtrlAltDel(). There is no
// binary evidence for mstsc's Ctrl+Alt+End mapping (docs/spec/input-evidence.md
// lists it as still unverified).
// Send a Ctrl+Alt+Del to the remote session. The window backend raises this for
// the Ctrl+Alt+End chord on Windows (mstsc's documented SAS shortcut); the
// protocol layer encodes it as a dedicated PDU, never as forwarded input.
constexpr uint8_t kCmdSendCtrlAltDel = 19;
constexpr uint8_t kCmdHelp = 21;
// Pause/Break. A bare 0x45 is NumLock's scancode, not Pause: the protocol layer
// must send EncodePauseKey()'s CTRL(EXTENDED1) + NUMLOCK sequence instead.
constexpr uint8_t kCmdSendPause = 22;
// Save the remote desktop as a 32bpp BMP. The front-end supplies the path and
// writes the file; the window backend only raises the command.
constexpr uint8_t kCmdSaveScreenshot = 23;
// Save the current connection settings as an .rdp file. The front-end supplies
// the path and writes the file.
constexpr uint8_t kCmdSaveConnectionFile = 24;
// Cycle the Windows-key routing local -> remote -> fullscreen-only. The item is
// a state cycle (mstsc's "Apply Windows key combinations" has the same three
// choices), so the command raises and the front-end owns the next mode.
constexpr uint8_t kCmdCycleWinKey = 25;
// Disconnect the session: the front-end closes every window of the session.
// Raised by the "连接>断开" menu so one monitor window tearing down the
// connection closes all of them (menu "断开" = end the session, not "close one
// view").
constexpr uint8_t kCmdDisconnect = 26;

namespace detail {
// Compile-time guard: every client-side command id must be distinct. A
// duplicated id silently maps one menu item onto another (the 19/19 clash
// between kCmdHelp and kCmdSendCtrlAltDel made "帮助" raise a SAS).
constexpr bool UiCommandIdsAreUnique() {
    constexpr uint8_t kSingles[] = {
        kCmdFit,          kCmdToggleSmartSizing, kCmdToggleFullscreen,
        kCmdConnectionInfo, kCmdToggleSmartCard, kCmdSendCtrlAltDel,
        kCmdHelp, kCmdSendPause, kCmdSaveScreenshot,
        kCmdSaveConnectionFile, kCmdCycleWinKey, kCmdDisconnect,
    };
    for (uint8_t id = kCmdZoomPresetFirst; id <= kCmdZoomPresetLast; ++id) {
        for (uint8_t single : kSingles) {
            if (id == single) return false;
        }
    }
    for (size_t i = 0; i < sizeof(kSingles); ++i) {
        for (size_t j = i + 1; j < sizeof(kSingles); ++j) {
            if (kSingles[i] == kSingles[j]) return false;
        }
    }
    return true;
}
}  // namespace detail

static_assert(kCmdZoomPresetFirst <= kCmdZoomPresetLast,
              "zoom preset command range is inverted");
static_assert(detail::UiCommandIdsAreUnique(),
              "kCmd* UI command ids must be pairwise distinct");

// Where the Windows key is applied. mstsc's "Apply Windows key combinations"
// setting has the same three choices. The default is kRemote: mstsc sends Win
// keys to the remote session (docs/spec/input-evidence.md E5 shows no
// exclusion at the dispatch site), so forwarding is the compatible default.
enum class WinKeyMode : uint8_t {
    kLocal = 0,
    kRemote = 1,
    kFullscreenOnly = 2,
};

// True when the Windows keys (LWIN/RWIN) belong to the remote session.
// mstsc "Apply Windows key combinations": kRemote always forwards, kLocal never
// does, and kFullscreenOnly forwards only while the window is fullscreen.
constexpr bool ForwardWinKey(WinKeyMode mode, bool fullscreen) {
    return mode == WinKeyMode::kRemote ||
           (mode == WinKeyMode::kFullscreenOnly && fullscreen);
}

// The state the window needs in order to label and tick its view menu items.
// Kept platform neutral so rtsc::ui does not depend on rtsc::client.
struct ViewMenuState {
    double zoom = 1.0;        // 1.0 == 1:1
    // Smart sizing (fit to window) is off by default: the default view is 1:1
    // (contract view.h:86-87 / tools/rtsc_gui/main.cpp:304-306).
    bool fit = false;         // smart sizing (fit to window)
    bool fullscreen = false;
    bool smart_card = true;   // smart card redirection requested
    // Which way the Windows key is routed; reported to the menu so the item
    // label can state the current mode instead of a bare tick. kRemote is the
    // mstsc-compatible default (window.h ForwardWinKey).
    WinKeyMode win_key_mode = WinKeyMode::kRemote;
};

// A normalised input event. The platform backend translates native events into
// this shape; the protocol layer turns them into Fast-Path input events.
struct InputEvent {
    enum class Kind : uint8_t {
        kNone,
        kKey,
        kMouseMove,
        kMouseButton,
        kMouseWheel,
        // Relative pointer movement (TS_FP_POINTERX_EVENT /
        // TS_POINTERX_EVENT). x/y carry a signed delta, not an absolute
        // position: unlike the other mouse kinds these fields are int16.
        kRelative,
        kClose,
        kUiCommand,  // client-side UI command (not forwarded to the server)
        kUnicode,    // one UTF-16 code unit typed as text (debug injection)
        kSync,       // sync NumLock/CapsLock/ScrollLock toggle state ([MS-RDPBCGR] 2.2.8.1.2.1)
    };

    Kind kind = Kind::kNone;

    // kKey
    uint8_t scancode = 0;
    bool key_release = false;
    bool key_extended = false;

    // kMouseMove
    uint16_t x = 0;
    uint16_t y = 0;

    // kRelative: signed pointer delta ([MS-RDPBCGR] 2.2.8.1.2.2.4 / .1.3.1.1.4).
    // The fields reuse x/y, so a relative event stores its int16 deltas there
    // and the encoder reads them back through this alias-free narrowing (the
    // wire form is two's complement in 16 bits either way).
    int16_t dx = 0;
    int16_t dy = 0;

    // kMouseButton (button: 1 = left, 2 = right, 3 = middle, 4 = X1, 5 = X2)
    uint8_t button = 0;
    bool button_down = false;

    // kMouseWheel (positive = up / right). `horizontal` selects the HWHEEL
    // pointer flag; Win32 delivers horizontal scrolling as WM_MOUSEHWHEEL.
    int16_t wheel_delta = 0;
    bool horizontal = false;

    // kUiCommand: one of the kCmd* ids above (zoom preset index, fit, smart
    // sizing, fullscreen, connection info, smart card).
    uint8_t command = 0;

    // kUnicode: one UTF-16 code unit (TS_FP_UNICODE_KEYBOARD_EVENT). The
    // release flag is key_release, shared with kKey.
    uint16_t unicode_code = 0;

    // kSync: toggle flags ([MS-RDPBCGR] 2.2.8.1.2.1). bit 0 = ScrollLock,
    // bit 1 = NumLock, bit 2 = CapsLock.
    uint8_t sync_flags = 0;
};

#if defined(_WIN32)
// ---- Win32 key-message translation -------------------------------------
//
// The Win32 backend turns WM_KEYDOWN / WM_KEYUP / WM_SYSKEYDOWN / WM_SYSKEYUP
// into set-1 scancode key events ([MS-RDPBCGR] 2.2.8.1.2.2). The translation is
// a pure function of (message, virtual key, lParam) so it is testable without an
// HWND or an interactive desktop. The four message ids are mirrored as plain
// constants so this header stays free of windows.h.
//
// `vk_to_scancode` is the layout mapper (MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
// nullptr selects it. Tests inject a fake so the mapper's behaviour and its
// zero result are exercised deterministically.
struct KeyTranslation {
    // False when the message must be DROPPED instead of forwarded: the AltGr
    // pseudo-Ctrl, and any key whose scancode cannot be resolved (a scancode of
    // 0 on the wire is not a key and would type garbage remotely).
    bool forward = false;
    uint8_t scancode = 0;
    bool release = false;
    bool extended = false;
};

inline constexpr uint32_t kWin32WmKeyDown = 0x0100;
inline constexpr uint32_t kWin32WmKeyUp = 0x0101;
inline constexpr uint32_t kWin32WmSysKeyDown = 0x0104;
inline constexpr uint32_t kWin32WmSysKeyUp = 0x0105;

// AltGr reaches Windows as a pseudo Ctrl (VK_CONTROL / VK_LCONTROL with the
// extended bit set) plus a right Alt (VK_RMENU, or VK_MENU with the extended
// bit, delivered as WM_SYSKEYDOWN). The pseudo Ctrl is dropped so the remote
// does not see Ctrl+AltGr chords; the right Alt is forwarded as set-1 scancode
// 0x38 with the extended flag. A real right Ctrl (VK_RCONTROL) is unaffected.
//
// Only the four WM_KEYDOWN/UP and WM_SYSKEYDOWN/UP ids are keyboard transitions;
// anything else is dropped. `win_key_mode` and `fullscreen` gate the Windows
// keys (LWIN/RWIN) through ForwardWinKey(): kRemote forwards them, kLocal keeps
// them local, and kFullscreenOnly forwards them only in fullscreen.
// The default is kRemote to match mstsc (docs/spec/input-evidence.md E5).
KeyTranslation TranslateWin32KeyMessage(
    uint32_t msg, uint32_t vk, uint32_t lparam,
    uint32_t (*vk_to_scancode)(uint32_t vk) = nullptr,
    WinKeyMode win_key_mode = WinKeyMode::kRemote, bool fullscreen = false);

// Set-1 scancodes the backend reasons about. They mirror rtsc::proto's named
// scancodes; window.h stays free of the protocol header.
inline constexpr uint8_t kWin32ScancodeCtrl = 0x1D;
inline constexpr uint8_t kWin32ScancodeAlt = 0x38;
inline constexpr uint8_t kWin32ScancodeEnd = 0x4F;

// What the backend does with one translated key message.
enum class Win32KeyAction : uint8_t {
    kIgnore = 0,      // drop (AltGr pseudo Ctrl, unmappable, IME marker)
    kForward,         // emit `key` as a Fast-Path key event
    kSendCtrlAltDel,  // raise kCmdSendCtrlAltDel instead of forwarding
};

// Tracks every key the backend has forwarded as down, so focus loss / close can
// release them (R1 reconciliation). This is an engineering implementation keyed
// off observable focus messages (WM_KILLFOCUS / WM_ACTIVATE(WA_INACTIVE) /
// WM_CLOSE); it does NOT claim to match mstsc's unverified trigger timing.
class Win32KeyState {
 public:
    // Consumes one translated message. A forwarded key is tracked; the
    // Ctrl+Alt+End chord yields kSendCtrlAltDel and the End key is swallowed
    // for the whole chord so no bare End scancode reaches the remote.
    Win32KeyAction Process(const KeyTranslation& key);

    // True when scancode+extended is currently forwarded-down.
    bool IsDown(uint8_t scancode, bool extended) const;

    // Key-up events for every still-down key, newest first (LIFO), then clears
    // the set. The backend appends these to its event queue on focus loss.
    std::vector<InputEvent> ReleaseAll();

    size_t down_count() const { return down_.size(); }

 private:
    struct DownKey {
        uint8_t scancode;
        bool extended;
    };
    std::vector<DownKey> down_;
    bool sas_end_held_ = false;
};
#endif  // defined(_WIN32)

class Window {
 public:
    virtual ~Window() = default;

    // The RGBA surface to draw into. Present() makes it visible.
    virtual Surface& surface() = 0;
    virtual void Present() = 0;

    // Presents only the given client-area rectangle. A remote desktop
    // session is idle most of the time and, when it is not, the server sends
    // small rectangles (a caret, a highlight, a window being dragged), so a
    // backend that can upload a sub-rectangle must do that instead of
    // re-uploading the whole surface for every update. The default forwards
    // to Present() so backends without partial upload (X11, Wayland, the
    // headless stub) stay correct.
    virtual void PresentRect(int /*x*/, int /*y*/, int /*w*/, int /*h*/) {
        Present();
    }

    // Flushes a frame that was staged through one or more PresentRect calls.
    // A backend whose presentation itself waits for the display refresh (the
    // Direct2D target) must not present per rectangle: that would pay one
    // refresh wait per region. Such a backend stages uploads in PresentRect and
    // presents once here, after the caller has staged every rectangle of the
    // frame. The default is a no-op because every other backend already
    // presented inside PresentRect.
    virtual void EndFrame() {}

    // Dequeues one pending input event. Returns false when the queue is empty.
    virtual bool PollEvent(InputEvent& out) = 0;

    virtual void Close() = 0;
    virtual bool closed() const = 0;
    virtual const char* backend_name() const = 0;

    // Resizes the backend's surface (and its native backing store) to the given
    // client-area size. The default is a no-op so backends without a resizable
    // buffer (X11 / Wayland) do not have to implement it; Win32 and headless do.
    virtual void Resize(uint16_t width, uint16_t height) {
        (void)width;
        (void)height;
    }

    // Updates the window title. The default is a no-op (e.g. headless).
    virtual void SetTitle(const std::string& title) { (void)title; }

    // Toggles borderless fullscreen (maximised, caption/menu/border hidden).
    // The default is a no-op so backends without a window (headless) and the
    // X11/Wayland backends, which manage the surface themselves, keep working.
    virtual void SetFullscreen(bool on) { (void)on; }
    virtual bool fullscreen() const { return false; }

    // Requests that the fullscreen toggle be applied on a LATER message-pump
    // iteration, never synchronously inside the caller's WM_COMMAND/TrackPopupMenu
    // dispatch stack. Entering/leaving fullscreen swaps the menu/style
    // (SetMenu(nullptr) + WS_POPUP) and re-enters the window message machinery;
    // doing that while a popup menu is still dispatching can land the window on
    // WM_CLOSE and exit the process. The default is a no-op (headless/X11/Wayland
    // have no such re-entrancy); the Win32 backend posts a self-message.
    virtual void RequestFullscreenToggle() {}

    // Drains all fullscreen-toggle requests accumulated since the last pump
    // and returns how many were pending (0 when none). The front-end applies
    // one toggle per returned request, so N requests in one frame produce N
    // toggles and never coalesce into one. Default 0 so other backends need
    // not act.
    virtual int PumpFullscreenToggleRequest() { return 0; }

    // True while the fullscreen connection bar is shown (Win32). The bar is a
    // client-side overlay: it reveals at the top edge, auto-hides, and its
    // buttons (pin/minimize/close) are handled locally. The default is false
    // for backends without the overlay.
    virtual bool connection_bar_visible() const { return false; }

    // Tells the window whether the session is compositing its own pointer into
    // the surface. Hiding the local arrow is only right while it is: a hidden
    // remote cursor (TS_PTR_NULL_ATTR) or a server that has not sent a pointer
    // shape yet would otherwise leave the client area with no cursor at all.
    // The default is true in spirit (a backend that does not draw its own
    // pointer must keep the system one), which is why the member starts true.
    virtual void SetRemoteCursorDrawn(bool drawn) { (void)drawn; }

    // Selects where the Windows key is applied (see WinKeyMode). The default is
    // a no-op so backends without Win-key handling (headless, X11, Wayland)
    // keep working; Win32 gates its forwarding with this mode. The default mode
    // is kRemote: mstsc sends Win keys to the remote session (input-evidence.md
    // E5), so forwarding is the compatible baseline.
    virtual void SetWinKeyMode(WinKeyMode mode) { (void)mode; }
    virtual WinKeyMode win_key_mode() const { return WinKeyMode::kRemote; }

    // Publishes the view state the window uses to label and tick its menu
    // items (zoom percent, smart sizing, fullscreen, smart card).
    virtual void SetViewMenuState(const ViewMenuState& state) { (void)state; }

    // Registers a callback invoked when the local clipboard changed (Win32:
    // WM_CLIPBOARDUPDATE). The CLIPRDR channel handler uses it to push the new
    // clipboard formats to the server. The default is a no-op so backends
    // without a clipboard observer (headless, X11, Wayland) keep working.
    virtual void SetClipboardChangeCallback(std::function<void()> callback) {
        (void)callback;
    }

    // Installs the platform clipboard backend the window uses to publish local
    // clipboard content (Win32: write CF_HDROP on drag-and-drop). The default
    // is a no-op so backends without a clipboard backend keep working.
    virtual void SetClipboard(rtsc::clipboard::Clipboard* clipboard) {
        (void)clipboard;
    }

    // The native window handle (HWND on Win32, Window on X11, ...) or nullptr.
    // The front-end uses it to parent a native dialog (the connection
    // information dialog). The default is nullptr (headless / no window).
    virtual void* native_handle() const { return nullptr; }

    // Test hook: enqueue an event as if the platform had produced it.
    virtual void PushEventForTest(const InputEvent& event) = 0;
};

// Creates a window. An empty `backend` means the platform default. Returns
// nullptr with `why` set when no backend can serve the request (e.g. headless
// CI without a display). The "headless" backend is always available.
std::unique_ptr<Window> CreateWindow(uint16_t width, uint16_t height,
                                     const std::string& backend, std::string& why);

// Toggles fullscreen on every window (borderless, covering its monitor, caption
// and menu hidden). Each window flips from its own current state, so a
// multi-monitor session enters and leaves fullscreen together. The front-end
// raises this from kCmdToggleFullscreen; the toggle is a kUiCommand and must
// never reach the input encoder (EncodeInput turns it into nothing).
void ToggleFullscreen(const std::vector<std::unique_ptr<Window>>& windows);

// Test seam for the window icon geometry. Paints the mark into a top-down
// 32-bpp BGRA buffer of `size` * `size` pixels. Exposed because a 16px icon
// cannot be judged from a WGC screenshot (JPEG blur), while a blank icon is
// exactly what the title bar shows when the geometry collapses.
void PaintWindowIconPixelsForTest(uint32_t* bgra_top_down, int size);

}  // namespace rtsc::ui
