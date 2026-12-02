// Batch 942 audit A probe 5: is the Post-delete DIB still usable?
// RecreateBitmap() (src/ui/window_win32.cpp:1390-1411) does:
//   SelectObject(mem_dc_, nullptr);      // "deselect"
//   DeleteObject(front_bitmap_);         // delete WHILE (maybe) selected
//   ... memcpy(..., front_bits_, ...)    // read the deleted DIB's bits
//   SelectObject(mem_dc_, front_bitmap_);// select the NEW bitmap
// This probe answers: after DeleteObject on the selected DIB, is the handle
// and its memory still usable? A "yes" means the code is relying on undefined
// behaviour; a "no" means a live use-after-free.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <cstdio>

int main() {
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (dc == nullptr) {
        std::printf("SKIP: CreateCompatibleDC\n");
        return 2;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 32;
    bi.bmiHeader.biHeight = -32;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp == nullptr || bits == nullptr) {
        DeleteDC(dc);
        std::printf("SKIP: CreateDIBSection\n");
        return 2;
    }
    auto* px = static_cast<uint8_t*>(bits);
    px[0] = 0x11;
    px[1] = 0x22;
    px[2] = 0x33;
    px[3] = 0xFF;
    SelectObject(dc, bmp);

    // Exactly the product sequence.
    SelectObject(dc, nullptr);
    const BOOL del = DeleteObject(bmp);
    const DWORD del_err = GetLastError();

    // 1. Is the handle still a valid GDI object?
    const DWORD type = GetObjectType(bmp);
    // 2. Does GDI still accept it as a DC bitmap?
    HGDIOBJ reselect = SelectObject(dc, bmp);
    const DWORD sel_err = GetLastError();
    // 3. Can we still blit from that DC (the real use: WM_PAINT)?
    SetLastError(0);
    const BOOL blt = BitBlt(dc, 0, 0, 1, 1, dc, 0, 0, SRCCOPY);
    const DWORD blt_err = GetLastError();
    // 4. Does the old bits pointer still read back the bytes we wrote?
    int read_ok = 0;
    int b0 = -1;
    __try {
        b0 = px[0];
        read_ok = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        read_ok = -1;
    }
    std::printf(
        "P13 deleted=%d del_err=%lu object_type=%lu reselect_ret=%p "
        "sel_err=%lu bitblt=%d blt_err=%lu bits_read_ok=%d bits0=0x%02X\n",
        del ? 1 : 0, static_cast<unsigned long>(del_err),
        static_cast<unsigned long>(type), reselect,
        static_cast<unsigned long>(sel_err), blt ? 1 : 0,
        static_cast<unsigned long>(blt_err), read_ok, b0);
    DeleteDC(dc);
    // Object type 0 means "not a valid handle": the product's later
    // SelectObject(mem_dc_, front_bitmap_) / BitBlt would then operate on an
    // invalid bitmap.
    return (type == 0) ? 1 : 0;
}
