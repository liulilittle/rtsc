// Layout for the themed failure dialog. See the header for the history: the
// body height is measured by the platform because a character-advance estimate
// clipped a three-line message to two.

#include "error_dialog_layout.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <string>
#include <vector>
#endif

namespace rtsc::gui {

int ScaleErrorMetric(int value, int dpi) {
    if (dpi <= 0) dpi = 96;
    return static_cast<int>((static_cast<long long>(value) * dpi + 48) / 96);
}

#if defined(_WIN32)
namespace {

// The same face and height the paint path builds for the body text.
HFONT CreateBodyFont(int dpi) {
    return CreateFontW(-ScaleErrorMetric(kErrorBodyFontHeight, dpi), 0, 0, 0,
                       FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

std::wstring ToWide(const char* utf8) {
    if (utf8 == nullptr || *utf8 == '\0') return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n) - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w.data(), n);
    return w;
}

}  // namespace

int MeasureErrorBodyHeight(const char* detail, int text_width, int dpi) {
    const int floor_height = ScaleErrorMetric(kErrorBodyLineHeight, dpi);
    if (text_width <= 0) return floor_height;
    const std::wstring text = ToWide(detail);
    if (text.empty()) return floor_height;

    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) return floor_height;
    HFONT font = CreateBodyFont(dpi);
    const HGDIOBJ old_font = font != nullptr ? SelectObject(dc, font) : nullptr;

    // DT_CALCRECT measures without drawing and DT_WORDBREAK makes the wrap match
    // the paint call, so the height returned here is exactly the height the
    // detail needs when it is drawn into a rectangle of this width.
    RECT r{0, 0, text_width, 0};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r,
              DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_CALCRECT);

    if (old_font != nullptr) SelectObject(dc, old_font);
    if (font != nullptr) DeleteObject(font);
    DeleteDC(dc);

    const int measured = r.bottom - r.top;
    return measured > floor_height ? measured : floor_height;
}

#else  // !_WIN32

int MeasureErrorBodyHeight(const char* detail, int text_width, int dpi) {
    // No GDI outside Windows. Rough wrap so callers still get a monotone height;
    // the failure dialog itself is Win32-only.
    const int floor_height = ScaleErrorMetric(kErrorBodyLineHeight, dpi);
    const int advance = ScaleErrorMetric(8, dpi);
    const int per_line = text_width > 0 ? text_width / (advance > 0 ? advance : 1)
                                        : 0;
    if (per_line <= 0) return floor_height;
    int lines = 1;
    int column = 0;
    for (const char* p = detail != nullptr ? detail : ""; *p != '\0'; ++p) {
        if (*p == '\n') {
            ++lines;
            column = 0;
            continue;
        }
        ++column;
        if (column >= per_line) {
            ++lines;
            column = 0;
        }
    }
    return lines * floor_height;
}

#endif  // _WIN32

ErrorDialogLayout ComputeErrorDialogLayout(const char* detail, int dpi) {
    ErrorDialogLayout out;
    out.client_width = ScaleErrorMetric(kErrorClientWidth, dpi);

    const int pad = ScaleErrorMetric(kErrorPad, dpi);
    const int button_h = ScaleErrorMetric(kErrorButtonHeight, dpi);
    const int button_w = ScaleErrorMetric(kErrorButtonWidth, dpi);
    const int accent_w = ScaleErrorMetric(kErrorAccentWidth, dpi);

    // One horizontal rule for every inset, so the card and the text always agree.
    const int card_left = pad;
    const int card_right = out.client_width - pad;
    const int text_left = card_left + ScaleErrorMetric(kErrorCardInset, dpi);
    const int text_right =
        card_right - ScaleErrorMetric(kErrorTextRightInset, dpi);
    out.text_width = text_right - text_left;

    out.required_body_height = MeasureErrorBodyHeight(detail, out.text_width, dpi);

    const int title_top = ScaleErrorMetric(kErrorTitleTop, dpi);
    const int title_h = ScaleErrorMetric(kErrorTitleHeight, dpi);
    const int title_to_body = ScaleErrorMetric(kErrorTitleToBody, dpi);
    const int body_bottom_inset = ScaleErrorMetric(kErrorBodyBottomInset, dpi);

    // The card's height is derived from the content it must hold, then the card
    // bottom is derived from that height. There is no second formula: the bug
    // this replaces computed the height from the text and the bottom edge from
    // the client height, and the two disagreed by 47 px at 120 DPI.
    const int card_top = pad;
    const int card_height = ScaleErrorMetric(kErrorCardTopPad, dpi) + title_top +
                            title_h + title_to_body + out.required_body_height +
                            body_bottom_inset;
    const int card_bottom = card_top + card_height;

    out.card = ErrorDialogRect{card_left, card_top, card_right, card_bottom};
    out.accent =
        ErrorDialogRect{card_left, card_top, card_left + accent_w, card_bottom};
    out.title = ErrorDialogRect{text_left, card_top + title_top, text_right,
                                card_top + title_top + title_h};
    out.body = ErrorDialogRect{out.title.left, out.title.bottom + title_to_body,
                               text_right, card_bottom - body_bottom_inset};

    // The button row hangs under the card, so the client height follows the card
    // instead of being computed beforehand from a line estimate.
    const int button_top = card_bottom + pad;
    out.button = ErrorDialogRect{card_right - button_w, button_top, card_right,
                                 button_top + button_h};
    out.client_height = out.button.bottom + pad;
    return out;
}

}  // namespace rtsc::gui
