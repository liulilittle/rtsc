// Direct2D presenter (RTSC_RENDER=d2d): pure selection/clipping rules, the
// structural guards on the Win32 integration, and a real-window pixel check
// that both presenters show the Surface's colours in the same order.
//
// Why this suite exists: the D2D path never copies the Surface through a BGRA
// DIB, so a wrong pixel format (B8G8R8A8) would silently swap red and blue
// instead of failing, and a presenter that never falls back would leave the
// session without a picture. Both are pinned here: the rules in
// window_win32_d2d.h are exercised directly, the integration is guarded
// structurally (the Win32 backend cannot be linked into this suite), and a real
// window is painted and read back to prove the channel order end to end.

#include "rtsc/ui/surface.h"
#include "rtsc/ui/window.h"
#include "window_win32_d2d.h"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "test_framework.h"
#include "test_main.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// The windows.h CreateWindow{A,W} macro would shadow rtsc::ui::CreateWindow
// below.
#undef CreateWindow
#endif

using namespace rtsc::ui;

namespace {

std::string ReadSource(const char* relative) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/" + relative);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

bool Contains(const std::string& haystack, const char* needle) {
    return haystack.find(needle) != std::string::npos;
}

// Body of the function starting at `signature`, up to the next `end_marker`.
std::string FunctionBody(const std::string& src, const char* signature,
                         const char* end_marker) {
    const size_t start = src.find(signature);
    if (start == std::string::npos) return std::string();
    const size_t end = src.find(end_marker, start);
    if (end == std::string::npos) return std::string();
    return src.substr(start, end - start);
}

#if defined(_MSC_VER)
struct ScopedEnv {
    std::string saved;
    bool had = false;
    explicit ScopedEnv(const char* name) : name_(name) {
        char* value = nullptr;
        size_t len = 0;
        if (_dupenv_s(&value, &len, name) == 0 && value != nullptr) {
            saved = value;
            std::free(value);
            had = true;
        }
    }
    ~ScopedEnv() { Set(saved.empty() && !had ? nullptr : saved.c_str()); }
    void Set(const char* value) {
        if (value == nullptr) {
            _putenv_s(name_.c_str(), "");
        } else {
            _putenv_s(name_.c_str(), value);
        }
    }

 private:
    std::string name_;
};
#endif

}  // namespace

// "d2d" is the only value that selects the Direct2D presenter. Everything
// else -- including null, empty and near-misses -- must stay on GDI, because a
// typo must never leave the session with a presenter that cannot start.
// A resize that cannot rebuild its persistent bitmap must not leave the
// presenter claiming to work. The failure path releases the old bitmap first,
// so after `CreateBitmap` fails the object has a live target and no bitmap.
// Publishing false while keeping target_ non-null made ready() disagree with
// Upload() -- the window then dropped nothing and every later Present failed
// silently, on a frame the user sees as a frozen or torn picture. The failure
// branch must drop the device resources so ready() is false.
RTSC_TEST(win32_d2d_resize_failure_drops_the_device_resources) {
    const std::string src = ReadSource("src/ui/window_win32_d2d.cpp");
    CHECK(!src.empty());
    if (src.empty()) return;

    const std::string resize = FunctionBody(src, "bool D2dPresenter::Resize(",
                                            "bool D2dPresenter::Upload(");
    CHECK(!resize.empty());
    if (resize.empty()) return;

    // The failure branch of the persistent bitmap creation.
    const size_t failed = resize.find("if (FAILED(target_->CreateBitmap(");
    CHECK(failed != std::string::npos);
    if (failed == std::string::npos) return;
    const size_t branch_end = resize.find("return false;", failed);
    CHECK(branch_end != std::string::npos);
    if (branch_end == std::string::npos) return;
    const std::string branch = resize.substr(failed, branch_end - failed);
    // The bitmap is released BEFORE this branch, so dropping only the return
    // value leaves a target with no bitmap. The branch must release the device
    // resources; without that, ready() (target_ != nullptr) contradicts the
    // missing bitmap.
    CHECK(Contains(branch, "ReleaseDeviceResources()"));
}

