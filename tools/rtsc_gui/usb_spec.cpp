// RTSC_REDIRECT_USB whitelist matching (see usb_spec.h). Fail-closed: an
// invalid token rejects the whole spec rather than widening the device set.

#include "usb_spec.h"

#include <cctype>
#include <cstdlib>
#include <string>

namespace rtsc::gui::usb_spec {
namespace {

std::string Trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return std::string{};
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string Normalise(const std::string& s) {
    std::string whole = Trim(s);
    for (char& c : whole) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return whole;
}

}  // namespace

bool Allows(const char* spec, uint16_t vendor_id, uint16_t product_id) {
    if (spec == nullptr || spec[0] == '\0') return false;
    const std::string whole = Normalise(spec);
    if (whole == "ALL") return true;

    bool matched = false;
    size_t start = 0;
    while (true) {
        const size_t comma = whole.find(',', start);
        const std::string token =
            Trim(whole.substr(start, comma == std::string::npos
                                         ? std::string::npos
                                         : comma - start));
        const size_t colon = token.find(':');
        if (colon == std::string::npos || colon == 0 ||
            token.size() < colon + 2) {
            return false;
        }
        const std::string vs = token.substr(0, colon);
        const std::string ps = token.substr(colon + 1);
        char* vid_end = nullptr;
        char* pid_end = nullptr;
        const unsigned long vid = std::strtoul(vs.c_str(), &vid_end, 16);
        const unsigned long pid = std::strtoul(ps.c_str(), &pid_end, 16);
        const bool vid_ok =
            vid_end != vs.c_str() && *vid_end == '\0' && vid <= 0xFFFFul;
        const bool pid_ok =
            pid_end != ps.c_str() && *pid_end == '\0' && pid <= 0xFFFFul;
        if (!vid_ok || !pid_ok) return false;
        if (static_cast<uint16_t>(vid) == vendor_id &&
            static_cast<uint16_t>(pid) == product_id) {
            matched = true;
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return matched;
}

bool IsAll(const char* spec) {
    if (spec == nullptr || spec[0] == '\0') return false;
    return Normalise(spec) == "ALL";
}

}  // namespace rtsc::gui::usb_spec