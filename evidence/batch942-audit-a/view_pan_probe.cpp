// R15 probe: at zoom > 1, can the user pan to an arbitrary region?
// Contract R15: "zoom > 1 -> 渲染 -> 可平移到任意区域（或明确记为未实现并禁止宣称支持）"
//
// All calls below are PRODUCT code (rtsc::client::ComputeViewTransform /
// MapViewportPoint / ApplyZoomInput). No reimplementation of the transform.
//
//   P0  discrimination self-check: a synthetic panned transform MUST be seen
//       as "far corner reachable", otherwise this probe could only ever print 0.
//   P1  the product transform at zoom 2x: where is the destination rect?
//   P2  is any pointer input a pan gesture (move / relative / left-drag)?
//   P3  at zoom 2x, which source pixel does the bottom-right viewport pixel map to?
//   P4  is zoom > 1 actually advertised/supported (presets up to 500%)?
//   VERDICT + exit code: 1 = contract R15 violated, 0 = satisfied.

#include <cmath>
#include <cstdio>
#include <thread>

#include "rtsc/client/view.h"
#include "rtsc/ui/window.h"

using namespace rtsc::client;

int main() {
    std::printf("== R15 probe: zoom>1 pan availability (product code) ==\n");
    std::printf("hardware_concurrency=%u\n",
                static_cast<unsigned>(std::thread::hardware_concurrency()));

    const int src_w = 1280;
    const int src_h = 1024;

    // ---- P0: discrimination self-check ------------------------------------
    // 2x zoom of a 1280x1024 source into a 1280x1024 viewport shows only half.
    // A panned view would place it at (-640, -512) to show the bottom-right
    // quadrant. If MapViewportPoint reports the far corner as reachable for
    // THAT transform, the probe can detect pan.
    ViewTransform panned;
    panned.width = 2560;
    panned.height = 2048;
    panned.scale = 2.0;
    panned.scale_x = 2.0;
    panned.scale_y = 2.0;
    panned.x = -1280;  // bottom-right quadrant of the enlarged image
    panned.y = -1024;
    int prx = -1;
    int pry = -1;
    MapViewportPoint(panned, src_w, src_h, 1279, 1023, prx, pry);
    const bool probe_detects_pan = (prx >= src_w - 1 && pry >= src_h - 1);
    std::printf("P0 synthetic_panned_vt maps (1279,1023)->(%d,%d) "
                "probe_detects_pan=%d\n",
                prx, pry, probe_detects_pan ? 1 : 0);
    if (!probe_detects_pan) {
        std::printf("R15_PROBE_INVALID: the probe cannot see a panned view; "
                    "result would be a constant\n");
        return 3;
    }

    // ---- P1: the product transform at zoom 2x -----------------------------
    const ViewTransform vt =
        ComputeViewTransform(src_w, src_h, src_w, src_h, 2.0, false);
    std::printf("P1 zoom2x src=%dx%d viewport=%dx%d -> vt=(%d,%d) size=%dx%d "
                "scale=%.4f\n",
                src_w, src_h, src_w, src_h, vt.x, vt.y, vt.width, vt.height,
                vt.scale);
    const bool origin_pinned = (vt.x == 0 && vt.y == 0);
    std::printf("P1 origin_pinned_to_top_left=%d (panning needs a carried "
                "negative origin)\n",
                origin_pinned ? 1 : 0);

    // ---- P2: is any pointer input a pan gesture? --------------------------
    ZoomState st;
    st.zoom = 2.0;
    st.fit = false;

    rtsc::ui::InputEvent mv;
    mv.kind = rtsc::ui::InputEvent::Kind::kMouseMove;
    mv.x = 900;
    mv.y = 700;
    const bool consumed_mv = ApplyZoomInput(mv, st);

    rtsc::ui::InputEvent rel;
    rel.kind = rtsc::ui::InputEvent::Kind::kRelative;
    rel.dx = -400;
    rel.dy = -300;
    const bool consumed_rel = ApplyZoomInput(rel, st);

    rtsc::ui::InputEvent drag;
    drag.kind = rtsc::ui::InputEvent::Kind::kMouseButton;
    drag.button = 1;
    drag.button_down = true;
    drag.x = 500;
    drag.y = 400;
    const bool consumed_drag = ApplyZoomInput(drag, st);

    std::printf("P2 mousemove_consumed=%d relative_consumed=%d "
                "button_consumed=%d zoom_after=%.2f fit_after=%d\n",
                consumed_mv ? 1 : 0, consumed_rel ? 1 : 0,
                consumed_drag ? 1 : 0, st.zoom, st.fit ? 1 : 0);

    // ---- P3: can the far corner of the source be reached? -----------------
    int rx = -1;
    int ry = -1;
    MapViewportPoint(vt, src_w, src_h, src_w - 1, src_h - 1, rx, ry);
    const bool far_corner_reachable = (rx >= src_w - 1 && ry >= src_h - 1);
    const double visible_w_frac = static_cast<double>(rx + 1) / src_w;
    const double visible_h_frac = static_cast<double>(ry + 1) / src_h;
    std::printf("P3 bottom-right viewport pixel (%d,%d) maps to source (%d,%d); "
                "far_corner_reachable=%d visible_fraction=%.2fx%.2f\n",
                src_w - 1, src_h - 1, rx, ry, far_corner_reachable ? 1 : 0,
                visible_w_frac, visible_h_frac);

    // ---- P4: is zoom > 1 advertised/supported? ---------------------------
    // kCmdZoomPresetLast is the 500% preset; the usage text names Ctrl+1..7.
    ZoomState zs;
    rtsc::ui::InputEvent preset;
    preset.kind = rtsc::ui::InputEvent::Kind::kUiCommand;
    preset.command = rtsc::ui::kCmdZoomPresetLast;
    const bool preset_consumed = ApplyZoomInput(preset, zs);
    std::printf("P4 zoom_preset_max consumed=%d zoom=%.2f "
                "advertises_zoom_above_1x=%d\n",
                preset_consumed ? 1 : 0, zs.zoom, zs.zoom > 1.0 ? 1 : 0);

    // ---- VERDICT ---------------------------------------------------------
    // R15 is satisfied when either (a) panning exists, or (b) zoom>1 is not
    // advertised at all. A product that offers 500% zoom with no pan hits
    // neither branch.
    const bool pan_available = !origin_pinned || consumed_mv || consumed_rel ||
                               consumed_drag || far_corner_reachable;
    const bool zoom_advertised = preset_consumed && zs.zoom > 1.0;
    const bool r15_ok = pan_available || !zoom_advertised;
    std::printf("R15_VERDICT pan_available=%d zoom_above_1x_advertised=%d "
                "r15_satisfied=%d\n",
                pan_available ? 1 : 0, zoom_advertised ? 1 : 0,
                r15_ok ? 1 : 0);
    if (!r15_ok) {
        std::printf("R15 FAIL: zoom up to 500%% is offered, but at 2x only the "
                    "top-left %dx%d of a %dx%d source is reachable and no input "
                    "path changes the view origin\n",
                    rx + 1, ry + 1, src_w, src_h);
        return 1;
    }
    std::printf("R15 PASS\n");
    return 0;
}
