// Batch 942 audit A probe 6: D2D -> GDI fallback consistency.
//
// src/ui/window_win32.cpp:423-433: while the presenter is alive, PresentRect
// uploads through it and RETURNS. The GDI front/back DIBs are only written by
// the GDI branch below, so for the whole D2D lifetime they keep the bytes
// RecreateBitmap() left there (all zero). When the presenter later fails and is
// dropped, WM_PAINT BitBlts that DIB (src/ui/window_win32.cpp:979-982) and the
// window shows the initial buffer, not the frame the user was looking at.
//
// The probe simulates a device loss by building a variant of
// window_win32_d2d.cpp whose Present() reports failure after `FAIL_AFTER`
// successful frames (that is exactly the contract D2dPresenter::Present has:
// "false means this frame could not be presented").
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <memory>
#include <string>

#include "rtsc/ui/window.h"

#ifdef CreateWindow
#undef CreateWindow
#endif

namespace {

struct Rgb {
    int r = -1;
    int g = -1;
    int b = -1;
    bool ok() const { return r >= 0; }
    bool is(int rr, int gg, int bb) const { return r == rr && g == gg && b == bb; }
};

Rgb Read(HWND hwnd, int x, int y) {
    Rgb out;
    HDC dc = GetDC(hwnd);
    if (dc == nullptr) return out;
    const COLORREF px = GetPixel(dc, x, y);
    ReleaseDC(hwnd, dc);
    if (px == CLR_INVALID) return out;
    out.r = GetRValue(px);
    out.g = GetGValue(px);
    out.b = GetBValue(px);
    return out;
}

void Pump(rtsc::ui::Window& w) {
    rtsc::ui::InputEvent ev;
    for (int i = 0; i < 20; ++i) {
        (void)w.PollEvent(ev);
        Sleep(2);
    }
}

}  // namespace

// Expected behaviour after the presenter drops: the window keeps showing the
// last presented frame (or at worst the next GDI frame is complete). A black
// window is the defect.
int main() {
    _putenv_s("RTSC_RENDER", "d2d");
    std::string why;
    auto w = rtsc::ui::CreateWindow(200, 150, "win32", why);
    if (!w) {
        std::printf("SKIP: %s\n", why.c_str());
        return 2;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
    Pump(*w);

    // Frame 1: the whole surface is red. D2D presents it.
    w->surface().Fill(255, 0, 0, 255);
    w->Present();
    Pump(*w);

    // Frame 2: a small patch changes; the presenter is at/after its simulated
    // device-loss point, so PresentRect drops it and finishes the frame on the
    // GDI DIB. Presenting the patch must keep the red desktop.
    w->surface().FillRect(20, 20, 30, 30, 0, 255, 0, 255);
    w->PresentRect(20, 20, 30, 30);
    Pump(*w);

    // Force a full repaint the way an uncovered window does.
    RECT whole{0, 0, 200, 150};
    InvalidateRect(hwnd, &whole, FALSE);
    UpdateWindow(hwnd);
    Pump(*w);

    const Rgb far_px = Read(hwnd, 180, 130);   // was red, outside the green patch
    const Rgb patch = Read(hwnd, 30, 30);   // must be green
    std::printf("P14 d2d_fallback: far_from_patch=%d,%d,%d patch=%d,%d,%d\n",
                far_px.r, far_px.g, far_px.b, patch.r, patch.g, patch.b);
    w->Close();
    if (!far_px.ok()) {
        std::printf("P14 SKIP: pixel readback unavailable (swap chain)\n");
        return 2;
    }
    // The defect: the far field is black (the never-written DIB) instead of red.
    const bool kept_frame = far_px.is(255, 0, 0);
    std::printf("P14 kept_last_frame=%d\n", kept_frame ? 1 : 0);
    return kept_frame ? 0 : 1;
}
