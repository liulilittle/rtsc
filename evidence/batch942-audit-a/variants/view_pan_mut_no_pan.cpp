// VARIANT (evidence only): the fix with its pan clamp removed -- the mutation
// the probe must reject. Same signature, but the origin stays pinned at (0,0),
// i.e. it reproduces the current product defect on purpose.

#include <algorithm>

#include "rtsc/client/view.h"

namespace rtsc::client {

ViewTransform ComputeViewTransformPanned(int src_w, int src_h, int dst_w,
                                        int dst_h, double zoom, bool fit,
                                        int pan_x, int pan_y) {
    (void)pan_x;
    (void)pan_y;
    // Mutation: ignore the requested pan entirely.
    return ComputeViewTransform(src_w, src_h, dst_w, dst_h, zoom, fit);
}

}  // namespace rtsc::client
