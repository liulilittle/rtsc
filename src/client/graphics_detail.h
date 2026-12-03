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

// Destination interval [first, last] (inclusive; empty when last < first) that
// a change of source pixel `v` actually alters, under the sampler the transform
// really uses on that axis.
//
// The sampler differs by axis rule and by direction, and using the wrong rule
// loses pixels -- the visible residue is a drag smear:
//   kCoverage  shrinking axis: destination d sums the source box
//              [d*S/D, ((d+1)*S-1)/D] using integer division, so a source
//              pixel can be covered by two adjacent boxes.
//   kNearest   1:1 or growing axis of an area-average transform: one
//              centre-phase sample per destination pixel.
//   kBilinear  growing axis of a pure enlargement: two taps, so `v` is read by
//              the destinations that sample `v` or `v-1` with a fractional
//              weight.
//   kIdentity  size-equal transform: the pixel maps to itself.
enum class AxisRule { kIdentity, kCoverage, kNearest, kBilinear };

void DestShowingSourceRange(int v, int src_len, int dst_len, AxisRule rule,
                            int* first, int* last);

}  // namespace rtsc::client::detail