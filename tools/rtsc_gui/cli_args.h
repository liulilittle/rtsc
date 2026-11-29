// Command-line argument value parsers for the rtsc_gui executable. They live
// in their own translation unit (not main.cpp) so the test suite can link and
// exercise them directly. Each parser rejects trailing garbage that
// std::atoi/strtod would silently accept ("32abc" -> 32, "10x" -> 10, "nan" /
// "inf" clamping), so a typo earlier surfaces at the argument instead of as a
// wrong window/bpp later.

#pragma once

#include <cstdint>

namespace rtsc::gui::cli {

// Parses a zoom factor in 0.5..5. Rejects empty/non-numeric/non-finite text
// and out-of-range values (the same range ClampZoom enforces).
bool ParseZoom(const char* text, double* out);

// Parses a decimal bit-depth value (4/8/15/16/24/32). Every character must be
// a digit so "--bpp=32abc" is rejected instead of read as 32.
bool ParseBpp(const char* text, int* out);

// Parses a decimal port in 0..65535. Zero is meaningful for --ui-debug-port
// (the OS picks an ephemeral port); use ParseTargetPort for an RDP endpoint,
// where 0 is not a port.
bool ParsePort(const char* text, uint16_t* out);

// Parses an RDP target port in 1..65535. Zero is rejected: the endpoint
// resolver treats 0 as 'not given' and substitutes 3389, so accepting it here
// would connect somewhere the operator did not ask for.
bool ParseTargetPort(const char* text, uint16_t* out);

// Parses a decimal dimension in 1..65535 (rejects 0).
bool ParseDimensionArg(const char* text, const char* name, uint16_t* out);

// Parses a non-negative long for --frames/--seconds (0 = unlimited), rejecting
// overflow before it wraps.
bool ParseNonNegativeLong(const char* text, const char* name, long* out);

// Parses a non-negative integer in 0..65535 (0 = "not specified").
bool ParseOptionalDim(const char* text, const char* name, uint16_t* out);

}  // namespace rtsc::gui::cli