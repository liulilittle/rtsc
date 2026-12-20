// View scaling: maps a remote-desktop surface into a window-sized viewport.
//
// This is the client-side "smart sizing" of mstsc: the remote desktop is scaled
// to the local window without re-negotiating the session desktop size. mstsc
// implements the same behaviour for its smart-sizing option.
//
// The server-driven alternative (Monitor Layout PDU / Deactivation-Reactivation,
// [MS-RDPBCGR] 2.2.12.1) needs Bitmap.desktopResizeFlag = TRUE
// ([MS-RDPBCGR] 2.2.7.1.2), which this client does not advertise, so scaling is
// the supported path here (see docs/spec/capabilities.md section 8.2).

#pragma once

#include <cstdint>
#include <string>

#include "rtsc/ui/surface.h"
#include "rtsc/ui/window.h"

namespace rtsc::client {

// Destination rectangle of a scaled view, in viewport pixels.
struct ViewTransform {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    // Requested zoom factor (fit == false). In fit mode the two axes share one
    // factor (the smaller of the two ratios), so `scale`, `scale_x` and
    // `scale_y` are all that factor (docs/spec/scaling-evidence.md D-5/R9).
    double scale = 1.0;
    // Actual per-axis ratios (width/src_w, height/src_h). In fit they are both
    // the single fitted ratio and are NOT recomputed from the rounded integer
    // size, so scale_x == scale_y exactly (error 0, well inside the 1e-9
    // contract). In zoom mode they differ from `zoom` only by the rounding of
    // the integer destination size.
    double scale_x = 1.0;
    double scale_y = 1.0;
    // Pan offset added to the centred zoom origin (zoom > 1 only). The value is
    // clamped inside ComputeViewTransform so the image always covers the
    // viewport: x is kept within [min(0, dst_w - width), max(0, (dst_w - width)/2)].
    // Fit ignores it (the whole image is always visible).
    int pan_x = 0;
    int pan_y = 0;
};

// Which resampling rule a view uses. The cases mirror the contract in
// docs/spec/scaling-evidence.md section 2 (as amended by D-5):
//   kExact   - destination size equals source size: pixel-exact copy.
//   kNearest - legacy point-sampling rule, retained for reference; the product
//              no longer selects it for enlargement.
//   kArea    - reduction: coverage-weighted area average.
//   kBilinear- enlargement: 2x2 weighted interpolation (D-5, owner decision).
enum class Resample { kExact, kNearest, kArea, kBilinear };

// Picks the rule for a transform. `sw`/`sh` are the source dimensions. A view
// whose size matches the source is exact even when it is offset: the criterion
// is size equality, not a zero origin.
Resample ChooseResample(const ViewTransform& vt, int sw, int sh);

// Clamps a zoom factor to the supported range (mstsc's 50% .. 500%).
double ClampZoom(double zoom);

// The zoom presets offered by the View menu and the title-bar system menu.
// The canonical table lives in rtsc::ui (the window labels its items with it);
// these aliases keep the client-side API in one place.
constexpr int kZoomPresetCount = rtsc::ui::kZoomPresetCount;
inline int ZoomPresetCount() { return rtsc::ui::ZoomPresetCount(); }
inline double ZoomPresetZoom(int index) { return rtsc::ui::ZoomPresetZoom(index); }
inline const char* ZoomPresetLabel(int index) {
    return rtsc::ui::ZoomPresetLabel(index);
}
inline int ZoomPresetIndex(double zoom) {
    return rtsc::ui::ZoomPresetIndex(zoom);
}

// The geometry a pan decision needs: the source surface size and the viewport
// (window client area) size. Supplied by the front-end, which owns the window;
// rtsc::client never queries a window.
struct GeoView {
    int source_w = 0;
    int source_h = 0;
    int view_w = 0;
    int view_h = 0;
};

// True when the scaled image does not fit the viewport on at least one axis, so
// the far side is clipped and there is something to pan to. A fit view always
// shows the whole image and never pans. Unknown geometry (any non-positive
// dimension) falls back to the zoom-only rule (`zoom > 1.0`), which is the same
// predicate for a source presented at its own size.
//
// This is the single authority for "can this view be panned". The zoom factor is
// not a substitute: at 1:1 in a window smaller than the desktop the image still
// overflows.
bool ViewCanPan(int src_w, int src_h, int view_w, int view_h, double zoom,
                bool fit);

// Computes the destination rectangle for a source image (src_w x src_h) inside
// a dst_w x dst_h viewport.
//
//   fit == true : the source is letterboxed into the viewport with ONE factor
//                 on both axes, scale_x = scale_y = min(dst_w/src_w,
//                 dst_h/src_h); the destination rectangle is centred and the
//                 surrounding bars are left for the presenter to clear. The
//                 aspect ratio is preserved (docs/spec/scaling-evidence.md R9);
//                 `pan_x`/`pan_y` are ignored.
//   fit == false: the source is scaled by `zoom` on both axes (1.0 == 1:1) and
//                 the result is centred. At zoom > 1 the centred origin is
//                 shifted by pan_x/pan_y, then clamped to
//                 [min(0, dst_w - width), max(0, (dst_w - width)/2)] (same for
//                 y), so the view can reach all four corners without bars.
ViewTransform ComputeViewTransform(int src_w, int src_h, int dst_w, int dst_h,
                                   double zoom, bool fit, int pan_x = 0,
                                   int pan_y = 0);

// Scales an RGBA8888 source into `dst` at (vt.x, vt.y) with size
// vt.width x vt.height, following the contract in
// docs/spec/scaling-evidence.md (section 2 + deviations):
//   1:1 (destination size == source size)      -> exact row copy (no loss);
//   scale > 1 (any factor, incl. 2x/3x/1.37x)  -> bilinear interpolation
//                                                 (D-5, owner decision);
//   scale < 1                                  -> area average (coverage weighted,
//                                                 half-pixel centred).
// The 1:1 case is the BitBlt(SRCCOPY) branch of mstscax!FUN_18003444c.
// Enlargement used to be nearest-neighbour (the measured GDI HALFTONE rule);
// it is now bilinear by owner decision (deviation D-5) and the two are no
// longer byte-identical at integer factors. Downscale area averaging is an
// intentional improvement over GDI's approximate box (deviation D-1), and alpha
// is resampled with the same weight as R/G/B (deviations D-2/D-5).
// Destination pixels outside the viewport are clipped. The default view is 1:1,
// so the common path is the exact copy.
void ScaleSurface(const ui::Surface& src, ui::Surface& dst,
                  const ViewTransform& vt);

// Same transform, but only the destination pixels inside `clip` are
// written. This is what makes a partial repaint possible: when the
// server sent a small rectangle, the client re-renders just the affected
// part of the viewport instead of the whole frame (mstsc does the same --
// it paints only the update rectangle). The result for the covered pixels
// is bit-identical to ScaleSurface over the whole destination.
void ScaleSurfaceClipped(const ui::Surface& src, ui::Surface& dst,
                         const ViewTransform& vt, int clip_x0, int clip_y0,
                         int clip_x1, int clip_y1);

// Maps a viewport point (vx, vy) back to the source image coordinate that
// ScaleSurface sampled there. Points outside the image (a zoomed view leaves
// bars; fit fills the viewport exactly, so it never produces one) are clamped to
// the image bounds. This is the inverse of the scale transform and keeps the
// remote pointer aligned with the local pointer while zoomed/fitted.
// The mapping uses the sampling phase of the renderer: a destination pixel d
// covers the centre of its source footprint,
//     sx = ((2 * (vx - vt.x) + 1) * src_w - 1) / (2 * vt.width)
// (resample.cpp NearestIndex), not the left-edge floor(d * src_w / width).
void MapViewportPoint(const ViewTransform& vt, int src_w, int src_h, int vx,
                      int vy, int& rx, int& ry);

// Translates a pointer position inside one monitor window (local client-area
// pixels) into the server desktop coordinate space. `monitor_left`/`top` are
// the signed primary-relative TS_MONITOR_DEF coordinates; `origin_x`/`origin_y`
// are the top-left corner of the monitors' union (GraphicsPipeline::origin_x/y)
// and `union_w`/`union_h` its size. The server desktop is that union and the
// pointer fields are 16-bit unsigned offsets from its top-left corner
// ([MS-RDPBCGR] 2.2.8.1.2.4), so primary-relative coordinates must never be
// sent: a monitor left of the primary would wrap around. The result is clamped
// to the union bounds.
void MapMonitorPointToDesktop(int monitor_left, int monitor_top, int origin_x,
                              int origin_y, int union_w, int union_h,
                              int local_x, int local_y, int& desktop_x,
                              int& desktop_y);

// The zoom/fit state shared by the render loop and the input handler.
struct ZoomState {
    double zoom = 1.0;
    // Smart sizing (fit to window) is off by default: the default view is 1:1
    // (contract view.h:86-87 / tools/rtsc_gui/main.cpp:304-306).
    bool fit = false;
    bool ctrl = false;  // Ctrl is held (VK_CONTROL); enables fine wheel zoom.
    // Pan offset carried into ComputeViewTransform when the image overflows the
    // viewport (which is not the same as zoom > 1: at 1:1 in a window smaller
    // than the desktop the image still overflows). Always <= 0 after clamping:
    // 0 shows the top-left source corner, the most negative value shows the
    // bottom-right one. Reset when fit is on.
    int pan_x = 0;
    int pan_y = 0;
    // Left-button drag state: allowed while the image overflows the viewport,
    // and only while the front-end has not asked us to forward the button to the
    // remote desktop.
    // `drag_last_x/y` are the last viewport position seen during the drag; a
    // kMouseMove with the button held moves pan by the delta. These fields are
    // public so the front-end can reset a stranded drag after a lost release.
    bool dragging = false;
    int drag_last_x = 0;
    int drag_last_y = 0;
    // Which button opened the gesture (1 = left, 3 = middle). Only a release of
    // THIS button closes it; any other release belongs to the remote desktop.
    // Left pans only while the view is enlarged, where the user explicitly
    // asked to inspect a part of the image. At 1:1 an overflowing image pans
    // with the MIDDLE button: a left press there is still a remote click, and
    // consuming it would make the remote desktop unclickable in a small window.
    int drag_button = 0;
};

// Applies one input event to `state`, knowing the geometry `geo` (the source
// size and the viewport size) that decides whether the view can be panned.
// Returns true when the event was consumed by the view (so the caller must not
// forward it to the server). Wheel zooms in / out (Ctrl held = finer step) and
// leaves fit mode; Ctrl+digit and the UI command events select a preset (see
// kCmdZoomPresetFirst) or fit to window.
// While the image overflows the viewport a left-button drag (press, move,
// release) pans the view: the press starts a drag, each move shifts
// pan_x/pan_y by the pointer delta, and the release ends it. All three are
// consumed while dragging so the remote desktop does not also see a click-drag.
// A kMouseMove without a drag pans nothing and is not consumed.
// The window-only commands (fullscreen, connection info, smart card) are not
// handled here because they need the window/dialog, not the zoom state.
bool ApplyZoomInput(const ui::InputEvent& ev, ZoomState& state,
                    const GeoView& geo);

// Same, with an unknown geometry: pan is allowed exactly when the zoomed image
// would not fit a viewport of the source's own size (the historical rule), so
// every existing caller and test keeps its behaviour.
bool ApplyZoomInput(const ui::InputEvent& ev, ZoomState& state);

// The zoom factor selected by a UI command, or -1 when the command is not a
// zoom preset (fit / smart-sizing toggle / window-only commands). Shared by the
// menu handlers and ApplyZoomInput so the preset mapping cannot drift between
// them.
double ZoomCommandZoom(uint8_t command);

// Human-readable status for the window title / status line.
std::string ZoomStatusText(const ZoomState& state);

// The connection state rendered into the window title. A session that is
// still handshaking shows "<host>:<port> - connecting", one that is live shows
// the zoom status, and an ended session shows "disconnected".
enum class WindowConnectionState : uint8_t {
    kConnected,
    kConnecting,
    kDisconnected,
};

// Window title for a session: "<host>:<port> - <ZoomStatusText>". The port is
// omitted when it is 0 (no explicit port); mstsc shows the endpoint in the
// title bar so the user can tell multiple sessions apart. The default state
// keeps existing callers (in-session title refreshes) unchanged.
std::string WindowTitleText(const std::string& host, uint16_t port,
                            const ZoomState& state,
                            WindowConnectionState conn =
                                WindowConnectionState::kConnected);

// A bounded retry schedule for auto-reconnect ([MS-RDPBCGR] 1.3.1.5). mstsc
// silently retries a dropped session; an unbounded loop would spin forever
// against a permanently dead host, so the schedule caps both the attempt count
// and the wait between attempts.
//
//   * Each call to NextDelayMs() returns the wait before the next attempt:
//     the first attempt is immediate (0), then 1 s, 2 s, 4 s, 8 s, then a
//     flat 15 s.
//   * After kMaxAttempts attempts it reports exhausted and the caller gives up.
//   * A successful reconnect calls Reset() so a later drop starts over.
class ReconnectSchedule {
 public:
    static constexpr unsigned kMaxAttempts = 10;
    static constexpr int kMaxDelayMs = 15000;

    // True when no further attempt may be made.
    bool exhausted() const { return attempts_ >= kMaxAttempts; }

    // Consumes one attempt and returns the delay in milliseconds to wait before
    // it. Returns -1 when exhausted (no attempt is consumed).
    int NextDelayMs();

    // Attempts made so far (the counter Reset() clears).
    unsigned attempts() const { return attempts_; }

    // Resets the backoff counter. `stable` describes the session that just
    // ended: true (the default) means it ran long enough to count as a clean
    // drop, so the next reconnect starts over at 0 ms. false means the session
    // was rejected within moments of connecting -- a server that drops every
    // session must not be hammered with 0 ms reconnect storms, because each
    // attempt lands a fresh session on the peer and fills its console slots.
    // An unstable reset keeps the counter high enough that the next delay is a
    // meaningful backoff, never immediate.
    void Reset(bool stable = true);

 private:
    unsigned attempts_ = 0;
};

}  // namespace rtsc::client
