// View scaling: maps a remote-desktop surface into a window-sized viewport.
//
// Sampling contract (docs/spec/scaling-evidence.md, as amended by D-5):
//   scale == 1.0 (both axes) -> exact copy        (BitBlt SRCCOPY, E1/E5)
//   scale > 1                -> bilinear          (owner decision, D-5)
//   scale < 1                -> area average      (intentional improvement)
// Fit uses ONE factor on both axes (min of the two ratios) and letterboxes.
// Deliberate deviations from mstsc, all documented in the evidence file:
//   D-1 downscale uses an exact box average; GDI's HALFTONE box is approximate.
//   D-2 alpha is resampled with the same weight as R/G/B; GDI ignores alpha.
//   D-3 integer upscales once kept the k x k block fast path; superseded by D-5
//      (enlargement is bilinear now, so no block path is selected).
//   D-4 the 1:1 offset (letterbox) view is still an exact copy.
//   D-5 enlargement is bilinear, not the measured GDI nearest-neighbour family.
// Do not describe any of these as "the same as mstsc".

#include "rtsc/client/view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "rtsc/ui/window.h"

#include "resample.h"

namespace rtsc::client {

namespace {

// The UI command ids are owned by rtsc::ui (they name window menu items); they
// are pulled in here so the switch below reads as a plain command id.
using rtsc::ui::kCmdFit;
using rtsc::ui::kCmdToggleSmartSizing;
using rtsc::ui::kCmdZoomPresetFirst;
using rtsc::ui::kCmdZoomPresetLast;

constexpr double kMinZoom = 0.50;
constexpr double kMaxZoom = 5.00;
constexpr double kWheelStep = 0.10;
constexpr double kWheelFineStep = 0.025;
// Wheel pan: pixels of origin movement per notch while zoomed in and the zoom
// itself cannot move any further (H1: "或滚轮").
constexpr int kWheelPanStep = 40;

}  // namespace

double ClampZoom(double zoom) {
    if (!(zoom > 0.0)) return 1.0;  // NaN / non-positive: keep 1:1
    if (zoom < kMinZoom) return kMinZoom;
    if (zoom > kMaxZoom) return kMaxZoom;
    return zoom;
}

double ZoomCommandZoom(uint8_t command) {
    if (command >= kCmdZoomPresetFirst && command <= kCmdZoomPresetLast) {
        return rtsc::ui::ZoomPresetZoom(command - kCmdZoomPresetFirst);
    }
    return -1.0;
}

ViewTransform ComputeViewTransform(int src_w, int src_h, int dst_w, int dst_h,
                                   double zoom, bool fit, int pan_x,
                                   int pan_y) {
    ViewTransform vt;
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) return vt;

    // Fit letterboxes the source into the viewport with ONE factor on both
    // axes:
    //   s = min(dst_w / src_w, dst_h / src_h).
    // The result is centred and the bars around it are left for the presenter
    // to clear. scale_x/scale_y are the factor itself, never recomputed from
    // the rounded integer size: recomputing made |sx - sy| up to 2.08e-4 on
    // 1920x1200 -> 1080p, while R9 requires < 1e-9.
    double scale_x;
    double scale_y;
    if (fit) {
        const double ratio_x =
            static_cast<double>(dst_w) / static_cast<double>(src_w);
        const double ratio_y =
            static_cast<double>(dst_h) / static_cast<double>(src_h);
        const double s = (ratio_x < ratio_y) ? ratio_x : ratio_y;
        scale_x = s;
        scale_y = s;
    } else {
        scale_x = zoom;
        scale_y = zoom;
    }
    if (!(scale_x > 0.0)) scale_x = 1.0;
    if (!(scale_y > 0.0)) scale_y = 1.0;

