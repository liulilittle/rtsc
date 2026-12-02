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
static bool ReadAt(HWND hwnd, int x, int y, int* r, int* g, int* b) {
    HDC dc = GetDC(hwnd);
    if (!dc) return false;
    COLORREF px = GetPixel(dc, x, y);
    ReleaseDC(hwnd, dc);
    if (px == CLR_INVALID) return false;
    *r = GetRValue(px); *g = GetGValue(px); *b = GetBValue(px);
    return true;
}
static void Pump(rtsc::ui::Window& w) {
    rtsc::ui::InputEvent ev;
    for (int i = 0; i < 8; ++i) { (void)w.PollEvent(ev); Sleep(10); }
}
static void Run(const char* renderer, bool topmost) {
    _putenv_s("RTSC_RENDER", renderer);
    std::string why;
    auto w = rtsc::ui::CreateWindow(200, 160, "win32", why);
    if (!w) { std::printf("%s SKIP %s\n", renderer, why.c_str()); return; }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    if (topmost) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd);
    }
    Pump(*w);
    int r=0,g=0,b=0;
    const int cols[2][3] = {{10,20,30},{200,90,40}};
    for (int i = 0; i < 2; ++i) {
        w->surface().Fill((uint8_t)cols[i][0],(uint8_t)cols[i][1],(uint8_t)cols[i][2],255);
        w->Present();
        Pump(*w);
        bool ok = ReadAt(hwnd, 100, 80, &r,&g,&b);
        std::printf("%s topmost=%d paint%d want=%d,%d,%d ok=%d got=%d,%d,%d\n",
                    renderer, topmost?1:0, i, cols[i][0],cols[i][1],cols[i][2], ok?1:0, r,g,b);
    }
    w->Close();
}
int main() { Run("d2d", false); Run("d2d", true); Run("gdi", false); Run("gdi", true); return 0; }
