// VARIANT (evidence only, not product code): the minimal shape a pan fix takes.
//
// Current product (src/client/view.cpp:110-113) pins the view origin at the
// top-left corner, so at zoom 2x only 50%x50% of the source is ever reachable.
// This variant adds a carried origin and clamps it so the image always covers
// the viewport (no bars introduced).
//
// It deliberately lives beside the probe and reuses the product
// ComputeViewTransform (rtsc_client.lib); only the pan offset is new. Wiring it
// into the product requires carrying the offset in ViewTransform/ZoomState, a
// header change, which is the real work item -- this file only proves the fix
// shape satisfies R15 and that the probe discriminates.

#include <algorithm>

#include "rtsc/client/view.h"

namespace rtsc::client {

ViewTransform ComputeViewTransformPanned(int src_w, int src_h, int dst_w,
                                        int dst_h, double zoom, bool fit,
                                        int pan_x, int pan_y) {
    ViewTransform vt = ComputeViewTransform(src_w, src_h, dst_w, dst_h, zoom, fit);
    if (fit) return vt;  // fit fills the viewport; nothing to pan

    // Allowed range: the destination rect must keep covering the viewport.
    // When zoomed in, vt.width > dst_w, so min_x < 0 and the origin may move.
    int min_x = dst_w - vt.width;
    int min_y = dst_h - vt.height;
    if (min_x > 0) min_x = 0;
    if (min_y > 0) min_y = 0;

    vt.x = std::max(min_x, std::min(0, pan_x));
    vt.y = std::max(min_y, std::min(0, pan_y));
    return vt;
}

}  // namespace rtsc::client
