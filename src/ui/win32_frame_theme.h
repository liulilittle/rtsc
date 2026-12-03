// Internal seam between the Win32 frame theme and its unit tests. NOT part of
// the public API: the window backend includes it, and tests/test_ui.cpp adds
// src/ui to its include path to reach the same declarations.
//
// The header is windows.h-free so the test suite can include it next to the
// public window.h without pulling the Win32 macro soup into the harness.
#pragma once

namespace rtsc::ui {

// Whether the native frame should be drawn with Windows 11 rounded corners.
// A window that owns the whole monitor edge (maximized or borderless
// fullscreen) is square: rounding would clip the desktop into the screen
// corners. Pure state so the policy is testable without an HWND.
bool UseRoundedCorners(bool maximized, bool fullscreen);

// Whether the system (local) cursor must be hidden for a WM_SETCURSOR hit.
// The remote pointer is painted into the composited surface by
// GraphicsPipeline::DrawCursor, so over the remote picture the system arrow
// would show as a second pointer. `hit_code` is the WM_SETCURSOR low word
// (HTCLIENT and friends) and `over_connection_bar` says the pointer sits on our
// own client-side connection-bar strip, which keeps the normal arrow.
//
// `remote_cursor_drawn` is whether the session is actually painting a pointer
// right now. SetCursor(NULL) removes the cursor from the screen entirely
// (Microsoft Learn, SetCursor: "If this parameter is NULL, the cursor is removed
// from the screen"), so hiding the local arrow when the remote one is hidden --
// TS_PTR_NULL_ATTR, or a server that has not sent any pointer shape yet --
// left the client area with NO cursor at all. Reaching a window you cannot
// point at is exactly the "the UI looks dead" complaint.
//
// Compared against the HTCLIENT value literally so the header stays
// windows.h-free.
bool HideLocalCursorForHit(int hit_code, bool over_connection_bar,
                           bool remote_cursor_drawn);

// Converts a chrome/design pixel length (specified against the 96-DPI baseline)
// to physical window pixels at `dpi`, with round-half-up. Pure integer math so
// the conversion is testable on a 96-DPI host that cannot exercise real scaling.
// value <= 0 is returned unchanged; dpi <= 0 falls back to 96. The product uses
// a 64-bit intermediate and the result is clamped to INT_MAX on overflow.
// Remote-picture dimensions are NOT chrome and must never go through this: the
// remote surface stays 1:1 physical pixels (see window_win32.cpp Start()).
int ScaleForDpi(int value, int dpi);

// Inverse of ScaleForDpi: physical window pixels at `dpi` back to the 96-DPI
// design length, with round-half-up and the same guards/overflow behaviour.
int UnscaleForDpi(int value, int dpi);

// The connection bar's design dimensions are specified against the 96-DPI
// baseline; at `dpi` every bar metric is scaled to physical pixels so the strip
// and its buttons keep a usable size. The remote picture is never scaled.
// Pure state: the same ScaleForDpi rounding applies to each metric.
struct ConnectionBarConfig;
ConnectionBarConfig DpiScaledBarConfig(int window_dpi);

}  // namespace rtsc::ui
