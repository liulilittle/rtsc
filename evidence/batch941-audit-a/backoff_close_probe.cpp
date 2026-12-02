// Batch 941 audit P-probe. Product sources are not modified.
// A Win32 WM_CLOSE remains pending while the reconnect-style backoff checks
// only Window::closed(). PollEvent dispatches it and changes the result.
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

    // This is the relevant reconnect backoff operation: no PollEvent call.
    for (int waited = 0; waited < 20 && !window->closed(); ++waited) {
        Sleep(1);
    }
    const bool closed_without_poll = window->closed();

    rtsc::ui::InputEvent event;
    (void)window->PollEvent(event);
    const bool closed_after_poll = window->closed();
    std::printf("closed_without_poll=%d closed_after_poll=%d\n",
                closed_without_poll ? 1 : 0, closed_after_poll ? 1 : 0);
    window->Close();

    // Red means the backoff observed the pending close as still open.
    return (!closed_without_poll && closed_after_poll) ? 1 : 0;
}
