// Layout model for the themed failure dialog.
//
// Why this exists: the first version of error_dialog_win32.cpp computed the
// window height from the text while computing the card's bottom edge from a
// different formula, and the two drifted apart. At 120 DPI with a one-line
// detail the body rectangle came out inverted (top 91, bottom 44), so DrawTextW
// silently painted nothing and the user saw a dialog with a title and an empty
// card -- the failure reason was invisible, which is the one thing the dialog
// exists to show.
//
// The second version replaced that with a pure character-advance estimate and
// clipped the tail of a three-line message: measured on a real window, "getaddr
// info failed for averylonghostnamethatwill...invalid" wrapped to three lines
// while the estimate said two, so ".invalid" was cut off. Estimates cannot know
// the font's advances.
//
// So the wrapped height is measured by GDI at the same font and width the paint
// path uses (DT_CALCRECT | DT_WORDBREAK), and the rectangles are derived from
// that measured height. Everything else stays pure geometry so a test can assert
// the invariants without a desktop.

#pragma once

namespace rtsc::gui {

struct ErrorDialogRect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    int width() const { return right - left; }
    int height() const { return bottom - top; }
};

struct ErrorDialogLayout {
    int client_width = 0;
    int client_height = 0;
    ErrorDialogRect card;
    ErrorDialogRect accent;
    ErrorDialogRect title;
    ErrorDialogRect body;
    ErrorDialogRect button;
    // Height the wrapped detail occupies at the body font and column width, as
    // measured by the platform. The body rectangle is exactly this tall.
    int required_body_height = 0;
    // The text column the measurement used, so a test can re-measure the same
    // way and compare (it must not read the number back out of the layout).
    int text_width = 0;
};

// Design metrics at 96 DPI. ScaleErrorMetric() multiplies these.
inline constexpr int kErrorClientWidth = 460;
inline constexpr int kErrorPad = 24;
inline constexpr int kErrorButtonWidth = 96;
inline constexpr int kErrorButtonHeight = 34;
inline constexpr int kErrorCardInset = 20;       // card left -> text left
inline constexpr int kErrorTextRightInset = 16;  // card right -> text right
inline constexpr int kErrorTitleTop = 14;
inline constexpr int kErrorTitleHeight = 28;
inline constexpr int kErrorTitleToBody = 6;
inline constexpr int kErrorBodyBottomInset = 12;
inline constexpr int kErrorAccentWidth = 4;
inline constexpr int kErrorCardTopPad = 14;
inline constexpr int kErrorBodyFontHeight = 14;
inline constexpr int kErrorBodyLineHeight = 18;  // floor for an empty detail

int ScaleErrorMetric(int value, int dpi);

// Wrapped height of `detail` at `text_width` using the dialog's body font
// scaled to `dpi`, measured with the same GDI call the paint path implies.
// Returns at least ScaleErrorMetric(kErrorBodyLineHeight, dpi) so an empty
// detail still gets one line rather than a zero-height body.
int MeasureErrorBodyHeight(const char* detail, int text_width, int dpi);

// Total layout for `detail` at `dpi`. Guarantees:
//   card.bottom > card.top, body.height() >= measured wrapped height,
//   card is inside the client area, and the button sits below the card.
ErrorDialogLayout ComputeErrorDialogLayout(const char* detail, int dpi);

}  // namespace rtsc::gui
