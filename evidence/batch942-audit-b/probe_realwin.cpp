// batch942 audit B: independent reproduction of the GDI double-buffer claim
// (AI-1 A-1). Real Win32 window through the shipped backend, two
// non-overlapping partial frames, then read the window DC back.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// windows.h defines CreateWindow as a macro; the backend has its own factory.
#undef CreateWindow

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "rtsc/ui/surface.h"
#include "rtsc/ui/window.h"

using rtsc::ui::CreateWindow;
using rtsc::ui::InputEvent;
using rtsc::ui::Surface;
using rtsc::ui::Window;

namespace {

void PumpFor(Window& w, int ms) {
    const auto end =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        InputEvent ev;
        while (w.PollEvent(ev)) {
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

COLORREF ReadPixel(HWND hwnd, int x, int y) {
    HDC dc = GetDC(hwnd);
    if (dc == nullptr) return CLR_INVALID;
    const COLORREF c = GetPixel(dc, x, y);
    ReleaseDC(hwnd, dc);
    return c;
}

std::string Rgb(COLORREF c) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "(%u,%u,%u)", GetRValue(c), GetGValue(c),
                  GetBValue(c));
    return std::string(buf);
}

}  // namespace

int main() {
    std::string why;
    auto w = CreateWindow(200, 200, "win32", why);
    if (!w) {
        std::printf("SKIP: no win32 window (%s)\n", why.c_str());
        return 2;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    if (hwnd == nullptr) {
        std::printf("SKIP: no native handle\n");
        return 2;
    }
    UpdateWindow(hwnd);
    PumpFor(*w, 50);

    Surface& s = w->surface();
    s.Fill(0, 0, 0, 255);
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 100; ++x) s.SetPixel(x, y, 255, 0, 0, 255);
    }
    w->PresentRect(0, 0, 100, 200);
    UpdateWindow(hwnd);
    PumpFor(*w, 30);
    const COLORREF f0_left = ReadPixel(hwnd, 50, 100);

    for (int y = 0; y < 200; ++y) {
        for (int x = 100; x < 200; ++x) s.SetPixel(x, y, 0, 255, 0, 255);
    }
    w->PresentRect(100, 0, 100, 200);
    UpdateWindow(hwnd);
    PumpFor(*w, 30);
    const COLORREF f1_left = ReadPixel(hwnd, 50, 100);
    const COLORREF f1_right = ReadPixel(hwnd, 150, 100);

    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateWindow(hwnd);
    PumpFor(*w, 30);
    const COLORREF after_left = ReadPixel(hwnd, 50, 100);
    const COLORREF after_right = ReadPixel(hwnd, 150, 100);

    std::printf(
        "frame0 left=%s  frame1 left=%s right=%s  after full invalidate "
        "left=%s right=%s\n",
        Rgb(f0_left).c_str(), Rgb(f1_left).c_str(), Rgb(f1_right).c_str(),
        Rgb(after_left).c_str(), Rgb(after_right).c_str());
    // The real contract: after a full-area WM_PAINT (what an uncover, a menu
    // bar interaction or a restore triggers), the front buffer must still hold
    // frame 0's band. It does not: the swap published a buffer that never
    // received it, so the band reverts to the DIB's initial contents.
    const bool f0_ok = GetRValue(f0_left) > 200 && GetGValue(f0_left) < 60;
    const bool after_band_ok =
        GetRValue(after_left) > 200 && GetGValue(after_left) < 60 &&
        GetBValue(after_left) < 60;
    std::printf(
        "ASSERT front_buffer_holds_a_complete_frame: %s "
        "(frame0 red=%d, after full invalidate still red=%d)\n",
        (f0_ok && after_band_ok) ? "PASS" : "FAIL", f0_ok ? 1 : 0,
        after_band_ok ? 1 : 0);
    w->Close();
    return 0;
}
