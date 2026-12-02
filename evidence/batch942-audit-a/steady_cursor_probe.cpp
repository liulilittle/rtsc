// Batch 942 audit A probe 8: fills the two evidence gaps AI-2 asked for, and
// independently verifies the pointer dirty-rectangle coordinate space.
//
// P15  Steady state: does A-1 lose pixels during continuous PresentRect updates
//      with NO external invalidation? Three sub-cases so the answer is precise:
//        A same region twice  -> expected: no loss (both DIBs get it)
//        B two regions, alternating, no external invalidate -> expected: no loss
//        C same two regions + a top-strip invalidation each frame -> the real
//          recurrent trigger (window_win32.cpp:1314 InvalidateBar /
//          :985-987 connection-bar paint / WM_DPICHANGED)
// P16  Multimon pointer dirty rect: MarkSurfaceRectDirty() is fed the PRIMARY-
//      relative pointer_x_, but the cursor is painted at pointer_x_ - origin_x_
//      (graphics.cpp:2744-2745). With a monitor left of the primary, origin_x_
//      is negative, so the dirty rectangle and the painted pixels are apart.
// P17  Cursor hotspot: MarkSurfaceRectDirty() uses (pointer_x_, pointer_y_) but
//      DrawCursor paints at (cx - hot_x, cy - hot_y). A non-zero hotspot puts
//      the dirty rect off the pixels.
//
// Exit 0 = every case matches "dirty rect covers exactly what was painted".
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/ui/window.h"

#ifdef CreateWindow
#undef CreateWindow
#endif

using rtsc::client::GraphicsPipeline;
using rtsc::client::Rect;
using rtsc::proto::FastPathOutputPdu;
using rtsc::proto::FastPathUpdate;
using rtsc::proto::FastPathUpdateCode;
using rtsc::proto::MonitorDef;

