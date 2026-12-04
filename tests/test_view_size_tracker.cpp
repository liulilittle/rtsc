// View-size tracking for the render loop, and the /multimon case that broke it.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"
#include "view_size_tracker.h"

namespace {
[[maybe_unused]] void SkipTest(const char* test_name, const std::string& why) {
    std::printf("[ SKIP ] %s (%s)\n", test_name, why.c_str());
}
}  // namespace

// The render loop used ONE remembered view size and compared it against every
// window in turn. With one window that is correct. Under /multimon each window
// is a different monitor with a different client size, so the remembered pair
// was overwritten by window 0 and then disagreed with window 1, and on the next
// iteration the other way round: the comparison reported a change on every
// single loop, so the full-source repaint (re-composite and re-upload the whole
// virtual desktop) ran forever at the frame cap even on an idle session. That is
// a permanent CPU burn plus a continuous stream of presents -- the "UI is slow
// and the picture keeps flickering" report.
RTSC_TEST(view_size_tracker_keeps_one_size_per_window) {
    rtsc::gui::ViewSizeTracker tracker;

    // Two monitors of different sizes, as /multimon presents them.
    const int w0 = 1920, h0 = 1080;
    const int w1 = 1280, h1 = 1024;

    // First sight of each window is a change (the frame must be painted).
    CHECK(tracker.Observe(0, w0, h0));
    CHECK(tracker.Observe(1, w1, h1));

    // The steady state is the one that matters: alternating between the windows
    // must NOT keep reporting changes. A single shared pair reports a change on
    // every call here, which is the defect.
    int spurious = 0;
    for (int i = 0; i < 8; ++i) {
        if (tracker.Observe(0, w0, h0)) ++spurious;
        if (tracker.Observe(1, w1, h1)) ++spurious;
    }
    if (spurious != 0) {
        std::printf(
            "      %d of 16 steady-state observations reported a change; each "
            "one repaints the whole virtual desktop\n",
            spurious);
    }
    CHECK_EQ(spurious, 0);

    // Each window keeps its own remembered size.
    CHECK_EQ(tracker.last_width(0), w0);
    CHECK_EQ(tracker.last_height(0), h0);
    CHECK_EQ(tracker.last_width(1), w1);
    CHECK_EQ(tracker.last_height(1), h1);

    // A real resize of one window is still reported, and only for that window.
    CHECK(tracker.Observe(1, 1600, 1200));
    CHECK(!tracker.Observe(0, w0, h0));
    CHECK_EQ(tracker.last_width(1), 1600);

    // A window that was never seen reports -1 rather than a plausible size.
    CHECK_EQ(tracker.last_width(7), -1);
    CHECK_EQ(tracker.last_height(7), -1);
}

// The /multimon rebuild destroys the original window and creates one per
// monitor. Remembered sizes must not survive that: a new window inheriting a
// destroyed window's size would be treated as "unchanged" and never painted.
RTSC_TEST(view_size_tracker_reset_reports_the_rebuilt_windows_as_changed) {
    rtsc::gui::ViewSizeTracker tracker;
    CHECK(tracker.Observe(0, 1920, 1080));
    CHECK(!tracker.Observe(0, 1920, 1080));
    tracker.Reset();
    CHECK_EQ(tracker.window_count(), 0u);
    CHECK(tracker.Observe(0, 1920, 1080));
    CHECK_EQ(tracker.last_width(0), 1920);
}