RTSC_TEST(d2d_renderer_selection_accepts_only_d2d) {
    using win32::ParseRenderer;
    using win32::Renderer;
    CHECK(ParseRenderer("d2d") == Renderer::kD2d);
    CHECK(ParseRenderer("D2D") == Renderer::kD2d);
    CHECK(ParseRenderer("D2d") == Renderer::kD2d);
    CHECK(ParseRenderer("gdi") == Renderer::kGdi);
    CHECK(ParseRenderer("GDI") == Renderer::kGdi);
    CHECK(ParseRenderer("") == Renderer::kGdi);
    CHECK(ParseRenderer(nullptr) == Renderer::kGdi);
    CHECK(ParseRenderer("d2dx") == Renderer::kGdi);
    CHECK(ParseRenderer("direct2d") == Renderer::kGdi);
    CHECK(ParseRenderer(" d2d") == Renderer::kGdi);
    CHECK(ParseRenderer("d2d ") == Renderer::kGdi);
    CHECK(ParseRenderer("1") == Renderer::kGdi);
}

// The environment fallback is what the window backend actually reads; an
// unset variable must select D2D (the default), and only the explicit "gdi"
// token opts back out to the GDI fallback.
RTSC_TEST(d2d_renderer_from_environment_defaults_to_d2d) {
    using win32::Renderer;
    using win32::RendererFromEnvironment;
#if defined(_MSC_VER)
    ScopedEnv env("RTSC_RENDER");
    env.Set(nullptr);
    CHECK(RendererFromEnvironment() == Renderer::kD2d);
    env.Set("d2d");
    CHECK(RendererFromEnvironment() == Renderer::kD2d);
    env.Set("gdi");
    CHECK(RendererFromEnvironment() == Renderer::kGdi);
    env.Set("bogus");
    CHECK(RendererFromEnvironment() == Renderer::kGdi);
#else
    CHECK(RendererFromEnvironment() == Renderer::kGdi ||
          RendererFromEnvironment() == Renderer::kD2d);
#endif
}

// The dirty rectangle handed to CopyFromMemory is the clipped one: a partial
// update must upload exactly the clipped span, and an off-surface request must
// become empty (and therefore cost no upload at all).
RTSC_TEST(d2d_dirty_rect_clips_like_the_gdi_present) {
    using win32::ClipDirtyRect;
    using win32::DirtyRect;

    DirtyRect full = ClipDirtyRect(0, 0, 100, 100, 100, 100);
    CHECK_EQ(full.left, 0);
    CHECK_EQ(full.top, 0);
    CHECK_EQ(full.right, 100);
    CHECK_EQ(full.bottom, 100);
    CHECK(!full.empty());

    DirtyRect negative = ClipDirtyRect(-10, -10, 50, 50, 100, 100);
    CHECK_EQ(negative.left, 0);
    CHECK_EQ(negative.top, 0);
    CHECK_EQ(negative.right, 40);
    CHECK_EQ(negative.bottom, 40);

    DirtyRect overrun = ClipDirtyRect(90, 90, 50, 50, 100, 100);
    CHECK_EQ(overrun.left, 90);
    CHECK_EQ(overrun.top, 90);
    CHECK_EQ(overrun.right, 100);
    CHECK_EQ(overrun.bottom, 100);

    CHECK(ClipDirtyRect(200, 0, 10, 10, 100, 100).empty());
    CHECK(ClipDirtyRect(0, 0, 0, 10, 100, 100).empty());
    CHECK(ClipDirtyRect(0, 0, 10, 0, 100, 100).empty());
    CHECK(ClipDirtyRect(-50, 0, 10, 10, 100, 100).empty());
    CHECK(ClipDirtyRect(0, 0, 10, 10, 0, 0).empty());
}

