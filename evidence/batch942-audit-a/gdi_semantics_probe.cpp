// Batch 942 audit A probe 4. Product sources are not modified.
//
// Pins the exact GDI semantics WindowWin32::RecreateBitmap depends on:
//   SelectObject(mem_dc_, nullptr)   // "deselect the old bitmaps"
//   DeleteObject(front_bitmap_)      // then delete them
//   ... memcpy from front_bits_ ...  // then read the OLD bits pointer
//
// P9  Does SelectObject(dc, NULL) actually deselect the bitmap?
// P10 Does DeleteObject on a still-selected DIB section succeed?
// P11 Are the DIB bits still readable after DeleteObject (use-after-free)?
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <cstdio>

namespace {

struct Dib {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    void* bits = nullptr;
    HGDIOBJ previous = nullptr;
};

bool MakeDib(Dib& d, int w, int h) {
    HDC screen = GetDC(nullptr);
    d.dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (d.dc == nullptr) return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    d.bitmap = CreateDIBSection(d.dc, &bi, DIB_RGB_COLORS, &d.bits, nullptr, 0);
    if (d.bitmap == nullptr || d.bits == nullptr) return false;
    d.previous = SelectObject(d.dc, d.bitmap);
    return true;
}

void PrintGdi(const char* tag, DWORD base) {
    const DWORD now = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    std::printf("%s gdi=%lu delta=%ld\n", tag, static_cast<unsigned long>(now),
                static_cast<long>(now) - static_cast<long>(base));
}

}  // namespace

int main() {
    const DWORD base = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);

    // P9: is SelectObject(dc, NULL) a deselect on this Windows build?
    {
        Dib d;
        if (!MakeDib(d, 64, 64)) {
            std::printf("P9 SKIP: DIB creation failed\n");
            return 2;
        }
        const HGDIOBJ before = GetCurrentObject(d.dc, OBJ_BITMAP);
        SetLastError(0);
        const HGDIOBJ ret = SelectObject(d.dc, nullptr);
        const DWORD err = GetLastError();
        const HGDIOBJ after = GetCurrentObject(d.dc, OBJ_BITMAP);
        std::printf(
            "P9 select_null: before=%p ret=%p err=%lu after=%p "
            "deselected=%d\n",
            before, ret, static_cast<unsigned long>(err), after,
            (after != d.bitmap) ? 1 : 0);
        // Cleanup: reselect whatever was there before and delete the DIB.
        SelectObject(d.dc, d.previous);
        DeleteObject(d.bitmap);
        DeleteDC(d.dc);
    }

    // P10/P11: delete a DIB section that is still selected, then read/write the
    // old bits pointer. RecreateBitmap does exactly this (it calls
    // SelectObject(mem_dc_, nullptr) first, which P9 may show is a no-op).
    {
        Dib d;
        if (!MakeDib(d, 64, 64)) {
            std::printf("P10 SKIP: DIB creation failed\n");
            return 2;
        }
        static_cast<uint8_t*>(d.bits)[0] = 0xAB;
        static_cast<uint8_t*>(d.bits)[1] = 0xCD;
        SetLastError(0);
        const BOOL del = DeleteObject(d.bitmap);
        const DWORD del_err = GetLastError();
        std::printf("P10 delete_selected_dib: deleted=%d err=%lu\n",
                    del ? 1 : 0, static_cast<unsigned long>(del_err));
        int read_ok = 0;
        int first = -1;
        __try {
            first = static_cast<uint8_t*>(d.bits)[0];
            read_ok = 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            read_ok = -1;  // access violation: the bits were unmapped
        }
        int write_ok = 0;
        __try {
            static_cast<uint8_t*>(d.bits)[2] = 0x5A;
            write_ok = 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            write_ok = -1;
        }
        std::printf("P11 old_bits_after_delete: read_ok=%d first=0x%02X "
                    "write_ok=%d\n",
                    read_ok, first, write_ok);
        if (!del) {
            SelectObject(d.dc, d.previous);
            DeleteObject(d.bitmap);
        }
        DeleteDC(d.dc);
    }

    // The same sequence the product uses, measured as GDI object growth over
    // many "recreate" cycles (each must free two bitmaps).
    {
        const DWORD pre = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        HDC screen = GetDC(nullptr);
        HDC dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = 320;
        bi.bmiHeader.biHeight = -240;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HBITMAP front = nullptr;
        HBITMAP back = nullptr;
        for (int i = 0; i < 200; ++i) {
            void* fb = nullptr;
            void* bb = nullptr;
            HBITMAP nf = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &fb, nullptr, 0);
            HBITMAP nb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bb, nullptr, 0);
            SelectObject(dc, nullptr);
            if (front != nullptr) DeleteObject(front);
            if (back != nullptr) DeleteObject(back);
            front = nf;
            back = nb;
            SelectObject(dc, front);
        }
        SelectObject(dc, nullptr);
        if (front != nullptr) DeleteObject(front);
        if (back != nullptr) DeleteObject(back);
        DeleteDC(dc);
        const DWORD post = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        std::printf("P12 recreate_cycles=200 gdi_before=%lu gdi_after=%lu "
                    "delta=%ld\n",
                    static_cast<unsigned long>(pre),
                    static_cast<unsigned long>(post),
                    static_cast<long>(post) - static_cast<long>(pre));
    }

    PrintGdi("FINAL", base);
    return 0;
}
