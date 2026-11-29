// Tests for the process-wide multimedia timer resolution (batch547).
//
// The GUI's input-to-screen latency is bounded by how fast its read poll can
// return: RDP input is forwarded from the same loop that waits for server data.
// On Windows a select()/WaitForSingleObject timeout is quantized to the system
// timer tick (15.6 ms at the default 64 Hz), so a 2 ms request actually waits
// 15.6 ms and interactive input visibly lags. Raising the timer resolution to
// 1 ms is what mstsc does; these tests pin the raise/restore contract so it
// cannot silently regress to "restored too early" or "raised twice leaks".
#include "rtsc/util/timer_resolution.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "test_main.h"

namespace {

using rtsc::util::ScopedHighResolutionTimer;
using rtsc::util::TimerResolutionPeriodMs;

RTSC_TEST(timer_resolution_scope_reports_requested_period) {
    ScopedHighResolutionTimer timer(1);
    CHECK_EQ(TimerResolutionPeriodMs(), 1u);
}

RTSC_TEST(timer_resolution_scope_restores_on_destruction) {
    {
        ScopedHighResolutionTimer timer(1);
        CHECK_EQ(TimerResolutionPeriodMs(), 1u);
    }
    // After the scope the process must be back at the default resolution, which
    // is documented as "more than 1 ms" (the platform default is 15.6 ms). A
    // value still equal to 1 would mean the restore was skipped.
    CHECK(TimerResolutionPeriodMs() != 1u);
}

RTSC_TEST(timer_resolution_scope_is_idempotent_for_nested_scopes) {
    // Two GUI windows (or a second session) must not fight over the period: the
    // inner scope's destruction must not drop the resolution while the outer one
    // is still alive.
    ScopedHighResolutionTimer outer(1);
    {
        ScopedHighResolutionTimer inner(1);
        CHECK_EQ(TimerResolutionPeriodMs(), 1u);
    }
    CHECK_EQ(TimerResolutionPeriodMs(), 1u);
}

// batch549: the raise is only useful where a bounded transport wait decides the
// iteration cadence. Every executable that calls Transport::Read must therefore
// hold a 1 ms scope in main(); leaving one out silently reintroduces the
// 15.6 ms stall for that host, which is exactly the half-fix batch547 shipped.
// The benchmark is exempt: it measures the platform as shipped, so altering the
// timer would falsify its numbers.
RTSC_TEST(timer_resolution_every_transport_read_host_raises_it) {
#ifdef RTSC_SOURCE_DIR
    const std::filesystem::path root(RTSC_SOURCE_DIR);
    const char* const hosts[] = {
        "tools/rtsc_gui/main.cpp",
        "tools/rtsc_server/main.cpp",
        "tools/rtsc_connect/main.cpp",
    };
    for (const char* host : hosts) {
        const std::filesystem::path path = root / host;
        std::ifstream in(path, std::ios::binary);
        CHECK(in.is_open());
        if (!in.is_open()) {
            std::printf("  FAIL: cannot open %s\n", path.string().c_str());
            continue;
        }
        std::string text;
        std::string line;
        while (std::getline(in, line)) {
            text += line;
            text.push_back('\n');
        }
        const bool raises =
            text.find("ScopedHighResolutionTimer high_resolution_timer(1)") !=
            std::string::npos;
        CHECK(raises);
        if (!raises) {
            std::printf("  FAIL: %s has no 1 ms timer scope\n", host);
        }
    }
#else
    std::printf("  FAIL: RTSC_SOURCE_DIR not defined; cannot locate hosts\n");
    CHECK(false);
#endif
}

}  // namespace

int main() { return ::rtsc::test::run_all("rtsc_timer_resolution_tests"); }
