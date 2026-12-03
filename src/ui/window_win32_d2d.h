// Presenter selection and dirty-rectangle geometry for the Win32 backend.
//
// RTSC_RENDER picks which presenter PresentRect drives: "d2d" selects the
// Direct2D presenter in window_win32_d2d.cpp, everything else (including an
// unset variable) selects the GDI DIB path in window_win32.cpp. The D2D
// presenter is opt-in: it exists so the GDI path can be compared against it at
// runtime and so a failure can silently drop back to GDI.
//
// The functions below carry no Windows or COM types, so the selection rules and
// the dirty-rectangle clipping are testable without creating a window.

#pragma once

#include <cstdint>

#if defined(_WIN32)
#include <functional>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <d2d1.h>

#include "rtsc/ui/surface.h"
#endif

namespace rtsc::ui {
namespace win32 {

enum class Renderer : uint8_t {
    kGdi = 0,
    kD2d = 1,
};

// Maps one RTSC_RENDER value to a Renderer. "d2d" (ASCII case-insensitive)
// selects kD2d; a null pointer, an empty string, "gdi" and any unrecognised
// value select kGdi, so an invalid setting can never leave the session without
// a working presenter.
Renderer ParseRenderer(const char* value);

// Reads RTSC_RENDER through _dupenv_s and maps it through ParseRenderer.
Renderer RendererFromEnvironment();

// A half-open rectangle [left, right) x [top, bottom) clipped to a surface.
struct DirtyRect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    bool empty() const { return left >= right || top >= bottom; }
    int width() const { return right - left; }
    int height() const { return bottom - top; }
};

// Clips (x, y, w, h) to a surface_w x surface_h surface. A non-positive width,
// height or surface dimension yields an empty rect, as does a request that lies
// entirely outside the surface.
DirtyRect ClipDirtyRect(int x, int y, int w, int h, int surface_w,
                        int surface_h);

#if defined(_WIN32)

// Direct2D presenter for one Win32Window: an ID2D1HwndRenderTarget plus one
// persistent bitmap of the whole surface.
//
// The target is created without D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE
// because a GDI-compatible HwndRenderTarget rejects an R8G8B8A8 target
// (D2DERR_UNSUPPORTED_PIXEL_FORMAT). The connection bar is therefore not drawn
// through ID2D1GdiInteropRenderTarget: the window backend paints it into a DIB
// and hands that strip to Compose(), which composites it as a B8G8R8A8 overlay
// bitmap on top of the surface bitmap.
//
// Every method is non-throwing and returns false on a D2D failure. Present's
// false means "this frame could not be presented"; the window backend then
// drops the presenter and finishes the frame on the GDI path. Repaint's false
// means the same for a WM_PAINT. A target that reports
// D2DERR_RECREATE_TARGET is rebuilt here, not dropped.
class D2dPresenter final {
 public:
    D2dPresenter() = default;
    ~D2dPresenter();

    D2dPresenter(const D2dPresenter&) = delete;
    D2dPresenter& operator=(const D2dPresenter&) = delete;

    // Creates the factory, the render target and the surface bitmap.
    bool Initialize(HWND hwnd, uint16_t width, uint16_t height);

    // Resizes the render target and the surface bitmap.
    bool Resize(uint16_t width, uint16_t height);

    // Uploads the clipped dirty rectangle of `surface`. Staging only: the
    // frame is published by Draw() once per frame (batch942-V2), because the
    // target waits for the display refresh on every present.
    bool Present(const Surface& surface, int x, int y, int w, int h);

    // Stages the whole surface for WM_PAINT without presenting (batch942-V4).
    // The caller composites the connection bar and then calls Draw() once, so
    // one message never waits for more than one refresh.
    bool RepaintStaged(const Surface& surface);

    // Stages and presents in one call. Kept for callers that own the whole
    // frame themselves; the window's WM_PAINT uses RepaintStaged + Draw().
    bool Repaint(const Surface& surface);

    // Replaces the overlay strip: `bgra` holds `height` rows of `width` pixels
    // in B8G8R8A8 (a top-down 32bpp DIB's native order) and is composited
    // after the surface bitmap. A null pointer or zero height removes it.
    bool Compose(const uint8_t* bgra, int width, int height);

    // Composites the current surface bitmap and overlay and presents. Compose()
    // only uploads the overlay, so the caller runs this in the same frame to
    // show the new bar state immediately instead of one frame later.
    bool Draw();

    // Releases the target, the bitmaps and the factory.
    void Shutdown();

    bool ready() const { return target_ != nullptr; }

 private:
    bool CreateDeviceResources();
    void ReleaseDeviceResources();
    bool Upload(const Surface& surface, const DirtyRect& span);
    bool DrawFrame();

    HWND hwnd_ = nullptr;
    uint16_t width_ = 0;
    uint16_t height_ = 0;
    uint16_t bitmap_width_ = 0;   // surface bitmap size
    uint16_t bitmap_height_ = 0;
    bool has_frame_ = false;      // bitmap holds a complete frame
    // Set by CreateDeviceResources, Resize and Upload's mismatch path: the next
    // Present must upload the whole surface because the bitmap does not describe
    // it. Cleared once a full upload succeeds. Compose() does NOT touch this: it
    // replaces the overlay strip only, and the surface bitmap keeps its frame.
    bool needs_full_upload_ = false;

    ID2D1Factory* factory_ = nullptr;
    ID2D1HwndRenderTarget* target_ = nullptr;
    ID2D1Bitmap* bitmap_ = nullptr;
    ID2D1Bitmap* overlay_ = nullptr;
    int overlay_width_ = 0;
    int overlay_height_ = 0;
};

#endif  // _WIN32


}  // namespace win32
}  // namespace rtsc::ui
