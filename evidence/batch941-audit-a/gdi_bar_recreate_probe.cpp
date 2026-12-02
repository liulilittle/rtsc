// Batch 941 audit validation artifact.
// Exercises the Win32 D2D connection-bar DPI recreate path without changing
// product sources. A selected HBITMAP cannot be deleted; a growing GDI handle
// count across WM_DPICHANGED is the executable red evidence.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "rtsc/ui/window.h"

// windows.h's object-like CreateWindow macro must not rewrite the facade.
#ifdef CreateWindow
#undef CreateWindow
#endif

namespace {

DWORD GdiCount() {
    return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
}

}  // namespace

int main() {
    // RTSC_RENDER=d2d is consumed before CreateConnectionBarDib is reached.
    _putenv_s("RTSC_RENDER", "d2d");

    std::string why;
    auto window = rtsc::ui::CreateWindow(160, 120, "win32", why);
    if (!window) {
        std::printf("SKIP: CreateWindow failed: %s\n", why.c_str());
        return 2;
    }
    auto* hwnd = static_cast<HWND>(window->native_handle());
    if (hwnd == nullptr) {
        std::printf("SKIP: native HWND unavailable\n");
        return 2;
    }

    const DWORD before = GdiCount();
    RECT rect{};
    GetClientRect(hwnd, &rect);
    for (int i = 0; i < 64; ++i) {
        const UINT dpi = (i & 1) == 0 ? 120 : 144;
        // WM_DPICHANGED is synchronous here so the suggested RECT pointer is
        // valid for the complete WndProc invocation.
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi),
                     reinterpret_cast<LPARAM>(&rect));
    }
    const DWORD after = GdiCount();
    std::printf("gdi_before=%lu gdi_after=%lu delta=%ld\n",
                static_cast<unsigned long>(before),
                static_cast<unsigned long>(after),
                static_cast<long>(after) - static_cast<long>(before));

    // Independent control: Windows documents that a selected bitmap cannot be
    // deleted. This confirms the probe's interpretation without relying on a
    // product-private member.
    HDC control_dc = CreateCompatibleDC(nullptr);
    HBITMAP control_bitmap = CreateCompatibleBitmap(control_dc, 8, 8);
    SelectObject(control_dc, control_bitmap);
    const BOOL delete_selected = DeleteObject(control_bitmap);
    const DWORD control_after_delete = GdiCount();
    SelectObject(control_dc, nullptr);
    const BOOL delete_after_deselect = DeleteObject(control_bitmap);
    DeleteDC(control_dc);
    std::printf("control_delete_selected=%d control_gdi_after=%lu "
                "control_delete_after_deselect=%d\n",
                delete_selected ? 1 : 0,
                static_cast<unsigned long>(control_after_delete),
                delete_after_deselect ? 1 : 0);

    window->Close();
    // The leak is observable before destruction; destruction is still called
    // to keep this probe's own resources clean.
    return after > before + 8 ? 1 : 0;
}
