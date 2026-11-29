// Windows GDI desktop capture for the RTSC RDP server.
//
// The server role serves a desktop framebuffer through the platform-neutral
// rtsc::server::DesktopSource seam (include/rtsc/server/server.h). The default
// source in src/server/server.cpp is a synthetic test pattern; this is the real
// desktop: it copies the Windows virtual screen (all monitors) or a chosen
// monitor and hands the pixels back in the server's RGBA layout (R at the
// lowest address).
//
// This header is Windows-only and leaks no Win32 type: the only exported symbol
// is the factory, and every parameter is a plain integer.

#pragma once

#ifdef _WIN32

#include <cstdint>
#include <memory>
#include <string>

#include "rtsc/server/server.h"

namespace rtsc::server {

// Converts one 32bpp BI_RGB DIB (top-down, B,G,R,A in memory order) into the
// server's RGBA8888 layout: R at the lowest address, alpha forced opaque. A
// BI_RGB DIB leaves the high byte undefined, so a zero alpha would render as
// transparent in a 32bpp client.
//
// Exposed as a pure function so the byte-order contract is testable without
// capturing the live screen: feeding it known bytes gives known output, and the
// capture path below uses the same code, so the test cannot pass while the
// production conversion is wrong.
void Dib32ToRgba(const uint8_t* src, uint8_t* dst, size_t pixel_count);

// Creates a GDI desktop capture source.
//
//   monitor_index  -1 (default) captures the whole virtual desktop (every
//                  monitor); >= 0 captures the monitor at that index, with 0
//                  the primary.
//   x, y           Origin offset of the capture rectangle, relative to the
//                  chosen display's top-left corner.
//   width, height  Capture size in pixels. <= 0 means the full size of the
//                  chosen display.
//   error          Receives a human-readable reason when the factory returns
//                  nullptr (no interactive desktop, unknown monitor, ...). May
//                  be null.
//
// Capture(width, height, rgba) then produces exactly width * height * 4 bytes
// for the negotiated desktop geometry, scaling the captured rectangle into it.
std::unique_ptr<DesktopSource> MakeGdiDesktopSource(
    int monitor_index = -1, int32_t x = 0, int32_t y = 0, int32_t width = 0,
    int32_t height = 0, std::string* error = nullptr);

// True when the SM_* metrics are physical pixels.
//
// `primary_width`/`primary_height` are SM_CXSCREEN/SM_CYSCREEN (the PRIMARY
// monitor's size) and `physical_width`/`physical_height` are
// DESKTOPHORZRES/DESKTOPVERTRES. The virtual-screen bounding box must NOT be
// used here: on a multi-monitor system it is larger than the primary monitor,
// while GetDeviceCaps on the desktop DC reports the primary monitor's physical
// size, so comparing the two would always fail and disable absolute movement.
// `dpi_ok` is the result of EnablePerMonitorDpiAwareness().
bool PixelsArePhysical(bool dpi_ok, int primary_width, int primary_height,
                       int physical_width, int physical_height);

// The metric lookups the physical-pixel decision needs, behind an interface so
// the decision's CHOICE of metric can be tested behaviorally instead of by
// reading this file's source text.
//
// A single-monitor host cannot distinguish SM_CXSCREEN from SM_CXVIRTUALSCREEN
// at runtime (they are equal), so a test that only drove the real factory could
// never catch the defect that matters: feeding the virtual-screen box to a
// comparison against the primary monitor's physical size. A fake source makes
// the two values differ on any host, so pointing the decision at the wrong
// metric flips the result and turns the test red.
class MetricSource {
 public:
    virtual ~MetricSource() = default;
    // GetSystemMetrics(index): SM_CXSCREEN, SM_CYSCREEN, SM_CXVIRTUALSCREEN,
    // SM_CYVIRTUALSCREEN. Returns 0 for an index a source does not model.
    virtual int SystemMetric(int index) const = 0;
    // GetDeviceCaps(desktop DC, DESKTOPHORZRES / DESKTOPVERTRES).
    virtual int PhysicalWidth() const = 0;
    virtual int PhysicalHeight() const = 0;
};

// The production decision, reading every metric through `metrics`:
//
//   dpi_ok && primary (SM_CXSCREEN/SM_CYSCREEN)
//              == physical (DESKTOPHORZRES/DESKTOPVERTRES) and both > 0
//
// Kept separate from the raw 5-argument predicate so the metric selection is
// covered by a behavioural test (see MetricSource).
bool PixelsArePhysicalFromMetrics(bool dpi_ok, const MetricSource& metrics);

// Test-only factory entry: the same assembly as MakeGdiDesktopSource
// (capture-rect resolution, desktop snapshot, physical-pixel decision) but
// every metric -- and the DPI-awareness outcome -- comes from the caller
// instead of the live Win32 source.
//
// The production factory and this overload both funnel through the same
// assembly function, so a defect at the assembly point flips
// Geometry().pixels_are_physical or the reported capture/desktop rectangles and
// turns the test red. Driving only PixelsArePhysicalFromMetrics directly would
// not cover that wiring (see .opencode/discover.md example 35).
//
// `dpi_ok` exists because the assembly used to hard-code `true` here while the
// production entry passed the real result of EnablePerMonitorDpiAwareness():
// replacing the production argument with `true` therefore stayed green. With it
// as a parameter, the "DPI awareness did not take effect" branch is reachable
// through the assembly too (example 37).
//
// `monitor_index >= 0` still enumerates the real monitors
// (EnumDisplayMonitors); only the virtual-desktop path (the default -1) can be
// driven entirely by `metrics`.
//
// The production entry calls EnablePerMonitorDpiAwareness() to obtain dpi_ok.
// That call cannot be faked from a test (it reports the process's real state,
// which is "aware" on any modern host), so replacing its result with the
// constant `true` stayed green even after `dpi_ok` became a parameter here
// (audit T item 1 and audit U, batch 26 F2). `MakeGdiDesktopSourceWithDpiProbe`
// is the injectable form of that entry: it takes the probe's outcome, so the
// production wiring "probe result -> assembly" is covered rather than only the
// parameter's pass-through.
using DpiAwarenessProbe = bool (*)();

std::unique_ptr<DesktopSource> MakeGdiDesktopSourceWithDpiProbe(
    DpiAwarenessProbe probe, int monitor_index = -1, int32_t x = 0,
    int32_t y = 0, int32_t width = 0, int32_t height = 0,
    std::string* error = nullptr);
std::unique_ptr<DesktopSource> MakeGdiDesktopSourceWithMetrics(
    const MetricSource& metrics, bool dpi_ok, int monitor_index = -1,
    int32_t x = 0, int32_t y = 0, int32_t width = 0, int32_t height = 0,
    std::string* error = nullptr);

}  // namespace rtsc::server

#endif  // _WIN32