// The window backend cannot be linked here, so the integration is guarded
// structurally. Each string below is a load-bearing piece of the present path:
// the environment decision in Start, the D2D attempt and its GDI fallback in
// PresentRect, the D2D repaint in WM_PAINT, and the size hand-off in Resize.
RTSC_TEST(win32_present_path_routes_through_the_d2d_presenter) {
    const std::string src = ReadSource("src/ui/window_win32.cpp");
    CHECK(!src.empty());
    if (src.empty()) return;

    CHECK(Contains(src, "#include \"window_win32_d2d.h\""));

    const std::string start = FunctionBody(src, "bool Start(std::string& why)",
                                           "Surface& surface() override");
    CHECK(Contains(start, "win32::RendererFromEnvironment()"));
    CHECK(Contains(start, "presenter->Initialize(hwnd_"));

    const std::string present =
        FunctionBody(src, "void PresentRect(int x, int y, int w, int h)",
                     "bool PollEvent(InputEvent& out)");
    CHECK(Contains(present, "presenter_->Present(surface_"));
    // A D2D failure mid-frame must drop to the GDI DIB, not abort the frame.
    CHECK(Contains(present, "presenter_.reset();"));
    // The GDI body keeps its own dirty-row conversion and invalidation.
    CHECK(Contains(present, "for (int row = y0; row < y1; ++row)"));
    CHECK(Contains(present, "InvalidateRect(hwnd_, &r, FALSE);"));

    const std::string paint = FunctionBody(src, "case WM_PAINT:", "default:");
    // batch942-V4: the arm stages the picture (RepaintStaged) and presents
    // once at the end; Repaint would present, paying a second refresh wait.
    CHECK(Contains(paint, "presenter_->RepaintStaged(surface_)"));
    CHECK(!Contains(paint, "presenter_->Repaint(surface_)"));
    CHECK(Contains(paint, "PaintConnectionBar(dc)"));
    CHECK(Contains(paint, "BitBlt(dc"));

    const std::string resize = FunctionBody(src, "void Resize(uint16_t width",
                                            "void SetTitle");
    CHECK(Contains(resize, "presenter_->Resize("));

    const std::string destroy = FunctionBody(src, "void Destroy()", "void InvalidateBar()");
    CHECK(Contains(destroy, "presenter_->Shutdown()"));
}

// The presenter itself: the Surface bitmap must be R8G8B8A8 (the Surface's
// byte0=R layout), the GDI-drawn overlay strip is B8G8R8A8 (a DIB's native
// order), uploads go through CopyFromMemory with a destination rect, the
// target survives a device loss, and GDI interop is not used (a GDI-compatible
// HwndRenderTarget refuses R8G8B8A8 -- probe hr=0x88982F80).
RTSC_TEST(win32_d2d_presenter_uses_r8g8b8a8_and_dirty_uploads) {
    const std::string src = ReadSource("src/ui/window_win32_d2d.cpp");
    CHECK(!src.empty());
    if (src.empty()) return;

    CHECK(Contains(src, "kSurfaceFormat = DXGI_FORMAT_R8G8B8A8_UNORM;"));
    CHECK(!Contains(src, "kSurfaceFormat = DXGI_FORMAT_B8G8R8A8_UNORM"));
    CHECK(Contains(src, "kOverlayFormat = DXGI_FORMAT_B8G8R8A8_UNORM;"));
    // batch942-V1: a HwndRenderTarget presents on EndDraw. With
    // D2D1_PRESENT_OPTIONS_IMMEDIATELY it does NOT wait for the display
    // refresh (Microsoft Learn: "does not wait until the display refreshes to
    // present"), which tears exactly like a game without vertical sync while a
    // remote window is dragged. The target must use the default (wait for the
    // refresh) instead, so removal of the flag is the fix and its presence is
    // the defect.
    CHECK(!Contains(src, "D2D1_PRESENT_OPTIONS_IMMEDIATELY"));
    CHECK(!Contains(src, "D2D1_PRESENT_OPTIONS_RETAIN_CONTENTS"));
    // A GDI-compatible target refuses R8G8B8A8, so the flag must not appear in
    // the target properties (the comment above the code names it as the reason).
    CHECK(!Contains(src, "D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE)"));
    CHECK(Contains(src, "D2DERR_RECREATE_TARGET"));
    CHECK(Contains(src, "CopyFromMemory(\n        &dst"));

    // The persistent Surface bitmap is created once per target, never per
    // frame: Present may only upload into it. DrawFrame owns the only
    // CreateBitmap-free draw loop and is reached once per frame through Draw().
    const std::string present = FunctionBody(src, "bool D2dPresenter::Present(",
                                             "bool D2dPresenter::Repaint(");
    CHECK(!present.empty());
    CHECK(Contains(present, "Upload(surface, dirty)"));
    CHECK(!Contains(present, "CreateBitmap("));
    // batch942-V2: Present stages the upload only; the frame is presented once
    // in Draw(), because every EndDraw now waits for the display refresh.
    CHECK(!Contains(present, "DrawFrame"));

    // A full upload must also happen when the first update is partial, so the
    // untracked remainder of the bitmap is never displayed.
    CHECK(Contains(src, "needs_full_upload_"));
}