    vt.scale_x = scale_x;
    vt.scale_y = scale_y;
    if (fit) {
        // One factor, one rounded size, centred. Both sides carry the same
        // scale, so the source aspect ratio is preserved; the leftover pixels
        // are bars (the presenter paints them black).
        vt.width = static_cast<int>(std::lround(src_w * scale_x));
        vt.height = static_cast<int>(std::lround(src_h * scale_y));
        if (vt.width < 1) vt.width = 1;
        if (vt.height < 1) vt.height = 1;
        if (vt.width > dst_w) vt.width = dst_w;
        if (vt.height > dst_h) vt.height = dst_h;
        vt.scale = scale_x;
        vt.x = (dst_w - vt.width) / 2;
        vt.y = (dst_h - vt.height) / 2;
        if (vt.x < 0) vt.x = 0;
        if (vt.y < 0) vt.y = 0;
        return vt;
    }

    vt.scale = scale_x;
    vt.width = static_cast<int>(std::lround(src_w * scale_x));
    vt.height = static_cast<int>(std::lround(src_h * scale_y));
    if (vt.width < 1) vt.width = 1;
    if (vt.height < 1) vt.height = 1;
    // Recompute the actual ratios: rounding can move them slightly off the
    // requested zoom factor, and consumers judge exactness on the integer sizes.
    vt.scale_x = static_cast<double>(vt.width) / static_cast<double>(src_w);
    vt.scale_y = static_cast<double>(vt.height) / static_cast<double>(src_h);

    // Pan: the origin is the centre of the image, shifted by pan_x/pan_y, then
    // clamped so no bar opens on any side. The clamp range is
    // [min(0, dst - size), max(0, (dst - size)/2)]: when the image overflows it
    // reaches both corners, and when it fits it stays inside the viewport.
    //
    // At zoom <= 1 an axis whose image is LARGER than the viewport is anchored
    // at the top-left corner instead of the centre: that is the retained
    // smartsizing_off contract (natural size, top-left clip, pan == 0) and a
    // centred anchor would put the origin at a negative offset before any pan.
    // Such an axis still overflows, so it must be pannable exactly like a
    // zoomed view -- at 1:1 in a small window the far side used to be
    // unreachable. The decision is per axis: an axis whose image fits keeps the
    // centred anchor, so a wide-but-short source does not jump to the top.
    const int centre_x = (dst_w - vt.width) / 2;
    const int centre_y = (dst_h - vt.height) / 2;
    const int anchor_x = (zoom > 1.0 || vt.width <= dst_w) ? centre_x : 0;
    const int anchor_y = (zoom > 1.0 || vt.height <= dst_h) ? centre_y : 0;
    vt.x = anchor_x + pan_x;
    vt.y = anchor_y + pan_y;
    const int min_x = std::min(0, dst_w - vt.width);
    const int max_x = std::max(0, (dst_w - vt.width) / 2);
    const int min_y = std::min(0, dst_h - vt.height);
    const int max_y = std::max(0, (dst_h - vt.height) / 2);
    vt.x = std::max(min_x, std::min(max_x, vt.x));
    vt.y = std::max(min_y, std::min(max_y, vt.y));
    // Report the offset that survived the clamp: a caller that keeps a pan
    // state can write it back here instead of guessing the same bounds twice
    // (the raw pan may have drifted far past the edge during a long drag).
    vt.pan_x = vt.x - anchor_x;
    vt.pan_y = vt.y - anchor_y;
    return vt;
}

Resample ChooseResample(const ViewTransform& vt, int sw, int sh) {
    if (sw <= 0 || sh <= 0 || vt.width <= 0 || vt.height <= 0) {
        return Resample::kExact;
    }
    // Size equality, not a zero origin: an offset view whose size matches the
    // source is still a 1:1 copy (docs/spec/scaling-evidence.md E5 / D-4).
    if (vt.width == sw && vt.height == sh) return Resample::kExact;
    // Any shrinking axis takes the area average, even when the other axis is
    // changing or growing: averaging is what the contract specifies for a
    // reduction, and per-axis mixing would smear the axis that is enlarging.
    if (vt.width < sw || vt.height < sh) return Resample::kArea;
    // Pure enlargement on both axes: bilinear (D-5, owner decision).
    return Resample::kBilinear;
}

