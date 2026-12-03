#pragma once

// The glyphs the fullscreen connection bar paints on its buttons.
//
// They live in a header rather than inline in the paint routine so the test
// suite can ask the SAME font the bar creates whether it actually has them.
//
// Every code point here must exist in the bar's font (Microsoft YaHei UI). A
// code point the face does not carry is rendered by GDI as a tofu box, so an
// unavailable glyph is not a cosmetic detail: the pin, restore and close
// buttons all became empty rectangles, which is exactly the "the UI is ugly"
// report. The original set had three such code points (U+25C9, U+21F1, U+2715);
// each replacement below was verified present in that face on this machine.
//
// Windows.h-free on purpose: the coverage test builds the font itself.
namespace rtsc::ui {

// Pin state. Both circles are in the face; the filled one reads as "pinned",
// the hollow one as "not pinned".
inline constexpr wchar_t kBarGlyphPinOn[] = L"\u25CF";   // BLACK CIRCLE
inline constexpr wchar_t kBarGlyphPinOff[] = L"\u25CB";  // WHITE CIRCLE

// Leave fullscreen: a diagonal arrow pointing back into the window.
inline constexpr wchar_t kBarGlyphRestore[] = L"\u2199";  // SOUTH WEST ARROW

// Minimize: a horizontal bar. U+2013 is present; it is the same dash the
// original set used, kept because it already read correctly.
inline constexpr wchar_t kBarGlyphMinimize[] = L"\u2013";  // EN DASH

// Close: the multiplication sign, the conventional close cross, and present.
inline constexpr wchar_t kBarGlyphClose[] = L"\u00D7";  // MULTIPLICATION SIGN

}  // namespace rtsc::ui
