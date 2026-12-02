// Validation control for backoff_close_probe.cpp: a repaired backoff pumps
// messages before checking closed(). It must be green, proving the red probe's
//判定 is sensitive to the missing PollEvent operation.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <string>

#include "rtsc/ui/window.h"

#ifdef CreateWindow
#undef CreateWindow
#endif

int main() {
    std::string why;
    auto window = rtsc::ui::CreateWindow(64, 64, "win32", why);
    if (!window) {
        std::printf("SKIP: %s\n", why.c_str());
        return 2;
    }
    const HWND hwnd = static_cast<HWND>(window->native_handle());
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    rtsc::ui::InputEvent event;
    for (int waited = 0; waited < 20 && !window->closed(); ++waited) {
        (void)window->PollEvent(event);
        Sleep(1);
    }
    const bool closed = window->closed();
    std::printf("closed_after_pumped_backoff=%d\n", closed ? 1 : 0);
    window->Close();
    return closed ? 0 : 1;
}