namespace {

// ---- P15 (real Win32 window, GDI) --------------------------------------

struct Rgb {
    int r = -1;
    int g = -1;
    int b = -1;
    bool ok() const { return r >= 0; }
    bool is(int rr, int gg, int bb) const { return r == rr && g == gg && b == bb; }
};

Rgb Read(HWND hwnd, int x, int y) {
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

void Pump(rtsc::ui::Window& w) {
    rtsc::ui::InputEvent ev;
    for (int i = 0; i < 20; ++i) {
        (void)w.PollEvent(ev);
        Sleep(2);
    }
}

bool OpenGdi(std::unique_ptr<rtsc::ui::Window>& w, uint16_t cw, uint16_t ch,
             HWND& hwnd, std::string& why) {
    _putenv_s("RTSC_RENDER", "gdi");
    w = rtsc::ui::CreateWindow(cw, ch, "win32", why);
    if (!w) return false;
    hwnd = static_cast<HWND>(w->native_handle());
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    Pump(*w);
    return true;
}

int SteadyStateProbe() {
    std::unique_ptr<rtsc::ui::Window> w;
    HWND hwnd = nullptr;
    std::string why;
    if (!OpenGdi(w, 176, 144, hwnd, why)) {
        std::printf("P15 SKIP: %s\n", why.c_str());
        return 2;
    }
    constexpr int kBg = 40;
    // Known background, fully published, so both DIBs start identical.
    w->surface().Fill(kBg, kBg, kBg, 255);
    w->Present();
    UpdateWindow(hwnd);
    Pump(*w);
    const Rgb seed = Read(hwnd, 5, 5);
    if (!seed.ok()) {
        std::printf("P15 SKIP: pixel readback unavailable\n");
        w->Close();
        return 2;
    }
    if (!seed.is(kBg, kBg, kBg)) {
        std::printf("P15 FAIL(seed): presented background not on screen\n");
        w->Close();
        return 1;
    }

    // --- A: the same region twice in a row -------------------------------
    w->surface().FillRect(20, 20, 30, 30, 255, 0, 0, 255);
    w->PresentRect(20, 20, 30, 30);
    UpdateWindow(hwnd);
    w->surface().FillRect(20, 20, 30, 30, 255, 0, 0, 255);
    w->PresentRect(20, 20, 30, 30);
    UpdateWindow(hwnd);
    const Rgb a = Read(hwnd, 30, 30);
    const bool a_ok = a.is(255, 0, 0);

    // --- B: two disjoint regions alternating, no external invalidation ---
    w->surface().FillRect(60, 20, 30, 30, 0, 255, 0, 255);
    w->PresentRect(60, 20, 30, 30);
    UpdateWindow(hwnd);
    w->surface().FillRect(20, 20, 30, 30, 255, 0, 0, 255);
    w->PresentRect(20, 20, 30, 30);
    UpdateWindow(hwnd);
    const Rgb b_red = Read(hwnd, 30, 30);
    const Rgb b_green = Read(hwnd, 70, 30);
    const bool b_ok = b_red.is(255, 0, 0) && b_green.is(0, 255, 0);

    // --- C: full frame, then a partial frame, then a top-strip invalidate -
    // This is the real recurrent trigger: every fullscreen WM_PAINT paints the
    // connection bar strip (window_win32.cpp:985-987) and InvalidateBar()
    // (:1314) invalidates exactly that strip outside any PresentRect.
    w->surface().Fill(255, 0, 0, 255);   // whole desktop red
    w->Present();
    UpdateWindow(hwnd);
    w->surface().FillRect(60, 60, 30, 30, 0, 0, 255, 255);  // one blue patch
    w->PresentRect(60, 60, 30, 30);
    UpdateWindow(hwnd);
    const Rgb c_before_strip = Read(hwnd, 80, 5);
    RECT strip{0, 0, 176, 20};           // the bar / DPI-changed strip
    InvalidateRect(hwnd, &strip, FALSE);
    UpdateWindow(hwnd);
    const Rgb c_after_strip = Read(hwnd, 80, 5);

    std::printf(
        "P15 A_same_region_twice: px=%d,%d,%d ok=%d\n", a.r, a.g, a.b,
        a_ok ? 1 : 0);
    std::printf(
        "P15 B_two_regions_alternating: red=%d,%d,%d green=%d,%d,%d ok=%d\n",
        b_red.r, b_red.g, b_red.b, b_green.r, b_green.g, b_green.b,
        b_ok ? 1 : 0);
    std::printf(
        "P15 C_top_strip: before=%d,%d,%d after=%d,%d,%d strip_kept_frame=%d\n",
        c_before_strip.r, c_before_strip.g, c_before_strip.b, c_after_strip.r,
        c_after_strip.g, c_after_strip.b,
        c_after_strip.is(255, 0, 0) ? 1 : 0);
    w->Close();
    // A and B must hold (they document "steady state alone is safe"). C is the
    // recurrent trigger and must also hold.
    return (a_ok && b_ok && c_after_strip.is(255, 0, 0)) ? 0 : 1;
}

// ---- P16 / P17 (public GraphicsPipeline, no window) --------------------

// Fast-path pointer position PDU (TS_PTRPOSATTRIBUTE).
FastPathOutputPdu PointerPosition(uint16_t x, uint16_t y) {
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPtrPosition;
    upd.data = {static_cast<uint8_t>(x & 0xFF), static_cast<uint8_t>(x >> 8),
                static_cast<uint8_t>(y & 0xFF), static_cast<uint8_t>(y >> 8)};
    pdu.updates.push_back(upd);
    return pdu;
}

// Fast-path "show the system arrow" (TS_PTR_DEFAULT_ATTR, no payload).
FastPathOutputPdu PointerDefault() {
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPtrDefault;
    upd.data.clear();
    pdu.updates.push_back(upd);
    return pdu;
}

// A w x h 32bpp colour pointer with the given hotspot (TS_COLORPOINTERATTRIBUTE).
FastPathOutputPdu ColorPointer(uint16_t w, uint16_t h, uint16_t hot_x,
                               uint16_t hot_y) {
    FastPathOutputPdu pdu;
    pdu.flags = 0;
    FastPathUpdate upd;
    upd.code = FastPathUpdateCode::kPointer;  // xorBpp-prefixed form
    std::vector<uint8_t>* d = &upd.data;
    auto u16 = [&](uint16_t v) {
        d->push_back(static_cast<uint8_t>(v & 0xFF));
        d->push_back(static_cast<uint8_t>(v >> 8));
    };
    u16(32);     // xorBpp: BGRA (decoder: bytes_per_pixel = 4)
    u16(0);      // cacheIndex
    u16(hot_x);  // hotSpot x
    u16(hot_y);  // hotSpot y
    u16(w);
    u16(h);
    const uint16_t xor_stride =
        static_cast<uint16_t>(((w * 32 + 7) / 8 + 1) & ~1);  // align2
    const uint16_t and_stride = static_cast<uint16_t>(((w + 7) / 8 + 1) & ~1);
    u16(static_cast<uint16_t>(and_stride * h));
    u16(static_cast<uint16_t>(xor_stride * h));
    // XOR mask: opaque magenta BGRA per pixel, top-down per row.
    for (uint16_t y = 0; y < h; ++y) {
        for (uint16_t x = 0; x < w; ++x) {
            d->push_back(0xFF);  // B
            d->push_back(0x00);  // G
            d->push_back(0xFF);  // R
            d->push_back(0xFF);  // A
        }
        for (uint16_t i = static_cast<uint16_t>(w * 4); i < xor_stride; ++i) {
            d->push_back(0);
        }
    }
    // AND mask: all zero = draw the XOR colour.
    for (int i = 0; i < and_stride * h; ++i) d->push_back(0x00);
    pdu.updates.push_back(upd);
    return pdu;
}

// The bounding box of pixels that differ between `with_cursor` and a clean
// render, i.e. exactly where the cursor was painted.
struct Box {
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
    int count = 0;
    bool empty() const { return count == 0; }
    void Add(int x, int y) {
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x > x1) x1 = x;
        if (y > y1) y1 = y;
        ++count;
    }
};

// Paints the pipeline onto a black surface and returns the bounding box of every
// pixel matching `pred`. Both renders carry the cursor, so a clean-vs-with diff
// would be empty; scanning for the cursor's own colours does not have that bug.
template <typename Pred>
Box PaintedBox(const GraphicsPipeline& g, int w, int h, Pred pred) {
    rtsc::ui::Surface s(static_cast<uint16_t>(w), static_cast<uint16_t>(h));
    s.Fill(0, 0, 0, 255);
    g.RenderTo(s);
    Box box;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t r = 0, gg = 0, b = 0, a = 0;
            if (!s.GetPixel(x, y, r, gg, b, a)) continue;
            if (pred(r, gg, b)) box.Add(x, y);
        }
    }
    return box;
}

