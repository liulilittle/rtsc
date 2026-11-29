// RTSC_REDIRECT_USB whitelist matching (extracted from main.cpp so the test
// suite can link and assert the exact semantics). The policy is fail-closed:
// an empty/unset spec selects nothing, "ALL" selects every device, and any
// malformed token rejects the whole spec instead of widening the set.

#pragma once

#include <cstdint>

namespace rtsc::gui::usb_spec {

// True when `spec` (trimmed, case-insensitive) admits the given device.
// "ALL" admits everything; a comma-separated VID:PID hex list admits a match.
// An invalid token rejects the entire spec (never widens).
bool Allows(const char* spec, uint16_t vendor_id, uint16_t product_id);

// True when `spec` is exactly "ALL" after trim + uppercase, so the privacy
// notice can advertise the "ALL" scope without contradicting the filter.
bool IsAll(const char* spec);

}  // namespace rtsc::gui::usb_spec