void ScaleSurface(const ui::Surface& src, ui::Surface& dst,
                  const ViewTransform& vt) {
    ScaleSurfaceClipped(src, dst, vt, 0, 0, dst.width(), dst.height());
}

void ScaleSurfaceClipped(const ui::Surface& src, ui::Surface& dst,
                         const ViewTransform& vt, int clip_x0,
                         int clip_y0, int clip_x1, int clip_y1) {
    if (vt.width <= 0 || vt.height <= 0) return;
    const int src_w = src.width();
    const int src_h = src.height();
    if (src_w <= 0 || src_h <= 0) return;

    // Intersect the viewport, the destination and the caller's dirty
    // rectangle. Everything below then works on a sub-rectangle of the
    // destination, so the resamplers only touch the pixels that changed.
    const int x0 = std::max(std::max(0, vt.x), clip_x0);
    const int y0 = std::max(std::max(0, vt.y), clip_y0);
    const int x1 = std::min(std::min<int>(dst.width(), vt.x + vt.width),
                            clip_x1);
    const int y1 = std::min(std::min<int>(dst.height(), vt.y + vt.height),
                            clip_y1);
    if (x0 >= x1 || y0 >= y1) return;

    detail::ScaleRect r;
    r.sw = src_w;
    r.sh = src_h;
    r.dw = vt.width;
    r.dh = vt.height;
    r.dx = vt.x;
    r.dy = vt.y;
    r.x0 = x0;
    r.y0 = y0;
    r.x1 = x1;
    r.y1 = y1;

    const uint8_t* sdata = src.data();
    uint8_t* ddata = dst.data();
    const int stride = dst.width();

    switch (ChooseResample(vt, src_w, src_h)) {
        case Resample::kExact:
            // BitBlt(SRCCOPY) branch of mstscax!FUN_18003444c: pixel-exact.
            detail::CopyExact(sdata, r, ddata, stride);
            return;
        case Resample::kNearest:
            // Legacy point-sampling rule (E7/E8): kept reachable only for a
            // caller that explicitly builds a transform and asks for it; the
            // product's enlargement path is kBilinear below.
            detail::ResampleNearest(sdata, r, ddata, stride);
            return;
        case Resample::kBilinear:
            // D-5: enlargement interpolates with a 2x2 weighted kernel.
            detail::ResampleBilinear(sdata, r, ddata, stride);
            return;
        case Resample::kArea:
            // Intentional improvement: exact coverage average, alpha included
            // (D-1/D-2). GDI's own reduction is only approximately this.
            detail::ResampleArea(sdata, r, ddata, stride);
            return;
    }
}

void MapViewportPoint(const ViewTransform& vt, int src_w, int src_h, int vx,
                      int vy, int& rx, int& ry) {
    if (vt.width <= 0 || vt.height <= 0 || src_w <= 0 || src_h <= 0) {
        rx = 0;
        ry = 0;
        return;
    }
    // The cursor must resolve to the source pixel the renderer actually painted
    // under it, so this is the inverse of the same centre-phase rule the
    // nearest-neighbour path uses (src/client/resample.cpp NearestIndex,
    // docs/spec/scaling-evidence.md E8):
    //   src = ((2*d + 1) * S - 1) / (2 * D)
    // Using the left edge here put a 100 -> 4 reduction 12 pixels away from what
    // the user sees (viewport 1 painted source 37, but mapped to 25).
    const long long dx = static_cast<long long>(vx) - vt.x;
    const long long dy = static_cast<long long>(vy) - vt.y;
      int sx = static_cast<int>(((2 * dx + 1) * src_w - 1) / (2LL * vt.width));
      int sy = static_cast<int>(((2 * dy + 1) * src_h - 1) / (2LL * vt.height));
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (sx > src_w - 1) sx = src_w - 1;
    if (sy > src_h - 1) sy = src_h - 1;
    rx = sx;
    ry = sy;
}