// P16: a monitor left of the primary makes origin_x_ negative. MarkSurfaceRect-
// Dirty() is called with the PRIMARY-relative pointer_x_ (graphics.cpp:373-377),
// but the cursor is painted at pointer_x_ - origin_x_ (:2744-2745).
int MultimonPointerCoordProbe() {
    // Monitor 1 (primary): 1920x1080 at (0,0). Monitor 2: 800x600, left of it.
    const int32_t kLeftWidth = 800;
    std::vector<MonitorDef> monitors(2);
    monitors[0].left = 0;
    monitors[0].top = 0;
    monitors[0].right = 1919;
    monitors[0].bottom = 1079;
    monitors[0].flags = MonitorDef::kPrimary;
    monitors[1].left = -kLeftWidth;
    monitors[1].top = 0;
    monitors[1].right = -1;
    monitors[1].bottom = 599;
    monitors[1].flags = 0;

    GraphicsPipeline g(2720, 1080);
    g.set_monitor_layout(monitors);
    if (static_cast<int>(g.surface().width()) != 2720) {
        std::printf("P16 SKIP: layout rejected (surface %ux%u)\n",
                    static_cast<unsigned>(g.surface().width()),
                    static_cast<unsigned>(g.surface().height()));
        return 2;
    }
    g.surface().Fill(0, 0, 0, 255);
    g.clear_dirty();

    g.ApplyFastPathOutput(PointerDefault());  // cursor_style_ = kArrow
    // Start clean BEFORE the move: the dirty region must then be exactly what
    // this one move marked. (Clearing after the move read an empty region.)
    g.clear_dirty();
    // Primary-relative position on the primary monitor. Painting lands at
    // pointer_x_ - origin_x_ = 100 + 800 = 900.
    const uint16_t px = 100;
    const uint16_t py = 100;
    g.ApplyFastPathOutput(PointerPosition(px, py));

    const Rect dirty = g.dirty_region();
    const Box painted =
        PaintedBox(g, 2720, 1080,
                   [](uint8_t r, uint8_t gg, uint8_t b) {
                       return r > 0 && gg > 0 && b > 0;  // arrow's white fill
                   });
    if (painted.empty()) {
        std::printf("P16 SKIP: cursor painted nothing\n");
        return 2;
    }
    // The contract: the ACTUAL dirty region must contain every painted pixel.
    // (Comparing against the raw marker rect instead was wrong: with the coarse
    // full-surface dirty the raw rect is irrelevant, and the actual region does
    // cover the cursor, which is why the defect is currently masked.)
    const int dirty_x0 = dirty.left;
    const int dirty_x1 = dirty.right;
    const bool dirty_covers =
        dirty.left <= painted.x0 && dirty.top <= painted.y0 &&
        dirty.right >= painted.x1 + 1 && dirty.bottom >= painted.y1 + 1;
    std::printf(
        "P16 multimon: dirty=[%d,%d,%d,%d] painted_box=[%d,%d,%d,%d] "
        "pixels=%d dirty_covers_painted=%d offset=%d\n",
        dirty.left, dirty.top, dirty.right, dirty.bottom, painted.x0,
        painted.y0, painted.x1, painted.y1, painted.count,
        dirty_covers ? 1 : 0, painted.x0 - px);
    // Also record whether coarse_dirty masked it (full-surface dirty).
    const bool coarse_masked =
        dirty.left == 0 && dirty.top == 0 &&
        dirty.right == static_cast<int>(g.surface().width()) &&
        dirty.bottom == static_cast<int>(g.surface().height());
    std::printf("P16 coarse_masked=%d (dirty covers the whole surface)\n",
                coarse_masked ? 1 : 0);
    // The contract: the recorded dirty rect must contain the painted pixels.
    return dirty_covers ? 0 : 1;
}

