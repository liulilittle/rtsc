// Batch 942 audit A probe 2 (letterbox presentation). Product sources are not
// modified. Links the real rtsc_client/rtsc_render from build\ui-main.
//
// The window surface is PERSISTENT (Win32Window::surface_ lives across frames
// and is only re-created on Resize), so whatever a frame leaves outside the
// painted region stays on screen. GraphicsPipeline::RenderTo clears the bars
// only inside [cx0,cx1) x [cy0,cy1) -- the mapped image rectangle -- so a bar
// that ever held remote-desktop pixels keeps them, and present_out never
// includes the bar, so the window never uploads it either.
//
// L1 control: a pristine (zeroed) surface, 1:1 into a larger viewport. Bars are
//             black only because the buffer started zeroed. Baseline passes.
// L2 red:     render 1:1 so the image fills the viewport, then zoom out and do
//             a full repaint. The bars keep the previous frame's image pixels
//             (stale remote desktop in the border).
// L3 red:     present_out must cover the bars, otherwise the window cannot
//             upload them even after the pixels are correct.
//
// Exit 0 = every case behaves (fixed); 1 = current red state.
#include <cstdio>
#include <vector>

#include "rtsc/client/graphics.h"
#include "rtsc/client/view.h"
#include "rtsc/ui/surface.h"

using namespace rtsc::client;

namespace {

struct Rgb {
    int r = -1;
    int g = -1;
    int b = -1;
    bool is(int rr, int gg, int bb) const { return r == rr && g == gg && b == bb; }
};

Rgb Read(const rtsc::ui::Surface& s, int x, int y) {
    Rgb out;
    uint8_t r = 0, g = 0, b = 0, a = 0;
    if (!s.GetPixel(x, y, r, g, b, a)) return out;
    out.r = r;
    out.g = g;
    out.b = b;
    return out;
}

// L1: pristine surface, image smaller than the viewport. Baseline: bars black
// because the buffer is zeroed. This is the control that shows the probe does
// not flag a correct implementation.
int PristineBarsControl() {
    GraphicsPipeline g(50, 50);
    g.surface().Fill(0xFF, 0, 0, 0xFF);
    g.set_zoom(1.0);
    g.set_fit(false);
    g.clear_dirty();
    rtsc::ui::Surface dst(100, 100);  // fresh: all zero, i.e. black
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, Rect{0, 0, 50, 50}, &present);
    const Rgb corner = Read(dst, 0, 0);
    const Rgb image = Read(dst, 50, 50);
    const bool ok = corner.is(0, 0, 0) && image.is(255, 0, 0);
    std::printf("L1 pristine_bars: corner=%d,%d,%d image=%d,%d,%d ok=%d\n",
                corner.r, corner.g, corner.b, image.r, image.g, image.b,
                ok ? 1 : 0);
    return ok ? 0 : 1;
}

// L2: the real zoom-out sequence on the persistent surface.
int ZoomOutLeavesStaleBorder() {
    GraphicsPipeline g(50, 50);
    // A desktop with a distinctive non-black pattern so a stale border is
    // unmistakable (a black bar and a black desktop would be indistinguishable).
    g.surface().Fill(0x00, 0x00, 0xFF, 0xFF);  // blue desktop
    g.clear_dirty();

    rtsc::ui::Surface dst(100, 100);  // persistent window surface
    dst.Fill(0x00, 0x00, 0x00, 0xFF);  // window starts black

    // Frame 1: 100% zoomed but the desktop is 50x50 in a 100x100 window, so the
    // image is centred with bars. Force the bars to be painted by first
    // rendering an oversized view: emulate "window was showing desktop at the
    // full client area" (the case a session is in before the user zooms out).
    g.set_zoom(2.0);  // 50x50 at 2x = 100x100: fills the viewport, no bars
    g.set_fit(false);
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, Rect{0, 0, 50, 50}, &present);
    const Rgb filled_corner = Read(dst, 0, 0);

    // Frame 2: the user zooms out to 100%. Full repaint (view_dirty), so dirty
    // is the whole source. The image now occupies only the centre; the border
    // must be cleared to black.
    g.set_zoom(1.0);
    g.RenderTo(dst, Rect{0, 0, 50, 50}, &present);
    const Rgb corner = Read(dst, 0, 0);
    const Rgb edge = Read(dst, 99, 99);
    const Rgb image = Read(dst, 50, 50);

    const bool bars_cleared = corner.is(0, 0, 0) && edge.is(0, 0, 0);
    const bool image_ok = image.is(0, 0, 0xFF);
    const bool present_covers_bar = present.left <= 0 && present.top <= 0 &&
                                    present.right >= 100 && present.bottom >= 100;
    std::printf(
        "L2 zoom_out: filled_corner=%d,%d,%d corner=%d,%d,%d edge=%d,%d,%d "
        "image=%d,%d,%d present=[%d,%d,%d,%d] bars_cleared=%d image_ok=%d "
        "present_covers_bar=%d\n",
        filled_corner.r, filled_corner.g, filled_corner.b, corner.r, corner.g,
        corner.b, edge.r, edge.g, edge.b, image.r, image.g, image.b,
        present.left, present.top, present.right, present.bottom,
        bars_cleared ? 1 : 0, image_ok ? 1 : 0, present_covers_bar ? 1 : 0);
    if (!filled_corner.is(0, 0, 0xFF)) {
        std::printf("L2 SKIP: precondition (2x fill) did not paint the border\n");
        return 2;
    }
    return (bars_cleared && image_ok && present_covers_bar) ? 0 : 1;
}

// L3: zoom-in leaves bars outside the viewport clip. The image is larger than
// the viewport (2x on 50x50 into 100x100 leaves none), so use an offset image:
// a 50x50 desktop at 150% is 75x75 centred at (12,12), bars on all sides and
// the viewport clip is the whole destination, so this is the pure
// present_out/pixel question.
int ZoomInBarsReported() {
    GraphicsPipeline g(50, 50);
    g.surface().Fill(0x00, 0xFF, 0x00, 0xFF);  // green desktop
    g.set_zoom(1.5);
    g.set_fit(false);
    g.clear_dirty();
    rtsc::ui::Surface dst(100, 100);
    dst.Fill(0x00, 0x00, 0x00, 0xFF);
    Rect present(999, 999, -1, -1);
    g.RenderTo(dst, Rect{0, 0, 50, 50}, &present);
    const bool present_covers =
        present.left <= 0 && present.top <= 0 && present.right >= 100 &&
        present.bottom >= 100;
    std::printf("L3 zoom_in: present=[%d,%d,%d,%d] covers_viewport=%d\n",
                present.left, present.top, present.right, present.bottom,
                present_covers ? 1 : 0);
    return present_covers ? 0 : 1;
}

}  // namespace

int main() {
    const int l1 = PristineBarsControl();
    const int l2 = ZoomOutLeavesStaleBorder();
    const int l3 = ZoomInBarsReported();
    const bool red = (l1 == 1 || l2 == 1 || l3 == 1);
    std::printf("LETTERBOX_VERDICT red=%d (control=%d zoom_out=%d zoom_in=%d)\n",
                red ? 1 : 0, l1, l2, l3);
    return red ? 1 : 0;
}