void MapMonitorPointToDesktop(int monitor_left, int monitor_top, int origin_x,
                              int origin_y, int union_w, int union_h,
                              int local_x, int local_y, int& desktop_x,
                              int& desktop_y) {
    // Pointer events carry a 16-bit unsigned position relative to the top-left
    // corner of the *union* of all monitors ([MS-RDPBCGR]: TS_FP_POINTER_EVENT
    // xPos/yPos, and the desktop is the union), while a monitor's left/top is a
    // signed offset from the primary. Subtracting the union origin is what keeps
    // a monitor placed left of or above the primary from wrapping (a -1920 left
    // edge used to become 63616). The result is clamped to the union bounds
    // (view.h promises), so a wrapped unsigned position (~65531 from a negative
    // local coordinate) or an oversized input can never escape the union.
    desktop_x = monitor_left - origin_x + local_x;
    desktop_y = monitor_top - origin_y + local_y;
    if (union_w > 0) {
        if (desktop_x < 0) desktop_x = 0;
        if (desktop_x >= union_w) desktop_x = union_w - 1;
    } else if (desktop_x < 0) {
        desktop_x = 0;
    }
    if (union_h > 0) {
        if (desktop_y < 0) desktop_y = 0;
        if (desktop_y >= union_h) desktop_y = union_h - 1;
    } else if (desktop_y < 0) {
        desktop_y = 0;
    }
}

bool ViewCanPan(int src_w, int src_h, int view_w, int view_h, double zoom,
                bool fit) {
    if (fit) return false;
    // Unknown geometry: the caller has not told us the viewport, so the only
    // rule left is the historical "a view is pannable only while enlarged".
    if (src_w <= 0 || src_h <= 0 || view_w <= 0 || view_h <= 0) {
        return zoom > 1.0;
    }
    // The scaled image must be larger than the viewport on at least one axis
    // for any of it to be hidden. Zoom is not the test: at 1:1 a window smaller
    // than the desktop still clips the far side, and at 0.75 it may still
    // overflow.
    const long long scaled_w =
        static_cast<long long>(std::llround(static_cast<double>(src_w) * zoom));
    const long long scaled_h =
        static_cast<long long>(std::llround(static_cast<double>(src_h) * zoom));
    return scaled_w > view_w || scaled_h > view_h;
}

bool ApplyZoomInput(const ui::InputEvent& ev, ZoomState& state) {
    return ApplyZoomInput(ev, state, GeoView{});
}