// The front-end must actually use the per-window tracker, not the shared pair it
// used before: a source-level guard, because the loop lives in the rtsc_gui
// executable that no test target can link.
RTSC_TEST(gui_render_loop_tracks_view_size_per_window) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_render_loop_tracks_view_size_per_window",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("#include \"view_size_tracker.h\"") != std::string::npos);
    CHECK(src.find("rtsc::gui::ViewSizeTracker view_sizes;") !=
          std::string::npos);
    CHECK(src.find("view_sizes.Observe(") != std::string::npos);
    // The rebuild replaces the window set, so the tracker must be reset there.
    const size_t clear = src.find("windows.clear();");
    CHECK(clear != std::string::npos);
    if (clear == std::string::npos) return;
    CHECK(src.find("view_sizes.Reset();", clear) != std::string::npos);
    // And the shared pair must be gone: keeping it would silently restore the
    // per-iteration flip even with the tracker present.
    CHECK(src.find("int last_view_w") == std::string::npos);
    CHECK(src.find("int last_view_h") == std::string::npos);
}
// The documented contract for the viewport_w/viewport_h positional arguments is
// "force the window surface size". A forced size was applied before the session
// came up and then silently replaced by the negotiated desktop size, so the
// documented behaviour never survived a real connection -- and nothing exercised
// it end to end. A forced viewport must win over the granted desktop size; with
// no forced viewport the window follows the desktop, as mstsc does.
RTSC_TEST(forced_viewport_wins_over_the_granted_desktop_size) {
    // Forced: the desktop size must not be adopted, whatever it is.
    CHECK(!rtsc::gui::ShouldAdoptDesktopSize(1280, 720, 3840, 2160));
    CHECK(!rtsc::gui::ShouldAdoptDesktopSize(1280, 720, 1280, 720));
    // Not forced (the optional arguments were omitted): adopt the desktop.
    CHECK(rtsc::gui::ShouldAdoptDesktopSize(0, 0, 3840, 2160));
    // A half-specified viewport cannot describe a size, so it is not a request.
    CHECK(rtsc::gui::ShouldAdoptDesktopSize(1280, 0, 3840, 2160));
    CHECK(rtsc::gui::ShouldAdoptDesktopSize(0, 720, 3840, 2160));
    // A desktop the server never granted is never adopted.
    CHECK(!rtsc::gui::ShouldAdoptDesktopSize(0, 0, 0, 0));
    CHECK(!rtsc::gui::ShouldAdoptDesktopSize(0, 0, 1280, 0));
}

// The zoom presets, fit and the Ctrl+wheel step are window commands, not
// desktop input, so they must run in every window mode. They used to sit inside
// the single-window branch of the input handler: under /multimon the "缩放"
// submenu and the fit toggle did nothing at all, and the unconsumed command fell
// through to the send path where EncodeInput drops it (silently, because a
// kUiCommand is not forwarded).
//
// The loop lives in the rtsc_gui executable that no test target can link, so
// this is a structural guard: the zoom handler must be reached before the
// multi-window branch, and there must be exactly one call site group (a second
// copy inside the else branch would let the two drift).
RTSC_TEST(gui_view_commands_run_in_every_window_mode) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_view_commands_run_in_every_window_mode",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // Anchor on the input dispatch loop, so an unrelated ApplyZoomInput
    // reference elsewhere in the file cannot satisfy this.
    const size_t loop = src.find("while (windows[wi]->PollEvent(ev))");
    CHECK(loop != std::string::npos);
    if (loop == std::string::npos) return;
    const size_t zoom_call = src.find("rtsc::client::ApplyZoomInput(ev, zs)", loop);
    const size_t multi = src.find("if (multi_window) {", loop);
    CHECK(zoom_call != std::string::npos);
    CHECK(multi != std::string::npos);
    if (zoom_call == std::string::npos || multi == std::string::npos) return;
    // Reaching the zoom handler BEFORE the multi-window branch is what makes it
    // mode-independent.
    CHECK(zoom_call < multi);
    // Exactly one handling BLOCK: the consumed branch must not also exist
    // inside the multi-window split. The two call sites above are the Ctrl+wheel
    // and the plain-event arms of one if/else and are expected; a second
    // `set_zoom` is what a duplicated block would bring back.
    const size_t first_set = src.find("client.graphics().set_zoom(zs.zoom)", loop);
    CHECK(first_set != std::string::npos);
    if (first_set == std::string::npos) return;
    CHECK(src.find("client.graphics().set_zoom(zs.zoom)", first_set + 1) ==
          std::string::npos);
}

int main() {
    return rtsc::test::run_all("rtsc_view_size_tracker_tests");
}
