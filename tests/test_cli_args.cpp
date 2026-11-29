// CLI argument value parsers (tools/rtsc_gui/cli_args.{h,cpp}). The parsers
// live outside main.cpp (an executable the suite cannot link) so the rejection
// of trailing garbage and out-of-range values is directly testable here.

#include "cli_args.h"

#include <cstdint>

#include "test_framework.h"
#include "test_main.h"

using rtsc::gui::cli::ParseZoom;
using rtsc::gui::cli::ParseBpp;
using rtsc::gui::cli::ParsePort;
using rtsc::gui::cli::ParseTargetPort;
using rtsc::gui::cli::ParseDimensionArg;
using rtsc::gui::cli::ParseNonNegativeLong;
using rtsc::gui::cli::ParseOptionalDim;

RTSC_TEST(cli_parse_zoom_rejects_trailing_garbage_and_non_finite) {
    double out = 0;
    CHECK(ParseZoom("1", &out));
    CHECK(out > 0.99 && out < 1.01);
    CHECK(ParseZoom("0.5", &out));
    CHECK(ParseZoom("5", &out));
    CHECK(!ParseZoom("1.5x", &out));
    CHECK(!ParseZoom("abc", &out));
    CHECK(!ParseZoom("", &out));
    CHECK(!ParseZoom(nullptr, &out));
    CHECK(!ParseZoom("nan", &out));
    CHECK(!ParseZoom("inf", &out));
    CHECK(!ParseZoom("0.4", &out));
    CHECK(!ParseZoom("5.1", &out));
}

RTSC_TEST(cli_parse_bpp_rejects_suffix_and_overflow) {
    int out = 0;
    CHECK(ParseBpp("32", &out));
    CHECK_EQ(out, 32);
    CHECK(ParseBpp("8", &out));
    CHECK(!ParseBpp("32abc", &out));
    CHECK(!ParseBpp("33", &out));
    CHECK(!ParseBpp("-8", &out));
    CHECK(!ParseBpp("", &out));
    CHECK(!ParseBpp(nullptr, &out));
}

RTSC_TEST(cli_parse_port_rejects_suffix_and_out_of_range) {
    uint16_t out = 0;
    CHECK(ParsePort("3389", &out));
    CHECK_EQ(out, 3389);
    CHECK(ParsePort("0", &out));
    CHECK(ParsePort("65535", &out));
    CHECK(!ParsePort("65536", &out));
    CHECK(!ParsePort("3389x", &out));
    CHECK(!ParsePort("abc", &out));
    CHECK(!ParsePort("", &out));
    CHECK(!ParsePort(nullptr, &out));
}

RTSC_TEST(cli_parse_dimension_requires_a_positive_decimal) {
    uint16_t out = 0;
    CHECK(ParseDimensionArg("640", "width", &out));
    CHECK_EQ(out, 640);
    CHECK(ParseDimensionArg("8192", "width", &out));
    CHECK(!ParseDimensionArg("0", "width", &out));
    CHECK(!ParseDimensionArg("10x", "width", &out));
    CHECK(!ParseDimensionArg("", "width", &out));
    CHECK(!ParseDimensionArg(nullptr, "width", &out));
    CHECK(!ParseDimensionArg("65536", "width", &out));
}

RTSC_TEST(cli_parse_non_negative_long_rejects_garbage_and_overflow) {
    long out = 0;
    CHECK(ParseNonNegativeLong("0", "--frames", &out));
    CHECK(ParseNonNegativeLong("999999", "--frames", &out));
    CHECK(!ParseNonNegativeLong("abc", "--frames", &out));
    CHECK(!ParseNonNegativeLong("10x", "--frames", &out));
    CHECK(!ParseNonNegativeLong("-1", "--frames", &out));
    CHECK(!ParseNonNegativeLong("", "--frames", &out));
    CHECK(!ParseNonNegativeLong(nullptr, "--frames", &out));
    CHECK(!ParseNonNegativeLong("2147483648", "--frames", &out));
    CHECK(!ParseNonNegativeLong("99999999999", "--frames", &out));
}

RTSC_TEST(cli_parse_optional_dim_accepts_zero_and_rejects_suffixes) {
    uint16_t out = 0;
    CHECK(ParseOptionalDim("0", "fit", &out));
    CHECK_EQ(out, 0);
    CHECK(ParseOptionalDim("65535", "fit", &out));
    CHECK(ParseOptionalDim("1024", "fit", &out));
    CHECK(!ParseOptionalDim("", "fit", &out));
    CHECK(!ParseOptionalDim("10x", "fit", &out));
    CHECK(!ParseOptionalDim("65536", "fit", &out));
    CHECK(!ParseOptionalDim(nullptr, "fit", &out));
}

RTSC_TEST(cli_parse_dimension_enforces_the_protocol_desktop_range) {
    // Batch894: --width/--height feed DISPLAYCONTROL_MONITOR_LAYOUT, whose
    // spec range is 200..8192 ([MS-RDPEDISP] 2.2.2.2.1, display_control.h:50).
    // The CLI accepted 1..65535, so `--width 100 --disp` started fine and then
    // failed silently inside MakePrimaryMonitorFromViewport. Reject the value
    // at the boundary of the boundary that actually applies.
    uint16_t out = 0;
    CHECK(ParseDimensionArg("200", "width", &out));
    CHECK(ParseDimensionArg("8192", "width", &out));
    CHECK(ParseDimensionArg("1024", "width", &out));
    CHECK(!ParseDimensionArg("199", "width", &out));
    CHECK(!ParseDimensionArg("8193", "width", &out));
    CHECK(!ParseDimensionArg("100", "width", &out));
    // ParseOptionalDim stays a 0..65535 switch parser (--multimon etc.).
    CHECK(ParseOptionalDim("1", "multimon", &out));
    CHECK(ParseOptionalDim("0", "multimon", &out));
}

RTSC_TEST(cli_port_parser_distinguishes_unset_from_explicit_zero) {
    // Batch895: ParsePort is shared by two different semantics.
    //   * --ui-debug-port: 0 is meaningful ("let the OS pick an ephemeral
    //     port", ui_debug_server.h:67), so it must stay accepted.
    //   * the RDP target port: 0 is not a port. It was nonetheless accepted
    //     and then collapsed onto "not given" by ResolveEndpoint
    //     (mstsc_args.cpp: "explicit_port != 0 ? explicit_port : 3389"), so
    //     `--port 0` silently connected to 3389 -- the opposite of what the
    //     operator typed.
    // The target-port entry point must reject 0 while the debug-port one keeps
    // it, so the two callers cannot be confused any more.
    uint16_t out = 0;
    CHECK(ParsePort("0", &out));  // ephemeral-port semantics preserved
    CHECK(ParseTargetPort("3389", &out));
    CHECK(!ParseTargetPort("0", &out));
    CHECK(!ParseTargetPort("65536", &out));
    CHECK(!ParseTargetPort("abc", &out));
    CHECK(ParseTargetPort("1", &out));
    CHECK(ParseTargetPort("65535", &out));
}

int main() { return ::rtsc::test::run_all("rtsc_cli_args_tests"); }