bool ApplyZoomInput(const ui::InputEvent& ev, ZoomState& state,
                    const GeoView& geo) {
    using Kind = ui::InputEvent::Kind;
    // Pan makes sense exactly while part of the image is clipped, which is a
    // geometry question, not a zoom question. Fit shows the whole image, so it
    // never pans.
    const bool can_pan =
        ViewCanPan(geo.source_w, geo.source_h, geo.view_w, geo.view_h,
                   state.zoom, state.fit);
    switch (ev.kind) {
        case Kind::kMouseButton: {
            // A pan gesture is started by the left button while the view is
            // ENLARGED (the user explicitly asked to inspect part of a zoomed
            // image), and by the MIDDLE button whenever part of the image is
            // clipped. At 1:1 an overflowing image is pannable, but a left press
            // there is an ordinary remote click: consuming it would make the
            // remote desktop unclickable in a window smaller than the desktop.
            //
            // The press and the release of the gesture are both consumed so the
            // remote never sees a click that was really a pan.
            const int pan_button =
                (can_pan && state.zoom > 1.0) ? 1 : (can_pan ? 3 : 0);
            if (pan_button != 0 && ev.button == pan_button) {
                if (!ev.button_down) {
                    if (!state.dragging) return false;
                    // Only the release closes the gesture. Clearing this from
                    // the zoom/fit branches below would make the eventual
                    // release look like a fresh remote click and forward it,
                    // even though the press it ends was consumed: the server
                    // then sees a button-up whose button-down it never got.
                    state.dragging = false;
                    state.drag_button = 0;
                    return true;
                }
                state.dragging = true;
                state.drag_button = pan_button;
                state.drag_last_x = static_cast<int>(ev.x);
                state.drag_last_y = static_cast<int>(ev.y);
                return true;
            }
            if (!state.dragging) return false;
            // Any button released during a gesture this view started ends it,
            // even if it is not the button that opened it: the remote never saw
            // the press, so forwarding the release would unbalance its button
            // state. The same applies to a second press of another button.
            if (!ev.button_down) {
                state.dragging = false;
                state.drag_button = 0;
                return true;
            }
            return true;
        }
        case Kind::kMouseMove: {
            // A move during a gesture this view started is consumed even when
            // panning is no longer allowed: the press was consumed, so the
            // remote desktop must not receive the moves of a drag it never saw
            // begin. A fit/preset command can drop `can_pan` mid-gesture, and
            // forwarding the moves then made the remote pointer jump around
            // with no button-down. The header states the contract: press, every
            // move and the release are all consumed while dragging.
            if (!state.dragging) return false;
            if (!can_pan) return true;
            // Moving the pointer right/down must reveal more of the image's
            // left/top, i.e. the origin moves toward zero (pan_x grows).
            const int dx = static_cast<int>(ev.x) - state.drag_last_x;
            const int dy = static_cast<int>(ev.y) - state.drag_last_y;
            state.drag_last_x = static_cast<int>(ev.x);
            state.drag_last_y = static_cast<int>(ev.y);
            state.pan_x += dx;  // clamped by ComputeViewTransform
            state.pan_y += dy;
            // The pan itself is bounded by the transform, which the caller
            // runs next; keep the stored value bounded too so the state does
            // not drift after a long drag past the edge.
            if (state.pan_x > 0) state.pan_x = 0;
            if (state.pan_y > 0) state.pan_y = 0;
            return true;
        }
        case Kind::kMouseWheel: {
            // A zero delta is not a view event: never zoom and never claim it
            // (the Win32 backend no longer emits one; this guards other
            // sources). At a zoom limit the wheel is CONSUMED so the front-end
            // does not forward it as a remote-desktop scroll: it could not
            // have changed the zoom, so there is nothing more to do with it.
            if (ev.wheel_delta == 0) return false;
            const double step = state.ctrl ? kWheelFineStep : kWheelStep;
            const double next =
                ClampZoom(state.zoom + (ev.wheel_delta > 0 ? step : -step));
            if (next == state.zoom) {
                // Zoom did not move. When zoomed in, a vertical wheel pans
                // instead (H1: wheel pans as well as the drag), so the user
                // can reach the corners without dragging; at 1:1 there is
                // nothing to pan, so the wheel stays a remote scroll.
                if (can_pan && !ev.horizontal) {
                    // One wheel notch pans a fixed fraction of a viewport
                    // (40 px at the default step), upward wheel revealing the
                    // top (pan_y toward 0).
                    const int dir = ev.wheel_delta > 0 ? 1 : -1;
                    state.pan_y += dir * kWheelPanStep;
                    if (state.pan_y > 0) state.pan_y = 0;
                    return true;
                }
                return true;
            }
            // Pan scales with the zoom change: the point under the pointer
            // stays put, which is the least surprising behaviour and stops a
            // zoom in from teleporting the view back to a corner.
            if (can_pan) {
                const double ratio = next / state.zoom;
                state.pan_x = static_cast<int>(std::lround(state.pan_x * ratio));
                state.pan_y = static_cast<int>(std::lround(state.pan_y * ratio));
            }
            state.zoom = next;
            state.fit = false;
            // Do NOT zero the pan at 1:1: the image may still overflow the
            // viewport there, so that offset is the only way to reach the far
            // side (the transform clamps it to the covered range). Fit is the
            // only state that discards it.
            if (state.pan_x > 0) state.pan_x = 0;
            if (state.pan_y > 0) state.pan_y = 0;
            return true;
        }
        case Kind::kKey: {
            // Track Ctrl so the wheel step can switch to fine mode. The Ctrl key
            // itself is not consumed (it is needed for other shortcuts).
            if (ev.scancode == 0x1D) {  // VK_CONTROL
                state.ctrl = !ev.key_release;
                return false;
            }
            if (!state.ctrl || ev.key_release) return false;
            // Ctrl+digit presets. The Win32 backend reports the virtual-key
            // code in `scancode` (VK_1 == 0x31), while a test or another
            // backend may report the RDP scancode (0x02); accept both so the
            // shortcut is not backend dependent.
            int digit = -1;
            if (ev.scancode >= 0x30 && ev.scancode <= 0x39) {
                digit = ev.scancode - 0x30;  // VK_0 .. VK_9
            } else if (ev.scancode >= 0x02 && ev.scancode <= 0x0B) {
                digit = (ev.scancode - 0x02 + 1) % 10;  // RDP '1'..'9','0'
            }
            if (digit < 0) return false;
            if (digit == 0) {  // '0' -> fit to window
                state.fit = true;
                state.pan_x = 0;
                state.pan_y = 0;
                return true;
            }
            if (digit > 7) return false;
            // 1..7 -> 100/125/150/200/300/400/500%.
            static const double kDigitZoom[7] = {1.0, 1.25, 1.5, 2.0,
                                                 3.0, 4.0, 5.0};
            state.zoom = ClampZoom(kDigitZoom[digit - 1]);
            state.fit = false;
            return true;
        }
        case Kind::kUiCommand: {
            // Zoom presets and the fit/smart-sizing toggle. The window-only
            // commands (fullscreen, connection info, smart card) are handled by
            // the front-end, which owns the window and the dialog.
            const bool toggle_fit = ev.command == kCmdToggleSmartSizing;
            const double preset = ZoomCommandZoom(ev.command);
            if (preset > 0.0) {
                state.zoom = ClampZoom(preset);
                state.fit = false;
                return true;
            }
            if (ev.command == kCmdFit) {
                state.fit = true;
                state.pan_x = 0;
                state.pan_y = 0;
                return true;
            }
            if (toggle_fit) {
                state.fit = !state.fit;
                if (state.fit) {
                    state.pan_x = 0;
                    state.pan_y = 0;
                }
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

std::string ZoomStatusText(const ZoomState& state) {
    if (state.fit) return "RTSC - fit to window";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "RTSC - zoom %.0f%%", state.zoom * 100.0);
    return std::string(buf);
}

std::string WindowTitleText(const std::string& host, uint16_t port,
                            const ZoomState& state,
                            WindowConnectionState conn) {
    std::string title = host;
    if (port != 0) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), ":%u", static_cast<unsigned>(port));
        title += buf;
    }
    title += " - ";
    if (conn == WindowConnectionState::kConnecting) {
        title += "连接中";
        return title;
    }
    if (conn == WindowConnectionState::kDisconnected) {
        title += "连接已断开";
        return title;
    }
    title += ZoomStatusText(state);
    return title;
}

int ReconnectSchedule::NextDelayMs() {
    if (exhausted()) return -1;
    const unsigned n = attempts_++;
    // The first attempt is immediate (0), then exponential from 1 s, capped:
    // 0, 1, 2, 4, 8, 15, 15, ...
    if (n == 0) return 0;
    int delay = 1000;
    for (unsigned i = 0; i < n - 1 && delay < kMaxDelayMs; ++i) delay *= 2;
    return delay > kMaxDelayMs ? kMaxDelayMs : delay;
}

void ReconnectSchedule::Reset(bool stable) {
    if (stable || attempts_ == 0) {
        attempts_ = 0;
        return;
    }
    // Unstable reset: the just-ended session was dropped quickly. Keep the
    // attempts already consumed so the schedule still reaches exhaustion
    // instead of being clamped back below kMaxAttempts; the next delay stays
    // a real backoff because attempts_ >= 1.
}

}  // namespace rtsc::client
