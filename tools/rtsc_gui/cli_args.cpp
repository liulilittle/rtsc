// Command-line argument value parsers (see cli_args.h). Each parser prints a
// diagnostic and returns false for any input std::atoi/strtod would have
// misread, so a bad value fails at the argument instead of silently changing
// the window/bpp/zoom later.

#include "cli_args.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace rtsc::gui::cli {

// Parses a zoom factor. std::atof returns 0 for "abc" and stops at the first
// non-numeric character, so "abc", "0" and "1.5x" all silently became the 1:1
// default; "inf"/"nan" reached ClampZoom and were silently clamped. Parse the
// whole token and reject a non-finite or non-positive value instead.
bool ParseZoom(const char* text, double* out) {
    if (text == nullptr || *text == '\0') {
        std::printf("invalid zoom: empty value (expected a factor in 0.5..5)\n");
        return false;
    }
    char* end = nullptr;
    const double value = std::strtod(text, &end);
    if (end == text || *end != '\0') {
        std::printf("invalid zoom: '%s' is not a number in 0.5..5\n", text);
        return false;
    }
    // NaN compares false against every bound, so test the range positively.
    if (!(value >= 0.5) || value > 5.0) {
        std::printf("invalid zoom: '%s' is outside the supported 0.5..5 range\n", text);
        return false;
    }
    *out = value;
    return true;
}

// Parses a decimal bit-depth value. std::atoi stops at the first non-digit, so
// "--bpp=32abc" was read as 32 and passed the 4/8/15/16/24/32 whitelist: the
// suffix garbage was never seen. Parse every character and reject anything
// that is not a plain decimal number.
bool ParseBpp(const char* text, int* out) {
    if (text == nullptr || *text == '\0') {
        std::printf("invalid --bpp: empty value (expected 4, 8, 15, 16, 24, or 32)\n");
        return false;
    }
    long value = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            std::printf("invalid --bpp '%s': not a decimal number (expected 4, "
                        "8, 15, 16, 24, or 32)\n",
                        text);
            return false;
        }
        value = value * 10 + (*p - '0');
        if (value > 32) {
            std::printf("invalid --bpp '%s': outside 4..32 (expected 4, 8, 15, "
                        "16, 24, or 32)\n",
                        text);
            return false;
        }
    }
    *out = static_cast<int>(value);
    return true;
}

// Parses a decimal port in 0..65535.
bool ParsePort(const char* text, uint16_t* out) {
    if (text == nullptr || *text == '\0') {
        std::printf("invalid port: empty value (expected 0..65535)\n");
        return false;
    }
    long value = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            std::printf("invalid port: '%s' is not a decimal number in "
                        "0..65535\n",
                        text);
            return false;
        }
        value = value * 10 + (*p - '0');
        if (value > 65535) {
            std::printf("invalid port: '%s' is outside 0..65535\n", text);
            return false;
        }
    }
    *out = static_cast<uint16_t>(value);
    return true;
}

// Parses an RDP target port in 1..65535. Zero is rejected because the endpoint
// resolver reads 0 as "not given" and substitutes 3389 (mstsc_args.cpp), so a
// literal --port 0 would connect to a different port than the operator typed.
bool ParseTargetPort(const char* text, uint16_t* out) {
    uint16_t value = 0;
    if (!ParsePort(text, &value)) return false;
    if (value == 0) {
        std::printf("invalid port: '%s' must be at least 1\n", text);
        return false;
    }
    *out = value;
    return true;
}

// Parses a desktop dimension. The accepted range is the DISPLAYCONTROL monitor
// range the value eventually has to satisfy ([MS-RDPEDISP] 2.2.2.2.1: 200..8192,
// rtsc/proto/display_control.h). Accepting 1..65535 here let `--width 100`
// start a session whose dynamic-resize request could never be built.
bool ParseDimensionArg(const char* text, const char* name, uint16_t* out) {
    constexpr long kMinDesktopDimension = 200;
    constexpr long kMaxDesktopDimension = 8192;
    if (text == nullptr || *text == '\0') {
        std::printf("invalid %s: empty value (expected 200..8192)\n", name);
        return false;
    }
    long value = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            std::printf("invalid %s: '%s' is not a decimal number in "
                        "200..8192\n",
                        name, text);
            return false;
        }
        value = value * 10 + (*p - '0');
        if (value > kMaxDesktopDimension) {
            std::printf("invalid %s: '%s' is outside 200..8192\n", name, text);
            return false;
        }
    }
    if (value < kMinDesktopDimension) {
        std::printf("invalid %s: '%s' must be at least 200\n", name, text);
        return false;
    }
    *out = static_cast<uint16_t>(value);
    return true;
}

// Parses a non-negative long for --frames/--seconds (0 = unlimited). It checks
// every character, where std::atol would turn "abc" into 0 (silently unlimited)
// and "10x" into 10 (silently accepting trailing garbage).
bool ParseNonNegativeLong(const char* text, const char* name, long* out) {
    if (text == nullptr || *text == '\0') {
        std::printf("invalid %s: empty value (expected a non-negative integer)\n",
                    name);
        return false;
    }
    long value = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            std::printf("invalid %s: '%s' is not a non-negative integer\n",
                        name, text);
            return false;
        }
        if (value > (2147483647L - (*p - '0')) / 10) {
            std::printf("invalid %s: '%s' is too large\n", name, text);
            return false;
        }
        value = value * 10 + (*p - '0');
    }
    *out = value;
    return true;
}

// Parses a non-negative integer in 0..65535 (0 means "not specified").
bool ParseOptionalDim(const char* text, const char* name, uint16_t* out) {
    if (text == nullptr || *text == '\0') return false;
    long value = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            std::printf("invalid %s: '%s' is not a decimal number in "
                        "0..65535\n",
                        name, text);
            return false;
        }
        value = value * 10 + (*p - '0');
        if (value > 65535) {
            std::printf("invalid %s: '%s' is outside 0..65535\n", name, text);
            return false;
        }
    }
    *out = static_cast<uint16_t>(value);
    return true;
}

}  // namespace rtsc::gui::cli