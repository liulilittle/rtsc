// Direct2D presenter for the Win32 window backend (RTSC_RENDER=d2d).
//
// The presenter owns one ID2D1HwndRenderTarget and one persistent bitmap the
// size of the Surface. Present() clips the dirty rectangle, uploads only that
// rectangle with CopyFromMemory, then draws the bitmap. WM_PAINT repaints
// without uploading.
//
// Pixel order: ui::Surface is RGBA8888 (byte 0 is red), so the surface bitmap
// is DXGI_FORMAT_R8G8B8A8_UNORM. The connection bar is drawn by the window
// backend's GDI code into a top-down 32bpp DIB (B8G8R8A8) and composited as an
// overlay bitmap, because a GDI-compatible render target would refuse the
// R8G8B8A8 surface bitmap (probe: D2DERR_UNSUPPORTED_PIXEL_FORMAT 0x88982F80).
//
// Every failure is reported by a false return, never by a message or an abort:
// the window backend then finishes the frame on its GDI path.

#include "window_win32_d2d.h"

#if defined(_WIN32)

#include <d2d1helper.h>

#include <cstdlib>

namespace rtsc::ui {
namespace win32 {

namespace {

// The Surface layout (byte 0 = red) as a DXGI format. B8G8R8A8 would swap red
// and blue; see include/rtsc/ui/surface.h.
constexpr DXGI_FORMAT kSurfaceFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
// A 32bpp top-down DIB stores B, G, R, A; the GDI-drawn overlay is uploaded in
// its native order so the two never pass through a conversion.
constexpr DXGI_FORMAT kOverlayFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

D2D1_BITMAP_PROPERTIES BitmapProperties(DXGI_FORMAT format) {
    D2D1_BITMAP_PROPERTIES props{};
    props.pixelFormat = D2D1::PixelFormat(format, D2D1_ALPHA_MODE_IGNORE);
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;
    return props;
}

}  // namespace

Renderer ParseRenderer(const char* value) {
    if (value == nullptr) return Renderer::kGdi;
    // Only the exact token selects D2D; a near-miss must stay on the path that
    // always works.
    if (_stricmp(value, "d2d") == 0) return Renderer::kD2d;
    return Renderer::kGdi;
}

Renderer RendererFromEnvironment() {
#if defined(_MSC_VER)
    char* value = nullptr;
    size_t len = 0;
    if (_dupenv_s(&value, &len, "RTSC_RENDER") != 0 || value == nullptr) {
        // D2D is the default presenter; only the explicit "gdi" token opts
        // back into the GDI path.
        return Renderer::kD2d;
    }
    const Renderer renderer = ParseRenderer(value);
    std::free(value);
    return renderer;
#else
    // Environment probing is MSVC-only today; the default presenter is D2D.
    return Renderer::kD2d;
#endif
}

DirtyRect ClipDirtyRect(int x, int y, int w, int h, int surface_w,
                        int surface_h) {
    DirtyRect out;
    if (w <= 0 || h <= 0 || surface_w <= 0 || surface_h <= 0) return out;
    const int left = x > 0 ? x : 0;
    const int top = y > 0 ? y : 0;
    const int right = (x + w) < surface_w ? (x + w) : surface_w;
    const int bottom = (y + h) < surface_h ? (y + h) : surface_h;
    if (left >= right || top >= bottom) return out;
    out.left = left;
    out.top = top;
    out.right = right;
    out.bottom = bottom;
    return out;
}

D2dPresenter::~D2dPresenter() { Shutdown(); }

void D2dPresenter::Shutdown() {
    ReleaseDeviceResources();
    if (factory_ != nullptr) {
        factory_->Release();
        factory_ = nullptr;
    }
    hwnd_ = nullptr;
}

bool D2dPresenter::Initialize(HWND hwnd, uint16_t width, uint16_t height) {
    if (hwnd == nullptr || width == 0 || height == 0) return false;
    hwnd_ = hwnd;
    width_ = width;
    height_ = height;
    if (factory_ == nullptr) {
        ID2D1Factory* factory = nullptr;
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                     &factory))) {
            return false;
        }
        factory_ = factory;
    }
    return CreateDeviceResources();
}

