// Batch 942 audit A probe 3. Product sources are not modified.
//
// P7  D2D mode only: CreateConnectionBarDib() does
//       if (bar_bitmap_) DeleteObject(bar_bitmap_);   // still selected in bar_dc_
//     DeleteObject on a bitmap selected into a DC FAILS, so every Resize /
//     WM_DPICHANGED leaks one bar DIB (and its pixels). In GDI mode the bar DIB
//     is never created, so the same loop is flat.
// P8  Resize cost: RecreateBitmap allocates two DIBs and copies the whole old
//     frame per WM_SIZE. Per-event cost and total are measured so the render
//     cost of a live window drag is visible.
//
// Exit 0 = no leak / prints measurements only; 1 = D2D bar-DIB leak observed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

#include "rtsc/ui/window.h"

#ifdef CreateWindow
#undef CreateWindow
#endif

namespace {

bool OpenWindow(const char* renderer, uint16_t w, uint16_t h,
                std::unique_ptr<rtsc::ui::Window>& out, std::string& why) {
    _putenv_s("RTSC_RENDER", renderer);
    out = rtsc::ui::CreateWindow(w, h, "win32", why);
    if (!out) return false;
    const HWND hwnd = static_cast<HWND>(out->native_handle());
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
    return true;
}

void Pump(rtsc::ui::Window& w) {
    rtsc::ui::InputEvent ev;
    for (int i = 0; i < 10; ++i) {
        (void)w.PollEvent(ev);
        Sleep(1);
    }
}

// Returns the GDI-object delta a renderer's window shows from creation to
// after `resizes` resizes. A +1 per resize means one leaked bitmap each time.
int BarDibLeakProbe(const char* renderer, const char* label) {
    std::string why;
    std::unique_ptr<rtsc::ui::Window> w;
    if (!OpenWindow(renderer, 320, 240, w, why)) {
        std::printf("P7[%s] SKIP: %s\n", label, why.c_str());
        return 2;
    }
    Pump(*w);
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    constexpr int kResizes = 24;
    for (int i = 0; i < kResizes; ++i) {
        w->Resize(static_cast<uint16_t>(320 + (i % 4)),
                  static_cast<uint16_t>(240 + (i % 3)));
    }
    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    const long delta = static_cast<long>(after) - static_cast<long>(before);
    std::printf("P7[%s] gdi_objects: before=%lu after=%lu delta=%ld resizes=%d\n",
                label, static_cast<unsigned long>(before),
                static_cast<unsigned long>(after), delta, kResizes);
    w->Close();
    // GDI mode must not grow; D2D must also not grow. Any growth is a leak.
    return delta > 0 ? 1 : 0;
}

// P8: per-resize cost with a live frame.
void ResizeCostProbe(const char* renderer) {
    std::string why;
    std::unique_ptr<rtsc::ui::Window> w;
    if (!OpenWindow(renderer, 1280, 1024, w, why)) {
        std::printf("P8[%s] SKIP: %s\n", renderer, why.c_str());
        return;
    }
    w->surface().Fill(0x20, 0x40, 0x60, 0xFF);
    w->Present();
    UpdateWindow(static_cast<HWND>(w->native_handle()));
    constexpr int kIters = 60;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        // 1 px alternating growth, the shape of a live horizontal drag.
        w->Resize(static_cast<uint16_t>(1280 + (i & 1)),
                  static_cast<uint16_t>(1024));
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double ms =
        std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
    std::printf("P8[%s] resize 1280x1024: %.3f ms per Resize (frame copy "
                "included)\n", renderer, ms);
    w->Close();
}

}  // namespace

int main() {
    const int gdi_leak = BarDibLeakProbe("gdi", "gdi");
    const int d2d_leak = BarDibLeakProbe("d2d", "d2d");
    ResizeCostProbe("gdi");
    ResizeCostProbe("d2d");
    // A SKIP (2) is not a leak; only an observed growth is red.
    const bool red = (gdi_leak == 1 || d2d_leak == 1);
    std::printf("RESOURCE_VERDICT red=%d (gdi=%d d2d=%d)\n", red ? 1 : 0,
                gdi_leak, d2d_leak);
    return red ? 1 : 0;
}
