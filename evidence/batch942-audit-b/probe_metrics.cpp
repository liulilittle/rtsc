// batch942 audit B, probe 6: the client-area size a maximized mstsc-style
// window gets on a 1920x1080 / 2560x1440 screen with this exact window style
// (WS_OVERLAPPEDWINDOW + menu bar), so the "fit" frame cost can be stated for
// a real geometry instead of a guessed one.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>

int main() {
    const int frame_x = GetSystemMetrics(SM_CXSIZEFRAME) +
                        GetSystemMetrics(SM_CXPADDEDBORDER);
    const int frame_y = GetSystemMetrics(SM_CYSIZEFRAME) +
                        GetSystemMetrics(SM_CXPADDEDBORDER);
    const int caption = GetSystemMetrics(SM_CYCAPTION);
    const int menu = GetSystemMetrics(SM_CYMENU);
    std::printf(
        "frame_x=%d frame_y=%d caption=%d menu=%d (DPI=%u)\n", frame_x,
        frame_y, caption, menu, GetDpiForSystem());
    struct Screen {
        int w, h;
        const char* label;
    } screens[] = {{1920, 1080, "1920x1080"}, {2560, 1440, "2560x1440"}};
    for (const Screen& s : screens) {
        const int cw = s.w - 2 * frame_x;
        const int ch = s.h - caption - 2 * frame_y - menu;
        std::printf("%s maximized client = %dx%d\n", s.label, cw, ch);
    }
    // The window is created with AdjustWindowRect over a width x height client
    // rect, so this is the exact same computation the backend uses.
    RECT r{0, 0, 1920, 1080};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, TRUE);
    std::printf("AdjustWindowRect(1920x1080 client, menu) -> window %ldx%ld\n",
                r.right - r.left, r.bottom - r.top);
    return 0;
}