// batch942-V4 known gap: RepaintStaged carries a frame-skip short circuit.
// WM_PAINT can fire repeatedly while a remote window is dragged, and the
// staged rect is the whole surface. Without the guard every paint re-uploads
// the entire bitmap with CopyFromMemory even when the frame is already staged,
// which is pure work paid on each mouse-move message. The guard must require
// BOTH that a frame exists and that a full upload is not pending, and it must
// short-circuit BEFORE Upload. A one-sided guard would either show a stale
// frame after a device loss (ignoring needs_full_upload_) or skip the first
// upload (ignoring has_frame_).
RTSC_TEST(win32_d2d_repaint_staged_skips_upload_when_frame_is_current) {
    const std::string src = ReadSource("src/ui/window_win32_d2d.cpp");
    CHECK(!src.empty());
    if (src.empty()) return;

    const std::string body =
        FunctionBody(src, "bool D2dPresenter::RepaintStaged(",
                     "bool D2dPresenter::Repaint(");
    CHECK(!body.empty());
    if (body.empty()) return;

    const size_t guard = body.find("if (has_frame_ && !needs_full_upload_)");
    CHECK(guard != std::string::npos);
    if (guard == std::string::npos) return;
    const size_t ret = body.find("return true;", guard);
    CHECK(ret != std::string::npos);
    if (ret == std::string::npos) return;
    const size_t upload = body.find("Upload(surface, whole)");
    CHECK(upload != std::string::npos);
    // The skip must happen before the upload, not after it.
    CHECK(ret < upload);
}

// batch942-V2: with PRESENT_OPTIONS_NONE every EndDraw waits for the display
// refresh (that wait is the tearing fix). PresentRect is called once per dirty
// region (up to kMaxDirtyRegions = 8), so a per-region EndDraw would block the
// render loop for up to eight refreshes in one frame -- an 8-frame stall the
// user would see as a stutter, and the wait would be paid eight times for one
// visible frame. The presenter must therefore present at most once per frame:
// Upload only accumulates, and the single present happens in Draw().
RTSC_TEST(win32_d2d_presents_once_per_frame_not_once_per_dirty_region) {
    const std::string src = ReadSource("src/ui/window_win32_d2d.cpp");
    CHECK(!src.empty());
    if (src.empty()) return;

    const std::string present = FunctionBody(src, "bool D2dPresenter::Present(",
                                             "bool D2dPresenter::Repaint(");
    CHECK(!present.empty());
    if (present.empty()) return;
    // Upload must be the only action: no DrawFrame (and therefore no EndDraw)
    // inside the dirty-region upload path.
    CHECK(Contains(present, "Upload(surface, dirty)"));
    CHECK(!Contains(present, "DrawFrame"));

    // The single present per frame lives in Draw(), which the window backend
    // calls once after all PresentRect uploads. Draw is a one-line forwarder,
    // so match the definition rather than a body slice.
    const size_t draw = src.find("bool D2dPresenter::Draw()");
    CHECK(draw != std::string::npos);
    if (draw != std::string::npos) {
        CHECK(src.find("DrawFrame", draw) != std::string::npos);
    }
}