// P17: the cursor hotspot is not subtracted when the dirty rectangle is marked.
int PointerHotspotProbe() {
    GraphicsPipeline g(200, 120);
    g.surface().Fill(0, 0, 0, 255);
    g.clear_dirty();
    // 6x6 colour pointer with hotspot (3,3): painting is shifted by -3,-3.
    g.ApplyFastPathOutput(ColorPointer(6, 6, 3, 3));
    // Park the cursor far from the target FIRST, then clear. A single move from
    // the (0,0) default would union the boxes back to the origin and hide the
    // hotspot error; a far-away origin makes the union tight at the new spot.
    g.ApplyFastPathOutput(PointerPosition(150, 90));
    g.clear_dirty();
    g.ApplyFastPathOutput(PointerPosition(100, 60));

    const Rect dirty = g.dirty_region();
    const Box painted = PaintedBox(
        g, 200, 120, [](uint8_t r, uint8_t gg, uint8_t b) {
            return r > 200 && b > 200 && gg < 60;  // magenta XOR colour
        });
    if (painted.empty()) {
        std::printf("P17 SKIP: cursor painted nothing (decode rejected)\n");
        return 2;
    }
    const bool dirty_covers = dirty.left <= painted.x0 &&
                              dirty.right >= painted.x1 + 1 &&
                              dirty.top <= painted.y0 &&
                              dirty.bottom >= painted.y1 + 1;
    std::printf(
        "P17 hotspot: dirty=[%d,%d,%d,%d] painted_box=[%d,%d,%d,%d] "
        "pixels=%d dirty_covers_painted=%d offset=(%d,%d)\n",
        dirty.left, dirty.top, dirty.right, dirty.bottom, painted.x0,
        painted.y0, painted.x1, painted.y1, painted.count,
        dirty_covers ? 1 : 0, painted.x0 - 100, painted.y0 - 60);
    const bool coarse_masked =
        dirty.left == 0 && dirty.top == 0 &&
        dirty.right == static_cast<int>(g.surface().width()) &&
        dirty.bottom == static_cast<int>(g.surface().height());
    std::printf("P17 coarse_masked=%d\n", coarse_masked ? 1 : 0);
    return dirty_covers ? 0 : 1;
}

