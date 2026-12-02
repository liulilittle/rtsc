// Batch 942 audit A probe (verdict version). Product sources are not modified.
//
// Scenarios, all through the real GDI window backend:
//   P1  SelectObject(dc, NULL) deselect semantics used by RecreateBitmap.
//   P2  three PresentRect() calls before one WM_PAINT (Windows coalesces the
//       three invalidations into ONE update region; the bounding box is blitted
//       from the front DIB).
//   P3  two painted frames, then an unrelated repaint of the first frame's
//       rectangle (the shape of a window expose / bar strip invalidation).
//   P4  GDI object count across Resize() (RecreateBitmap handle pairing).
//   P5  two painted frames, then a full-client repaint (the shape of a window
//       restore / uncovered client), comparing a pixel grid against the surface
//       the client believes it published.
//
// Exit code: 0 when every scenario matches "both DIBs are complete frames",
// 1 when the current implementation loses pixels (the red state).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "rtsc/ui/window.h"

#ifdef CreateWindow
#undef CreateWindow
#endif

namespace {

int SelectNullProbe() {
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (dc == nullptr) {
        std::printf("P1 SKIP: CreateCompatibleDC failed\n");
        return 2;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 64;
    bi.bmiHeader.biHeight = -64;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp == nullptr) {
        DeleteDC(dc);
        std::printf("P1 SKIP: CreateDIBSection failed\n");
        return 2;
    }
    HGDIOBJ old = SelectObject(dc, bmp);
    SetLastError(0);
    HGDIOBJ ret = SelectObject(dc, nullptr);
    const DWORD select_err = GetLastError();
    // Resolve the NULL-return ambiguity: is the DC really holding no bitmap?
    const HGDIOBJ current = GetCurrentObject(dc, OBJ_BITMAP);
    SetLastError(0);
    const BOOL del = DeleteObject(bmp);
    const DWORD del_err = GetLastError();
    std::printf(
        "P1 select_null_ret=%p select_err=%lu selected_before=%p "
        "current_after_null=%p delete_after_null=%d delete_err=%lu\n",
        ret, static_cast<unsigned long>(select_err), old, current, del ? 1 : 0,
        static_cast<unsigned long>(del_err));
    if (!del) {
        SelectObject(dc, old);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
    return 0;
}

struct ProbeWindow {
    std::unique_ptr<rtsc::ui::Window> w;
    HWND hwnd = nullptr;
    std::string why;
};

bool OpenWindow(ProbeWindow& pw, uint16_t width, uint16_t height) {
    _putenv_s("RTSC_RENDER", "gdi");
    pw.w = rtsc::ui::CreateWindow(width, height, "win32", pw.why);
    if (!pw.w) return false;
    pw.hwnd = static_cast<HWND>(pw.w->native_handle());
    SetWindowPos(pw.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(pw.hwnd);
    return true;
}

void PumpPaint(rtsc::ui::Window& w) {
    rtsc::ui::InputEvent ev;
    for (int i = 0; i < 20; ++i) {
        (void)w.PollEvent(ev);
        Sleep(2);
    }
}

struct Rgb {
    int r = -1;
    int g = -1;
    int b = -1;
    bool ok() const { return r >= 0; }
    bool equals(int rr, int gg, int bb) const {
        return r == rr && g == gg && b == bb;
    }
};

Rgb ReadPixel(HWND hwnd, int x, int y) {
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

void PrintRgb(const char* tag, const Rgb& px) {
    if (!px.ok()) {
        std::printf("%s=READFAIL", tag);
    } else {
        std::printf("%s=%d,%d,%d", tag, px.r, px.g, px.b);
    }
}

// Makes the whole window a known background through the real GDI path.
// 0 = seeded, 1 = the window shows a different colour than what was just
// published (the front buffer is not the frame that was presented), 2 = no
// pixel readback at all (no interactive desktop).
int SeedBackground(ProbeWindow& pw, uint8_t r, uint8_t g, uint8_t b) {
    pw.w->surface().Fill(r, g, b, 255);
    pw.w->Present();
    UpdateWindow(pw.hwnd);
    const Rgb px = ReadPixel(pw.hwnd, 5, 5);
    if (!px.ok()) return 2;
    return px.equals(r, g, b) ? 0 : 1;
}

void PresentRectFill(ProbeWindow& pw, int x, int y, int w, int h, uint8_t r,
                     uint8_t g, uint8_t b) {
    pw.w->surface().FillRect(x, y, w, h, r, g, b, 255);
    pw.w->PresentRect(x, y, w, h);
}

constexpr int kBg = 40;
const int kR0[4] = {20, 20, 40, 40};    // red
const int kR1[4] = {120, 20, 40, 40};   // green
const int kR2[4] = {220, 120, 40, 40};  // blue

int CoalescedProbe() {
    ProbeWindow pw;
    if (!OpenWindow(pw, 320, 240)) {
        std::printf("P2 SKIP: %s\n", pw.why.c_str());
        return 2;
    }
    {
        const int seed = SeedBackground(pw, kBg, kBg, kBg);
        if (seed == 2) {
            std::printf("P2 SKIP: window pixel readback unavailable\n");
            pw.w->Close();
            return 2;
        }
        if (seed == 1) {
            std::printf("P2 FAIL: presented background is not on screen "
                        "(front buffer is not the presented frame)\n");
            pw.w->Close();
            return 1;
        }
    }
    PumpPaint(*pw.w);
    (void)SeedBackground(pw, kBg, kBg, kBg);
    UpdateWindow(pw.hwnd);

    PresentRectFill(pw, kR0[0], kR0[1], kR0[2], kR0[3], 255, 0, 0);  // frame 0
    PresentRectFill(pw, kR1[0], kR1[1], kR1[2], kR1[3], 0, 255, 0);  // frame 1
    PresentRectFill(pw, kR2[0], kR2[1], kR2[2], kR2[3], 0, 0, 255);  // frame 2
    UpdateWindow(pw.hwnd);  // one WM_PAINT over the union of three frames

    const Rgb a = ReadPixel(pw.hwnd, 40, 40);
    const Rgb b = ReadPixel(pw.hwnd, 140, 40);
    const Rgb c = ReadPixel(pw.hwnd, 240, 140);
    std::printf("P2 coalesced3: ");
    PrintRgb("f0_red", a);
    std::printf(" ");
    PrintRgb("f1_green", b);
    std::printf(" ");
    PrintRgb("f2_blue", c);
    const bool want = a.equals(255, 0, 0) && b.equals(0, 255, 0) &&
                      c.equals(0, 0, 255);
    std::printf(" p2_all_frames_visible=%d\n", want ? 1 : 0);
    pw.w->Close();
    return want ? 0 : 1;
}

// Two frames painted normally, then a repaint of the first frame's rectangle.
// With complete-frame buffers the red must still be there; the current
// swap-only-dirty scheme has already lost it from the front DIB.
int StaleRepaintProbe() {
    ProbeWindow pw;
    if (!OpenWindow(pw, 320, 240)) {
        std::printf("P3 SKIP: %s\n", pw.why.c_str());
        return 2;
    }
    {
        const int seed = SeedBackground(pw, kBg, kBg, kBg);
        if (seed == 2) {
            std::printf("P3 SKIP: window pixel readback unavailable\n");
            pw.w->Close();
            return 2;
        }
        if (seed == 1) {
            std::printf("P3 FAIL: presented background is not on screen "
                        "(front buffer is not the presented frame)\n");
            pw.w->Close();
            return 1;
        }
    }
    PumpPaint(*pw.w);
    (void)SeedBackground(pw, kBg, kBg, kBg);
    UpdateWindow(pw.hwnd);

    PresentRectFill(pw, kR0[0], kR0[1], kR0[2], kR0[3], 255, 0, 0);
    UpdateWindow(pw.hwnd);  // frame 0 painted: on screen red
    PresentRectFill(pw, kR1[0], kR1[1], kR1[2], kR1[3], 0, 255, 0);
    UpdateWindow(pw.hwnd);  // frame 1 painted: on screen red + green
    const Rgb before = ReadPixel(pw.hwnd, 40, 40);

    // An unrelated repaint of frame 0's rectangle (window expose / bar strip).
    RECT expose{kR0[0], kR0[1], kR0[0] + kR0[2], kR0[1] + kR0[3]};
    InvalidateRect(pw.hwnd, &expose, FALSE);
    UpdateWindow(pw.hwnd);

    const Rgb a = ReadPixel(pw.hwnd, 40, 40);
    const Rgb b = ReadPixel(pw.hwnd, 140, 40);
    std::printf("P3 stale_repaint: ");
    PrintRgb("before", before);
    std::printf(" ");
    PrintRgb("after_f0", a);
    std::printf(" ");
    PrintRgb("after_f1", b);
    const bool kept =
        before.equals(255, 0, 0) && a.equals(255, 0, 0) && b.equals(0, 255, 0);
    std::printf(" p3_old_frame_survives_repaint=%d\n", kept ? 1 : 0);
    pw.w->Close();
    return kept ? 0 : 1;
}

// Two frames, then a full-client repaint (window restore / uncovered client),
// compared against what the client believes it published. Every sampled pixel
// must match the surface (bg outside the two rectangles, red/green inside).
int FullRepaintProbe() {
    ProbeWindow pw;
    if (!OpenWindow(pw, 176, 144)) {
        std::printf("P5 SKIP: %s\n", pw.why.c_str());
        pw.w->Close();
        return 2;
    }
    {
        const int seed = SeedBackground(pw, kBg, kBg, kBg);
        if (seed == 2) {
            std::printf("P5 SKIP: window pixel readback unavailable\n");
            pw.w->Close();
            return 2;
        }
        if (seed == 1) {
            std::printf("P5 FAIL: presented background is not on screen "
                        "(front buffer is not the presented frame)\n");
            pw.w->Close();
            return 1;
        }
    }
    PumpPaint(*pw.w);
    (void)SeedBackground(pw, kBg, kBg, kBg);
    UpdateWindow(pw.hwnd);

    PresentRectFill(pw, 10, 10, 20, 20, 255, 0, 0);
    UpdateWindow(pw.hwnd);
    PresentRectFill(pw, 60, 10, 20, 20, 0, 255, 0);
    UpdateWindow(pw.hwnd);

    RECT whole{0, 0, 176, 144};
    InvalidateRect(pw.hwnd, &whole, FALSE);
    UpdateWindow(pw.hwnd);

    int sampled = 0;
    int mismatched = 0;
    int mismatched_f0 = 0;
    for (int y = 2; y < 144; y += 6) {
        for (int x = 2; x < 176; x += 6) {
            const Rgb px = ReadPixel(pw.hwnd, x, y);
            if (!px.ok()) continue;
            ++sampled;
            const bool in_f0 = x >= 10 && x < 30 && y >= 10 && y < 30;
            const bool in_f1 = x >= 60 && x < 80 && y >= 10 && y < 30;
            const bool ok = in_f0 ? px.equals(255, 0, 0)
                           : in_f1 ? px.equals(0, 255, 0)
                                   : px.equals(kBg, kBg, kBg);
            if (!ok) {
                ++mismatched;
                if (in_f0) ++mismatched_f0;
            }
        }
    }
    std::printf(
        "P5 full_repaint: sampled=%d mismatched=%d mismatched_f0=%d "
        "p5_front_is_a_complete_frame=%d\n",
        sampled, mismatched, mismatched_f0, mismatched == 0 ? 1 : 0);
    pw.w->Close();
    return mismatched == 0 ? 0 : 1;
}

// P6: the pure swap discriminator. Present() publishes the surface; the window
// must immediately show it. With swap-only-dirty the first Present() after a
// background fill leaves the old (background) frame in front, so the very first
// frame is already wrong.
int FirstPresentProbe() {
    ProbeWindow pw;
    if (!OpenWindow(pw, 64, 64)) {
        std::printf("P6 SKIP: %s\n", pw.why.c_str());
        return 2;
    }
    PumpPaint(*pw.w);
    // Frame A: solid red through the real Present() (whole-surface dirty rect).
    pw.w->surface().Fill(255, 0, 0, 255);
    pw.w->Present();
    UpdateWindow(pw.hwnd);
    const Rgb a = ReadPixel(pw.hwnd, 32, 32);
    // Frame B: solid blue. A complete-frame front must show blue now; a
    // swap-only-dirty front still holds the pre-A buffer (black/whatever).
    pw.w->surface().Fill(0, 0, 255, 255);
    pw.w->Present();
    UpdateWindow(pw.hwnd);
    const Rgb b = ReadPixel(pw.hwnd, 32, 32);
    std::printf("P6 first_present: ");
    PrintRgb("frame_a", a);
    std::printf(" ");
    PrintRgb("frame_b", b);
    const bool ok = a.equals(255, 0, 0) && b.equals(0, 0, 255);
    std::printf(" p6_present_is_visible_immediately=%d\n", ok ? 1 : 0);
    pw.w->Close();
    if (!a.ok() || !b.ok()) return 2;
    return ok ? 0 : 1;
}

int GdiHandleProbe() {
    ProbeWindow pw;
    if (!OpenWindow(pw, 640, 480)) {
        std::printf("P4 SKIP: %s\n", pw.why.c_str());
        return 2;
    }
    PumpPaint(*pw.w);
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    constexpr int kResizes = 40;
    for (int i = 0; i < kResizes; ++i) {
        pw.w->Resize(static_cast<uint16_t>(400 + i * 3),
                     static_cast<uint16_t>(300 + i * 2));
    }
    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    std::printf("P4 gdi_objects: before=%lu after=%lu delta=%ld resizes=%d\n",
                static_cast<unsigned long>(before),
                static_cast<unsigned long>(after),
                static_cast<long>(after) - static_cast<long>(before), kResizes);
    pw.w->Close();
    return 0;
}

}  // namespace

int main() {
    const int p1 = SelectNullProbe();
    const int p2 = CoalescedProbe();
    const int p3 = StaleRepaintProbe();
    const int p4 = GdiHandleProbe();
    const int p5 = FullRepaintProbe();
    const int p6 = FirstPresentProbe();
    const bool red = (p2 == 1 || p3 == 1 || p5 == 1 || p6 == 1);
    std::printf("VERDICT red=%d (p1=%d p2=%d p3=%d p4=%d p5=%d p6=%d)\n",
                red ? 1 : 0, p1, p2, p3, p4, p5, p6);
    return red ? 1 : 0;
}