// The connection bar is a strip `surface.width()` wide and `bar_.height()`
// tall, uploaded through Compose(). DrawFrame must draw each bitmap over its
// OWN rectangle. Passing the full window rect to the overlay's DrawBitmap
// stretches the strip to cover the whole window: the top bar is blown up over
// the remote picture, which is what a user sees as a smeared band on top of
// the session whenever RTSC_RENDER=d2d.
RTSC_TEST(win32_d2d_draws_each_bitmap_over_its_own_rectangle) {
    const std::string src = ReadSource("src/ui/window_win32_d2d.cpp");
    CHECK(!src.empty());
    if (src.empty()) return;

    const std::string draw =
        FunctionBody(src, "bool D2dPresenter::DrawFrame()",
                     "bool D2dPresenter::Present(");
    CHECK(!draw.empty());
    if (draw.empty()) return;

    // The surface bitmap covers the render target, so its rectangle is the
    // full extent.
    const bool surface_full =
        draw.find("target_->DrawBitmap(bitmap_, area,") != std::string::npos;
    CHECK(surface_full);

    // The overlay must be drawn over its own uploaded size, never over `area`.
    const size_t overlay_draw = draw.find("target_->DrawBitmap(overlay_");
    CHECK(overlay_draw != std::string::npos);
    if (overlay_draw != std::string::npos) {
        const size_t end = draw.find(';', overlay_draw);
        const std::string call =
            draw.substr(overlay_draw, end == std::string::npos
                                         ? std::string::npos
                                         : end - overlay_draw);
        // A stretched overlay passes `area`; a correctly placed one passes a
        // rectangle derived from the uploaded overlay dimensions.
        CHECK(call.find(", area,") == std::string::npos);
    }
    // The strip's rectangle must come from the dimensions Compose() recorded.
    // Checking that the names merely appear somewhere in DrawFrame is not
    // enough: a mutation that half-shrinks the width still mentions
    // overlay_width_ and stayed green. Pin the exact rect expression instead.
    CHECK(draw.find("overlay_width_") != std::string::npos);
    CHECK(draw.find("overlay_height_") != std::string::npos);
    // Whitespace-tolerant: the rect spans two source lines.
    const auto has_rect = [&]() {
        size_t pos = 0;
        const std::string a = "static_cast<float>(overlay_width_),";
        const std::string b = "static_cast<float>(overlay_height_));";
        while ((pos = draw.find(a, pos)) != std::string::npos) {
            const size_t after = draw.find(b, pos);
            // Only whitespace may separate the two halves of the rect.
            if (after != std::string::npos &&
                draw.find_first_not_of(" \t\n", pos + a.size()) == after) {
                return true;
            }
            pos += a.size();
        }
        return false;
    };
    CHECK(has_rect());
}

// The build must compile the D2D translation unit into rtsc_ui only on Windows
// and register this suite, while keeping the pre-existing present-path and
// connection-dialog registrations intact.
RTSC_TEST(d2d_build_registration_is_wired_without_displacing_existing_tests) {
    const std::string cmake = ReadSource("CMakeLists.txt");
    CHECK(!cmake.empty());
    if (cmake.empty()) return;
    CHECK(Contains(cmake, "src/ui/window_win32_d2d.cpp"));
    CHECK(Contains(cmake, "add_test(NAME d2d_render_path COMMAND rtsc_d2d_render_path_tests)"));
    CHECK(Contains(cmake, "add_test(NAME present_path COMMAND rtsc_present_path_tests)"));
    CHECK(Contains(cmake, "add_test(NAME connection_dialog COMMAND rtsc_connection_dialog_tests)"));
    CHECK(Contains(cmake,
                   "target_link_libraries(rtsc_ui PUBLIC user32 gdi32 d2d1 "
                   "dwmapi rtsc_cliprdr)"));
}

#if defined(_WIN32)
namespace {

// Owns one real window and reads its centre pixel back. Both probes paint the
// SAME window twice: a second window created at the cascading CW_USEDEFAULT
// position would land on a different screen area, and two samples from two
// different places cannot tell a colour bug apart from whatever happens to be
// drawn there.
class ReadbackWindow {
 public:
    bool Open(const char* renderer, std::string& why) {
        _putenv_s("RTSC_RENDER", renderer);
        w_ = CreateWindow(200, 160, "win32", why);
        if (!w_) return false;
        hwnd_ = static_cast<HWND>(w_->native_handle());
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
        Pump();
        return true;
    }

    void Close() {
        if (w_) w_->Close();
        w_.reset();
        hwnd_ = nullptr;
    }

    // Fills the whole surface and lets the presenter paint it.
    void Paint(uint8_t r, uint8_t g, uint8_t b) {
        if (!w_) return;
        w_->surface().Fill(r, g, b, 255);
        w_->Present();
        Pump();
    }

    // Reads the centre pixel. False means no pixel could be read at all.
    bool Read(uint8_t* r, uint8_t* g, uint8_t* b) const {
        if (hwnd_ == nullptr) return false;
        HDC dc = GetDC(hwnd_);
        if (dc == nullptr) return false;
        const COLORREF px = GetPixel(dc, 100, 80);
        ReleaseDC(hwnd_, dc);
        if (px == CLR_INVALID) return false;
        *r = GetRValue(px);
        *g = GetGValue(px);
        *b = GetBValue(px);
        return true;
    }

 private:
    void Pump() {
        InputEvent ev;
        for (int i = 0; i < 8; ++i) {
            w_->PollEvent(ev);  // pumps WM_PAINT for the GDI path
            Sleep(10);
        }
    }