// P18: §8 assertion #11 "render_draws_inside_present", on PRODUCT code.
// DrawCursor() paints AFTER ScaleSurfaceClipped(), but present_out is computed
// from the mapped dirty rect only. At a downscale (fit 0.8) the mapped rect is
// smaller than the unscaled 12x19 cursor, so part of the cursor is painted
// outside the rect the window uploads -> ghost pixels in an otherwise idle view.
int RenderDrawsInsidePresentProbe() {
    GraphicsPipeline g(100, 100);
    g.surface().Fill(0, 0, 0, 255);
    g.set_zoom(1.0);
    g.set_fit(false);  // 1:1 so the only offset is the dirty rect itself
    g.ApplyFastPathOutput(PointerDefault());
    g.ApplyFastPathOutput(PointerPosition(60, 60));  // cursor at (60,60)
    g.clear_dirty();
    // A small dirty rect FAR from the cursor: present_out maps this rect only,
    // while DrawCursor() still paints the cursor at (60,60).
    const Rect dirty_only{10, 10, 15, 15};

    rtsc::ui::Surface dst(100, 100);
    dst.Fill(0, 0, 0, 255);
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, dirty_only, &present);

    int painted = 0;
    int outside = 0;
    int first_out_x = -1, first_out_y = -1;
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 100; ++x) {
            uint8_t r = 0, gg = 0, b = 0, a = 0;
            if (!dst.GetPixel(x, y, r, gg, b, a)) continue;
            if (!(r > 0 && gg > 0 && b > 0)) continue;  // arrow's white fill
            ++painted;
            const bool inside = x >= present.left && x < present.right &&
                                y >= present.top && y < present.bottom;
            if (!inside) {
                ++outside;
                if (first_out_x < 0) { first_out_x = x; first_out_y = y; }
            }
        }
    }
    std::printf(
        "P18 draw_inside_present: painted=%d outside_present=%d "
        "present=[%d,%d,%d,%d] first_outside=(%d,%d)\n",
        painted, outside, present.left, present.top, present.right,
        present.bottom, first_out_x, first_out_y);
    if (painted == 0) {
        std::printf("P18 SKIP: cursor painted nothing\n");
        return 2;
    }
    return outside == 0 ? 0 : 1;
}

}  // namespace

int main() {
    const int p15 = SteadyStateProbe();
    const int p16 = MultimonPointerCoordProbe();
    const int p17 = PointerHotspotProbe();
    const int p18 = RenderDrawsInsidePresentProbe();
    const bool red = (p15 == 1 || p16 == 1 || p17 == 1 || p18 == 1);
    std::printf("VERDICT red=%d (P15=%d P16=%d P17=%d P18=%d)\n", red ? 1 : 0,
                p15, p16, p17, p18);
    return red ? 1 : 0;
}