bool D2dPresenter::CreateDeviceResources() {
    if (factory_ == nullptr || hwnd_ == nullptr) return false;
    ReleaseDeviceResources();
    if (width_ == 0 || height_ == 0) return false;

    // No D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE: that usage rejects an
    // R8G8B8A8 target, and the connection bar is composited as a bitmap
    // instead of being drawn through ID2D1GdiInteropRenderTarget.
    const D2D1_RENDER_TARGET_PROPERTIES target_props =
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(kSurfaceFormat, D2D1_ALPHA_MODE_IGNORE));
    // batch942-V1: present only on the display refresh (present options NONE).
    // ID2D1HwndRenderTarget presents inside EndDraw; the "immediately" option
    // makes it skip waiting for the refresh (Microsoft Learn,
    // D2D1_PRESENT_OPTIONS: "does not wait until the display refreshes to
    // present"), so a frame can be scanned out while the next one is being
    // presented -- the horizontal tear a game shows without vertical sync. The
    // GDI path never had this problem because WM_PAINT is scheduled by the
    // DWM; the D2D target must not opt out of the same synchronisation.
    const D2D1_HWND_RENDER_TARGET_PROPERTIES hwnd_props =
        D2D1::HwndRenderTargetProperties(
            hwnd_, D2D1::SizeU(width_, height_),
            D2D1_PRESENT_OPTIONS_NONE);
    ID2D1HwndRenderTarget* target = nullptr;
    if (FAILED(factory_->CreateHwndRenderTarget(target_props, hwnd_props,
                                                &target))) {
        return false;
    }
    target_ = target;
    // One surface pixel MUST be one screen pixel. An HwndRenderTarget works in
    // DIPs and takes its DPI from the system setting, while `width_`/`height_`
    // are the surface's PHYSICAL pixel counts (the view layer scales the remote
    // desktop itself, in pixels, and the window's client area is in pixels too).
    // At 120 DPI (125%) Direct2D would draw every DIP as 1.25 physical pixels:
    // the picture would be blown up by a quarter and its right and bottom
    // quarter cut off by the client area -- the operator's "various
    // deformations". Pinning the target to 96 DPI makes a DIP equal a pixel, so
    // DrawFrame's RectF(0, 0, width_, height_) really is the whole client area.
    target_->SetDpi(96.0f, 96.0f);

    ID2D1Bitmap* bitmap = nullptr;
    if (FAILED(target_->CreateBitmap(D2D1::SizeU(width_, height_), nullptr, 0,
                                     BitmapProperties(kSurfaceFormat),
                                     &bitmap))) {
        ReleaseDeviceResources();
        return false;
    }
    bitmap_ = bitmap;
    bitmap_width_ = width_;
    bitmap_height_ = height_;
    has_frame_ = false;
    needs_full_upload_ = true;
    return true;
}

void D2dPresenter::ReleaseDeviceResources() {
    if (overlay_ != nullptr) {
        overlay_->Release();
        overlay_ = nullptr;
    }
    overlay_width_ = 0;
    overlay_height_ = 0;
    if (bitmap_ != nullptr) {
        bitmap_->Release();
        bitmap_ = nullptr;
    }
    bitmap_width_ = 0;
    bitmap_height_ = 0;
    has_frame_ = false;
    needs_full_upload_ = false;
    if (target_ != nullptr) {
        target_->Release();
        target_ = nullptr;
    }
}

bool D2dPresenter::Resize(uint16_t width, uint16_t height) {
    if (target_ == nullptr) return false;
    if (width == 0 || height == 0) return false;
    if (width == width_ && height == height_) return true;

    width_ = width;
    height_ = height;
    // Resize keeps the device; a lost device is reported by
    // D2DERR_RECREATE_TARGET and rebuilt in CreateDeviceResources.
    if (FAILED(target_->Resize(D2D1::SizeU(width, height)))) {
        return CreateDeviceResources();
    }
    if (bitmap_ != nullptr) {
        bitmap_->Release();
        bitmap_ = nullptr;
    }
    ID2D1Bitmap* bitmap = nullptr;
    if (FAILED(target_->CreateBitmap(D2D1::SizeU(width, height), nullptr, 0,
                                     BitmapProperties(kSurfaceFormat),
                                     &bitmap))) {
        // The old bitmap is already released, so the presenter can no longer
        // upload anything. Reporting false is not enough on its own: the caller
        // checks only the return value, and a target that is still non-null
        // makes ready() claim the presenter works while it has no bitmap. Drop
        // the device resources so ready() and Upload() agree with reality; the
        // caller's next Present returns false and the frame falls back to GDI.
        ReleaseDeviceResources();
        width_ = 0;
        height_ = 0;
        return false;
    }
    bitmap_ = bitmap;
    bitmap_width_ = width;
    bitmap_height_ = height;
    has_frame_ = false;
    needs_full_upload_ = true;
    // The overlay belongs to the old client width.
    if (overlay_ != nullptr) {
        overlay_->Release();
        overlay_ = nullptr;
    }
    overlay_width_ = 0;
    overlay_height_ = 0;
    return true;
}

bool D2dPresenter::Upload(const Surface& surface, const DirtyRect& span) {
    if (bitmap_ == nullptr) return false;
    const int surface_w = surface.width();
    const size_t pitch = static_cast<size_t>(surface_w) * 4;
    if (surface_w <= 0 || surface.height() <= 0) return false;
    if (bitmap_width_ != surface_w || bitmap_height_ != surface.height()) {
        return false;
    }
    if (span.left >= span.right || span.top >= span.bottom) return false;

    if (needs_full_upload_ || !has_frame_) {
        const HRESULT hr = bitmap_->CopyFromMemory(
            nullptr, surface.data(), static_cast<UINT32>(pitch));
        if (FAILED(hr)) return false;
        has_frame_ = true;
        needs_full_upload_ = false;
        return true;
    }

    // Only the dirty span is published. CopyFromMemory takes the source pitch,
    // so the source pointer starts at the dirty rectangle's first pixel.
    const size_t offset = static_cast<size_t>(span.top) * pitch +
                          static_cast<size_t>(span.left) * 4;
    const D2D1_RECT_U dst{static_cast<UINT32>(span.left),
                          static_cast<UINT32>(span.top),
                          static_cast<UINT32>(span.right),
                          static_cast<UINT32>(span.bottom)};
    const HRESULT hr = bitmap_->CopyFromMemory(
        &dst, surface.data() + offset, static_cast<UINT32>(pitch));
    return SUCCEEDED(hr);
}