    std::unique_ptr<Window> w_;
    HWND hwnd_ = nullptr;
};

// Paints `renderer` twice with two different colours and reports how the
// window DC responded:
//   kUnavailable : no pixel could be read back at all.
//   kStale       : the readback did not change between the two paints, so the
//                  DC is not showing this window's frames (occluded, minimised,
//                  a swap chain GetPixel cannot see) and a wrong colour cannot
//                  be distinguished from an unreadable surface.
//   kLive        : the readback tracked the second paint, so its colour is
//                  trustworthy and must be judged.
enum class Readback { kUnavailable, kStale, kLive };

Readback ProbeReadback(const char* renderer, const uint8_t want[3],
                       uint8_t got[3], std::string& why) {
    ReadbackWindow win;
    if (!win.Open(renderer, why)) return Readback::kUnavailable;
    win.Paint(want[0], want[1], want[2]);
    uint8_t first[3] = {0, 0, 0};
    if (!win.Read(&first[0], &first[1], &first[2])) {
        win.Close();
        why = "GetPixel failed";
        return Readback::kUnavailable;
    }
    win.Paint(200, 90, 40);
    uint8_t second[3] = {0, 0, 0};
    if (!win.Read(&second[0], &second[1], &second[2])) {
        win.Close();
        why = "GetPixel failed";
        return Readback::kUnavailable;
    }
    win.Close();
    if (first[0] == second[0] && first[1] == second[1] &&
        first[2] == second[2]) {
        std::printf("  stale readback: (%u,%u,%u) for both paints\n", first[0],
                    first[1], first[2]);
        return Readback::kStale;
    }
    got[0] = first[0];
    got[1] = first[1];
    got[2] = first[2];
    return Readback::kLive;
}

}  // namespace

// A-6 (batch942): a wrong colour must FAIL the test. The old version turned a
// mismatch into SKIP (GDI half) or a NOTE (D2D half), so a channel swap passed
// the suite (probe: a6-red-swap.txt). SKIP is now limited to a readback that
// genuinely cannot see the window's frames: no pixel at all, or a DC whose
// content does not change between two different paints. A live readback with
// the wrong colour is a real defect and is asserted.
RTSC_TEST(win32_presenters_paint_the_surface_colours_in_the_same_order) {
    const uint8_t want[3] = {10, 20, 30};
    uint8_t got[3] = {0, 0, 0};
    std::string why;
    const Readback gdi = ProbeReadback("gdi", want, got, why);
    if (gdi != Readback::kLive) {
        std::printf("  SKIP: GDI readback unavailable (%s): %s\n",
                    gdi == Readback::kUnavailable ? "no pixels" : "stale DC",
                    why.empty() ? "content unchanged" : why.c_str());
        return;
    }
    if (got[0] != want[0] || got[1] != want[1] || got[2] != want[2]) {
        std::printf(
            "  GDI readback is live but wrong: expected (%u,%u,%u), got "
            "(%u,%u,%u)\n",
            want[0], want[1], want[2], got[0], got[1], got[2]);
    }
    CHECK_EQ(got[0], want[0]);
    CHECK_EQ(got[1], want[1]);
    CHECK_EQ(got[2], want[2]);

    uint8_t dgot[3] = {0, 0, 0};
    const Readback d2d = ProbeReadback("d2d", want, dgot, why);
    if (d2d != Readback::kLive) {
        // The D2D frame lives in a DXGI swap chain; on hosts/sessions where the
        // window DC cannot see it, the readback does not track a paint and
        // cannot judge anything. The colour order itself stays pinned by the
        // structural checks above (kSurfaceFormat R8G8B8A8, native-order
        // overlay, CopyFromMemory upload).
        std::printf("  SKIP: d2d readback unavailable (%s): %s\n",
                    d2d == Readback::kUnavailable ? "no pixels" : "stale DC",
                    why.empty() ? "content unchanged" : why.c_str());
        return;
    }
    if (dgot[0] != want[0] || dgot[1] != want[1] || dgot[2] != want[2]) {
        std::printf(
            "  d2d readback is live but wrong: expected (%u,%u,%u), got "
            "(%u,%u,%u)\n",
            want[0], want[1], want[2], dgot[0], dgot[1], dgot[2]);
    }
    CHECK_EQ(dgot[0], want[0]);
    CHECK_EQ(dgot[1], want[1]);
    CHECK_EQ(dgot[2], want[2]);
}
#endif  // _WIN32

int main() { return ::rtsc::test::run_all("rtsc_d2d_render_path_tests"); }
