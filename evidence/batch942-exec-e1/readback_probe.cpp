// Probe: does GetPixel(window DC) observe the D2D presenter's output on this host?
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
static bool Read(const char* renderer, int r0, int g0, int b0, int* r, int* g, int* b, std::string& why) {
    _putenv_s("RTSC_RENDER", renderer);
    auto w = rtsc::ui::CreateWindow(200, 160, "win32", why);
    if (!w) return false;
    w->surface().Fill((uint8_t)r0, (uint8_t)g0, (uint8_t)b0, 255);
    w->Present();
    rtsc::ui::InputEvent ev;
    for (int i = 0; i < 8; ++i) { (void)w->PollEvent(ev); Sleep(10); }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    HDC dc = GetDC(hwnd);
    if (!dc) { w->Close(); why = "GetDC"; return false; }
    COLORREF px = GetPixel(dc, 100, 80);
    ReleaseDC(hwnd, dc);
    w->Close();
    if (px == CLR_INVALID) { why = "GetPixel CLR_INVALID"; return false; }
    *r = GetRValue(px); *g = GetGValue(px); *b = GetBValue(px);
    return true;
}
int main() {
    std::string why;
    int r=-1,g=-1,b=-1;
    bool ok = Read("gdi", 10, 20, 30, &r,&g,&b, why);
    std::printf("gdi ok=%d rgb=%d,%d,%d why=%s\n", ok?1:0, r,g,b, why.c_str());
    r=-1;g=-1;b=-1; why.clear();
    ok = Read("d2d", 10, 20, 30, &r,&g,&b, why);
    std::printf("d2d ok=%d rgb=%d,%d,%d why=%s\n", ok?1:0, r,g,b, why.c_str());
    return 0;
}
