// UTF-16 to UTF-8 text conversion shared by the virtual channels.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace rtsc::proto {

// Decodes UTF-16 code units to UTF-8 ([RFC 3629]). A surrogate pair becomes a
// single 4-byte sequence; an unpaired surrogate becomes U+FFFD, so the output
// is always valid UTF-8. NUL termination is the caller's concern: the channels
// pass an already trimmed string, while fixed-field parsers stop at NUL first.
inline std::string Utf16ToUtf8(const std::u16string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        uint32_t cp = static_cast<uint16_t>(in[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (i + 1 < in.size()) {
                const uint32_t low = static_cast<uint16_t>(in[i + 1]);
                if (low >= 0xDC00 && low <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    ++i;
                } else {
                    cp = 0xFFFD;
                }
            } else {
                cp = 0xFFFD;
            }
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

namespace utf16_detail {

// Decodes UTF-8 into UTF-16 code units. Strict mode rejects malformed input
// (invalid lead/continuation byte, overlong form, surrogate, > U+10FFFF);
// lossy mode substitutes U+FFFD for one byte and continues.
inline bool DecodeUtf8(const std::string& in, bool lossy,
                       std::u16string& out) {
    size_t i = 0;
    while (i < in.size()) {
        const uint32_t lead = static_cast<uint8_t>(in[i]);
        uint32_t cp = 0;
        size_t length = 0;
        uint32_t minimum = 0;
        if (lead < 0x80) {
            cp = lead;
            length = 1;
        } else if ((lead & 0xE0) == 0xC0) {
            cp = lead & 0x1F;
            length = 2;
            minimum = 0x80;
        } else if ((lead & 0xF0) == 0xE0) {
            cp = lead & 0x0F;
            length = 3;
            minimum = 0x800;
        } else if ((lead & 0xF8) == 0xF0) {
            cp = lead & 0x07;
            length = 4;
            minimum = 0x10000;
        } else {
            if (!lossy) return false;
            out.push_back(u'\uFFFD');
            ++i;
            continue;
        }
        bool ok = i + length <= in.size();
        if (ok) {
            for (size_t k = 1; k < length; ++k) {
                const uint32_t cont = static_cast<uint8_t>(in[i + k]);
                if ((cont & 0xC0) != 0x80) {
                    ok = false;
                    break;
                }
                cp = (cp << 6) | (cont & 0x3F);
            }
        }
        if (ok && (cp < minimum || cp > 0x10FFFF ||
                   (cp >= 0xD800 && cp <= 0xDFFF))) {
            ok = false;
        }
        if (!ok) {
            if (!lossy) return false;
            out.push_back(u'\uFFFD');
            ++i;
            continue;
        }
        i += length;
        if (cp <= 0xFFFF) {
            out.push_back(static_cast<char16_t>(cp));
        } else {
            const uint32_t v = cp - 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (v >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (v & 0x3FF)));
        }
    }
    return true;
}

}  // namespace utf16_detail

// Strict UTF-8 to UTF-16 conversion. Returns false (and clears `out`) when the
// input is not well-formed UTF-8, so fixed-size field encoders can fail closed.
inline bool Utf8ToUtf16(const std::string& in, std::u16string& out) {
    out.clear();
    if (!utf16_detail::DecodeUtf8(in, false, out)) {
        out.clear();
        return false;
    }
    return true;
}

// Lossy UTF-8 to UTF-16 conversion for open-ended fields: malformed bytes
// become U+FFFD rather than failing the whole message.
inline std::u16string Utf8ToUtf16Lossy(const std::string& in) {
    std::u16string out;
    utf16_detail::DecodeUtf8(in, true, out);
    return out;
}

}  // namespace rtsc::proto
