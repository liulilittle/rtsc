#pragma once

// The glyph the mstsc-style owner-drawn menu paints to mark a checked item.
//
// It lives in a header rather than inline in the paint routine so the test
// suite can ask the SAME font the menu uses (GetStockObject(DEFAULT_GUI_FONT))
// whether it actually has the glyph. GDI draws a code point the face does not
// carry as a tofu box, so a missing tick is not cosmetic: fullscreen, smart
// sizing, smart card and the current zoom preset all looked unchanged after a
// click, which is exactly the "the menu does nothing" report.
//
// Every code point here must exist in DEFAULT_GUI_FONT. The original value
// (U+2713) was measured MISSING (GetGlyphIndicesW == 0xFFFF) in that stock
// font; U+221A was measured PRESENT with real ink.
//
// Windows.h-free on purpose: the coverage test builds the font itself.
namespace rtsc::ui {

inline constexpr wchar_t kMenuTickGlyph[] = L"\u221A";  // SQUARE ROOT (present)

}  // namespace rtsc::ui
