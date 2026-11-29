// RTSC_REDIRECT_USB whitelist semantics (tools/rtsc_gui/usb_spec.{h,cpp}).
// The policy is fail-closed: anything malformed rejects the whole spec instead
// of widening which devices get redirected.

#include "usb_spec.h"

#include <cstdint>

#include "test_framework.h"
#include "test_main.h"

using rtsc::gui::usb_spec::Allows;
using rtsc::gui::usb_spec::IsAll;

RTSC_TEST(usb_spec_empty_and_null_select_nothing) {
    CHECK(!Allows(nullptr, 0x1234, 0x5678));
    CHECK(!Allows("", 0x1234, 0x5678));
    CHECK(!Allows("   ", 0x1234, 0x5678));
    CHECK(!IsAll(nullptr));
    CHECK(!IsAll(""));
    CHECK(!IsAll("  \t\r\n "));
}

RTSC_TEST(usb_spec_all_admits_every_device) {
    CHECK(Allows("ALL", 0x1234, 0x5678));
    CHECK(Allows("all", 0x0001, 0x0002));
    CHECK(Allows("  All  ", 0xFFFF, 0xFFFF));
    CHECK(IsAll("ALL"));
    CHECK(IsAll(" all "));
    CHECK(!IsAll("12ab:34cd"));
    CHECK(!IsAll("ALL,12ab:34cd"));
}

RTSC_TEST(usb_spec_whitelist_matches_vid_pid_in_hex) {
    CHECK(Allows("12ab:34cd", 0x12AB, 0x34CD));
    CHECK(!Allows("12ab:34cd", 0x12AB, 0x0000));
    CHECK(!Allows("12ab:34cd", 0x0000, 0x34CD));
    // Case-insensitive, trimmed, and comma-separated lists work.
    CHECK(Allows(" 12AB:34CD , 0001:0002 ", 0x0001, 0x0002));
    CHECK(Allows("12ab:34cd,0001:0002", 0x12AB, 0x34CD));
    // A list that matches no entry selects nothing.
    CHECK(!Allows("12ab:34cd,0001:0002", 0x9999, 0x8888));
}

RTSC_TEST(usb_spec_malformed_token_rejects_the_whole_spec) {
    // Any bad token fails closed: the valid entry must NOT still be honoured.
    CHECK(!Allows("12ab:34cd,xyz", 0x12AB, 0x34CD));
    CHECK(!Allows("12ab:34cd,", 0x12AB, 0x34CD));
    CHECK(!Allows("12ab", 0x12AB, 0x0000));
    CHECK(!Allows(":34cd", 0x0000, 0x34CD));
    CHECK(!Allows("12ab:", 0x12AB, 0x0000));
    CHECK(!Allows("12ab:34cd:56", 0x12AB, 0x34CD));
    CHECK(!Allows("12abg:34cd", 0x12AB, 0x34CD));
    CHECK(!Allows("12ab:34cdz", 0x12AB, 0x34CD));
}

RTSC_TEST(usb_spec_vid_pid_out_of_range_is_rejected) {
    // Values above 0xFFFF are not valid USB ids and must fail closed.
    CHECK(!Allows("10000:34cd", 0x12AB, 0x34CD));
    CHECK(!Allows("12ab:10000", 0x12AB, 0x34CD));
    // Boundary values still work.
    CHECK(Allows("ffff:ffff", 0xFFFF, 0xFFFF));
    CHECK(Allows("0:0", 0x0000, 0x0000));
}

int main() { return ::rtsc::test::run_all("rtsc_usb_spec_tests"); }