bool D2dPresenter::DrawFrame() {
    if (target_ == nullptr || bitmap_ == nullptr) return false;

    const D2D1_RECT_F area =
        D2D1::RectF(0.0f, 0.0f, static_cast<float>(width_),
                    static_cast<float>(height_));
    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    target_->Clear(D2D1::ColorF(D2D1::ColorF::Black));
    target_->DrawBitmap(bitmap_, area, 1.0f,
                        D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    if (overlay_ != nullptr) {
        // The overlay is the connection bar's strip, `overlay_width_ x
        // overlay_height_`, uploaded by Compose(). It must be drawn over ITS
        // OWN rectangle, not over `area`: stretching a strip to the full
        // window paints the bar across the whole remote picture. The strip
        // always sits at the top-left of the client area.
        const D2D1_RECT_F overlay_area = D2D1::RectF(
            0.0f, 0.0f, static_cast<float>(overlay_width_),
            static_cast<float>(overlay_height_));
        target_->DrawBitmap(overlay_, overlay_area, 1.0f,
                            D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    }
    const HRESULT hr = target_->EndDraw();

    if (hr == D2DERR_RECREATE_TARGET) {
        // Device loss is recovered in place; the caller's retry re-uploads the
        // whole surface because the new bitmap starts empty.
        if (!CreateDeviceResources()) return false;
        return false;
    }
    return SUCCEEDED(hr);
}

bool D2dPresenter::Present(const Surface& surface, int x, int y, int w,
                           int h) {
    if (target_ == nullptr) return false;
    const DirtyRect dirty =
        ClipDirtyRect(x, y, w, h, surface.width(), surface.height());
    if (dirty.empty()) return true;
    // batch942-V2: upload only. PresentRect is called once per dirty region
    // (up to eight in one frame), and the target now waits for the display
    // refresh on every EndDraw; presenting per region would block the loop for
    // one refresh per region. The frame's single present happens in Draw(),
    // which the window backend calls once after all regions are uploaded.
    // One retry covers a device loss: CreateDeviceResources resets
    // needs_full_upload_, so the second attempt uploads the whole surface.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (Upload(surface, dirty)) return true;
        if (target_ == nullptr) return false;
    }
    return false;
}

bool D2dPresenter::RepaintStaged(const Surface& surface) {
    if (target_ == nullptr) return false;
    const DirtyRect whole =
        ClipDirtyRect(0, 0, surface.width(), surface.height(), surface.width(),
                      surface.height());
    if (whole.empty()) return false;
    // batch942-V4: stage only. WM_PAINT also composites the connection bar into
    // the same frame, and the caller presents once afterwards; presenting here
    // would pay a second display-refresh wait for the same visible frame.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (has_frame_ && !needs_full_upload_) return true;
        if (Upload(surface, whole)) return true;
        if (target_ == nullptr) return false;
    }
    return false;
}

bool D2dPresenter::Repaint(const Surface& surface) {
    if (!RepaintStaged(surface)) return false;
    return DrawFrame();
}

bool D2dPresenter::Compose(const uint8_t* bgra, int width, int height) {
    if (bgra == nullptr || width <= 0 || height <= 0) {
        if (overlay_ != nullptr) {
            overlay_->Release();
            overlay_ = nullptr;
        }
        overlay_width_ = 0;
        overlay_height_ = 0;
        return true;
    }
    if (target_ == nullptr) return false;
    if (width > static_cast<int>(width_) || height > static_cast<int>(height_)) {
        return false;
    }
    const UINT32 pitch = static_cast<UINT32>(width) * 4;
    if (overlay_ == nullptr || overlay_width_ != width ||
        overlay_height_ != height) {
        if (overlay_ != nullptr) {
            overlay_->Release();
            overlay_ = nullptr;
        }
        ID2D1Bitmap* overlay = nullptr;
        if (FAILED(target_->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(width),
                            static_cast<UINT32>(height)),
                bgra, pitch, BitmapProperties(kOverlayFormat), &overlay))) {
            return false;
        }
        overlay_ = overlay;
        overlay_width_ = width;
        overlay_height_ = height;
        return true;
    }
    return SUCCEEDED(overlay_->CopyFromMemory(nullptr, bgra, pitch));
}

bool D2dPresenter::Draw() { return DrawFrame(); }

}  // namespace win32
}  // namespace rtsc::ui

#endif  // _WIN32
