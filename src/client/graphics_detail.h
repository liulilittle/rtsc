// Internal seam between graphics.cpp and its unit tests. NOT part of the public
// API: the graphics backend includes it, and tests add src/client to their
// include path to reach the same declarations. Kept free of ui/rtsc headers so
// the test harness can include it standalone.

#pragma once

#include <cstdint>

namespace rtsc::client::detail {

// True when an output_origin from a fast-path PDU survives the consumer's
// uint32 -> int conversion plus view/monitor offsets. An origin exactly on the
// output edge stays legal (it simply shows nothing); anything larger could only
// overflow the signed arithmetic and is rejected at the PDU.
bool OutputOriginRepresentable(uint32_t x, uint32_t y);

// First destination pixel that shows source pixel `v` under the exact
// area-averaging sample rule:
//   ((2*d+1)*src_len - 1) / (2*dst_len) >= v
// The naive d = v*dst_len/src_len approximation is off by one on non-integer
// scales, which leaves the last row/column of a changed block unpainted.
// v <= 0 maps to 0; v >= src_len maps to dst_len (clamped).
int FirstDestShowingSource(int v, int src_len, int dst_len);

}  // namespace rtsc::client::detail