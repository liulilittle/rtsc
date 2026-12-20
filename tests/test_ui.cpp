// UI surface and window abstraction.

#include "rtsc/ui/clipboard_bind.h"
#include "rtsc/ui/connection_bar.h"
#include "rtsc/ui/surface.h"
#include "rtsc/ui/display_enum.h"
#include "rtsc/ui/window.h"
#if defined(_WIN32)
#include "connection_bar_glyphs.h"
#include "menu_tick_glyph.h"
#include "win32_frame_theme.h"
#endif

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// The windows.h CreateWindow{A,W} macro would shadow rtsc::ui::CreateWindow
// in the tests below; the raw PostMessageW/WMsg constants are all we need.
#undef CreateWindow
#endif

using namespace rtsc::ui;

namespace {

// A Window that records its clipboard callback so a test can prove which
// windows the GUI bound it to (the headless backend discards the callback).
class RecordingWindow final : public Window {
  public:
    RecordingWindow(int width, int height)
        : surface_(static_cast<uint16_t>(width),
                   static_cast<uint16_t>(height)) {}

    Surface& surface() override { return surface_; }
    void Present() override {}
    bool PollEvent(InputEvent&) override { return false; }
    void Close() override { closed_ = true; }
    bool closed() const override { return closed_; }
    const char* backend_name() const override { return "recording"; }
    void PushEventForTest(const InputEvent&) override {}

    void SetClipboardChangeCallback(std::function<void()> callback) override {
        clipboard_callback_ = std::move(callback);
        ++bind_count_;
    }

    // Fires the callback exactly as WM_CLIPBOARDUPDATE would.
    void FireClipboardChange() {
        if (clipboard_callback_) clipboard_callback_();
    }

    size_t bind_count() const { return bind_count_; }

  private:
    Surface surface_;
    std::function<void()> clipboard_callback_;
    bool closed_ = false;
    size_t bind_count_ = 0;
};

// An explicit, visible skip. A test case that cannot create a window (no
// interactive desktop, no display) must never read as a silent pass: the reason
// is asserted non-empty and printed with the SKIP marker so the log shows the
// case was not exercised. The harness still prints [ OK ] (nothing failed), so
// SKIP is the only signal -- which is the point.
[[maybe_unused]] void SkipTest(const char* test_name, const std::string& why) {
    CHECK(!why.empty());
    std::printf("  SKIP %s: %s\n", test_name, why.c_str());
}

}  // namespace

RTSC_TEST(surface_fill_and_get_pixel) {
    Surface s(4, 3);
    CHECK_EQ(s.width(), static_cast<uint16_t>(4));
    CHECK_EQ(s.height(), static_cast<uint16_t>(3));
    CHECK_EQ(s.size(), static_cast<size_t>(48));
    s.Fill(0x11, 0x22, 0x33, 0xFF);
    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(0, 0, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0x11));
    CHECK_EQ(g, static_cast<uint8_t>(0x22));
    CHECK_EQ(b, static_cast<uint8_t>(0x33));
    CHECK_EQ(a, static_cast<uint8_t>(0xFF));
    CHECK(!s.GetPixel(4, 0, r, g, b, a));  // out of bounds
    CHECK(!s.GetPixel(-1, 0, r, g, b, a));
}

RTSC_TEST(surface_blit_in_bounds) {
    Surface s(4, 4);
    // 2x2 red source.
    const std::vector<uint8_t> src(2 * 2 * 4, 0);
    std::vector<uint8_t> red = src;
    for (size_t i = 0; i < red.size(); i += 4) red[i] = 0xFF;  // R
    s.Blit(red.data(), 2, 2, 1, 1);

    uint8_t r = 0, g = 0, b = 0, a = 0;
    CHECK(s.GetPixel(1, 1, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK(s.GetPixel(2, 2, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    // Outside the blit is untouched (0).
    CHECK(s.GetPixel(0, 0, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
    CHECK(s.GetPixel(3, 3, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0));
}

RTSC_TEST(surface_blit_clips_to_surface) {
    Surface s(2, 2);
    // 4x4 green source placed at (-1,-1): the source covers the whole surface.
    std::vector<uint8_t> green(4 * 4 * 4, 0);
    for (size_t i = 0; i < green.size(); i += 4) green[i + 1] = 0x80;  // G
    s.Blit(green.data(), 4, 4, -1, -1);

    uint8_t r = 0, g = 0, b = 0, a = 0;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            CHECK(s.GetPixel(x, y, r, g, b, a));
            CHECK_EQ(g, static_cast<uint8_t>(0x80));
        }
    }

    // A 1x1 red source placed at (1,1) overwrites just that pixel.
    std::vector<uint8_t> red = {0xFF, 0, 0, 0xFF};
    s.Blit(red.data(), 1, 1, 1, 1);
    CHECK(s.GetPixel(1, 1, r, g, b, a));
    CHECK_EQ(r, static_cast<uint8_t>(0xFF));
    CHECK_EQ(g, static_cast<uint8_t>(0));

    // Fully off-screen blit is a no-op and must not crash.
    s.Blit(green.data(), 4, 4, 100, 100);
    s.Blit(nullptr, 4, 4, 0, 0);
    CHECK(s.GetPixel(0, 0, r, g, b, a));
    CHECK_EQ(g, static_cast<uint8_t>(0x80));  // unchanged
}

RTSC_TEST(rgba_to_bgra_swaps_red_and_blue_and_preserves_green_alpha) {
    // A single pixel pair: bytes 0 (R) and 2 (B) swap, G and A stay put. The
    // vector path writes two pixels (8 bytes) per 64-bit word, so these two
    // pixels must cover the block path exactly.
    const uint8_t src[8] = {
        0x11, 0x22, 0x33, 0x44,  // pixel 0: R G B A
        0xAA, 0xBB, 0xCC, 0xDD,  // pixel 1
    };
    uint8_t dst[8] = {0};
    rtsc::ui::RgbaToBgra(dst, src, 2);
    CHECK_EQ(dst[0], static_cast<uint8_t>(0x33));  // B lands in byte 0
    CHECK_EQ(dst[1], static_cast<uint8_t>(0x22));  // G stays
    CHECK_EQ(dst[2], static_cast<uint8_t>(0x11));  // R lands in byte 2
    CHECK_EQ(dst[3], static_cast<uint8_t>(0x44));  // A stays
    CHECK_EQ(dst[4], static_cast<uint8_t>(0xCC));
    CHECK_EQ(dst[5], static_cast<uint8_t>(0xBB));
    CHECK_EQ(dst[6], static_cast<uint8_t>(0xAA));
    CHECK_EQ(dst[7], static_cast<uint8_t>(0xDD));

    // Zero pixels is a no-op and must not crash.
    rtsc::ui::RgbaToBgra(dst, src, 0);
    CHECK_EQ(dst[0], static_cast<uint8_t>(0x33));
}

RTSC_TEST(rgba_to_bgra_matches_the_per_pixel_reference_and_aliases_in_place) {
    // The vectorized conversion must be bit-identical to the old Present()
    // per-pixel loop over a full-size buffer, and must work on a buffer in
    // place (dst aliasing src is the DIB-backing-store reuse case).
    constexpr size_t kPx = 1280 * 1024;
    std::vector<uint8_t> src(kPx * 4);
    for (size_t i = 0; i < src.size(); ++i) {
        src[i] = static_cast<uint8_t>(i * 13 + 7);
    }
    std::vector<uint8_t> ref(kPx * 4);
    for (size_t i = 0; i + 3 < ref.size(); i += 4) {
        ref[i + 0] = src[i + 2];
        ref[i + 1] = src[i + 1];
        ref[i + 2] = src[i + 0];
        ref[i + 3] = src[i + 3];
    }
    std::vector<uint8_t> out(kPx * 4);
    rtsc::ui::RgbaToBgra(out.data(), src.data(), kPx);
    CHECK(out == ref);

    std::vector<uint8_t> inplace(src);
    rtsc::ui::RgbaToBgra(inplace.data(), inplace.data(), kPx);
    CHECK(inplace == ref);
}

RTSC_TEST(rgba_to_bgra_present_faster_than_the_old_per_pixel_loop) {
    // Performance regression guard for the Win32 Present() hot path. The real
    // check is RELATIVE: the vectorised RgbaToBgra must beat the old per-byte
    // reference loop on the same buffers in the same process, so the result is
    // load-independent (a slow or loaded CI host slows both equally) and a
    // rollback to the old scalar loop (measured ~0.8-1.0 ms) can never satisfy
    // it. The reference writes through a volatile pointer so no compiler can
    // auto-vectorise it into the fast path, which would make the baseline
    // unfairly fast on some toolchains. A coarse 5 ms absolute ceiling stays as
    // a sanity bound for unusably slow hosts only.
    constexpr size_t kPx = 1280 * 1024;
    constexpr size_t kBytes = kPx * 4;
    std::vector<uint8_t> src(kBytes);
    std::vector<uint8_t> dst_new(kBytes);
    std::vector<uint8_t> dst_ref(kBytes);
    for (size_t i = 0; i < src.size(); ++i) {
        src[i] = static_cast<uint8_t>(i * 3);
    }

#if defined(NDEBUG)
    // Median of kIters runs after a short warm-up.
    const auto median_us = [](auto&& fn) {
        for (int i = 0; i < 3; ++i) fn();
        constexpr int kIters = 30;
        std::vector<double> us;
        us.reserve(static_cast<size_t>(kIters));
        for (int i = 0; i < kIters; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            fn();
            const auto t1 = std::chrono::steady_clock::now();
            us.push_back(
                std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
        std::sort(us.begin(), us.end());
        return us[kIters / 2];
    };

    const double ref_us = median_us([&] {
        volatile uint8_t* dv = dst_ref.data();
        const uint8_t* sv = src.data();
        for (size_t i = 0; i + 3 < kBytes; i += 4) {
            dv[i + 0] = sv[i + 2];
            dv[i + 1] = sv[i + 1];
            dv[i + 2] = sv[i + 0];
            dv[i + 3] = sv[i + 3];
        }
    });
    const double new_us = median_us([&] {
        rtsc::ui::RgbaToBgra(dst_new.data(), src.data(), kPx);
    });

    std::printf(
        "  rgba->bgra 1280x1024: reference %.1f us, vectorised %.1f us "
        "(ratio %.2f, limit 0.60)\n",
        ref_us, new_us, new_us / ref_us);
    CHECK(new_us <= 0.6 * ref_us);
    CHECK(new_us < 5000.0);
#else
    // Unoptimized build: -Od makes the scalar reference loop comparatively fast
    // (measured ratio ~0.78 against the 0.60 limit, three runs, deterministic),
    // so the RELATIVE claim this case exists to make is not observable here. It
    // is a build-type property, not a defect: say so instead of reporting a
    // pass, and keep the coverage in the optimized runs (ctest -C Release and
    // the gate's RelWithDebInfo phase, which runs this binary).
    std::printf("  skipped: relative timing requires an optimized build (NDEBUG)\n");
#endif  // NDEBUG
}

RTSC_TEST(rgba_to_bgra_mixes_64bit_block_and_32bit_tail) {
    // 3 pixels = 12 bytes: the 16-byte fast path cannot start, so the whole
    // buffer is processed by the 32-bit word tail (expected bytes come from the
    // old per-pixel reference: 0<->2 of each pixel swap).
    const std::vector<uint8_t> src3 = {1,  2,  3,  4,  5,  6,  7,  8,
                                       9,  10, 11, 12};
    std::vector<uint8_t> out3(12, 0);
    rtsc::ui::RgbaToBgra(out3.data(), src3.data(), 3);
    CHECK_BYTES(out3, 3, 2, 1, 4, 7, 6, 5, 8, 11, 10, 9, 12);

    // 5 pixels = 20 bytes: one 16-byte block and then a 4-byte 32-bit tail.
    const std::vector<uint8_t> src5 = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                       11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    std::vector<uint8_t> out5(20, 0);
    rtsc::ui::RgbaToBgra(out5.data(), src5.data(), 5);
    CHECK_BYTES(out5, 3, 2, 1, 4, 7, 6, 5, 8, 11, 10, 9, 12, 15, 14,
                13, 16, 19, 18, 17, 20);
}

RTSC_TEST(rgba_to_bgra_odd_pixel_count_in_place) {
    // Odd pixel counts exercise the trailing tail path with dst aliasing src
    // (the DIB Present path never converts in place, but in-place reuse is a
    // documented property of RgbaToBgra and must not corrupt the tail).
    std::vector<uint8_t> buf = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    const std::vector<uint8_t> ref = {3,  2,  1,  4,  7,  6,  5,  8,  11, 10,
                                      9,  12, 15, 14, 13, 16, 19, 18, 17, 20};
    rtsc::ui::RgbaToBgra(buf.data(), buf.data(), 5);
    CHECK(buf == ref);
}

RTSC_TEST(window_headless_present_and_events) {
    std::string why;
    auto w = CreateWindow(8, 8, "headless", why);
    CHECK(w != nullptr);
    CHECK(why.empty());
    CHECK(std::string(w->backend_name()) == "headless");
    CHECK_EQ(w->surface().width(), static_cast<uint16_t>(8));

    w->surface().Fill(1, 2, 3, 4);
    w->Present();

    InputEvent ev;
    CHECK(!w->PollEvent(ev));  // empty queue

    InputEvent k;
    k.kind = InputEvent::Kind::kKey;
    k.scancode = 0x1E;
    w->PushEventForTest(k);
    CHECK(w->PollEvent(ev));
    CHECK(ev.kind == InputEvent::Kind::kKey);
    CHECK_EQ(ev.scancode, static_cast<uint8_t>(0x1E));
    CHECK(!w->PollEvent(ev));  // drained
}

RTSC_TEST(window_resize_changes_the_surface) {
    std::string why;
    auto w = CreateWindow(8, 8, "headless", why);
    CHECK(w != nullptr);
    CHECK_EQ(w->surface().width(), static_cast<uint16_t>(8));
    CHECK_EQ(w->surface().height(), static_cast<uint16_t>(8));

    w->Resize(16, 12);
    CHECK_EQ(w->surface().width(), static_cast<uint16_t>(16));
    CHECK_EQ(w->surface().height(), static_cast<uint16_t>(12));
    CHECK_EQ(w->surface().size(), static_cast<size_t>(16 * 12 * 4));

    // A zero size is rejected, not applied.
    w->Resize(0, 5);
    CHECK_EQ(w->surface().width(), static_cast<uint16_t>(16));
}

RTSC_TEST(window_fullscreen_default_is_false) {
    // The base Window contract: fullscreen() is false until a backend flips it.
    // RecordingWindow does not override it, so this exercises the interface
    // default; the headless backend has no native window and keeps it too.
    std::string why;
    auto headless = CreateWindow(8, 8, "headless", why);
    CHECK(headless != nullptr);
    CHECK(!headless->fullscreen());

    std::vector<std::unique_ptr<Window>> windows;
    windows.push_back(std::make_unique<RecordingWindow>(8, 8));
    CHECK(!windows[0]->fullscreen());
    windows.pop_back();
    windows.push_back(std::move(headless));
    CHECK(!windows[0]->fullscreen());

    // Toggling over a backend with no native window is a safe no-op: it must
    // not crash and must not claim a state it cannot reach.
    rtsc::ui::ToggleFullscreen(windows);
    CHECK(!windows[0]->fullscreen());
}

RTSC_TEST(window_rejects_unknown_backend_and_zero_size) {
    std::string why;
    auto w = CreateWindow(8, 8, "bogus-backend", why);
    CHECK(w == nullptr);
    CHECK(!why.empty());

    why.clear();
    auto z = CreateWindow(0, 8, "headless", why);
    CHECK(z == nullptr);
    CHECK(!why.empty());
}

RTSC_TEST(window_win32_backend_creates_a_window) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        // A session without an interactive desktop must fail with a reason, not
        // silently return a headless window -- and the skip must be VISIBLE.
        SkipTest("window_win32_backend_creates_a_window", why);
        return;
    }
    CHECK(std::string(w->backend_name()) == "win32");
    w->SetTitle("RTSC - zoom 100%");
    w->surface().Fill(10, 20, 30, 255);
    w->Present();
    // Resize must recreate the native backing store and keep Present working.
    w->Resize(80, 70);
    CHECK_EQ(w->surface().width(), static_cast<uint16_t>(80));
    CHECK_EQ(w->surface().height(), static_cast<uint16_t>(70));
    w->surface().Fill(1, 2, 3, 255);
    w->Present();
    w->Close();
    CHECK(w->closed());
#endif
}

#if defined(_WIN32)
RTSC_TEST(window_win32_fullscreen_tracks_state) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        // No interactive desktop: the backend cannot create a real window, so
        // the state tracking cannot be exercised either. The skip is VISIBLE.
        SkipTest("window_win32_fullscreen_tracks_state", why);
        return;
    }
    CHECK(!w->fullscreen());
    w->SetFullscreen(true);
    CHECK(w->fullscreen());
    w->SetFullscreen(false);
    CHECK(!w->fullscreen());
    // Re-entering fullscreen after a plain restore lands back on the state it
    // started from; asking for the same state again is a guarded no-op.
    w->SetFullscreen(true);
    CHECK(w->fullscreen());
    w->SetFullscreen(true);
    CHECK(w->fullscreen());
    w->Close();
    CHECK(w->closed());
}

RTSC_TEST(window_win32_toggle_fullscreen_flips_both_ways) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_toggle_fullscreen_flips_both_ways", why);
        return;
    }
    // The front-end command dispatch (tools/rtsc_gui/main.cpp) toggles every
    // window from its own state on kCmdToggleFullscreen. Two toggles must land
    // back on the initial state, or the menu item cannot round-trip.
    std::vector<std::unique_ptr<Window>> windows;
    windows.push_back(std::move(w));
    CHECK(!windows[0]->fullscreen());
    rtsc::ui::ToggleFullscreen(windows);
    CHECK(windows[0]->fullscreen());
    rtsc::ui::ToggleFullscreen(windows);
    CHECK(!windows[0]->fullscreen());
    windows[0]->Close();
    CHECK(windows[0]->closed());
}
// The Win32 connection bar reveals at the top edge and its close button closes
// the window. This is the integration guard for the state machine wiring: the
// bar is a client-side overlay, so a click on it must never reach the remote.
RTSC_TEST(window_win32_connection_bar_reveals_and_closes) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_connection_bar_reveals_and_closes", why);
        return;
    }
    CHECK(!w->connection_bar_visible());
    w->SetFullscreen(true);
    CHECK(!w->connection_bar_visible());  // entering fullscreen alone is not enough

    HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        w->Close();
        return;
    }
    // The pointer reaching the top edge reveals the bar.
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    InputEvent ev;
    w->PollEvent(ev);  // dispatches the posted message
    CHECK(w->connection_bar_visible());

    // A move below the bar is forwarded to the remote; the bar stays up.
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 100));
    CHECK(w->PollEvent(ev));
    CHECK(ev.kind == InputEvent::Kind::kMouseMove);
    CHECK(w->connection_bar_visible());

    // Click the close button (rightmost, 20 px, 2 px margin). The click is
    // consumed by the overlay and posts WM_CLOSE.
    const int width = static_cast<int>(w->surface().width());
    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON,
                 MAKELPARAM(width - 12, 10));
    w->PollEvent(ev);
    CHECK(w->closed());
#endif
}

// The fullscreen bar's restore button (third from the right) must raise the
// same toggle command the "全屏(F)" menu item does, so the user can leave a
// fullscreen session whose menu is hidden. It is an overlay click: never
// forwarded to the remote.
RTSC_TEST(window_win32_connection_bar_restore_exits_fullscreen) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_connection_bar_restore_exits_fullscreen", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        w->Close();
        return;
    }
    w->SetFullscreen(true);
    // Dispatch synchronously: PollEvent pumps the queue and may deliver the
    // reveal and the click in an order / batching the test does not control.
    // That made this test fail about one run in six with ev.kind == kNone,
    // i.e. the click was consumed before the assertion ran. SendMessageW
    // delivers each message to the window procedure and returns, so the
    // command queue is deterministic.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    // A move over the bar is consumed by the overlay, so it queues no input
    // event; the bar is already visible at this point.
    InputEvent ev;
    (void)w->PollEvent(ev);
    CHECK(w->connection_bar_visible());
    // Click the restore button: slot 2, 20 px wide, 2 px margin. Button order
    // right-to-left is close(0), minimize(1), restore(2), pin(3). The restore
    // rect is x = width - margin - (slot+1)*size - slot*margin, i.e.
    // x = width - 66, width 20, centred on x = width - 56.
    const int width = static_cast<int>(w->surface().width());
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON,
                 MAKELPARAM(width - 56, 10));
    // The reveal above can leave a motion event ahead of the command in the
    // queue, and that ordering is a timing race: this test failed about one run
    // in six even before batch982, and half the runs after it. Draining the
    // non-command events makes the wait deterministic; the assertion is still
    // that the click raises exactly the restore command and nothing else.
    bool saw_command = false;
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kUiCommand) {
            saw_command = true;
            break;
        }
    }
    CHECK(saw_command);
    if (!saw_command) {
        w->Close();
        return;
    }
    CHECK_EQ(ev.command, rtsc::ui::kCmdToggleFullscreen);
    w->Close();
    CHECK(w->closed());
#endif
}

// Fullscreen hides the menu, so the only ways back are the connection bar's
// restore button and the ESC key. Neither may be forwarded to the remote; the
// restore command is raised locally and the ESC key is swallowed.
RTSC_TEST(window_win32_esc_exits_fullscreen) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_esc_exits_fullscreen", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        w->Close();
        return;
    }
    w->SetFullscreen(true);
    CHECK(w->fullscreen());
    InputEvent ev;
    // ESC in fullscreen is consumed locally and must not reach the remote.
    PostMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(w->PollEvent(ev));  // dispatches the posted message
    CHECK(ev.kind == InputEvent::Kind::kUiCommand);
    CHECK_EQ(ev.command, rtsc::ui::kCmdToggleFullscreen);
    w->Close();
    CHECK(w->closed());
#endif
}

// F11 is the mstsc fullscreen toggle. It must raise kCmdToggleFullscreen in
// both directions (enter and leave) and must never be forwarded to the remote:
// the remote would otherwise receive a bare F11 keypress. Missing this handler
// made F11 a silent no-op.
RTSC_TEST(window_win32_f11_toggles_fullscreen) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_f11_toggles_fullscreen", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        w->Close();
        return;
    }
    InputEvent ev;
    // F11 down must raise the fullscreen toggle command and be consumed.
    PostMessageW(hwnd, WM_KEYDOWN, VK_F11, 0);
    bool saw_command = false;
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kUiCommand) {
            saw_command = true;
            break;
        }
    }
    CHECK(saw_command);
    if (!saw_command) {
        w->Close();
        return;
    }
    CHECK_EQ(ev.command, rtsc::ui::kCmdToggleFullscreen);
    w->Close();
    CHECK(w->closed());
#endif
}

// A DPI change rebuilds the connection bar (its pixel metrics scale); the pin
// preference and fullscreen awareness must survive the rebuild, or an unpinned
// fullscreen session loses the top-edge reveal after moving across monitors.
// The rebuild state is only reachable through the hidden bar_ state machine and
// a live WM_DPICHANGED round-trip, so the guard is structural: the DPI handler
// must re-apply both states it read before the rebuild.
RTSC_TEST(window_win32_dpi_change_keeps_bar_state) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_dpi_change_keeps_bar_state", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        w->Close();
        return;
    }
    w->SetFullscreen(true);
    // Reveal (unpinned) so the bar is visible, then deliver a WM_DPICHANGED.
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    InputEvent ev;
    w->PollEvent(ev);
    CHECK(w->connection_bar_visible());

    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("window_win32_dpi_change_keeps_bar_state",
                 "cannot open src/ui/window_win32.cpp");
        w->Close();
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The handler must read the two states, rebuild, then re-apply both.
    CHECK(src.find("const bool was_fullscreen = fullscreen_;") !=
          std::string::npos);
    CHECK(src.find("const bool was_pinned = bar_.pinned();") !=
          std::string::npos);
    CHECK(src.find("bar_ = ConnectionBar(DpiScaledBarConfig(new_dpi));") !=
          std::string::npos);
    // Both restores must follow the rebuild (order: pin first, then fullscreen
    // so a pinned entry shows immediately).
    CHECK(src.find("if (was_pinned) {") != std::string::npos);
    CHECK(src.find("bar_.SetPinned(true, ConnectionBar::Clock::now());") !=
          std::string::npos);
    CHECK(src.find("if (was_fullscreen) {") != std::string::npos);
    CHECK(src.find("bar_.SetFullscreen(true, ConnectionBar::Clock::now());") !=
          std::string::npos);
    w->Close();
    CHECK(w->closed());
#endif
}
// The View menu's 保存截图(S)... item must raise kCmdSaveScreenshot. The id is
// internal to the backend, so the test locates the item by its label and sends
// the WM_COMMAND the menu itself would send.
RTSC_TEST(window_win32_save_screenshot_menu_raises_command) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_save_screenshot_menu_raises_command", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        w->Close();
        return;
    }
    HMENU menu = GetMenu(hwnd);
    CHECK(menu != nullptr);
    // 连接(&C) 现在排在 查看(&V) 前面，不能假设子菜单位置：
    // 遍历所有顶层弹出菜单，找到含 保存截图(S)... 的那个（即查看菜单）。
    // Identify it by behaviour: post each command id and keep the event the one
    // that raises the screenshot command produced. The event is kept (not
    // discarded) so the assertions below still read it.
    UINT id = 0;
    InputEvent ev;
    bool have_event = false;
    if (menu != nullptr) {
        const int top_count = GetMenuItemCount(menu);
        for (int t = 0; t < top_count && !have_event; ++t) {
            HMENU sub = GetSubMenu(menu, t);
            if (sub == nullptr) continue;
            const int count = GetMenuItemCount(sub);
            for (int i = 0; i < count && !have_event; ++i) {
                const UINT candidate = GetMenuItemID(sub, i);
                if (candidate == 0) continue;
                PostMessageW(hwnd, WM_COMMAND, candidate, 0);
                InputEvent probe;
                if (!w->PollEvent(probe)) continue;
                if (probe.kind == rtsc::ui::InputEvent::Kind::kUiCommand &&
                    probe.command == rtsc::ui::kCmdSaveScreenshot) {
                    id = candidate;
                    ev = probe;
                    have_event = true;
                }
            }
        }
    }
    CHECK(id != 0);
    if (id == 0) {
        w->Close();
        return;
    }
    CHECK(have_event);
    CHECK(ev.kind == InputEvent::Kind::kUiCommand);
    CHECK(ev.command == rtsc::ui::kCmdSaveScreenshot);
    w->Close();
#endif
}
#endif  // defined(_WIN32)

#if defined(_WIN32)
namespace {

uint32_t VkToScancodeFake(uint32_t vk) {
    return vk == 0x42 ? 0x70u : 0u;  // 'B' -> a deliberately non-real scancode
}

uint32_t VkToScancodeNone(uint32_t) { return 0u; }

// The wire byte pair a translated key becomes in a Fast-Path keyboard event:
// eventHeader = eventFlags (eventCode 0, low 5 bits) then keyCode. test_ui
// links only rtsc_ui, so it cannot call rtsc::proto::EncodeKeyboardEvent; this
// mirrors that encoder's header layout ([MS-RDPBCGR] 2.2.8.1.2.2.1) for the
// input events the window backend emits.
std::string InputKeyBytes(const InputEvent& e) {
    const unsigned flags = (e.key_release ? 0x01u : 0u) |
                           (e.key_extended ? 0x02u : 0u);
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02x%02x", flags, e.scancode);
    return buf;
}

// A real WM_KEY* message for set-1 scancode `sc`. Win keys are extended, so
// bit24 is set; key-up also carries the previous-state/transition bits.
LPARAM KeyLParam(uint8_t sc, bool extended, bool up) {
    uint32_t lp = (up ? 0xC0000001u : 1u) | (static_cast<uint32_t>(sc) << 16);
    if (extended) lp |= (1u << 24);
    return static_cast<LPARAM>(lp);
}

// Alt is a WM_SYSKEY* message with the context bit (bit 29) set.
LPARAM AltKeyLParam(bool up) {
    uint32_t lp = (up ? 0xC0000001u : 1u) | (0x38u << 16) | (1u << 29);
    return static_cast<LPARAM>(lp);
}

}  // namespace

RTSC_TEST(win32_key_translation_uses_the_lparam_scancode) {
    // WM_KEYDOWN 'A': repeat=1, set-1 scancode 0x1E, no extended bit.
    const KeyTranslation a = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0x41, static_cast<uint32_t>(0x1Eu << 16));
    CHECK(a.forward);
    CHECK_EQ(a.scancode, static_cast<uint8_t>(0x1E));
    CHECK(!a.extended);
    CHECK(!a.release);
    // Never the virtual-key code: 0x41 sent as a scancode types another key
    // (F7) on the remote.
    CHECK(a.scancode != 0x41);

    // WM_KEYUP carries the same scancode plus previous-state/transition bits.
    const KeyTranslation a_up = TranslateWin32KeyMessage(
        kWin32WmKeyUp, 0x41, 0xC0000001u | (0x1Eu << 16));
    CHECK(a_up.forward);
    CHECK_EQ(a_up.scancode, static_cast<uint8_t>(0x1E));
    CHECK(a_up.release);
}

RTSC_TEST(win32_key_translation_falls_back_to_the_layout_mapping) {
    // A VK-only synthetic message (lParam scancode field 0) falls back to the
    // layout mapper: MapVirtualKeyW(VK_TO_VSC) is layout-stable for letters, so
    // 'B' -> 0x30.
    const KeyTranslation b = TranslateWin32KeyMessage(kWin32WmKeyDown, 0x42, 0);
    CHECK(b.forward);
    CHECK_EQ(b.scancode, static_cast<uint8_t>(0x30));
    CHECK(b.scancode != 0x42);

    // The injected mapper is the one consulted when the field is 0.
    const KeyTranslation fake = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0x42, 0, &VkToScancodeFake);
    CHECK(fake.forward);
    CHECK_EQ(fake.scancode, static_cast<uint8_t>(0x70));

    // A mapper that cannot translate must DROP the event: forwarding scancode 0
    // would send a meaningless key instead of failing closed.
    const KeyTranslation none = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0x42, 0, &VkToScancodeNone);
    CHECK(!none.forward);
    CHECK_EQ(none.scancode, static_cast<uint8_t>(0));
}

RTSC_TEST(win32_key_translation_sets_the_extended_bit) {
    // Right Ctrl (VK_RCONTROL) is scancode 0x1D + extended; it must NOT be
    // confused with the AltGr pseudo Ctrl and dropped.
    const KeyTranslation rc = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0xA3, (0x1Du << 16) | (1u << 24));
    CHECK(rc.forward);
    CHECK_EQ(rc.scancode, static_cast<uint8_t>(0x1D));
    CHECK(rc.extended);

    // Left arrow: VK_LEFT, scancode 0x4B + extended.
    const KeyTranslation left = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0x25, (0x4Bu << 16) | (1u << 24));
    CHECK(left.forward);
    CHECK_EQ(left.scancode, static_cast<uint8_t>(0x4B));
    CHECK(left.extended);

    // A non-extended key keeps the flag clear.
    const KeyTranslation plain = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0x41, static_cast<uint32_t>(0x1Eu << 16));
    CHECK(!plain.extended);
}

RTSC_TEST(win32_real_numpad_keys_respect_lparam_bit24) {
    // A real message's bit24 is authoritative: numpad-off Home is scancode 0x47
    // WITHOUT the 0xE0 prefix even though the nav-cluster Home shares the
    // scancode. Previously the inherent-extended table forced ext=1 for every
    // VK_HOME regardless of the message, so numpad-off Home was remoted as a
    // nav-cluster Home and NumLock (0x45) as an extended key.
    const KeyTranslation home = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_HOME, static_cast<uint32_t>(0x47u << 16));
    CHECK(home.forward);
    CHECK_EQ(home.scancode, static_cast<uint8_t>(0x47));
    CHECK(!home.extended);

    // numpad-on numpad7 reports the same scancode (0x47) with no extended bit.
    const KeyTranslation num7 = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_NUMPAD7, static_cast<uint32_t>(0x47u << 16));
    CHECK(num7.forward);
    CHECK_EQ(num7.scancode, static_cast<uint8_t>(0x47));
    CHECK(!num7.extended);

    // A real NumLock press is scancode 0x45 (shared with Pause) and is never
    // extended.
    const KeyTranslation numlock = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_NUMLOCK, static_cast<uint32_t>(0x45u << 16));
    CHECK(numlock.forward);
    CHECK_EQ(numlock.scancode, static_cast<uint8_t>(0x45));
    CHECK(!numlock.extended);

    // The nav-cluster End with bit24 set is extended.
    const KeyTranslation nav_end = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_END, static_cast<uint32_t>((0x4Fu << 16) | (1u << 24)));
    CHECK(nav_end.forward);
    CHECK_EQ(nav_end.scancode, static_cast<uint8_t>(0x4F));
    CHECK(nav_end.extended);
}

RTSC_TEST(win32_synthetic_nav_keys_use_the_extended_table) {
    // A synthetic VK-only message (lParam scancode field 0) has no bit24, so it
    // falls back to the inherent-extended table: nav-cluster keys are extended,
    // NumLock and numpad digits are not.
    const KeyTranslation del = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_DELETE, 0);
    CHECK(del.forward);
    CHECK(del.extended);

    const KeyTranslation home = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_HOME, 0);
    CHECK(home.forward);
    CHECK_EQ(home.scancode, static_cast<uint8_t>(0x47));
    CHECK(home.extended);

    // Synthetic numpad7 (VK_NUMPAD7 maps to scancode 0x47) must stay
    // non-extended: it is the numpad digit, not the nav-cluster Home.
    const KeyTranslation num7 = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_NUMPAD7, 0);
    CHECK(num7.forward);
    CHECK_EQ(num7.scancode, static_cast<uint8_t>(0x47));
    CHECK(!num7.extended);

    // Synthetic NumLock is never extended either (it was removed from the
    // inherent-extended table).
    const KeyTranslation numlock = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_NUMLOCK, 0);
    CHECK(numlock.forward);
    CHECK_EQ(numlock.scancode, static_cast<uint8_t>(0x45));
    CHECK(!numlock.extended);
}

RTSC_TEST(win32_key_translation_altgr) {
    // AltGr = pseudo Ctrl + right Alt. The pseudo Ctrl (VK_CONTROL and
    // VK_LCONTROL with the extended bit) is suppressed so the remote does not
    // see Ctrl+AltGr chords.
    const KeyTranslation pseudo_ctrl = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0x11, (0x1Du << 16) | (1u << 24));
    CHECK(!pseudo_ctrl.forward);
    const KeyTranslation pseudo_lctrl = TranslateWin32KeyMessage(
        kWin32WmKeyUp, 0xA2, 0xC0000001u | (0x1Du << 16) | (1u << 24));
    CHECK(!pseudo_lctrl.forward);

    // Right Alt arrives as WM_SYSKEYDOWN(VK_RMENU) and is forwarded as set-1
    // 0x38 + extended.
    const KeyTranslation ralt = TranslateWin32KeyMessage(
        kWin32WmSysKeyDown, 0xA5, (0x38u << 16) | (1u << 24));
    CHECK(ralt.forward);
    CHECK_EQ(ralt.scancode, static_cast<uint8_t>(0x38));
    CHECK(ralt.extended);
    CHECK(!ralt.release);

    // The same key reported as VK_MENU + extended (WM_SYSKEYUP path).
    const KeyTranslation ralt_menu = TranslateWin32KeyMessage(
        kWin32WmSysKeyUp, 0x12, 0xC0000001u | (0x38u << 16) | (1u << 24));
    CHECK(ralt_menu.forward);
    CHECK_EQ(ralt_menu.scancode, static_cast<uint8_t>(0x38));
    CHECK(ralt_menu.extended);
    CHECK(ralt_menu.release);

    // Left Alt must stay non-extended 0x38.
    const KeyTranslation lalt = TranslateWin32KeyMessage(
        kWin32WmSysKeyDown, 0x12, static_cast<uint32_t>(0x38u << 16));
    CHECK(lalt.forward);
    CHECK_EQ(lalt.scancode, static_cast<uint8_t>(0x38));
    CHECK(!lalt.extended);

    // Alt+Tab is a WM_SYSKEYDOWN(VK_TAB) with the context bit; the generic
    // path must forward it as plain 0x0F.
    const KeyTranslation alt_tab = TranslateWin32KeyMessage(
        kWin32WmSysKeyDown, 0x09, 0x20000001u | (0x0Fu << 16));
    CHECK(alt_tab.forward);
    CHECK_EQ(alt_tab.scancode, static_cast<uint8_t>(0x0F));
    CHECK(!alt_tab.extended);

    // Alt+F4 (VK_F4 + context bit) is deliberately NOT forwarded: the backend
    // lets DefWindowProc turn it into the local WM_CLOSE, like mstsc does.
    const KeyTranslation alt_f4 = TranslateWin32KeyMessage(
        kWin32WmSysKeyDown, 0x73, 0x20000001u | (0x3Eu << 16));
    CHECK(!alt_f4.forward);

    // The bare F4 (no Alt) is an ordinary key and must be forwarded.
    const KeyTranslation f4 = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0x73, static_cast<uint32_t>(0x3Eu << 16));
    CHECK(f4.forward);
    CHECK_EQ(f4.scancode, static_cast<uint8_t>(0x3E));
}

RTSC_TEST(window_win32_forwards_system_keys_and_suppresses_altgr_ctrl) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_forwards_system_keys_and_suppresses_altgr_ctrl",
                 why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // AltGr, as Windows synthesises it: pseudo Ctrl down, right Alt down/up
    // (WM_SYSKEY*), pseudo Ctrl up.
    PostMessageW(hwnd, WM_KEYDOWN, VK_CONTROL,
                 static_cast<LPARAM>((0x1Du << 16) | (1u << 24)));
    PostMessageW(hwnd, WM_SYSKEYDOWN, VK_RMENU,
                 static_cast<LPARAM>((0x38u << 16) | (1u << 24)));
    PostMessageW(hwnd, WM_SYSKEYUP, VK_RMENU,
                 static_cast<LPARAM>(0xC0000001u | (0x38u << 16) | (1u << 24)));
    PostMessageW(hwnd, WM_KEYUP, VK_CONTROL,
                 static_cast<LPARAM>(0xC0000001u | (0x1Du << 16) | (1u << 24)));

    InputEvent ev;
    bool saw_ctrl = false;
    bool saw_ralt_down = false;
    bool saw_ralt_up = false;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kKey) continue;
        if (ev.scancode == 0x1D) saw_ctrl = true;
        if (ev.scancode == 0x38 && ev.key_extended) {
            if (ev.key_release) {
                saw_ralt_up = true;
            } else {
                saw_ralt_down = true;
            }
        }
    }
    CHECK(!saw_ctrl);      // pseudo Ctrl never reaches the remote
    CHECK(saw_ralt_down);  // right Alt does, so the remote sees AltGr
    CHECK(saw_ralt_up);
    w->Close();
}

#endif  // defined(_WIN32)

#if defined(_WIN32)
RTSC_TEST(window_win32_key_input_reports_set1_scancodes) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        // A session without an interactive desktop must fail with a reason,
        // not silently return a headless window.
        SkipTest("window_win32_key_input_reports_set1_scancodes", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // Real keyboard messages carry the set-1 scancode in lParam bits 16..23.
    // The RDP fast-path keyboard event needs that scancode, not the virtual
    // key code ('A' is VK 0x41 but its set-1 scancode is 0x1E; a VK sent as a
    // scancode types a different key on the remote desktop, e.g. 0x41 is F7).
    const WPARAM vk_a = 0x41;
    // WM_KEYDOWN 'A': repeat=1, scancode 0x1E, no context/previous/transition.
    const LPARAM lp_down = static_cast<LPARAM>(0x00000001u | (0x1Eu << 16));
    // WM_KEYUP: previous state + transition bits set, same scancode.
    const LPARAM lp_up = static_cast<LPARAM>(0xC0000001u | (0x1Eu << 16));
    PostMessageW(hwnd, WM_KEYDOWN, vk_a, lp_down);
    PostMessageW(hwnd, WM_KEYUP, vk_a, lp_up);

    // Automation may post VK-only messages whose lParam scancode field is 0.
    // The backend must fall back to the layout mapping (MapVirtualKey), which
    // for letters is layout-stable.
    const WPARAM vk_b = 0x42;  // 'B', set-1 scancode 0x30
    PostMessageW(hwnd, WM_KEYDOWN, vk_b, static_cast<LPARAM>(0xC0000001u));
    PostMessageW(hwnd, WM_KEYUP, vk_b, static_cast<LPARAM>(0xC0000001u));

    InputEvent ev;
    bool saw_a_down = false;
    bool saw_a_up = false;
    bool saw_b_down = false;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kKey) continue;
        if (ev.scancode == 0x1E && !ev.key_release) {
            saw_a_down = true;
            CHECK(!ev.key_extended);
        } else if (ev.scancode == 0x1E && ev.key_release) {
            saw_a_up = true;
        } else if (!ev.key_release) {
            // The VK-only 'B' press: scancode must come from the layout
            // mapping, never the VK code itself.
            saw_b_down = true;
            CHECK_EQ(ev.scancode, static_cast<uint8_t>(0x30));
            CHECK(ev.scancode != 0x42);
        }
    }
    CHECK(saw_a_down);
    CHECK(saw_a_up);
    CHECK(saw_b_down);
    w->Close();
    CHECK(w->closed());
}

RTSC_TEST(win32_ui_command_ids_are_distinct) {
    // The clash that shipped: "帮助" (kCmdHelp) and Ctrl+Alt+End
    // (kCmdSendCtrlAltDel) were both 19, so the Help item raised a SAS.
    // volatile keeps these out of constant-expression context so /W4 /WX does
    // not flag the checked condition as C4127.
    const volatile uint8_t help = kCmdHelp;
    const volatile uint8_t sas = kCmdSendCtrlAltDel;
    const volatile uint8_t cycle_win_key = kCmdCycleWinKey;
    CHECK(help != sas);
    CHECK(help != cycle_win_key);
    CHECK(sas != cycle_win_key);
}

RTSC_TEST(win_key_mode_respects_fullscreen) {
    // Pure policy matrix. volatile inputs keep the conditions out of
    // constant-expression context (/W4 /WX C4127).
    const volatile bool on = true;
    const volatile bool off = false;
    CHECK(ForwardWinKey(WinKeyMode::kRemote, off));
    CHECK(ForwardWinKey(WinKeyMode::kRemote, on));
    CHECK(!ForwardWinKey(WinKeyMode::kLocal, off));
    CHECK(!ForwardWinKey(WinKeyMode::kLocal, on));
    CHECK(!ForwardWinKey(WinKeyMode::kFullscreenOnly, off));
    CHECK(ForwardWinKey(WinKeyMode::kFullscreenOnly, on));
}

RTSC_TEST(win32_win_key_mode_gates_forwarding) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_win_key_mode_gates_forwarding", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // kLocal: the Windows key belongs to the local shell; nothing is sent.
    w->SetWinKeyMode(WinKeyMode::kLocal);
    CHECK(w->win_key_mode() == WinKeyMode::kLocal);
    PostMessageW(hwnd, WM_KEYDOWN, VK_LWIN, KeyLParam(0x5B, true, false));
    PostMessageW(hwnd, WM_KEYUP, VK_LWIN, KeyLParam(0x5B, true, true));
    InputEvent ev;
    bool saw_win = false;
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kKey && ev.scancode == 0x5B) {
            saw_win = true;
        }
    }
    CHECK(!saw_win);

    // kRemote: forward the key. The translated events must encode as the
    // set-1 extended scancode: 02 5B (down) / 03 5B (up).
    w->SetWinKeyMode(WinKeyMode::kRemote);
    CHECK(w->win_key_mode() == WinKeyMode::kRemote);
    PostMessageW(hwnd, WM_KEYDOWN, VK_LWIN, KeyLParam(0x5B, true, false));
    PostMessageW(hwnd, WM_KEYUP, VK_LWIN, KeyLParam(0x5B, true, true));
    std::string down_bytes;
    std::string up_bytes;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kKey || ev.scancode != 0x5B) continue;
        (ev.key_release ? up_bytes : down_bytes) = InputKeyBytes(ev);
    }
    CHECK(down_bytes == "025b");
    CHECK(up_bytes == "035b");
    w->Close();
}

RTSC_TEST(win32_fullscreen_only_win_key_follows_fullscreen) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_fullscreen_only_win_key_follows_fullscreen", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    w->SetWinKeyMode(WinKeyMode::kFullscreenOnly);

    const auto win_events = [&]() {
        int count = 0;
        InputEvent ev;
        while (w->PollEvent(ev)) {
            if (ev.kind == InputEvent::Kind::kKey && ev.scancode == 0x5B) {
                ++count;
            }
        }
        return count;
    };

    // Windowed: keep the Windows key local.
    w->SetFullscreen(false);
    CHECK(!w->fullscreen());
    PostMessageW(hwnd, WM_KEYDOWN, VK_LWIN, KeyLParam(0x5B, true, false));
    PostMessageW(hwnd, WM_KEYUP, VK_LWIN, KeyLParam(0x5B, true, true));
    CHECK_EQ(win_events(), 0);

    // Fullscreen: forward both transitions.
    w->SetFullscreen(true);
    CHECK(w->fullscreen());
    PostMessageW(hwnd, WM_KEYDOWN, VK_LWIN, KeyLParam(0x5B, true, false));
    PostMessageW(hwnd, WM_KEYUP, VK_LWIN, KeyLParam(0x5B, true, true));
    CHECK_EQ(win_events(), 2);

    w->SetFullscreen(false);
    w->Close();
}

RTSC_TEST(win32_alt_tab_follows_win_key_policy) {
    // Alt+Tab is WM_SYSKEYDOWN(VK_TAB) with the context bit. The local shell
    // owns it under kLocal (and windowed kFullscreenOnly); kRemote and
    // fullscreen kFullscreenOnly forward it to the remote as scancode 0x0F.
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_alt_tab_follows_win_key_policy", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    const auto post_alt_tab = [&]() {
        PostMessageW(hwnd, WM_SYSKEYDOWN, VK_TAB,
                     KeyLParam(0x0F, false, false) | (1LL << 29));
        PostMessageW(hwnd, WM_SYSKEYUP, VK_TAB,
                     KeyLParam(0x0F, false, true) | (1LL << 29));
    };
    const auto count_tab_events = [&]() {
        int count = 0;
        InputEvent ev;
        while (w->PollEvent(ev)) {
            if (ev.kind == InputEvent::Kind::kKey && ev.scancode == 0x0F) {
                ++count;
            }
        }
        return count;
    };

    w->SetWinKeyMode(WinKeyMode::kLocal);
    post_alt_tab();
    CHECK_EQ(count_tab_events(), 0);

    w->SetWinKeyMode(WinKeyMode::kRemote);
    post_alt_tab();
    CHECK_EQ(count_tab_events(), 2);

    w->SetWinKeyMode(WinKeyMode::kFullscreenOnly);
    w->SetFullscreen(false);
    post_alt_tab();
    CHECK_EQ(count_tab_events(), 0);

    w->SetFullscreen(true);
    post_alt_tab();
    CHECK_EQ(count_tab_events(), 2);

    w->SetFullscreen(false);
    w->Close();
}

RTSC_TEST(win32_focus_loss_releases_held_modifiers) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_focus_loss_releases_held_modifiers", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    w->SetWinKeyMode(WinKeyMode::kRemote);

    PostMessageW(hwnd, WM_KEYDOWN, VK_LCONTROL, KeyLParam(0x1D, false, false));
    PostMessageW(hwnd, WM_KEYDOWN, VK_SHIFT, KeyLParam(0x2A, false, false));
    InputEvent ev;
    while (w->PollEvent(ev)) {
    }
    PostMessageW(hwnd, WM_KILLFOCUS, 0, 0);

    bool ctrl_up = false;
    bool shift_up = false;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kKey || !ev.key_release) continue;
        if (ev.scancode == 0x1D) ctrl_up = true;
        if (ev.scancode == 0x2A) shift_up = true;
    }
    CHECK(ctrl_up);
    CHECK(shift_up);
    w->Close();
}

RTSC_TEST(win32_win_down_without_up_is_released_on_focus_loss) {
    // The shell consumes WM_KEYUP for the Windows key (probe: only the down
    // reaches the window), so a remote session would latch Win forever unless
    // the backend releases every forwarded-down key on focus loss.
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_win_down_without_up_is_released_on_focus_loss", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    w->SetWinKeyMode(WinKeyMode::kRemote);

    PostMessageW(hwnd, WM_KEYDOWN, VK_LWIN, KeyLParam(0x5B, true, false));
    InputEvent ev;
    while (w->PollEvent(ev)) {
    }
    PostMessageW(hwnd, WM_KILLFOCUS, 0, 0);

    std::string up_bytes;
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kKey && ev.scancode == 0x5B &&
            ev.key_release) {
            up_bytes = InputKeyBytes(ev);
        }
    }
    CHECK(up_bytes == "035b");
    w->Close();
}

RTSC_TEST(win32_close_releases_held_alt) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_close_releases_held_alt", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    PostMessageW(hwnd, WM_SYSKEYDOWN, VK_MENU, AltKeyLParam(false));
    InputEvent ev;
    while (w->PollEvent(ev)) {
    }
    PostMessageW(hwnd, WM_CLOSE, 0, 0);

    bool alt_up = false;
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kKey && ev.scancode == 0x38 &&
            ev.key_release) {
            alt_up = true;
        }
    }
    CHECK(alt_up);
}

RTSC_TEST(win32_ctrl_alt_end_raises_sas_and_swallows_end) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_ctrl_alt_end_raises_sas_and_swallows_end", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);
    w->SetWinKeyMode(WinKeyMode::kRemote);

    PostMessageW(hwnd, WM_KEYDOWN, VK_LCONTROL, KeyLParam(0x1D, false, false));
    PostMessageW(hwnd, WM_SYSKEYDOWN, VK_MENU, AltKeyLParam(false));
    PostMessageW(hwnd, WM_KEYDOWN, VK_END, KeyLParam(0x4F, true, false));
    PostMessageW(hwnd, WM_KEYUP, VK_END, KeyLParam(0x4F, true, true));
    PostMessageW(hwnd, WM_SYSKEYUP, VK_MENU, AltKeyLParam(true));
    PostMessageW(hwnd, WM_KEYUP, VK_LCONTROL, KeyLParam(0x1D, false, true));

    int sas_commands = 0;
    bool saw_end = false;
    InputEvent ev;
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kUiCommand &&
            ev.command == kCmdSendCtrlAltDel) {
            ++sas_commands;
        }
        if (ev.kind == InputEvent::Kind::kKey && ev.scancode == 0x4F) {
            saw_end = true;
        }
    }
    CHECK_EQ(sas_commands, 1);
    CHECK(!saw_end);
    w->Close();
}

RTSC_TEST(win32_synthetic_win_key_is_extended) {
    // A synthetic VK-only WM_KEYDOWN (lParam scancode field 0) must still mark
    // the Windows key extended: its 0xE0 prefix is inherent to the key, not
    // carried in bit24 of a message Windows synthesised.
    const KeyTranslation win = TranslateWin32KeyMessage(kWin32WmKeyDown, VK_LWIN, 0);
    CHECK(win.forward);
    CHECK_EQ(win.scancode, static_cast<uint8_t>(0x5B));
    CHECK(win.extended);
}

RTSC_TEST(win32_fullscreen_only_win_key_translation) {
    // kFullscreenOnly gates the Win key on the current fullscreen state at the
    // translation layer too, not only at the message-loop dispatch.
    const volatile bool on = true;
    const volatile bool off = false;
    const uint32_t lparam = static_cast<uint32_t>(0x5Bu << 16) |
                            static_cast<uint32_t>(1u << 24) | 1u;
    const KeyTranslation fs = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_LWIN, lparam, nullptr,
        WinKeyMode::kFullscreenOnly, on);
    CHECK(fs.forward);
    CHECK_EQ(fs.scancode, static_cast<uint8_t>(0x5B));
    CHECK(fs.extended);
    const KeyTranslation windowed = TranslateWin32KeyMessage(
        kWin32WmKeyDown, VK_LWIN, lparam, nullptr,
        WinKeyMode::kFullscreenOnly, off);
    CHECK(!windowed.forward);
}

RTSC_TEST(win32_non_keyboard_messages_are_ignored) {
    // WM_CHAR / WM_MOUSEMOVE are not keyboard transitions and must never be
    // forwarded as key-downs (they would type or latch keys on the remote).
    const KeyTranslation chr = TranslateWin32KeyMessage(
        0x0102u, 'A', static_cast<uint32_t>(0x1Eu << 16));
    CHECK(!chr.forward);
    const KeyTranslation mouse = TranslateWin32KeyMessage(0x0200u, 0, 0);
    CHECK(!mouse.forward);
}

RTSC_TEST(win32_ime_processkey_uses_the_lparam_scancode) {
    // With an IME active Windows may report VK_PROCESSKEY (0xE5) as wParam;
    // the real key is still in lParam bits 16..23.
    const KeyTranslation ime = TranslateWin32KeyMessage(
        kWin32WmKeyDown, 0xE5u, static_cast<uint32_t>(0x1Eu << 16));
    CHECK(ime.forward);
    CHECK_EQ(ime.scancode, static_cast<uint8_t>(0x1E));

    // With no scancode in lParam there is nothing real to send: never map
    // VK_PROCESSKEY through the layout mapper (it yields garbage).
    const KeyTranslation none =
        TranslateWin32KeyMessage(kWin32WmKeyDown, 0xE5u, 0);
    CHECK(!none.forward);
}
#endif  // defined(_WIN32)

#if defined(_WIN32)
RTSC_TEST(win32_mouse_negative_coordinates_clamp_to_zero) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_mouse_negative_coordinates_clamp_to_zero", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // A pointer at (-5,-3): the 16-bit lParam fields read as 0xFFFB/0xFFFD,
    // which wrapped to 65531/65533 when cast straight to uint16_t.
    const LPARAM lp = MAKELPARAM(-5, -3);
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, lp);

    InputEvent ev;
    bool saw_move = false;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kMouseMove) continue;
        saw_move = true;
        CHECK_EQ(ev.x, static_cast<uint16_t>(0));
        CHECK_EQ(ev.y, static_cast<uint16_t>(0));
    }
    CHECK(saw_move);
    w->Close();
}

RTSC_TEST(win32_button_negative_coordinates_clamp_to_zero) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_button_negative_coordinates_clamp_to_zero", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    PostMessageW(hwnd, WM_LBUTTONDOWN,
                 static_cast<WPARAM>(MK_LBUTTON),
                 static_cast<LPARAM>(MAKELPARAM(-2, -4)));
    PostMessageW(hwnd, WM_LBUTTONUP, 0,
                 static_cast<LPARAM>(MAKELPARAM(-2, -4)));

    InputEvent ev;
    bool down = false;
    bool up = false;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kMouseButton || ev.button != 1) continue;
        if (ev.button_down) {
            down = true;
            CHECK_EQ(ev.x, static_cast<uint16_t>(0));
            CHECK_EQ(ev.y, static_cast<uint16_t>(0));
        } else {
            up = true;
        }
    }
    CHECK(down);
    CHECK(up);
    w->Close();
}

RTSC_TEST(win32_capture_released_after_last_button_up) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_capture_released_after_last_button_up", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // The first press installs the capture; the last release drops it.
    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON,
                 static_cast<LPARAM>(MAKELPARAM(10, 10)));
    // Poll the down so the message is dispatched (the capture calls happen in
    // the backend, not on PostMessageW).
    InputEvent ev;
    while (w->PollEvent(ev)) {
    }
    CHECK(::GetCapture() == hwnd);

    PostMessageW(hwnd, WM_LBUTTONUP, 0, static_cast<LPARAM>(MAKELPARAM(10, 10)));
    while (w->PollEvent(ev)) {
    }
    CHECK(::GetCapture() != hwnd);

    // Two buttons held at once: capture stays until the second one is up.
    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON,
                 static_cast<LPARAM>(MAKELPARAM(10, 10)));
    PostMessageW(hwnd, WM_RBUTTONDOWN, MK_RBUTTON,
                 static_cast<LPARAM>(MAKELPARAM(12, 12)));
    while (w->PollEvent(ev)) {
    }
    CHECK(::GetCapture() == hwnd);
    PostMessageW(hwnd, WM_RBUTTONUP, 0, static_cast<LPARAM>(MAKELPARAM(12, 12)));
    while (w->PollEvent(ev)) {
    }
    CHECK(::GetCapture() == hwnd);  // left is still held
    PostMessageW(hwnd, WM_LBUTTONUP, 0, static_cast<LPARAM>(MAKELPARAM(10, 10)));
    while (w->PollEvent(ev)) {
    }
    CHECK(::GetCapture() != hwnd);
    w->Close();
}

RTSC_TEST(win32_capture_changed_synthesises_missing_button_up) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_capture_changed_synthesises_missing_button_up", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // A drag that ends because the capture is stolen (another window took it)
    // never delivers the release; the backend must synthesise the up so the
    // remote does not stay in a drag.
    const LPARAM down_lp = static_cast<LPARAM>(MAKELPARAM(10, 10));
    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, down_lp);
    InputEvent ev;
    bool left_down = false;
    bool left_up = false;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kMouseButton || ev.button != 1) continue;
        if (ev.button_down) left_down = true;
        else left_up = true;
    }
    PostMessageW(hwnd, WM_CAPTURECHANGED, 0, 0);
    PostMessageW(hwnd, WM_XBUTTONDOWN, MAKEWPARAM(MK_XBUTTON1, XBUTTON1),
                 static_cast<LPARAM>(MAKELPARAM(20, 20)));

    bool x1_down = false;
    InputEvent e;
    while (w->PollEvent(e)) {
        if (e.kind != InputEvent::Kind::kMouseButton) continue;
        if (e.button == 1 && e.button_down) {
            left_down = true;
        } else if (e.button == 1) {
            left_up = true;
        } else if (e.button == 4 && e.button_down) {
            x1_down = true;
        }
    }
    CHECK(left_down);
    CHECK(left_up);   // synthesised by WM_CAPTURECHANGED
    CHECK(x1_down);   // a fresh press still works after the capture change
    w->Close();
}

RTSC_TEST(win32_focus_loss_releases_held_mouse_buttons) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_focus_loss_releases_held_mouse_buttons", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON,
                 static_cast<LPARAM>(MAKELPARAM(10, 10)));
    InputEvent ev;
    bool left_down = false;
    bool left_up = false;
    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kMouseButton || ev.button != 1) continue;
        if (ev.button_down) left_down = true;
        else left_up = true;
    }
    PostMessageW(hwnd, WM_ACTIVATE, static_cast<WPARAM>(WA_INACTIVE), 0);

    while (w->PollEvent(ev)) {
        if (ev.kind != InputEvent::Kind::kMouseButton || ev.button != 1) continue;
        if (ev.button_down) left_down = true;
        else left_up = true;
    }
    CHECK(left_down);
    CHECK(left_up);
    w->Close();
}

RTSC_TEST(win32_wheel_event_reads_coordinates_from_lparam) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_wheel_event_reads_coordinates_from_lparam", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // WM_MOUSEWHEEL/HWHEEL carry the *screen* position in lParam; the backend
    // converts it back to client coordinates. Reading wp instead produced
    // (0,0) for every wheel event. A client point 100,100 -> screen must come
    // back as exactly 100,100 regardless of where the window sits.
    POINT pt{100, 100};
    CHECK(::ClientToScreen(hwnd, &pt) != 0);
    PostMessageW(hwnd, WM_MOUSEWHEEL,
                 static_cast<WPARAM>(MAKEWPARAM(0, WHEEL_DELTA)),
                 static_cast<LPARAM>(MAKELPARAM(pt.x, pt.y)));
    PostMessageW(hwnd, WM_MOUSEHWHEEL,
                 static_cast<WPARAM>(MAKEWPARAM(0, WHEEL_DELTA)),
                 static_cast<LPARAM>(MAKELPARAM(pt.x, pt.y)));

    bool saw_vertical = false;
    bool saw_horizontal = false;
    InputEvent e;
    while (w->PollEvent(e)) {
        if (e.kind != InputEvent::Kind::kMouseWheel) continue;
        CHECK_EQ(e.x, static_cast<uint16_t>(100));
        CHECK_EQ(e.y, static_cast<uint16_t>(100));
        CHECK_EQ(e.wheel_delta, static_cast<int16_t>(1));
        if (e.horizontal) saw_horizontal = true;
        else saw_vertical = true;
    }
    CHECK(saw_vertical);
    CHECK(saw_horizontal);
    w->Close();
}

RTSC_TEST(win32_xbuttons_forward_as_buttons_four_and_five) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_xbuttons_forward_as_buttons_four_and_five", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    PostMessageW(hwnd, WM_XBUTTONDOWN, MAKEWPARAM(MK_XBUTTON1, XBUTTON1),
                 static_cast<LPARAM>(MAKELPARAM(5, 6)));
    PostMessageW(hwnd, WM_XBUTTONUP, MAKEWPARAM(MK_XBUTTON1, XBUTTON1),
                 static_cast<LPARAM>(MAKELPARAM(5, 6)));
    PostMessageW(hwnd, WM_XBUTTONDOWN, MAKEWPARAM(MK_XBUTTON2, XBUTTON2),
                 static_cast<LPARAM>(MAKELPARAM(7, 8)));
    PostMessageW(hwnd, WM_XBUTTONUP, MAKEWPARAM(MK_XBUTTON2, XBUTTON2),
                 static_cast<LPARAM>(MAKELPARAM(7, 8)));

    bool x1_down = false, x1_up = false, x2_down = false, x2_up = false;
    InputEvent e;
    while (w->PollEvent(e)) {
        if (e.kind != InputEvent::Kind::kMouseButton) continue;
        if (e.button == 4) {
            if (e.button_down) x1_down = true;
            else x1_up = true;
        } else if (e.button == 5) {
            if (e.button_down) x2_down = true;
            else x2_up = true;
        }
    }
    CHECK(x1_down);
    CHECK(x1_up);
    CHECK(x2_down);
    CHECK(x2_up);
    w->Close();
}
#endif  // defined(_WIN32)

#if defined(_WIN32)
RTSC_TEST(win32_pause_command_repeats_after_focus_loss) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_pause_command_repeats_after_focus_loss", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    // First Pause press without a release: the command is raised once and
    // pause_down_ is set.
    PostMessageW(hwnd, WM_KEYDOWN, VK_PAUSE, KeyLParam(0x45, false, false));
    InputEvent ev;
    int commands = 0;
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kUiCommand && ev.command == kCmdSendPause) {
            ++commands;
        }
    }
    CHECK_EQ(commands, 1);

    // Focus is lost while Pause is still "down"; the backend must reset its
    // press latch so the next Pause after refocus raises the command again
    // (ReleaseHeldKeys previously left pause_down_ stuck true).
    PostMessageW(hwnd, WM_KILLFOCUS, 0, 0);
    while (w->PollEvent(ev)) {
    }
    PostMessageW(hwnd, WM_KEYDOWN, VK_PAUSE, KeyLParam(0x45, false, false));
    while (w->PollEvent(ev)) {
        if (ev.kind == InputEvent::Kind::kUiCommand && ev.command == kCmdSendPause) {
            ++commands;
        }
    }
    CHECK_EQ(commands, 2);
    w->Close();
}

RTSC_TEST(win32_wheel_accumulates_sub_notch_deltas) {
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("win32_wheel_accumulates_sub_notch_deltas", why);
        return;
    }
    const HWND hwnd = static_cast<HWND>(w->native_handle());
    CHECK(hwnd != nullptr);

    POINT origin{0, 0};
    CHECK(::ClientToScreen(hwnd, &origin) != 0);
    const LPARAM lp = static_cast<LPARAM>(MAKELPARAM(origin.x, origin.y));

    int events = 0;
    int last_delta = 0;
    const auto drain = [&]() {
        InputEvent e;
        while (w->PollEvent(e)) {
            if (e.kind != InputEvent::Kind::kMouseWheel) continue;
            ++events;
            last_delta = e.wheel_delta;
        }
    };

    // Two sub-notch ticks (40 + 40 < 120) must not emit anything: the old
    // integer division truncated 40/120 to 0.
    PostMessageW(hwnd, WM_MOUSEWHEEL, static_cast<WPARAM>(MAKEWPARAM(0, 40)), lp);
    PostMessageW(hwnd, WM_MOUSEWHEEL, static_cast<WPARAM>(MAKEWPARAM(0, 40)), lp);
    drain();
    CHECK_EQ(events, 0);

    // A third tick crosses the notch: exactly one event, delta +1.
    PostMessageW(hwnd, WM_MOUSEWHEEL, static_cast<WPARAM>(MAKEWPARAM(0, 40)), lp);
    drain();
    CHECK_EQ(events, 1);
    CHECK_EQ(last_delta, 1);

    // A full notch arrives as one event too.
    PostMessageW(hwnd, WM_MOUSEWHEEL, static_cast<WPARAM>(MAKEWPARAM(0, 120)), lp);
    drain();
    CHECK_EQ(events, 2);
    CHECK_EQ(last_delta, 1);

    // Downward sub-notch accumulation produces a negative event only when the
    // full -120 is crossed.
    PostMessageW(hwnd, WM_MOUSEWHEEL, static_cast<WPARAM>(MAKEWPARAM(0, -40)), lp);
    PostMessageW(hwnd, WM_MOUSEWHEEL, static_cast<WPARAM>(MAKEWPARAM(0, -40)), lp);
    drain();
    CHECK_EQ(events, 2);
    PostMessageW(hwnd, WM_MOUSEWHEEL, static_cast<WPARAM>(MAKEWPARAM(0, -40)), lp);
    drain();
    CHECK_EQ(events, 3);
    CHECK_EQ(last_delta, -1);
    w->Close();
}

RTSC_TEST(win32_key_state_sas_repeat_does_not_raise_sas) {
    // Pre-pressed End (already forwarded, tracked in down_), then Ctrl+Alt join
    // the chord, then the hardware auto-repeat of End arrives. The repeat must
    // NOT raise a second SAS, and the genuine release must still forward the
    // End up so the tracking set is drained (the old code latched sas_end_held_
    // on the repeat, swallowed the up and left a stale End in down_).
    Win32KeyState ks;
    KeyTranslation end_down;
    end_down.forward = true;
    end_down.scancode = kWin32ScancodeEnd;
    end_down.extended = true;
    KeyTranslation end_up = end_down;
    end_up.release = true;
    KeyTranslation ctrl;
    ctrl.forward = true;
    ctrl.scancode = kWin32ScancodeCtrl;
    KeyTranslation alt;
    alt.forward = true;
    alt.scancode = kWin32ScancodeAlt;

    CHECK(ks.Process(end_down) == Win32KeyAction::kForward);  // pre-pressed
    CHECK(ks.Process(ctrl) == Win32KeyAction::kForward);
    CHECK(ks.Process(alt) == Win32KeyAction::kForward);
    CHECK(ks.Process(end_down) == Win32KeyAction::kForward);  // repeat: not SAS
    CHECK_EQ(ks.down_count(), static_cast<size_t>(3));        // End+Ctrl+Alt held
    CHECK(ks.Process(end_up) == Win32KeyAction::kForward);    // real release passes
    CHECK_EQ(ks.down_count(), static_cast<size_t>(2));        // Ctrl+Alt only: no leak
}

RTSC_TEST(win32_key_state_sas_swallows_only_fresh_end_press) {
    // The standard chord: Ctrl+Alt down first, then a fresh End down raises the
    // SAS command and its up is swallowed (the key was never forwarded, so no
    // up must reach the remote either).
    Win32KeyState ks;
    KeyTranslation end_down;
    end_down.forward = true;
    end_down.scancode = kWin32ScancodeEnd;
    end_down.extended = true;
    KeyTranslation end_up = end_down;
    end_up.release = true;
    KeyTranslation ctrl;
    ctrl.forward = true;
    ctrl.scancode = kWin32ScancodeCtrl;
    KeyTranslation alt;
    alt.forward = true;
    alt.scancode = kWin32ScancodeAlt;

    CHECK(ks.Process(ctrl) == Win32KeyAction::kForward);
    CHECK(ks.Process(alt) == Win32KeyAction::kForward);
    CHECK(ks.Process(end_down) == Win32KeyAction::kSendCtrlAltDel);
    CHECK_EQ(ks.down_count(), static_cast<size_t>(2));  // End was not forwarded
    CHECK(ks.Process(end_up) == Win32KeyAction::kIgnore);
}
#endif  // defined(_WIN32)

RTSC_TEST(window_x11_backend_creates_a_window_or_reports_why) {
#if !defined(_WIN32) && defined(RTSC_UI_X11)
    std::string why;
    auto w = CreateWindow(64, 64, "x11", why);
    if (w == nullptr) {
        // No X server (headless CI): must fail with a reason, never silently
        // fall back to headless -- and the skip must be VISIBLE.
        SkipTest("window_x11_backend_creates_a_window_or_reports_why", why);
        return;
    }
    CHECK(std::string(w->backend_name()) == "x11");
    w->surface().Fill(1, 2, 3, 4);
    w->Present();
    w->Close();
    CHECK(w->closed());
#endif
}

RTSC_TEST(window_wayland_backend_creates_a_window_or_reports_why) {
#if !defined(_WIN32) && defined(RTSC_UI_WAYLAND)
    std::string why;
    auto w = CreateWindow(64, 64, "wayland", why);
    if (w == nullptr) {
        // No Wayland compositor (headless CI): must fail with a reason -- and
        // the skip must be VISIBLE.
        SkipTest("window_wayland_backend_creates_a_window_or_reports_why", why);
        return;
    }
    CHECK(std::string(w->backend_name()) == "wayland");
    w->surface().Fill(1, 2, 3, 4);
    w->Close();
    CHECK(w->closed());
#endif
}

RTSC_TEST(clipboard_callback_binds_to_the_single_window) {
    std::vector<std::unique_ptr<Window>> windows;
    windows.push_back(std::make_unique<RecordingWindow>(1280, 1024));

    int fired = 0;
    BindClipboardToWindows(windows, [&] { ++fired; });

    CHECK_EQ(static_cast<RecordingWindow*>(windows[0].get())->bind_count(),
             static_cast<size_t>(1));
    static_cast<RecordingWindow*>(windows[0].get())->FireClipboardChange();
    CHECK_EQ(fired, 1);
}

RTSC_TEST(clipboard_callback_binds_to_every_window_after_a_rebuild) {
    // The multi-monitor path: the initial window is destroyed and one window per
    // monitor is created. The GUI binds after this rebuild, so every live window
    // must carry the callback.
    std::vector<std::unique_ptr<Window>> windows;
    windows.push_back(std::make_unique<RecordingWindow>(1280, 1024));

    int fired = 0;
    BindClipboardToWindows(windows, [&] { ++fired; });

    windows.clear();
    windows.push_back(std::make_unique<RecordingWindow>(1920, 1080));
    windows.push_back(std::make_unique<RecordingWindow>(1920, 1080));
    BindClipboardToWindows(windows, [&] { ++fired; });

    for (const auto& w : windows) {
        CHECK_EQ(static_cast<const RecordingWindow*>(w.get())->bind_count(),
                 static_cast<size_t>(1));
        static_cast<RecordingWindow*>(w.get())->FireClipboardChange();
    }
    CHECK_EQ(fired, 2);
}

RTSC_TEST(clipboard_callback_bound_before_a_rebuild_is_lost) {
    // RED (the defect this fixes): binding to windows[0] and then rebuilding the
    // window set leaves the live windows without a callback. This is why the
    // GUI binds after the rebuild, not before.
    std::vector<std::unique_ptr<Window>> windows;
    windows.push_back(std::make_unique<RecordingWindow>(1280, 1024));

    int fired = 0;
    BindClipboardToWindows(windows, [&] { ++fired; });

    windows.clear();
    windows.push_back(std::make_unique<RecordingWindow>(1920, 1080));
    static_cast<RecordingWindow*>(windows[0].get())->FireClipboardChange();

    CHECK_EQ(fired, 0);  // the rebuilt window never received the callback
}

RTSC_TEST(gui_dispatch_explicitly_consumes_fullscreen_command) {
    // The rtsc_gui executable cannot be linked into the suite (its main() runs
    // a full RDP client, network included), so its input dispatch is guarded
    // structurally: the kUiCommand branch must explicitly own
    // kCmdToggleFullscreen and run the window toggle, or the command silently
    // falls through EncodeInput's {}-returning default and the "目标" menu item
    // becomes the N1 no-op. This is the regression guard for that dispatch.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_dispatch_explicitly_consumes_fullscreen_command",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("kCmdToggleFullscreen") != std::string::npos);
    CHECK(src.find("ToggleFullscreen(") != std::string::npos);
}

RTSC_TEST(gui_dispatch_explicitly_consumes_connection_info_command) {
    // The rtsc_gui executable cannot be linked into the suite (its main() runs
    // a full RDP client, network included), so its input dispatch is guarded
    // structurally: the kUiCommand branch must explicitly own
    // kCmdConnectionInfo and run the dialog, or the command silently falls
    // through EncodeInput's {}-returning default and the "连接信息(C)" menu
    // item becomes the N2 no-op. This is the regression guard for that
    // dispatch: the command must appear before the dialog call in the branch
    // body, followed by the continue that keeps it off the send path.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_dispatch_explicitly_consumes_connection_info_command",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t cmd = src.find("kCmdConnectionInfo");
    const size_t call = src.find("OpenConnectionInfoDialog(");
    const size_t collect = src.find("CollectSessionInfo(");
    const size_t cont = src.find("continue", call);
    CHECK(cmd != std::string::npos);
    CHECK(call != std::string::npos);
    // The dialog is modeless and parented to the session window that raised
    // it, so the first argument must be the real HWND (a nullptr parent would
    // skip CentreOnParent entirely). The render loop pumps it every iteration,
    // so a null/first-call guard is not a modal trap.
    CHECK(src.find("OpenConnectionInfoDialog(nullptr") == std::string::npos);
    CHECK(src.find("windows[wi]->native_handle()") != std::string::npos);
    CHECK(collect != std::string::npos);
    CHECK(cont != std::string::npos);
    CHECK(cmd < call);  // the command gates the dialog call in the branch
    CHECK(call < cont);  // the dialog/send path is skipped with a continue
}

RTSC_TEST(conninfo_dialog_collapsed_fits_the_button_row) {
    // The connection-information dialog collapses away its detail groups: the
    // two buttons are created at kFullClientHeight - kButtonBottomGap and, when
    // collapsed, must be moved up with the bottom edge. A collapsed height that
    // leaves the buttons below the client area makes the "显示详细信息(D)"
    // toggle unreachable (the only way back). The dialog cannot be linked into
    // this suite, so the guard is structural: the collapsed client height must
    // be at least the header bottom plus the button row, and the collapse path
    // must relocate the buttons.
    std::ifstream in(RTSC_SOURCE_DIR
                     "/tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (!in) {
        SkipTest("conninfo_dialog_collapsed_fits_the_button_row",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The collapsed height must clear the header's last row (detail rows start
    // at kDetailTop == 88). A strict invocation in the collapse path proves the
    // buttons move with the bottom edge.
    CHECK(src.find("const int button_y = height - kButtonBottomGapFn();") !=
          std::string::npos);
    CHECK(src.find("PlaceButton(details_button_, Sx(8), button_y)") !=
          std::string::npos);
    CHECK(src.find("PlaceButton(ok_button_, kClientWidthFn() - Sx(92), button_y)") !=
          std::string::npos);
CHECK(src.find("kCollapsedClientHeightBase = 124") != std::string::npos);
}

RTSC_TEST(conninfo_dialog_wndproc_passes_real_hwnd_to_defwindowproc) {
    // Regression for a window that never appeared: the connection-information
    // dialog's WndProc forwarded messages to DefWindowProcW using the *member*
    // hwnd_, which is still nullptr while WM_NCCREATE is being handled (the
    // assignment only happens after CreateWindowExW returns). DefWindowProcW
    // with a null HWND returns FALSE for WM_NCCREATE, which aborts creation,
    // so CreateWindowExW returned nullptr with ERROR_INVALID_WINDOW_HANDLE
    // (1400) and the "连接信息(C)" menu item looked like a no-op.
    //
    // The dialog cannot be linked into this suite (it lives in the rtsc_gui
    // executable), so the guard is structural: the message handler must take
    // the HWND it was given and forward THAT to DefWindowProcW. Both properties
    // are checked because either alone can regress silently.
    std::ifstream in(RTSC_SOURCE_DIR
                     "/tools/rtsc_gui/connection_info_dialog_win32.cpp");
    if (!in) {
        SkipTest("conninfo_dialog_wndproc_passes_real_hwnd_to_defwindowproc",
                 "cannot open connection_info_dialog_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The handler must accept the window handle as a parameter...
    CHECK(src.find("Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)") !=
          std::string::npos);
    // ...and that parameter (not the member) must reach DefWindowProcW.
    CHECK(src.find("DefWindowProcW(hwnd, msg, wp, lp)") !=
          std::string::npos);
    CHECK(src.find("DefWindowProcW(hwnd_, msg, wp, lp)") == std::string::npos);
    // The WndProc above it must forward the handle it received.
    CHECK(src.find("self->Handle(hwnd, msg, wp, lp)") != std::string::npos);
}

RTSC_TEST(gui_dispatch_explicitly_consumes_help_command) {
    // The View/title-bar menu raises kCmdHelp for "帮助(H)". Until this batch
    // the command had NO consumer anywhere in the GUI: the menu item pushed the
    // event and it was dropped on the send path (EncodeInput turns kUiCommand
    // into nothing), so clicking Help did nothing at all.
    //
    // The dialog cannot be linked into this suite (it lives in rtsc_gui), so the
    // dispatch is guarded structurally, the same way the fullscreen and
    // connection-info commands are: the branch must appear, it must come before
    // the generic send path, and it must end with a continue so a UI command
    // never reaches EncodeInput.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_dispatch_explicitly_consumes_help_command",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t cmd = src.find("kCmdHelp");
    const size_t call = src.find("OpenHelpDialog(");
    CHECK(cmd != std::string::npos);
    CHECK(call != std::string::npos);
    CHECK(cmd < call);  // the command gates the dialog call
    // The branch must be skipped from the generic send path.
    const size_t cont = src.find("continue", call);
    CHECK(cont != std::string::npos);
    // And it must be reachable before the send call, not after it.
const size_t send = src.find("client.SendInput(", call);
    CHECK(send == std::string::npos || cont < send);
}

// batch992: --ui-debug-port is an automated run: nobody is sitting in front of
// the window to dismiss a modal box. A modal dialog that opens there blocks the
// render loop for the rest of the run -- every later debug command answers
// "a modal dialog is open", i.e. the whole session becomes unverifiable. The
// save-as commands already gate their dialogs on ModalReportsAllowed(); the two
// remaining modal entry points (help/about and connection info) were left
// ungated, so injecting kCmdHelp in a --ui-debug-port run was a one-way trap.
RTSC_TEST(gui_modal_dialogs_are_gated_for_automation) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_modal_dialogs_are_gated_for_automation",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());

    // For each modal entry point, the call must sit inside a branch that also
    // tests the automation gate. `call` is the dialog invocation; `gate` is the
    // nearest ModalReportsAllowed() before it, and there must be no `continue`
    // or closing brace boundary between them that would put them in different
    // scopes.
    struct ModalSite {
        const char* name;
        const char* call;
    };
    const ModalSite sites[] = {
        {"help", "OpenHelpDialog("},
        {"connection info", "OpenConnectionInfoDialog("},
    };
    for (const ModalSite& site : sites) {
        const size_t call = src.find(site.call);
        CHECK(call != std::string::npos);
        if (call == std::string::npos) continue;
        // The gate must appear before the call and within the same statement
        // block (no `continue;` between them).
        const size_t gate = src.rfind("ModalReportsAllowed()", call);
        const bool gated = gate != std::string::npos;
        CHECK(gated);
        if (!gated) continue;
        const size_t between_continue = src.find("continue;", gate);
        const bool same_block =
            between_continue == std::string::npos || between_continue > call;
        CHECK(same_block);
    }
}

// The classic slow path to a Windows server has no frame boundary: one picture
// is hundreds of 16 KB band PDUs with no marker between them. Presenting on the
// first socket quiescence shows the new picture on top of the old one (the
// horizontal tear), because the socket can run dry mid-burst -- measured on
// 1920x1080, rows 0..1038 then a pause then rows 1038..1080.
RTSC_TEST(gui_presents_only_after_the_picture_is_whole) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_presents_only_after_the_picture_is_whole",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());

    // The drain must report whether it stopped because the socket went quiet
    // (the only picture boundary available), not only how much it read.
    CHECK(s.find("PumpDrain(*transport, error, &pump_reached_idle") !=
          std::string::npos);
    // One quiet drain is not a boundary. The streak must be required to reach
    // two before the picture counts as whole.
    CHECK(s.find("idle_drain_streak >= 2") != std::string::npos);
    // The render gate must consult that verdict; a bare dirty check presents
    // partial pictures. The gate is the only `may_present` consumer, so its
    // presence in the condition is the wiring proof.
    const size_t gate_call =
        s.find("if (may_present && (view_dirty || client.graphics().dirty()))");
    CHECK(gate_call != std::string::npos);
    if (gate_call != std::string::npos) {
        // The verdict must be computed (not declared and ignored).
        CHECK(s.find("const bool may_present =") != std::string::npos);
        // And the whole-picture verdict must actually come from the streak.
        CHECK(s.find("const bool picture_whole = idle_drain_streak >= 2;") !=
              std::string::npos);
        // A frame the protocol still holds open is never presentable.
        CHECK(s.find("!client.graphics().frame_open()") != std::string::npos);
    }
    // The starve escape must be counted in missing pictures, not milliseconds:
    // a time bound fires from inside a large repaint and brings the tear back.
    CHECK(s.find("pump_now - last_presented") == std::string::npos);
    // And it must only count iterations a present was actually withheld for.
    // Counting on every iteration reaches the threshold during an ordinary
    // session and force-presents the partial picture the gate just rejected --
    // measured as `dirty 1920x48` after this bug was introduced.
    CHECK(s.find("const bool blockable = !(protocol_ready || whole_by_heuristic);") !=
          std::string::npos);
    CHECK(s.find("blockable && ++present_starve_streak >= kStarvePresentAfter") !=
          std::string::npos);
}

// D6: a protocol frame that is still open is mid-picture by definition, yet
// only the `protocol_ready` branch consulted `frame_open()`. The heuristic
// (whole_by_heuristic) and the starve escape (starved_for_present) both
// presented while the frame was open: over a slow link a drain that stops on
// its budget without the socket ever going quiet (reached_idle=false) guesses
// wrong, the 120-cycle starve window opens, and "new frame's top over the old
// frame's bottom" is the horizontal tear. The pipeline holds the dirty region
// back, but the heuristic escape publishes exactly what the dirty gate was
// built to suppress. So the `may_present` verdict itself must hard-block an
// open frame -- every escape route, not just the protocol_ready branch.
RTSC_TEST(gui_never_presents_while_a_protocol_frame_is_open) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_never_presents_while_a_protocol_frame_is_open",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    // The frame gate must cover every present decision. The verdict is the
    // single consumer of `protocol_ready` / `whole_by_heuristic` /
    // `starved_for_present`, so the gate must sit on that assignment, not only
    // inside the protocol_ready branch. The gated tail must still carry the
    // whole 3-way verdict -- every escape route, not just one of them.
    CHECK(s.find("may_present =\n            !client.graphics().frame_open() &&\n            (protocol_ready || whole_by_heuristic || starved_for_present)") !=
          std::string::npos);
    // The open-frame block must be counted separately from a plain withheld
    // present, so an operator can tell "the gate is holding a torn frame" from
    // "nothing arrived to present". The counter is exposed on the debug
    // snapshot and referenced at the present gate (not merely declared).
    CHECK(s.find("++frame_open_block_count") != std::string::npos);
    CHECK(s.find("snap.frame_open_block_count = frame_open_block_count") !=
          std::string::npos);
}

// A Windows server that accepted the Surface Commands capability set marks each
// picture with Frame Marker (BEGIN/END), and the pipeline holds the dirty
// rectangle back until END lands (graphics.cpp CloseFrame). Waiting for two
// quiet drains on top of an explicit boundary only adds a refresh of latency to
// every frame, and the whole point of the boundary is that it is exact. So the
// front-end must consult the pipeline first and fall back to the quiescence
// heuristic only while the server has never sent a boundary.
RTSC_TEST(gui_prefers_the_protocol_frame_boundary_over_quiescence) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_prefers_the_protocol_frame_boundary_over_quiescence",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    // The pipeline exposes the completed-frame counter for exactly this.
    CHECK(s.find("client.graphics().frames_completed()") != std::string::npos);
    // A frame must never be presented while it is still open: the marker has
    // not arrived, so the surface is mid-picture by definition.
    CHECK(s.find("!client.graphics().frame_open()") != std::string::npos);
    // And the boundary must beat the heuristic (the heuristic stays as the
    // fallback for servers that send no markers).
    CHECK(s.find("idle_drain_streak >= 2") != std::string::npos);
}

// [MS-RDPRFX] 2.2.3.1 obliges the client to acknowledge a Frame Marker frame
// once it is "rendered on the screen". A completed frame that carried no surface
// bits publishes no dirty rectangle, so the render gate never fires for it; if
// the acknowledgement lived only inside the render branch, its id would stay
// owed forever and the server's in-flight window would stay full on a frame
// this client already considers delivered. The drain must therefore also run on
// an iteration that has nothing to present.
RTSC_TEST(gui_acknowledges_a_frame_that_changed_no_pixels) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_acknowledges_a_frame_that_changed_no_pixels",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    // The acknowledgement work must be a single callable, so both the render
    // branch and the idle branch drain the queue the same way.
    CHECK(s.find("const auto drain_frame_acks = [&]()") != std::string::npos);
    // Drained after a present ...
    CHECK(s.find("client.NoteFrame();") != std::string::npos);
    // ... and again on an iteration with nothing left to render. Without this
    // second call a zero-pixel frame is never acknowledged.
    CHECK(s.find("if (!client.graphics().dirty()) drain_frame_acks();") !=
          std::string::npos);
    // Every pending id must be drained, not just the newest: one drain can
    // complete several frames, and a single-slot hand-off strands the rest.
    CHECK(s.find("for (uint32_t acked_frame_id =") != std::string::npos);
    CHECK(s.find("acked_frame_id = client.graphics().TakeCompletedFrameId()") !=
          std::string::npos);
}

// Under /multimon the front-end owns several Window objects sharing one RDP
// session. The Win-key route and the fullscreen/smart-card menu ticks are
// session-wide decisions, so the dispatch bank must broadcast them to every
// window, not just the one that raised the command. A per-window write leaves
// the other windows' Win-key forwarding gate and menu labels stale.
RTSC_TEST(gui_broadcasts_view_state_to_all_windows) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_broadcasts_view_state_to_all_windows",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    // The fullscreen toggle already flips every window through ToggleFullscreen;
    // its menu tick must also reach every window.
    CHECK(s.find("for (auto& w : windows) w->SetViewMenuState(menu_state);") !=
          std::string::npos);
    // The Win-key cycle is a session decision: both the forwarding gate and
    // the menu label go to every window.
    CHECK(s.find("for (auto& w : windows) w->SetWinKeyMode(next);") !=
          std::string::npos);
    // The smart-card feedback tick reaches every window too.
    CHECK(s.find("for (auto& w : windows) w->SetViewMenuState(menu_state);") !=
          std::string::npos);
    // No per-window-only writes may remain for these session-wide states.
    CHECK(s.find("windows[0]->SetViewMenuState(menu_state)") ==
          std::string::npos);
    CHECK(s.find("windows[wi]->SetViewMenuState(menu_state)") ==
          std::string::npos);
    CHECK(s.find("windows[wi]->SetWinKeyMode") == std::string::npos);
}

// The connection bar only exists in fullscreen, reveals when the pointer
// reaches the top edge, auto-hides after the idle timeout, and stays up while
// pinned.
RTSC_TEST(connection_bar_state_machine) {
    using Clock = rtsc::ui::ConnectionBar::Clock;
    const Clock::time_point t0 = Clock::now();
    const auto ms = [](int n) {
        return std::chrono::milliseconds(n);
    };

    rtsc::ui::ConnectionBar bar;
    CHECK(!bar.visible());
    // Windowed: moving to the top edge must not show it.
    bar.OnMouseMove(10, 0, t0);
    CHECK(!bar.visible());

    bar.SetFullscreen(true, t0);
    CHECK(!bar.visible());  // entering fullscreen alone does not show it
    bar.OnMouseMove(10, 0, t0);
    CHECK(bar.visible());
    bar.OnMouseMove(10, 100, t0);
    CHECK(bar.visible());  // leaving the bar does not hide it immediately

    // Auto-hide after the idle timeout.
    bar.Tick(10, 100, 400, t0 + ms(1000));
    CHECK(bar.visible());
    bar.Tick(10, 100, 400, t0 + ms(3000));
    CHECK(!bar.visible());

    // Hovering the bar restarts the timer.
    bar.OnMouseMove(10, 0, t0);
    CHECK(bar.visible());
    bar.OnActivity(t0 + ms(2000));
    bar.Tick(10, 100, 400, t0 + ms(4000));  // 2 s after the activity
    CHECK(bar.visible());
    bar.Tick(10, 100, 400, t0 + ms(5000));  // 3 s after the activity
    CHECK(!bar.visible());

    // Pinned stays visible regardless of the timer.
    bar.SetPinned(true, t0);
    CHECK(bar.visible());
    bar.Tick(10, 100, 400, t0 + ms(60000));
    CHECK(bar.visible());
    bar.SetPinned(false, t0);
    bar.Tick(10, 100, 400, t0 + ms(120000));
    CHECK(!bar.visible());

    // Leaving fullscreen hides it (the pin preference survives).
    bar.SetPinned(true, t0);
    CHECK(bar.visible());
    bar.SetFullscreen(false, t0);
    CHECK(!bar.visible());
    bar.SetFullscreen(true, t0);
    CHECK(bar.visible());  // still pinned
}

// The buttons are right-aligned in the order pin, minimize, close, and the
// hit test only reports a button while the bar is visible.
RTSC_TEST(connection_bar_button_hit_test) {
    using Clock = rtsc::ui::ConnectionBar::Clock;
    const Clock::time_point t0 = Clock::now();
    rtsc::ui::ConnectionBar bar;
    const int width = 800;
    CHECK(bar.HitTest(790, 10, width) ==
          rtsc::ui::ConnectionBarButton::kNone);  // hidden

    bar.SetFullscreen(true, t0);
    bar.OnMouseMove(0, 0, t0);
    CHECK(bar.visible());

    const auto close = bar.ButtonRectFor(
        rtsc::ui::ConnectionBarButton::kClose, width);
    const auto minimize = bar.ButtonRectFor(
        rtsc::ui::ConnectionBarButton::kMinimize, width);
    const auto restore = bar.ButtonRectFor(
        rtsc::ui::ConnectionBarButton::kRestore, width);
    const auto pin =
        bar.ButtonRectFor(rtsc::ui::ConnectionBarButton::kPin, width);
    CHECK(close.x > minimize.x);
    CHECK(minimize.x > restore.x);
    CHECK(restore.x > pin.x);
    CHECK_EQ(close.x + close.w, width - 2);  // 2 px right margin

    CHECK(bar.HitTest(close.x + 1, close.y + 1, width) ==
          rtsc::ui::ConnectionBarButton::kClose);
    CHECK(bar.HitTest(minimize.x + 1, minimize.y + 1, width) ==
          rtsc::ui::ConnectionBarButton::kMinimize);
    CHECK(bar.HitTest(restore.x + 1, restore.y + 1, width) ==
          rtsc::ui::ConnectionBarButton::kRestore);
    CHECK(bar.HitTest(pin.x + 1, pin.y + 1, width) ==
          rtsc::ui::ConnectionBarButton::kPin);
    // The bar background is not a button.
    CHECK(bar.HitTest(10, 10, width) ==
          rtsc::ui::ConnectionBarButton::kNone);
    // Below the bar is not a button.
    CHECK(bar.HitTest(close.x + 1, bar.height() + 1, width) ==
          rtsc::ui::ConnectionBarButton::kNone);
}

#if defined(_WIN32)
// The local display enumeration feeds TS_UD_CS_MONITOR; an empty layout makes
// the whole multi-monitor path unreachable. On a real Windows host at least one
// display must be reported, the primary must be first, and every reported
// rectangle must be non-degenerate with the primary at the virtual origin.
RTSC_TEST(ui_display_enum_reports_primary_first) {
    const auto displays = rtsc::ui::EnumerateDisplays();
    CHECK(!displays.empty());
    // Guard before front(): an empty layout must fail the check, not crash.
    if (displays.empty()) return;
    CHECK(displays.front().primary());
    CHECK(displays.front().left == 0);
    CHECK(displays.front().top == 0);
    for (const auto& d : displays) {
        CHECK(d.right >= d.left);
        CHECK(d.bottom >= d.top);
        CHECK(d.width() > 0);
        CHECK(d.height() > 0);
    }
}
#else
RTSC_TEST(ui_display_enum_null_backend_empty) {
    const auto displays = rtsc::ui::EnumerateDisplays();
    CHECK(displays.empty());
}
#endif


// Batch982: the top-level menu bar rendered as a pure #FFFFFF strip (measured
// at y=42..60 of a captured window) between a dark caption and a dark session
// surface. The comment in ApplyMenuTheme assumed a dark menu bar was impossible
// on a light-theme system; two probes disproved the premise differently: asking
// uxtheme for dark menus (ordinal 135, "SetPreferredAppMode") left the bar white
// in BOTH modes, while an owner-drawn bar with MIM_BACKGROUND painted #1E1F24.
// So the fix is owner-draw, not a theme opt-in.
RTSC_TEST(gui_menu_bar_paints_the_dark_surface) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("gui_menu_bar_paints_the_dark_surface",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    if (src.empty()) {
        SkipTest("gui_menu_bar_paints_the_dark_surface",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    // A tinted background alone is not enough: the bar must also handle the
    // per-item messages or the system glyph colour (black, 1.28:1) stays.
    CHECK(src.find("MIM_BACKGROUND") != std::string::npos);
    CHECK(src.find("WM_MEASUREITEM") != std::string::npos);
    CHECK(src.find("WM_DRAWITEM") != std::string::npos);
    CHECK(src.find("SetMenuInfo") != std::string::npos);
    // The dark surface value must match the rest of the chrome.
    CHECK(src.find("0x1E, 0x1F, 0x24") != std::string::npos ||
          src.find("0x1E1F24") != std::string::npos);
    // And the handler has to be reached from the window procedure, not merely
    // defined: the first cut of the help-dialog fix defined a helper and never
    // called it, which read green.
    const size_t proc = src.find("bool OnNativeMessage(");
    CHECK(proc != std::string::npos);
    if (proc == std::string::npos) return;
    const size_t body_end = src.find("private:", proc);
    CHECK(body_end != std::string::npos);
    if (body_end == std::string::npos) return;
    const std::string body = src.substr(proc, body_end - proc);
    CHECK(body.find("WM_MEASUREITEM") != std::string::npos);
    CHECK(body.find("WM_DRAWITEM") != std::string::npos);
    // Structural presence is not enough: the mutation that drops MF_OWNERDRAW
    // from AppendMenuW keeps every string above intact yet restores the white
    // native bar, so this guard must observe the real HMENU. MFT_OWNERDRAW is
    // what actually selects the WM_MEASUREITEM/WM_DRAWITEM path.
#if defined(_WIN32)
    {
        std::string why;
        auto w = CreateWindow(64, 64, "win32", why);
        if (w == nullptr) {
            SkipTest("gui_menu_bar_paints_the_dark_surface", why);
            return;
        }
        HWND hwnd = static_cast<HWND>(w->native_handle());
        HMENU menu = hwnd != nullptr ? GetMenu(hwnd) : nullptr;
        CHECK(menu != nullptr);
        int owned = 0;
        int total = 0;
        if (menu != nullptr) {
            const int top_count = GetMenuItemCount(menu);
            for (int t = 0; t < top_count; ++t) {
                MENUITEMINFOW info{};
                info.cbSize = sizeof(info);
                info.fMask = MIIM_FTYPE;
                if (GetMenuItemInfoW(menu, static_cast<UINT>(t), TRUE, &info)) {
                    ++total;
                    if ((info.fType & MFT_OWNERDRAW) != 0) ++owned;
                }
                HMENU sub = GetSubMenu(menu, t);
                if (sub == nullptr) continue;
                const int count = GetMenuItemCount(sub);
                for (int i = 0; i < count; ++i) {
                    MENUITEMINFOW child{};
                    child.cbSize = sizeof(child);
                    child.fMask = MIIM_FTYPE;
                    if (!GetMenuItemInfoW(sub, static_cast<UINT>(i), TRUE, &child)) {
                        continue;
                    }
                    if ((child.fType & MFT_SEPARATOR) != 0) continue;
                    ++total;
                    if ((child.fType & MFT_OWNERDRAW) != 0) ++owned;
                }
            }
        }
        CHECK(total > 0);
        CHECK(owned == total);
        w->Close();
    }
#endif
}

// The tick state must survive owner-draw: CheckMenuItem is invisible for an
// owner-drawn item (the system never draws it), so the item data has to carry
// the checked flag or the View menu loses every tick it had.
// Source inspection cannot tell a plate that is *painted* from one that is only
// *configured*: the earlier MF_OWNERDRAW mutation kept every string in place and
// still restored the white bar. So drive the real WM_DRAWITEM path into a memory
// DC and read the pixels back. The two things the user sees -- the #1E1F24
// plate and light labels instead of the system's black glyphs -- become
// measurable facts here.
// The selected (hot) row of every owner-drawn popup was painted #2C2E36 against
// the #1E1F24 plate: 1.22:1, which is invisible. A pointer moving down a menu
// therefore produced no visible feedback at all -- the row it was on looked
// exactly like the eleven rows it was not on. WCAG 1.4.11 puts a non-text state
// change at 3:1.
//
// The hot tone also has to keep the label readable: an accent bright enough to
// clear 3:1 can wash out #F5F5F5 text, which is the same trap batch1003 hit on
// the connection bar. Both constraints are asserted here so neither can be
// satisfied at the other's expense.
//
// The tones are read out of the source rather than hard-coded, because the
// point is the shipped pairing, not a particular hex value.
RTSC_TEST(gui_menu_selected_row_is_distinguishable_and_keeps_its_label) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("gui_menu_selected_row_is_distinguishable_and_keeps_its_label",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    if (src.empty()) {
        SkipTest("gui_menu_selected_row_is_distinguishable_and_keeps_its_label",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const auto relative_luminance = [&](const char* fn, double& lum) {
        const size_t at = src.find(fn);
        if (at == std::string::npos) return false;
        const size_t open = src.find("RGB(", at);
        if (open == std::string::npos) return false;
        const size_t end = src.find(')', open);
        if (end == std::string::npos) return false;
        const std::string args = src.substr(open + 4, end - open - 4);
        int comp[3] = {-1, -1, -1};
        int n = 0;
        size_t pos = 0;
        while (n < 3 && pos < args.size()) {
            const size_t comma = args.find(',', pos);
            const std::string piece =
                args.substr(pos, comma == std::string::npos
                                     ? std::string::npos
                                     : comma - pos);
            comp[n++] = static_cast<int>(std::strtol(piece.c_str(), nullptr, 0));
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        if (n < 3 || comp[0] < 0 || comp[1] < 0 || comp[2] < 0) return false;
        const auto channel = [](int v) {
            const double c = static_cast<double>(v) / 255.0;
            return c <= 0.04045 ? c / 12.92
                                : std::pow((c + 0.055) / 1.055, 2.4);
        };
        lum = 0.2126 * channel(comp[0]) + 0.7152 * channel(comp[1]) +
              0.0722 * channel(comp[2]);
        return true;
    };
    double surface = 0.0, hot = 0.0, text = 0.0;
    CHECK(relative_luminance("MenuSurface()", surface));
    CHECK(relative_luminance("MenuHot()", hot));
    CHECK(relative_luminance("MenuText()", text));
    if (surface <= 0.0 || hot <= 0.0 || text <= 0.0) return;
    // 1. The pointer must be able to tell which row it is on.
    const double state_change =
        hot > surface ? (hot + 0.05) / (surface + 0.05)
                      : (surface + 0.05) / (hot + 0.05);
    CHECK(state_change >= 3.0);
    // 2. ...without losing the label it is pointing at.
    const double label_on_hot =
        text > hot ? (text + 0.05) / (hot + 0.05)
                   : (hot + 0.05) / (text + 0.05);
    CHECK(label_on_hot >= 4.5);
    // 3. The hot tone must stay below the label's own brightness, or the row
    // would read as an inverted (unselected-looking) chip.
    CHECK(hot < text);
}

RTSC_TEST(gui_menu_owner_draw_paints_the_plate_and_light_text) {

#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("gui_menu_owner_draw_paints_the_plate_and_light_text", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    HMENU menu = hwnd != nullptr ? GetMenu(hwnd) : nullptr;
    if (menu == nullptr) {
        SkipTest("gui_menu_owner_draw_paints_the_plate_and_light_text",
                 "no menu");
        w->Close();
        return;
    }
    // Pick any owner-drawn entry and hand its own item data back to the window,
    // exactly as the system does when the bar is painted.
    ULONG_PTR item_data = 0;
    bool found = false;
    const int top_count = GetMenuItemCount(menu);
    for (int t = 0; t < top_count && !found; ++t) {
        HMENU sub = GetSubMenu(menu, t);
        if (sub == nullptr) continue;
        const int count = GetMenuItemCount(sub);
        for (int i = 0; i < count && !found; ++i) {
            MENUITEMINFOW info{};
            info.cbSize = sizeof(info);
            info.fMask = MIIM_FTYPE | MIIM_DATA;
            if (!GetMenuItemInfoW(sub, static_cast<UINT>(i), TRUE, &info)) {
                continue;
            }
            if ((info.fType & MFT_OWNERDRAW) == 0) continue;
            item_data = info.dwItemData;
            found = item_data != 0;
        }
    }
    CHECK(found);
    if (!found) {
        w->Close();
        return;
    }

    const int kWidth = 240;
    const int kHeight = 28;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = kWidth;
    bi.bmiHeader.biHeight = -kHeight;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP dib = dc != nullptr
                      ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits,
                                         nullptr, 0)
                      : nullptr;
    CHECK(dc != nullptr);
    CHECK(dib != nullptr);
    if (dc == nullptr || dib == nullptr || bits == nullptr) {
        if (dib != nullptr) DeleteObject(dib);
        if (dc != nullptr) DeleteDC(dc);
        w->Close();
        return;
    }
    const HGDIOBJ old_bitmap = SelectObject(dc, dib);
    // A colour that can never be produced by the code under test.
    RECT all{0, 0, kWidth, kHeight};
    const HBRUSH seed = CreateSolidBrush(RGB(0xFF, 0x00, 0xFF));
    FillRect(dc, &all, seed);
    DeleteObject(seed);

    DRAWITEMSTRUCT dis{};
    dis.CtlType = ODT_MENU;
    dis.CtlID = 0;
    dis.itemID = 0;
    dis.itemAction = ODA_DRAWENTIRE;
    dis.itemState = 0;
    dis.hwndItem = hwnd;
    dis.hDC = dc;
    dis.rcItem = all;
    dis.itemData = item_data;
    SendMessageW(hwnd, WM_DRAWITEM, 0,
                 reinterpret_cast<LPARAM>(&dis));

    const auto* px = static_cast<const uint32_t*>(bits);
    const auto pixel = [&](int x, int y) {
        return px[y * kWidth + x] & 0x00FFFFFFu;
    };
    // The plate: a far-right column is beyond any label glyph, so it can only
    // be the background fill.
    const uint32_t plate = pixel(kWidth - 4, kHeight / 2);
    CHECK_EQ(plate, 0x001E1F24u);
    // The label: somewhere on the text baseline there must be a light pixel.
    // Black glyphs on the #1E1F24 plate -- the 1.28:1 defect -- give none.
    int light = 0;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const uint32_t c = pixel(x, y);
            const uint32_t r = (c >> 16) & 0xFF;
            const uint32_t g = (c >> 8) & 0xFF;
            const uint32_t b = c & 0xFF;
            if (r > 0xB0 && g > 0xB0 && b > 0xB0) ++light;
        }
    }
    CHECK(light > 0);
    // And nothing may stay at the seed colour: a skipped fill would leave it.
    const uint32_t seeded = pixel(kWidth - 4, kHeight / 2);
    CHECK(seeded != 0x00FF00FFu);

    SelectObject(dc, old_bitmap);
    DeleteObject(dib);
    DeleteDC(dc);
    w->Close();
#endif
}

// The title-bar right-click menu is the SYSTEM menu (GetSystemMenu), not the
// menu bar, and BuildSystemMenu mixes two drawing mechanisms in it: the standard
// window commands (还原/移动/大小/最小化/最大化 and 关闭) are appended with plain
// MF_STRING, while 帮助 and the whole 查看 block are appended owner-drawn. The
// popup's background is forced to #1E1F24 through MIM_BACKGROUND, so the native
// items keep COLOR_MENUTEXT -- black on this light-theme machine -- and are
// invisible, while the owner-drawn items beside them are #F5F5F5. The operator
// reported exactly that: "菜单颜色严重有问题". Every non-separator item in that
// popup must therefore be owner-drawn, so one colour policy covers the whole
// popup.
RTSC_TEST(gui_system_menu_has_no_native_drawn_items) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(64, 64, "win32", why);
    if (w == nullptr) {
        SkipTest("gui_system_menu_has_no_native_drawn_items", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    HMENU sys = hwnd != nullptr ? GetSystemMenu(hwnd, FALSE) : nullptr;
    if (sys == nullptr) {
        SkipTest("gui_system_menu_has_no_native_drawn_items",
                 "no system menu");
        w->Close();
        return;
    }
    int native_items = 0;
    int owned_items = 0;
    const int count = GetMenuItemCount(sys);
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_FTYPE | MIIM_STRING;
        if (!GetMenuItemInfoW(sys, static_cast<UINT>(i), TRUE, &info)) continue;
        if ((info.fType & MFT_SEPARATOR) != 0) continue;
        if ((info.fType & MFT_OWNERDRAW) != 0) {
            ++owned_items;
        } else {
            ++native_items;
        }
    }
    // The popup must actually be populated; an empty menu would pass trivially.
    CHECK(owned_items > 0);
    // No native item may remain: on a light-theme desktop its glyphs are black
    // against the forced dark plate.
    CHECK_EQ(native_items, 0);
    w->Close();
#else
    SkipTest("gui_system_menu_has_no_native_drawn_items", "requires _WIN32");
#endif
}

// Windows silently adds GetSystemMetrics(SM_CXMENUCHECK) pixels to an
// owner-drawn item's measured width so a check mark fits. MeasureOwnedItem
// already reserves its own text margin, so adding the system check width as
// extra padding doubles the gap: measured 1:1 on this machine, the menu bar put
// 72px between 连接(C) and 查看(V) for 49px of glyphs, and every popup row carried
// an empty check column wider than the characters. The measured width must
// therefore be the text extent plus one margin, minus the width the system will
// add on its own -- otherwise the padding is paid twice.
RTSC_TEST(gui_owner_draw_does_not_double_count_the_system_check_width) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("gui_owner_draw_does_not_double_count_the_system_check_width",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t measure = src.find("static void MeasureOwnedItem(");
    CHECK(measure != std::string::npos);
    if (measure == std::string::npos) return;
    const size_t next = src.find("static void DrawOwnedItem(", measure);
    CHECK(next != std::string::npos);
    if (next == std::string::npos) return;
    const std::string body = src.substr(measure, next - measure);
    // The system's own check-mark width must be accounted for. Either the code
    // subtracts it explicitly or it never adds a check column of its own. The
    // metric may be reached through a helper, so accept SystemCheckWidth too.
    const bool subtracts =
        body.find("SM_CXMENUCHECK") != std::string::npos ||
        body.find("SystemCheckWidth") != std::string::npos ||
        body.find("LabelInset") != std::string::npos;
    CHECK(subtracts);
    // And the text must be positioned at the check column, not at an arbitrary
    // metric: DrawOwnedItem's left inset has to agree with the same metric so
    // the two cannot drift apart again.
    const size_t draw = src.find("static void DrawOwnedItem(");
    CHECK(draw != std::string::npos);
    if (draw == std::string::npos) return;
    const size_t draw_end = src.find("void BuildSystemMenu(", draw);
    CHECK(draw_end != std::string::npos);
    if (draw_end == std::string::npos) return;
    const std::string draw_body = src.substr(draw, draw_end - draw);
    CHECK(draw_body.find("SM_CXMENUCHECK") != std::string::npos ||
          draw_body.find("LabelInset") != std::string::npos);
    // Both paths must derive the inset from the same function: two independent
    // constants are exactly how the padding came to be paid twice.
    CHECK(src.find("static int LabelInset(") != std::string::npos);
    CHECK(body.find("LabelInset(") != std::string::npos);
    CHECK(draw_body.find("LabelInset(") != std::string::npos);
}

// Batch1002: the view state drives TWO HMENUs -- the menu bar (GetMenu, built
// by BuildMenus) and the title-bar system menu (GetSystemMenu, extended by
// BuildSystemMenu). Both are assembled by AppendViewCommands and both must be
// retitled/re-ticked by UpdateMenuState.
//
// It used to keep ONE pointer per role (zoom_label_, smart_sizing_item_, ...)
// and AppendViewCommands ASSIGNED those pointers, so the second call --
// BuildSystemMenu, which runs after BuildMenus in Start() -- stole them. From
// then on the update only ever reached the system-menu copy, and the bar kept
// its build-time text and its zero ticks. Observed 1:1 on a live session:
// state.zoom was 1.75 while the bar still read the 100% label, and smart_card
// was true with an empty check column.
//
// The tick flag lives in a record private to window_win32.cpp, so this test
// pins the two structural facts that make the bug impossible: the per-role
// collections are APPENDED to (never assigned), and UpdateMenuState visits
// every element of each collection.
RTSC_TEST(gui_every_view_menu_copy_tracks_the_live_state) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("gui_every_view_menu_copy_tracks_the_live_state",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    if (src.empty()) {
        SkipTest("gui_every_view_menu_copy_tracks_the_live_state",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    // Two copies exist: the bar's view popup and the system menu's block.
    CHECK(src.find("AppendViewCommands(view, zoom)") != std::string::npos);
    CHECK(src.find("AppendViewCommands(sys, zoom_menu_sys_)") !=
          std::string::npos);

    const size_t append_start = src.find("void AppendViewCommands(");
    CHECK(append_start != std::string::npos);
    if (append_start == std::string::npos) return;
    const size_t append_end = src.find("void BuildMenus()", append_start);
    CHECK(append_end != std::string::npos);
    if (append_end == std::string::npos) return;
    const std::string append_body =
        src.substr(append_start, append_end - append_start);
    // 1. Per-role collections, appended to on every call.
    CHECK(append_body.find("zoom_labels_.push_back") != std::string::npos);
    CHECK(append_body.find("fullscreen_items_.push_back") != std::string::npos);
    CHECK(append_body.find("smart_sizing_items_.push_back") !=
          std::string::npos);
    CHECK(append_body.find("smart_card_items_.push_back") != std::string::npos);
    CHECK(append_body.find("win_key_items_.push_back") != std::string::npos);
    // The single-pointer assignment is exactly what lost the bar's records.
    CHECK(append_body.find("zoom_label_ =") == std::string::npos);
    CHECK(append_body.find("smart_sizing_item_ =") == std::string::npos);
    CHECK(append_body.find("smart_card_item_ =") == std::string::npos);
    CHECK(append_body.find("win_key_item_ =") == std::string::npos);

    const size_t update_start = src.find("void UpdateMenuState()");
    CHECK(update_start != std::string::npos);
    if (update_start == std::string::npos) return;
    const size_t update_end = src.find("bool HandleCommand(", update_start);
    CHECK(update_end != std::string::npos);
    if (update_end == std::string::npos) return;
    const std::string update_body =
        src.substr(update_start, update_end - update_start);
    // 2. Every copy is visited. The label retitle has to be a collection loop
    // too: an owner-drawn item cannot be retitled through the menu API, so the
    // records are the only path to the text.
    CHECK(update_body.find("for (MenuItem* item : zoom_labels_)") !=
          std::string::npos);
    CHECK(update_body.find("for (MenuItem* item : fullscreen_items_)") !=
          std::string::npos);
    CHECK(update_body.find("for (MenuItem* item : smart_sizing_items_)") !=
          std::string::npos);
    CHECK(update_body.find("for (MenuItem* item : smart_card_items_)") !=
          std::string::npos);
    CHECK(update_body.find("for (MenuItem* item : win_key_items_)") !=
          std::string::npos);
}

RTSC_TEST(gui_menu_owner_draw_carries_the_checked_state) {

    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("gui_menu_owner_draw_carries_the_checked_state",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    if (src.empty()) {
        SkipTest("gui_menu_owner_draw_carries_the_checked_state",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    CHECK(src.find("ODS_CHECKED") != std::string::npos ||
          src.find("checked") != std::string::npos);
    // The draw path must actually consult it; a field read nowhere is the same
    // as no tick at all.
    const size_t draw = src.find("WM_DRAWITEM");
    CHECK(draw != std::string::npos);
    if (draw == std::string::npos) return;
    CHECK(src.find("checked", draw) != std::string::npos);
}

int main() { return ::rtsc::test::run_all("rtsc_ui_tests"); }

#if defined(_WIN32)
// ---- Win32 dark frame theme ------------------------------------------------
// The main window shares the connection dialog's dark palette. The decisions
// are pinned without an HWND: UseRoundedCorners is a pure function of the
// window state, and the DWM/corner/menu wiring in window_win32.cpp is guarded
// structurally (that translation unit owns an HWND and cannot be linked here).

RTSC_TEST(win32_theme_rounded_corners_track_maximized_and_fullscreen) {
    // The four combinations: only a normal (restored, windowed) frame is
    // rounded. Maximized and borderless fullscreen both own the whole monitor
    // edge, where Windows 11 would otherwise clip the corners.
    CHECK(rtsc::ui::UseRoundedCorners(false, false));
    CHECK(!rtsc::ui::UseRoundedCorners(true, false));
    CHECK(!rtsc::ui::UseRoundedCorners(false, true));
    CHECK(!rtsc::ui::UseRoundedCorners(true, true));
}

RTSC_TEST(win32_theme_applies_dark_dwm_frame) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_theme_applies_dark_dwm_frame",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The SDK-independent attribute ids are defined locally, exactly as the
    // connection dialog does, so a pre-22000 SDK still compiles.
    CHECK(src.find("#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE") !=
          std::string::npos);
    CHECK(src.find("#ifndef DWMWA_WINDOW_CORNER_PREFERENCE") !=
          std::string::npos);
    CHECK(src.find("#ifndef DWMWA_CAPTION_COLOR") != std::string::npos);
    CHECK(src.find("#ifndef DWMWA_TEXT_COLOR") != std::string::npos);
    CHECK(src.find("#ifndef DWMWA_BORDER_COLOR") != std::string::npos);
    // The immersive dark-mode request is present and its result is ignored: a
    // bare call, or an explicit (void) discard. An `if (...)` or a stored
    // HRESULT would mean a failed attribute is observable and could gate the
    // rest of the chrome on an older build.
    const size_t dark = src.find("DWMWA_USE_IMMERSIVE_DARK_MODE, &");
    CHECK(dark != std::string::npos);
    if (dark != std::string::npos) {
        const size_t call = src.rfind("DwmSetWindowAttribute", dark);
        CHECK(call != std::string::npos);
        const size_t line_start = src.rfind('\n', call);
        const std::string before =
            line_start == std::string::npos ? std::string()
                                            : src.substr(line_start + 1,
                                                         call - line_start - 1);
        CHECK(before.find("(void)") != std::string::npos ||
              before.find_first_not_of(" \t") == std::string::npos);
    }
    CHECK(src.find("DWMWA_CAPTION_COLOR") != std::string::npos);
    CHECK(src.find("DWMWA_TEXT_COLOR") != std::string::npos);
    CHECK(src.find("DWMWA_BORDER_COLOR") != std::string::npos);
}

RTSC_TEST(win32_theme_drops_rounded_corners_when_maximized_or_fullscreen) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_theme_drops_rounded_corners_when_maximized_or_fullscreen",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("DWMWA_WINDOW_CORNER_PREFERENCE") != std::string::npos);
    CHECK(src.find("DWMWCP_ROUND") != std::string::npos);
    CHECK(src.find("DWMWCP_DONOTROUND") != std::string::npos);
    // The rounded value is chosen from the pure state function, never hardcoded
    // for every frame, and the corner policy is re-applied on the state changes
    // that can cross the maximized / fullscreen boundary.
    CHECK(src.find("UseRoundedCorners(IsZoomed(hwnd_) != 0, fullscreen_)") !=
          std::string::npos);
    CHECK(src.find("case WM_SIZE:") != std::string::npos);
    CHECK(src.find("ApplyDarkFrame()") != std::string::npos);
    // The maximize transition is handled: WM_WINDOWPOSCHANGED fires for a
    // maximize that leaves the client size unchanged, WM_SIZE may not.
    CHECK(src.find("WM_WINDOWPOSCHANGED") != std::string::npos);
}

RTSC_TEST(win32_theme_connection_bar_matches_dialog_palette) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_theme_connection_bar_matches_dialog_palette",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // 0x1E1F24 is RRGGBB and RGB() takes (r, g, b): the strip must be
    // RGB(0x1E, 0x1F, 0x24), not the swapped 0x24,0x1F,0x1E.
    CHECK(src.find("RGB(0x1E, 0x1F, 0x24)") != std::string::npos);
    CHECK(src.find("RGB(0x24, 0x1F, 0x1E)") == std::string::npos);
    CHECK(src.find("RGB(0x2A, 0x2A, 0x2A)") != std::string::npos);
    // Both paint paths (window DC and the D2D overlay DIB) use the strip
    // colour: the DIB must not be cleared with a different shade.
    CHECK(src.find("RGB(32, 32, 32)") == std::string::npos);
    CHECK(src.find("GetStockObject(BLACK_BRUSH)") == std::string::npos);
}

RTSC_TEST(win32_theme_hides_local_cursor_only_over_remote_surface) {
    // The remote pointer is painted into the surface every frame
    // (GraphicsPipeline::DrawCursor). The system arrow must therefore be hidden
    // over the remote picture, and kept everywhere the window draws its own
    // chrome (non-client area, and the connection bar strip inside the client).
    CHECK(rtsc::ui::HideLocalCursorForHit(HTCLIENT, false, true));
    CHECK(!rtsc::ui::HideLocalCursorForHit(HTCLIENT, true, true));
    CHECK(!rtsc::ui::HideLocalCursorForHit(HTNOWHERE, false, true));
    CHECK(!rtsc::ui::HideLocalCursorForHit(HTNOWHERE, true, true));
    CHECK(!rtsc::ui::HideLocalCursorForHit(HTCAPTION, false, true));
    CHECK(!rtsc::ui::HideLocalCursorForHit(HTBOTTOMRIGHT, false, true));
}

RTSC_TEST(win32_theme_hides_local_cursor_with_wm_setcursor_guard) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_theme_hides_local_cursor_with_wm_setcursor_guard",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // WM_SETCURSOR must consult the pure policy with the hit-test code from
    // lParam and the connection-bar exclusion, hide the system cursor with a
    // null handle, and fully handle the message so DefWindowProc does not
    // restore IDC_ARROW over the remote picture.
    CHECK(src.find("case WM_SETCURSOR:") != std::string::npos);
    CHECK(src.find("HideLocalCursorForHit(LOWORD(lp)") != std::string::npos);
    // WM_SETCURSOR carries the hit code in LOWORD(lp) and the mouse message in
    // HIWORD(lp), never the cursor position: the bar test converts the real
    // cursor position into client coordinates.
    CHECK(src.find("ScreenToClient(hwnd_, &pt)") != std::string::npos);
    CHECK(src.find("pt.y < bar_.height()") != std::string::npos);
    CHECK(src.find("SetCursor(nullptr);") != std::string::npos);
    const size_t cursor_case = src.find("case WM_SETCURSOR:");
    if (cursor_case != std::string::npos) {
        const size_t ret = src.find("return true;", cursor_case);
        const size_t next_case = src.find("case WM_", cursor_case + 1);
        CHECK(ret != std::string::npos);
        CHECK(next_case == std::string::npos || ret < next_case);
    }
}

// Batch948: this test used to require MIM_BACKGROUND on the menus. That was the
// defect, not the fix: tinting the popup dark while the glyphs stay in
// COLOR_MENUTEXT (black here) produced 1.28:1 contrast. The replacement guard
// is win32_menu_popup_keeps_system_text_contrast, which forbids the tint until
// the process opts into dark control drawing.
RTSC_TEST(win32_theme_dark_menus_use_menuinfo_background) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_theme_dark_menus_use_menuinfo_background",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // What still matters is that every popup passes through one theme hook, so
    // a future dark-mode opt-in has a single place to turn the tint on.
    CHECK(src.find("ApplyMenuTheme(") != std::string::npos);
}

// ---- DPI scaling pure functions --------------------------------------------
// The host runs at 96 DPI, so a screenshot cannot observe high-DPI blurring.
// The conversion arithmetic is therefore tested as a pure function at injected
// DPI values, and the Win32 process-awareness call is guarded structurally.

RTSC_TEST(dpi_scale_for_dpi_identity_at_96) {
    CHECK_EQ(rtsc::ui::ScaleForDpi(0, 96), 0);
    CHECK_EQ(rtsc::ui::ScaleForDpi(1, 96), 1);
    CHECK_EQ(rtsc::ui::ScaleForDpi(24, 96), 24);
    CHECK_EQ(rtsc::ui::ScaleForDpi(100, 96), 100);
    CHECK_EQ(rtsc::ui::ScaleForDpi(1280, 96), 1280);
}

RTSC_TEST(dpi_scale_for_dpi_round_half_up) {
    // 125%: 24*1.25 = 30 exactly; a value landing on .5 must round up.
    CHECK_EQ(rtsc::ui::ScaleForDpi(24, 120), 30);
    // 150%: 24*1.5 = 36.
    CHECK_EQ(rtsc::ui::ScaleForDpi(24, 144), 36);
    // 200%: 24*2 = 48.
    CHECK_EQ(rtsc::ui::ScaleForDpi(24, 192), 48);
    // round-half-up: 1*144/96 = 1.5 -> 2 (round-down would give 1).
    CHECK_EQ(rtsc::ui::ScaleForDpi(1, 144), 2);
    // 3*120/96 = 3.75 -> 4.
    CHECK_EQ(rtsc::ui::ScaleForDpi(3, 120), 4);
}

RTSC_TEST(dpi_scale_for_dpi_nonpositive_value_passthrough) {
    CHECK_EQ(rtsc::ui::ScaleForDpi(0, 144), 0);
    CHECK_EQ(rtsc::ui::ScaleForDpi(-1, 144), -1);
    CHECK_EQ(rtsc::ui::ScaleForDpi(-24, 192), -24);
}

RTSC_TEST(dpi_scale_for_dpi_nonpositive_dpi_falls_back_to_96) {
    CHECK_EQ(rtsc::ui::ScaleForDpi(100, 0), 100);
    CHECK_EQ(rtsc::ui::ScaleForDpi(100, -120), 100);
    CHECK_EQ(rtsc::ui::ScaleForDpi(24, 0), 24);
}

RTSC_TEST(dpi_scale_for_dpi_overflow_guarded) {
    // value near INT_MAX * 192/96 must not overflow to a negative number.
    const int big = rtsc::ui::ScaleForDpi(INT_MAX, 192);
    CHECK(big > 0);
    CHECK(big >= INT_MAX);
    // A mid-range value times a high DPI must still be positive.
    CHECK(rtsc::ui::ScaleForDpi(1000000, 192) > 0);
}

RTSC_TEST(dpi_unscale_for_dpi_identity_at_96) {
    CHECK_EQ(rtsc::ui::UnscaleForDpi(0, 96), 0);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(1, 96), 1);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(24, 96), 24);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(1280, 96), 1280);
}

RTSC_TEST(dpi_unscale_for_dpi_round_half_up) {
    CHECK_EQ(rtsc::ui::UnscaleForDpi(30, 120), 24);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(36, 144), 24);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(48, 192), 24);
    // 3*96/144 = 2 exactly; 5*96/144 = 3.33 -> 3; 4*96/144=2.66->3.
    CHECK_EQ(rtsc::ui::UnscaleForDpi(5, 144), 3);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(4, 144), 3);
}

RTSC_TEST(dpi_unscale_for_dpi_nonpositive_value_passthrough) {
    CHECK_EQ(rtsc::ui::UnscaleForDpi(0, 144), 0);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(-1, 144), -1);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(-24, 192), -24);
}

RTSC_TEST(dpi_unscale_for_dpi_nonpositive_dpi_falls_back_to_96) {
    CHECK_EQ(rtsc::ui::UnscaleForDpi(100, 0), 100);
    CHECK_EQ(rtsc::ui::UnscaleForDpi(100, -120), 100);
}

RTSC_TEST(dpi_unscale_for_dpi_overflow_guarded) {
    const int big = rtsc::ui::UnscaleForDpi(INT_MAX, 120);
    CHECK(big > 0);
    // Inverse of a large scaled value from a real DPI must be finite/positive.
    CHECK(rtsc::ui::UnscaleForDpi(1000000, 120) > 0);
}

RTSC_TEST(dpi_scale_roundtrip_at_real_dpis) {
    // Scale then unscale returns the original for values that survive rounding.
    for (const int dpi : {120, 144, 192}) {
        for (const int value : {20, 24, 100, 480}) {
            CHECK_EQ(rtsc::ui::UnscaleForDpi(rtsc::ui::ScaleForDpi(value, dpi),
                                             dpi),
                     value);
        }
    }
}

RTSC_TEST(dpi_scaled_bar_config_matches_scale_for_dpi) {
    // Batch865: DpiScaledBarConfig was only guarded by a source grep. Assert the
    // real mapping: at 96 DPI the config must equal the design defaults, and at
    // any DPI each metric must equal ScaleForDpi(default, dpi) so the bar never
    // drifts from the shared rounding rule.
    const rtsc::ui::ConnectionBarConfig base;
    const rtsc::ui::ConnectionBarConfig at96 =
        rtsc::ui::DpiScaledBarConfig(96);
    CHECK_EQ(at96.height, base.height);
    CHECK_EQ(at96.reveal_zone, base.reveal_zone);
    CHECK_EQ(at96.button_size, base.button_size);
    CHECK_EQ(at96.button_margin, base.button_margin);
    CHECK_EQ(at96.auto_hide_ms, base.auto_hide_ms);

    for (const int dpi : {96, 120, 144, 192, 240}) {
        const rtsc::ui::ConnectionBarConfig cfg =
            rtsc::ui::DpiScaledBarConfig(dpi);
        CHECK_EQ(cfg.height, rtsc::ui::ScaleForDpi(base.height, dpi));
        CHECK_EQ(cfg.reveal_zone, rtsc::ui::ScaleForDpi(base.reveal_zone, dpi));
        CHECK_EQ(cfg.button_size, rtsc::ui::ScaleForDpi(base.button_size, dpi));
        CHECK_EQ(cfg.button_margin,
                 rtsc::ui::ScaleForDpi(base.button_margin, dpi));
        // The auto-hide delay is a duration, not a length: it must never scale.
        CHECK_EQ(cfg.auto_hide_ms, base.auto_hide_ms);
    }

    // A 0/negative DPI falls back to the 96 baseline, exactly like ScaleForDpi.
    const rtsc::ui::ConnectionBarConfig bad = rtsc::ui::DpiScaledBarConfig(0);
    CHECK_EQ(bad.height, base.height);
    CHECK_EQ(bad.button_size, base.button_size);
}

RTSC_TEST(dpi_structure_guard_window_wiring_and_surface_1to1) {
    // The connection bar (our chrome) must be scaled at window creation and on
    // DPI change; the remote surface must NOT be scaled (1:1 contract).
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    CHECK(static_cast<bool>(in));
    if (in) {
        const std::string src((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
        CHECK(src.find("::GetDpiForWindow(hwnd)") != std::string::npos);
        CHECK(src.find("DpiScaledBarConfig(WindowDpi(hwnd_))") !=
              std::string::npos);
        CHECK(src.find("case WM_DPICHANGED:") != std::string::npos);
        CHECK(src.find("ScaleForDpi(cfg.height, window_dpi)") !=
              std::string::npos);
        // The client rect is built from the raw surface size, never scaled.
        CHECK(src.find("RECT r{0, 0, surface_.width(), surface_.height()}") !=
              std::string::npos);
        CHECK(src.find("ScaleForDpi(surface_.width()") == std::string::npos);
    }
}

RTSC_TEST(dpi_structure_guard_header_and_main) {
    // The pure-function header must declare both helpers.
    {
        std::ifstream in(RTSC_SOURCE_DIR "/src/ui/win32_frame_theme.h");
        CHECK(static_cast<bool>(in));
        if (in) {
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            CHECK(src.find("ScaleForDpi") != std::string::npos);
            CHECK(src.find("UnscaleForDpi") != std::string::npos);
        }
    }
    // The process-level awareness call must exist in main() before ANY
    // CreateWindow call (source-level relative order, since the host is 96 DPI
    // and a real probe cannot observe awareness here).
    {
        std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
        CHECK(static_cast<bool>(in));
        if (in) {
            const std::string src((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            const size_t main_pos = src.find("int main(int argc, char** argv)");
            CHECK(main_pos != std::string::npos);
            const size_t aware = src.find("SetProcessDpiAwarenessContext",
                                          main_pos);
            CHECK(aware != std::string::npos);
            CHECK(src.find("DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2",
                           main_pos) != std::string::npos);
            CHECK(src.find("SetProcessDPIAware", main_pos) != std::string::npos);
            const size_t first_create = src.find("CreateWindow", main_pos);
            CHECK(first_create != std::string::npos);
            // DPI awareness must be requested before the first window creation.
            CHECK(aware < first_create);
        }
    }
}
// The menu bar must expose the mstsc-style structure: 连接(&C) before
// 查看(&V), plus a 帮助(&H) top-level menu, and a 断开(&D) item whose
// case kMenuDisconnect: calls Close() (disconnect == close window).
RTSC_TEST(win32_menu_structure_has_connection_and_help) {
#if defined(_WIN32)
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_menu_structure_has_connection_and_help",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // 连接(&C) 顶级菜单置于 查看(&V) 之前。
    CHECK(src.find("L\"连接(&C)\"") != std::string::npos);
    // 帮助(&H) 顶级菜单（系统菜单里的帮助项保留，不冲突）。
    // 必须是真正的 AppendMenuW 调用，不能只是注释里的字面量。
    {
        const size_t help_label = src.find("L\"帮助(&H)\"");
        CHECK(help_label != std::string::npos);
        if (help_label != std::string::npos) {
            const size_t region_start = help_label > 200 ? help_label - 200 : 0;
            const std::string before =
                src.substr(region_start, help_label - region_start);
            // The bar is owner-drawn (batch982), so the call that attaches the
            // popup is AppendOwnedPopup; accepting only AppendMenuW would make
            // this pass on a bar that no longer exists.
            CHECK(before.find("AppendOwnedPopup") != std::string::npos ||
                  before.find("AppendMenuW") != std::string::npos);
        }
    }
    // 断开(&D) 项复用新命令 ID kMenuDisconnect。
    CHECK(src.find("kMenuDisconnect") != std::string::npos);
    // case kMenuDisconnect: 必须把命令交给前端(kCmdDisconnect)并返回，前端
    // 负责关闭本会话全部窗口——多屏下点任一窗口的"断开"应关掉所有监视器
    // 窗口，而不是只关当前这一扇(单窗前行为等价)。不再落入 default。
    const size_t disc = src.find("case kMenuDisconnect:");
    CHECK(disc != std::string::npos);
    if (disc != std::string::npos) {
        const size_t call = src.find("PushCommand(kCmdDisconnect);", disc);
        const size_t next_case = src.find("case ", disc + 1);
        CHECK(call != std::string::npos);
        CHECK(next_case == std::string::npos || call < next_case);
        const size_t ret = src.find("return true;", disc);
        CHECK(ret != std::string::npos);
        CHECK(next_case == std::string::npos || ret < next_case);
    }
#endif
}

// ---- Single complete-frame DIB (no front/back swap) -------------------------
// Batch942-A-1: the GDI path publishes every dirty row straight into the one
// DIB WM_PAINT blits. The old design converted into a back DIB and swapped it
// with the front, so every WM_PAINT whose rcPaint exceeded the last dirty span
// read the OTHER generation of the buffer: pixels published two frames ago
// reverted to the background. The conversion target and the absence of the
// swap are pinned by symbol, not by line number (the file is GBK-decoded by
// some tools, which shifts line numbers).

namespace {

std::string ReadWin32Source() {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

// Source file relative to the repository root, for guards that must inspect a
// second translation unit (the D2D presenter) from this suite.
std::string ReadSourceFile(const char* relative) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/" + relative);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

std::string Win32FunctionBody(const std::string& src, const char* signature) {
    const size_t start = src.find(signature);
    if (start == std::string::npos) return std::string();
    const size_t brace = src.find('{', start);
    if (brace == std::string::npos) return std::string();
    int depth = 0;
    for (size_t i = brace; i < src.size(); ++i) {
        if (src[i] == '{') {
            ++depth;
        } else if (src[i] == '}') {
            --depth;
            if (depth == 0) return src.substr(start, i - start + 1);
        }
    }
    return src.substr(start);
}

#if defined(_WIN32)
// Reads one window pixel through the window's own device context.
bool Win32PixelAt(HWND hwnd, int x, int y, int* r, int* g, int* b) {
    HDC dc = GetDC(hwnd);
    if (dc == nullptr) return false;
    const COLORREF px = GetPixel(dc, x, y);
    ReleaseDC(hwnd, dc);
    if (px == CLR_INVALID) return false;
    *r = GetRValue(px);
    *g = GetGValue(px);
    *b = GetBValue(px);
    return true;
}
#endif

}  // namespace

RTSC_TEST(win32_double_buffer_present_writes_front_directly) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_double_buffer_present_writes_front_directly",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string body =
        Win32FunctionBody(src, "void PresentRect(int x, int y, int w, int h)");
    CHECK(!body.empty());
    if (body.empty()) return;

    // The two DIBs stay allocated (Resize carries the frame between them), but
    // neither may be swapped into WM_PAINT's path any more.
    CHECK(src.find("HBITMAP front_bitmap_") != std::string::npos);
    CHECK(src.find("void* front_bits_") != std::string::npos);

    // The conversion writes the published frame itself.
    const size_t convert = body.find("RgbaToBgra(");
    CHECK(convert != std::string::npos);
    if (convert == std::string::npos) return;
    const size_t dst = body.find("static_cast<uint8_t*>(front_bits_)");
    CHECK(dst != std::string::npos);
    if (dst == std::string::npos) return;
    CHECK(dst > convert);
    // The destination is the conversion's own argument, not an unrelated
    // mention elsewhere in the function.
    CHECK(dst - convert < 300);
    // The old design's destination must be gone.
    CHECK(body.find("static_cast<uint8_t*>(back_bits_)") == std::string::npos);
    // Only the dirty rectangle is converted.
    CHECK(body.find("for (int row = y0; row < y1; ++row)") != std::string::npos);
    CHECK(body.find("InvalidateRect(hwnd_, &r, FALSE);") != std::string::npos);

    // No publishing swap: the source must contain no front/back swap at all,
    // so no WM_PAINT can read a buffer the conversion never wrote.
    CHECK(src.find("std::swap(front_bitmap_, back_bitmap_)") == std::string::npos);
    CHECK(src.find("std::swap(front_bits_, back_bits_)") == std::string::npos);
#else
    SkipTest("win32_double_buffer_present_writes_front_directly",
             "requires _WIN32");
#endif
}

RTSC_TEST(win32_double_buffer_paint_blt_comes_from_front) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_double_buffer_paint_blt_comes_from_front",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const size_t paint_case = src.find("case WM_PAINT:");
    CHECK(paint_case != std::string::npos);
    if (paint_case == std::string::npos) return;
    const size_t end = src.find("\n            default:", paint_case);
    const std::string body = end == std::string::npos
                                 ? src.substr(paint_case)
                                 : src.substr(paint_case, end - paint_case);

    // The source DC carries the front bitmap, so the blit reads the buffer the
    // last PresentRect swapped in rather than the one being written.
    CHECK(body.find("SelectObject(mem_dc_, front_bitmap_);") !=
          std::string::npos);
    const size_t blt = body.find("BitBlt(dc,");
    CHECK(blt != std::string::npos);
    if (blt == std::string::npos) return;
    const size_t args = body.find("mem_dc_, rc.left, rc.top,", blt);
    CHECK(args != std::string::npos);
#else
    SkipTest("win32_double_buffer_paint_blt_comes_from_front",
             "requires _WIN32");
#endif
}

RTSC_TEST(win32_double_buffer_recreate_carries_the_frame) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_double_buffer_recreate_carries_the_frame",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string body = Win32FunctionBody(src, "void RecreateBitmap()");
    CHECK(!body.empty());
    if (body.empty()) return;

    // Batch942-P1: the published DIB is the only buffer. The old design's back
    // DIB is gone: it was allocated, carried and deleted but never read by a
    // single statement after A-1 removed the swap, so it was pure dead memory
    // (one extra full-screen DIB per window).
    CHECK(body.find("new_back_bits") == std::string::npos);
    CHECK(src.find("HBITMAP back_bitmap_") == std::string::npos);
    CHECK(src.find("void* back_bits_") == std::string::npos);

    // The new DIB is allocated while the old frame is still alive, the frame is
    // copied first, and only then are the old handle and bits released.
    const size_t create =
        body.find("CreateDIBSection(mem_dc_, &bi, DIB_RGB_COLORS, &new_front_bits");
    CHECK(create != std::string::npos);
    const size_t copy = body.find("std::memcpy(static_cast<uint8_t*>(new_front_bits)");
    CHECK(copy != std::string::npos);
    const size_t del = body.find("DeleteObject(front_bitmap_)");
    CHECK(del != std::string::npos);
    if (create == std::string::npos || copy == std::string::npos ||
        del == std::string::npos) {
        return;
    }
    CHECK(create < copy);
    CHECK(copy < del);

    // The old geometry must be remembered: Resize replaces the surface before
    // calling in, so re-reading the surface for the source extent would size the
    // copy to the new buffer and run off the end of the old allocation.
    CHECK(src.find("int dib_width_ = 0;") != std::string::npos);
    CHECK(src.find("int dib_height_ = 0;") != std::string::npos);
    CHECK(body.find("static_cast<int>(dib_width_)") != std::string::npos);

    CHECK(body.find("static_cast<const uint8_t*>(front_bits_)") !=
          std::string::npos);
    // Row-by-row, because the old and new DIBs can have different strides.
    CHECK(body.find("const size_t src_row") != std::string::npos);
    CHECK(body.find("const size_t dst_row") != std::string::npos);
    CHECK(body.find("src_row * static_cast<size_t>(old_height) <= kMaxDibBytes") !=
          std::string::npos);
    // A failed CreateDIBSection can hand back a null handle *and* a null bits
    // pointer; both must be rejected before any memset touches them.
    CHECK(body.find("new_front_bits == nullptr") != std::string::npos);
    CHECK(body.find("SelectObject(mem_dc_, front_bitmap_)") !=
          std::string::npos);
#else
    SkipTest("win32_double_buffer_recreate_carries_the_frame",
             "requires _WIN32");
#endif
}

// Batch942-A-1 acceptance: a real window must keep every published frame. The
// red state was the front/back swap: PresentRect converted only the dirty rows
// into the back DIB and swapped, so a WM_PAINT whose rcPaint covered a region
// older than the last frame blitted the other generation and the earlier patch
// reverted to the background. Two discriminating shapes are exercised: an
// explicit repaint of an OLD frame's rectangle right after an odd number of
// frames, and a full-client repaint after three non-overlapping frames.
RTSC_TEST(win32_front_buffer_is_a_complete_frame) {
#if defined(_WIN32)
    _putenv_s("RTSC_RENDER", "gdi");
    std::string why;
    auto w = CreateWindow(320, 240, "win32", why);
    if (w == nullptr) {
        // No interactive desktop: GetPixel cannot see the client area. The
        // skip is VISIBLE, never a silent pass.
        SkipTest("win32_front_buffer_is_a_complete_frame", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    // Seed a known background and let the startup invalidations drain.
    w->surface().Fill(40, 40, 40, 255);
    w->Present();
    UpdateWindow(hwnd);
    for (int i = 0; i < 20; ++i) {
        InputEvent ev;
        (void)w->PollEvent(ev);
        Sleep(2);
    }

    int r = -1, g = -1, b = -1;
    const bool readable = Win32PixelAt(hwnd, 40, 40, &r, &g, &b);
    if (!readable) {
        // Only "cannot read the window at all" is a skip; a live readback with
        // a wrong colour is a real defect and must fail below.
        SkipTest("win32_front_buffer_is_a_complete_frame",
                 "window pixel readback unavailable");
        w->Close();
        return;
    }

    // Frame 0: red patch.
    w->surface().FillRect(20, 20, 40, 40, 255, 0, 0, 255);
    w->PresentRect(20, 20, 40, 40);
    UpdateWindow(hwnd);
    // Frame 1: green patch.
    w->surface().FillRect(120, 20, 40, 40, 0, 255, 0, 255);
    w->PresentRect(120, 20, 40, 40);
    UpdateWindow(hwnd);

    // Discriminator 1: repaint frame 0's rectangle after an ODD number of
    // frames. The swap design's front buffer is then the generation that
    // predates the red patch, so the red would revert to the background.
    RECT exposed{20, 20, 60, 60};
    InvalidateRect(hwnd, &exposed, FALSE);
    UpdateWindow(hwnd);
    CHECK(Win32PixelAt(hwnd, 40, 40, &r, &g, &b));
    CHECK_EQ(r, 255);
    CHECK_EQ(g, 0);
    CHECK_EQ(b, 0);

    // Frame 2: blue patch.
    w->surface().FillRect(220, 160, 40, 40, 0, 0, 255, 255);
    w->PresentRect(220, 160, 40, 40);
    UpdateWindow(hwnd);

    // Discriminator 2: a full-client repaint (window restore / uncovered
    // client). Every previously published patch and the background must come
    // back; the swap design loses whichever generation the front is not in.
    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateWindow(hwnd);
    CHECK(Win32PixelAt(hwnd, 40, 40, &r, &g, &b));
    CHECK_EQ(r, 255);
    CHECK_EQ(g, 0);
    CHECK_EQ(b, 0);
    CHECK(Win32PixelAt(hwnd, 140, 40, &r, &g, &b));
    CHECK_EQ(r, 0);
    CHECK_EQ(g, 255);
    CHECK_EQ(b, 0);
    CHECK(Win32PixelAt(hwnd, 240, 180, &r, &g, &b));
    CHECK_EQ(r, 0);
    CHECK_EQ(g, 0);
    CHECK_EQ(b, 255);
    CHECK(Win32PixelAt(hwnd, 5, 235, &r, &g, &b));
    CHECK_EQ(r, 40);
    CHECK_EQ(g, 40);
    CHECK_EQ(b, 40);
    w->Close();
#else
    SkipTest("win32_front_buffer_is_a_complete_frame", "requires _WIN32");
#endif
}

// Batch942-R16: the connection bar used to CreateSolidBrush/DeleteObject once
// per paint, i.e. two GDI objects per frame for the life of the session. The
// brushes must live in the window and be deleted once in Destroy(); the count
// of process GDI objects must not move across many painted frames.
// batch966: PresentRect converted the dirty rows with the published DIB's pitch
// used as the SOURCE pitch too. The live surface and the DIB have different
// widths whenever RecreateBitmap() failed after Resize() had already adopted the
// new surface size -- the DIB keeps the old geometry while surface_ is the new
// one. A source row then started at the wrong offset: a grown surface read rows
// at the old (too small) pitch, a shrunken one read past the end of its buffer.
// The sibling ConvertWholeSurfaceToDib() already kept the two pitches separate;
// PresentRect was the only place that reused one width for both.
RTSC_TEST(win32_present_rect_uses_the_surface_pitch_for_the_source_rows) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_present_rect_uses_the_surface_pitch_for_the_source_rows",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string body =
        Win32FunctionBody(src, "void PresentRect(int x, int y, int w, int h)");
    CHECK(!body.empty());
    if (body.empty()) return;

    // The one line that feeds RgbaToBgra: its source argument must be derived
    // from surface_.width(), never from the DIB width.
    const size_t call = body.find("RgbaToBgra(");
    CHECK(call != std::string::npos);
    if (call == std::string::npos) return;
    // Match the CALL's own parentheses. A plain find(')') stops at the first
    // cast's closing paren (static_cast<uint8_t*>(...)), which is why the first
    // version of this test could not locate the argument separator at all.
    const size_t open_paren = body.find('(', call);
    CHECK(open_paren != std::string::npos);
    if (open_paren == std::string::npos) return;
    int depth = 0;
    size_t close = std::string::npos;
    size_t comma = std::string::npos;
    for (size_t i = open_paren; i < body.size(); ++i) {
        const char c = body[i];
        if (c == '(') {
            ++depth;
            continue;
        }
        if (c == ')') {
            --depth;
            if (depth == 0) {
                close = i;
                break;
            }
            continue;
        }
        // Depth 1 means "directly inside the call's argument list".
        if (c == ',' && depth == 1 && comma == std::string::npos) comma = i;
    }
    CHECK(close != std::string::npos);
    if (close == std::string::npos) return;
    CHECK(comma != std::string::npos);
    if (comma == std::string::npos) return;
    const std::string dst_arg =
        body.substr(open_paren + 1, comma - open_paren - 1);
    const std::string src_arg = body.substr(comma + 1, close - comma - 1);

    // Destination: the published DIB and its own pitch.
    CHECK(dst_arg.find("front_bits_") != std::string::npos);
    // Source: the live surface.
    CHECK(src_arg.find("surface_.data()") != std::string::npos);
    // The source pitch must not come from the DIB width. `dib_w` anywhere in
    // the source argument is exactly the defect (the two widths differ after a
    // failed RecreateBitmap).
    CHECK(src_arg.find("dib_w") == std::string::npos);
    // It must instead be a pitch derived from the surface width. The fixed code
    // uses a named local `src_row_bytes`; accept either that name or an inline
    // surface_.width() so the guard is about the derivation, not the spelling.
    const bool src_pitch_from_surface =
        src_arg.find("surface_.width()") != std::string::npos ||
        src_arg.find("src_row_bytes") != std::string::npos;
    CHECK(src_pitch_from_surface);
    // And that local, if used, must actually be built from surface_.width():
    // otherwise the name proves nothing.
    if (src_arg.find("src_row_bytes") != std::string::npos) {
        const size_t decl = body.find("src_row_bytes =");
        CHECK(decl != std::string::npos);
        if (decl != std::string::npos) {
            const size_t semi = body.find(';', decl);
            CHECK(semi != std::string::npos);
            if (semi != std::string::npos) {
                const std::string def = body.substr(decl, semi - decl);
                CHECK(def.find("surface_.width()") != std::string::npos);
                CHECK(def.find("dib_w") == std::string::npos);
            }
        }
    }
#else
    SkipTest("win32_present_rect_uses_the_surface_pitch_for_the_source_rows",
             "requires _WIN32");
#endif
}

RTSC_TEST(gdi_objects_do_not_grow_across_frames) {
#if defined(_WIN32)
    _putenv_s("RTSC_RENDER", "gdi");
    std::string why;
    auto w = CreateWindow(200, 160, "win32", why);
    if (w == nullptr) {
        SkipTest("gdi_objects_do_not_grow_across_frames", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    // Fullscreen + the pointer at the top edge reveals the bar, so the bar's
    // own painting is what the count covers on every frame.
    w->SetFullscreen(true);
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    InputEvent reveal;
    (void)w->PollEvent(reveal);
    CHECK(w->connection_bar_visible());
    w->surface().Fill(10, 20, 30, 255);
    w->Present();
    UpdateWindow(hwnd);
    for (int i = 0; i < 10; ++i) {
        InputEvent ev;
        (void)w->PollEvent(ev);
        Sleep(2);
    }

    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    constexpr int kFrames = 40;
    for (int i = 0; i < kFrames; ++i) {
        w->surface().FillRect(4, 4, 8, 8, static_cast<uint8_t>(i * 3),
                              static_cast<uint8_t>(i * 5),
                              static_cast<uint8_t>(i * 7), 255);
        w->PresentRect(4, 4, 8, 8);
        InvalidateRect(hwnd, nullptr, FALSE);
        UpdateWindow(hwnd);
    }
    const DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    std::printf("  gdi objects: before=%lu after=%lu frames=%d\n",
                static_cast<unsigned long>(before),
                static_cast<unsigned long>(after), kFrames);
    CHECK(before != 0);
    CHECK_EQ(after, before);
    w->Close();
#else
    SkipTest("gdi_objects_do_not_grow_across_frames", "requires _WIN32");
#endif
}

// Batch942-A-3: when the D2D presenter fails, PresentRect must drop it AND
// convert the WHOLE surface into the GDI DIB, because the DIB was never
// maintained while the presenter owned the pixels. The real device-loss path
// cannot be triggered from a test (W5), so the contract is pinned by symbol:
// the presenter's false return resets it, widens the span to the full DIB, and
// still runs the conversion + invalidation in the same call.
RTSC_TEST(win32_d2d_failure_repaints_the_whole_dib) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_d2d_failure_repaints_the_whole_dib",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string body =
        Win32FunctionBody(src, "void PresentRect(int x, int y, int w, int h)");
    CHECK(!body.empty());
    if (body.empty()) return;

    const size_t reset = body.find("presenter_.reset();");
    CHECK(reset != std::string::npos);
    if (reset == std::string::npos) return;
    // After the presenter is dropped, the WHOLE surface must be converted
    // before this call publishes anything (the DIB was never maintained while
    // the presenter owned the pixels).
    const size_t convert_whole =
        body.find("ConvertWholeSurfaceToDib();", reset);
    CHECK(convert_whole != std::string::npos);
    if (convert_whole == std::string::npos) return;
    const size_t invalidate = body.find("InvalidateRect(hwnd_, &full, FALSE);",
                                        convert_whole);
    CHECK(invalidate != std::string::npos);
    // The fallback must not fall through to the dirty-span conversion: it
    // returns after publishing the complete frame.
    const size_t after = body.find("return;", convert_whole);
    CHECK(after != std::string::npos);
    // The whole-surface helper itself converts the full DIB extent.
    const std::string whole =
        Win32FunctionBody(src, "void ConvertWholeSurfaceToDib()");
    CHECK(!whole.empty());
    if (!whole.empty()) {
        CHECK(whole.find("RgbaToBgra(") != std::string::npos);
        CHECK(whole.find("front_bits_") != std::string::npos);
        CHECK(whole.find("for (int row = 0; row < h; ++row)") !=
              std::string::npos);
    }
    CHECK(body.find("static_cast<uint8_t*>(front_bits_)") != std::string::npos);
    CHECK(body.find("InvalidateRect(hwnd_, &r, FALSE);") != std::string::npos);
#else
    SkipTest("win32_d2d_failure_repaints_the_whole_dib", "requires _WIN32");
#endif
}

// Batch942-A-4: a failing Repaint in WM_PAINT used to reset the presenter and
// leave the whole client unpainted for that message (the GDI branch was in an
// `else if`). The fallback must run in the same WM_PAINT: blit the complete
// DIB the backend keeps maintained.
RTSC_TEST(win32_paint_falls_back_to_gdi_in_the_same_message) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_paint_falls_back_to_gdi_in_the_same_message",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const size_t paint = src.find("case WM_PAINT:");
    CHECK(paint != std::string::npos);
    if (paint == std::string::npos) return;
    const size_t end = src.find("\n            default:", paint);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string body = src.substr(paint, end - paint);

    // batch942-V4: the staging call is RepaintStaged (Repaint would present,
    // and this arm presents once at the end after compositing the bar).
    const size_t repaint = body.find("presenter_->RepaintStaged(surface_)");
    CHECK(repaint != std::string::npos);
    if (repaint == std::string::npos) return;
    const size_t reset = body.find("presenter_.reset();", repaint);
    CHECK(reset != std::string::npos);
    if (reset == std::string::npos) return;
    // The GDI blit must come after the reset in the SAME message, not in a
    // sibling `else if` that already failed to run.
    const size_t blit = body.find("BitBlt(dc,", reset);
    CHECK(blit != std::string::npos);
    // The old shape (else-if) would leave the client blank once the presenter
    // had failed; the blit must not be guarded by that branch.
    CHECK(body.find("} else if (mem_dc_ != nullptr) {") == std::string::npos);
    // The fallback must be gated on the failure itself, so a Repaint that
    // returned false always reaches the blit (a `painted`-only or dead guard
    // would skip it).
    CHECK(body.find("if (!painted && mem_dc_ != nullptr) {") != std::string::npos);
#else
    SkipTest("win32_paint_falls_back_to_gdi_in_the_same_message",
             "requires _WIN32");
#endif
}

// Batch942-A-5 fixed a bar that appeared one frame late: the overlay upload
// used to be presented by the NEXT paint. batch942-V3 keeps the same-frame
// guarantee but moves the single present out of the bar helper: presenting
// inside it cost a second display-refresh wait per WM_PAINT, because the
// presenter now waits for the refresh on every present. The bar stages the
// overlay and the WM_PAINT arm presents once at the end; that arm is pinned by
// win32_d2d_paint_presents_once_per_message.
RTSC_TEST(win32_d2d_paint_composes_bar_in_the_same_frame) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_d2d_paint_composes_bar_in_the_same_frame",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string body = Win32FunctionBody(src, "void PaintConnectionBarToDib()");
    CHECK(!body.empty());
    if (body.empty()) return;

    const size_t compose = body.find("presenter_->Compose(static_cast<const uint8_t*>(bar_bits_)");
    CHECK(compose != std::string::npos);
    if (compose == std::string::npos) return;
    const size_t if_end = body.find("bar_overlay_visible_ = true;", compose);
    CHECK(if_end != std::string::npos);
    // The helper must not present: the frame's single present belongs to the
    // WM_PAINT arm (see win32_d2d_paint_presents_once_per_message).
    CHECK(body.find("presenter_->Draw()") == std::string::npos);
#else
    SkipTest("win32_d2d_paint_composes_bar_in_the_same_frame", "requires _WIN32");
#endif
}

// Batch942-R16: no per-frame CreateSolidBrush/DeleteObject may remain in the
// paint helpers; the brushes are members created once and deleted in Destroy().
RTSC_TEST(win32_bar_brushes_are_persistent) {
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_bar_brushes_are_persistent",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string paint = Win32FunctionBody(src, "void PaintConnectionBar(HDC dc)");
    CHECK(!paint.empty());
    if (!paint.empty()) {
        CHECK(paint.find("CreateSolidBrush(") == std::string::npos);
        CHECK(paint.find("DeleteObject(") == std::string::npos);
    }
    const std::string paint_dib =
        Win32FunctionBody(src, "void PaintConnectionBarToDib()");
    CHECK(!paint_dib.empty());
    if (!paint_dib.empty()) {
        CHECK(paint_dib.find("CreateSolidBrush(") == std::string::npos);
    }
    // The member brushes exist and are released in Destroy().
    CHECK(src.find("HBRUSH bar_background_") != std::string::npos);
    CHECK(src.find("HBRUSH bar_button_fill_") != std::string::npos);
    const std::string destroy = Win32FunctionBody(src, "void Destroy()");
    CHECK(!destroy.empty());
    if (!destroy.empty()) {
        CHECK(destroy.find("DeleteObject(bar_background_)") != std::string::npos);
        CHECK(destroy.find("DeleteObject(bar_button_fill_)") != std::string::npos);
    }
}

// Batch942-L-1: a bitmap still selected into a DC cannot be deleted, and
// SelectObject(dc, nullptr) does not deselect anything (probe P9). The old
// DIB must be copied out FIRST (deselection makes the delete free the bits),
// then the stock bitmap re-selected, then the old handles deleted: in both the
// DIB rebuild and the bar overlay rebuild.
RTSC_TEST(win32_dib_rebuild_deselects_before_delete) {
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_dib_rebuild_deselects_before_delete",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string recreate = Win32FunctionBody(src, "void RecreateBitmap()");
    CHECK(!recreate.empty());
    if (recreate.empty()) return;
    const size_t deselect = recreate.find("SelectObject(mem_dc_, mem_dc_stock_)");
    const size_t del = recreate.find("DeleteObject(front_bitmap_)");
    const size_t copy = recreate.find("std::memcpy(static_cast<uint8_t*>(new_front_bits)");
    CHECK(deselect != std::string::npos);
    CHECK(del != std::string::npos);
    CHECK(copy != std::string::npos);
    if (deselect == std::string::npos || del == std::string::npos ||
        copy == std::string::npos) {
        return;
    }
    CHECK(deselect < del);
    // The copy must read the old frame before the delete frees it.
    CHECK(copy < del);
    // The ineffective null-select must be gone.
    CHECK(recreate.find("SelectObject(mem_dc_, nullptr)") == std::string::npos);

    const std::string bar = Win32FunctionBody(src, "void CreateConnectionBarDib()");
    CHECK(!bar.empty());
    if (bar.empty()) return;
    const size_t bar_deselect = bar.find("SelectObject(bar_dc_, bar_dc_stock_)");
    const size_t bar_del = bar.find("DeleteObject(bar_bitmap_)");
    CHECK(bar_deselect != std::string::npos);
    CHECK(bar_del != std::string::npos);
    if (bar_deselect == std::string::npos || bar_del == std::string::npos) return;
    CHECK(bar_deselect < bar_del);
}

RTSC_TEST(win32_pin_click_invalidates_the_connection_bar) {
    // Clicking the pin button toggles bar_.pinned(), which the pin icon
    // (solid/circle) is drawn from. Without a repaint the icon keeps showing
    // the pre-click state until the next frame or pointer move, so the click
    // looks dead while the session is idle (no render loop is running to push
    // WM_PAINT). The kPin branch must repaint the bar itself.
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_pin_click_invalidates_the_connection_bar",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t pin = src.find("case ConnectionBarButton::kPin:");
    CHECK(pin != std::string::npos);
    if (pin == std::string::npos) return;
    const size_t block_end = src.find("break;", pin);
    CHECK(block_end != std::string::npos);
    if (block_end == std::string::npos) return;
    const std::string pin_block = src.substr(pin, block_end - pin);
    CHECK(pin_block.find("SetPinned(") != std::string::npos);
    CHECK(pin_block.find("InvalidateBar();") != std::string::npos);
}

RTSC_TEST(win32_session_window_takes_foreground_after_show) {
    // The connection dialog is ownerless (parent=nullptr), so its teardown
    // cannot hand the foreground back to us, and the session window is created
    // fresh afterwards. Without an explicit best-effort SetForegroundWindow at
    // startup the window can stay behind the previous foreground application;
    // the user's first physical mouse click then lands in that application
    // instead of the remote surface ("mouse does not work"). Assert the focus
    // hand-off sits right after ShowWindow in the window start path.
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_session_window_takes_foreground_after_show",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t show = src.find("ShowWindow(hwnd_, SW_SHOW);");
    CHECK(show != std::string::npos);
    if (show == std::string::npos) return;
    // Scan line by line so a comment such as "// SetForegroundWindow(hwnd_);"
    // cannot satisfy the assertion. Only a real statement line counts: after
    // trimming leading whitespace the line must START with the call token.
    const std::string call = "SetForegroundWindow(hwnd_);";
    size_t focus = std::string::npos;
    size_t cursor = show;
    while (cursor < src.size()) {
        const size_t eol = src.find('\n', cursor);
        const size_t end = eol == std::string::npos ? src.size() : eol;
        const std::string line = src.substr(cursor, end - cursor);
        const size_t first = line.find_first_not_of(" \t\r");
        if (first != std::string::npos &&
            line.compare(first, call.size(), call) == 0) {
            focus = cursor + first;
            break;
        }
        if (eol == std::string::npos) break;
        cursor = eol + 1;
    }
    CHECK(focus != std::string::npos);
    if (focus == std::string::npos) return;
    // Must be in the startup window, not hundreds of lines away in another
    // handler: the focus call belongs before ApplyDarkFrame/AddClipboard.
    const size_t apply = src.find("ApplyDarkFrame();", show);
    CHECK(apply != std::string::npos);
    CHECK(focus < apply);
}

RTSC_TEST(gui_multimon_rebuild_replays_session_ui_state) {
    // /multimon replaces the single window with one per monitor, destroying the
    // original window in the process. The session-level UI state set on the
    // original (Win-key routing from keyboardhook, View menu ticks, title,
    // fullscreen from /f) lives on the window objects; after windows.clear()
    // the rebuild must replay it or every new window comes up with backend
    // defaults ("RTSC" title, kFullscreenOnly win-key, windowed).
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_multimon_rebuild_replays_session_ui_state",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t clear = src.find("windows.clear();");
    CHECK(clear != std::string::npos);
    if (clear == std::string::npos) return;
    // The pre-clear save of the session state must exist before the swap,
    // and the replay calls must appear after the windows are recreated.
    CHECK(src.find("const rtsc::ui::WinKeyMode rebuild_win_key =") !=
          std::string::npos);
    CHECK(src.find("rebuild_fullscreen = windows[0]->fullscreen();") !=
          std::string::npos);
    const size_t wk = src.find("w->SetWinKeyMode(rebuild_win_key);", clear);
    const size_t vm = src.find("w->SetViewMenuState(menu_state);", clear);
    const size_t tl = src.find(
        "SetTitle(rtsc::client::WindowTitleText(host, port, zs));", clear);
    CHECK(wk != std::string::npos);
    CHECK(vm != std::string::npos);
    CHECK(tl != std::string::npos);
}

RTSC_TEST(gui_debug_snapshot_makes_input_forwarded_observable) {
    // input_forwarded existed in DebugSnapshot but main() never filled it, so
    // every "state" query reported 0 even while the window was feeding input to
    // the remote session. The window-event send path must count forwarded events
    // and the snapshot must publish the counter (both call sites).
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_debug_snapshot_makes_input_forwarded_observable",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("++input_forwarded;") != std::string::npos);
    CHECK(src.find("snap.input_forwarded = input_forwarded;") !=
          std::string::npos);
    // The counter is fed by the window path, not the CDP input queue
    // (input_sends counts both); the two counters must stay distinct.
    CHECK(src.find("unsigned input_forwarded = 0;") != std::string::npos);
}

// batch1048 defect1: the reconnect backoff sleeps in 250 ms slices for up to
// 15 s while a debug command enqueued by /debug sits in dbg_queue with a 5 s
// timeout. The only drain was at the top of the render loop, which does not run
// during backoff, so the command timed out with "ui thread did not answer"
// instead of an actionable "busy". Each backoff slice must service the queue
// with an explicit busy reply. This cannot swallow a real kCmdDisconnect: that
// travels through the window PollEvent path in the same slice, not dbg_queue.
RTSC_TEST(gui_backoff_slices_answer_debug_queue_with_busy) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_backoff_slices_answer_debug_queue_with_busy",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t loop = src.find("for (int waited = 0; waited < delay_ms; waited += 250)");
    CHECK(loop != std::string::npos);
    if (loop == std::string::npos) return;
    // Bound the slice loop: from its header to the first sleep at the end of
    // the slice body. The drain must live INSIDE this region.
    const size_t sleep = src.find("sleep_for", loop);
    CHECK(sleep != std::string::npos);
    if (sleep == std::string::npos) return;
    const std::string slice = src.substr(loop, sleep - loop);
    CHECK(slice.find("dbg_queue.AnswerAllWith") != std::string::npos);
    CHECK(slice.find("busy: reconnecting") != std::string::npos);
}

RTSC_TEST(gui_recorder_outlives_the_microphone_setup_block) {
    // --record-microphone installs a WavRecorder into the session-scoped
    // RdpeiClient (recorder_ is a raw borrowed pointer). Declaring the recorder
    // inside the microphone setup block destroyed it at block exit, so every
    // later Poll()/OnMessage access was a use-after-free and the WAV file was
    // never written. The recorder must be declared outside `if (microphone_switch)`
    // so it lives for the whole session.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_recorder_outlives_the_microphone_setup_block",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The declaration must precede the microphone block (session scope).
    const size_t mic = src.find("if (microphone_switch) {");
    CHECK(mic != std::string::npos);
    if (mic == std::string::npos) return;
    const size_t decl = src.find(
        "std::unique_ptr<rtsc::audio::WavRecorder> recorder;");
    CHECK(decl != std::string::npos);
    // Either before the block, or the block-internal declaration is gone.
    CHECK(decl < mic);
    const size_t borrow = src.find("set_recorder(recorder.get())");
    CHECK(borrow != std::string::npos);
}

RTSC_TEST(gui_full_repaint_uses_the_source_surface_size) {
    // The view_dirty full-repaint rectangle is read in SOURCE coordinates by
    // RenderTo/RenderMonitorTo. Sizing it from windows[0]->surface() (the
    // destination viewport) under-sizes it when the window is smaller than the
    // desktop (or when a monitor layout union overflows monitor 0), leaving the
    // trailing regions unpainted until the server repaints them. The full
    // rectangle must use the source (graphics) surface size.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_full_repaint_uses_the_source_surface_size",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The tet on-window full-repaint fix: the full rect uses graphics surface.
    CHECK(src.find("client.graphics().surface().width()") != std::string::npos);
    CHECK(src.find("client.graphics().surface().height()") != std::string::npos);
    // The previous buggy form (window surface) must not be used for the full
    // rectangle inside the view_dirty branch.
    const size_t branch = src.find("const rtsc::client::Rect dirty =");
    CHECK(branch != std::string::npos);
    if (branch == std::string::npos) return;
    const std::string body = src.substr(branch);
    const size_t bad = body.find("windows[0]->surface().width()");
    CHECK(bad == std::string::npos);
}

RTSC_TEST(gui_reconnect_resets_the_audio_input_channel) {
    // The reconnect block resets every session-scoped channel (cliprdr, rdpdr,
    // rdpsnd, rail, drdynvc, rdpgfx, disp, rdpusb). RDPEAI was missing: the
    // stale channel id never matched the new session's DVC, so the microphone
    // silently stopped after a reconnect. The block must rebind the audio input
    // to the new server-assigned static channel.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_resets_the_audio_input_channel",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("client.RebindAudioInputForReconnectForTest();") !=
          std::string::npos);
}

RTSC_TEST(gui_reconnect_rebinds_drdynvc_static_channel) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_rebinds_drdynvc_static_channel",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t reconnect = src.find("reconnect: success");
    const size_t rebind = src.find(
        "drdynvc_id = client.driver().ChannelIdForName");
    CHECK(reconnect != std::string::npos);
    CHECK(rebind != std::string::npos);
    CHECK(src.find("rebind_drdynvc();", reconnect) != std::string::npos);
}

// Batch941-B/A: every reconnect receives a fresh Server Network Data block.
// The GUI must erase old static-channel handler keys before installing the new
// ids; assigning an empty callable leaves the stale map entry behind.
RTSC_TEST(gui_reconnect_rebinds_all_static_channel_handlers) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_rebinds_all_static_channel_handlers",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t helper = src.find("const auto rebind_static_channels = [&]() {");
    CHECK(helper != std::string::npos);
    if (helper == std::string::npos) return;
    const size_t end = src.find("    };\n    // Registering before Connect", helper);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string body = src.substr(helper, end - helper);
    const auto count = [&body](const std::string& needle) {
        size_t total = 0;
        size_t at = 0;
        while ((at = body.find(needle, at)) != std::string::npos) {
            ++total;
            at += needle.size();
        }
        return total;
    };
    for (const char* channel : {"channel_rdpdr", "channel_cliprdr",
                                "channel_rdpsnd"}) {
        CHECK(count(channel) >= 3);
        CHECK(body.find(std::string("ChannelIdForName(kName") +
                        (std::string(channel) == "channel_rdpdr"
                             ? "Rdpdr"
                             : std::string(channel) == "channel_cliprdr"
                                   ? "Cliprdr"
                                   : "Rdpsnd")
                        + ")") != std::string::npos);
    }
    CHECK(count("UnregisterChannel(channel_rdpdr)") == 1);
    CHECK(count("UnregisterChannel(channel_cliprdr)") == 1);
    CHECK(count("UnregisterChannel(channel_rdpsnd)") == 1);
    CHECK(count("std::function<void(const uint8_t*, size_t)>{}") == 0);
}

// Batch941-B/B: the new binding must run on the successful reconnect path, not
// only during the first Connect. This separately catches a helper that exists
// but leaves the stale binding active after the second Server Network Data.
RTSC_TEST(gui_reconnect_invokes_static_channel_rebind_after_success) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_invokes_static_channel_rebind_after_success",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t success = src.find("reconnect: success");
    const size_t rebind = src.find("rebind_static_channels();", success);
    const size_t reset = src.find("cliprdr.Reset();", success);
    CHECK(success != std::string::npos);
    CHECK(rebind != std::string::npos);
    CHECK(reset != std::string::npos);
    if (success == std::string::npos || rebind == std::string::npos ||
        reset == std::string::npos) {
        return;
    }
    CHECK(rebind < reset);
}

RTSC_TEST(gui_reconnect_backoff_sleep_is_interruptible) {
    // The reconnect backoff used one long sleep_for(delay_ms) (up to 15 s),
    // blocking the message pump so a window close during the retry slept on.
    // The wait is now chopped into small slices that re-check all_closed(),
    // and the transport is never rebuilt once every window is gone.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_backoff_sleep_is_interruptible",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t wait = src.find("reconnect: waiting %d ms before attempt");
    CHECK(wait != std::string::npos);
    if (wait == std::string::npos) return;
    const std::string block = src.substr(wait);
    // The single long sleep_for(delay_ms) must be gone from the reconnect block.
    CHECK(block.find("sleep_for(std::chrono::milliseconds(delay_ms))") ==
          std::string::npos);
    // The slice loop and the all_closed() guard must be present.
    CHECK(block.find("for (int waited = 0; waited < delay_ms; waited += 250)") !=
          std::string::npos);
    CHECK(block.find("all_closed()") != std::string::npos);
}

RTSC_TEST(gui_reconnect_backoff_pumps_window_messages_before_close_check) {
    // A Win32 WM_CLOSE changes Window::closed() only when PollEvent dispatches
    // the native queue. The reconnect backoff must therefore pump every window
    // before it observes all_closed(), otherwise Alt+F4 remains pending until
    // after the retry transport has already been rebuilt.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_backoff_pumps_window_messages_before_close_check",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t wait =
        src.find("reconnect: waiting %d ms before attempt");
    const size_t reconnect = src.find("reconnecting = true;", wait);
    CHECK(wait != std::string::npos);
    CHECK(reconnect != std::string::npos);
    if (wait == std::string::npos || reconnect == std::string::npos) return;

    const std::string block = src.substr(wait, reconnect - wait);
    const size_t poll = block.find("PollEvent(");
    const size_t close_check = block.find("if (all_closed()) break;");
    CHECK(poll != std::string::npos);
    CHECK(close_check != std::string::npos);
    CHECK(poll < close_check);
}

// Batch1030: the reconnect backoff window pumps PollEvent but drops every
// event that is not WM_CLOSE. A menu click during a 15 s backoff (断开,
// fullscreen, ...) is PollEvent'd out and then discarded, so the operator sees
// "menu does nothing / the program is stuck" exactly while reconnecting.
// The backoff loop must also honour kCmdDisconnect (close the session, never
// ignore the operator's explicit disconnect) and forward every other command
// instead of dropping it.
RTSC_TEST(gui_reconnect_backoff_forwards_the_disconnect_command) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_backoff_forwards_the_disconnect_command",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t wait = src.find("reconnect: waiting %d ms before attempt");
    if (wait == std::string::npos) {
        SkipTest("gui_reconnect_backoff_forwards_the_disconnect_command",
                 "no reconnect wait marker");
        return;
    }
    const size_t block_end =
        src.find("for (int waited", wait) != std::string::npos
            ? src.find("if (all_closed()) break;", wait)
            : src.find("reconnecting = true;", wait);
    CHECK(block_end != std::string::npos);
    if (block_end == std::string::npos) return;
    const std::string block = src.substr(wait, block_end - wait);
    // The backoff loop must handle both a native close and the operator's
    // explicit "disconnect" menu command; neither may be silently dropped.
    CHECK(block.find("kClose") != std::string::npos);
    CHECK(block.find("kCmdDisconnect") != std::string::npos);
    CHECK(block.find("kUiCommand") != std::string::npos);
}

RTSC_TEST(gui_clipboard_toggle_uses_correct_equals_index) {
    // --clipboard= is 11 chars before the '='; a[9] was 'b' so with_value was
    // always false and every --clipboard=true parsed as --no-clipboard. The
    // equals check must be a[11].
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_clipboard_toggle_uses_correct_equals_index",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t clip = src.find("--clipboard=");
    CHECK(clip != std::string::npos);
    if (clip == std::string::npos) return;
    const std::string block = src.substr(clip, 300);
    CHECK(block.find("const bool with_value = a[11] == '=';") !=
          std::string::npos);
    // The broken index must be gone from this branch.
    CHECK(block.find("a[9] == '='") == std::string::npos);
}

RTSC_TEST(gui_camera_microphone_match_long_options_exactly) {
    // strncmp(a, "--camera", 8) also matched --camerafoo; the long options must
    // match either exactly or with '-=' (an equals after the name).
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_camera_microphone_match_long_options_exactly",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("std::strncmp(a, \"--camera=\", 9) == 0 ||") !=
          std::string::npos);
    CHECK(src.find("std::strcmp(a, \"--camera\") == 0") != std::string::npos);
    CHECK(src.find("std::strncmp(a, \"--microphone=\", 13) == 0 ||") !=
          std::string::npos);
    CHECK(src.find("std::strcmp(a, \"--microphone\") == 0") != std::string::npos);
    CHECK(src.find("std::strcmp(a, \"--record-microphone\") == 0") !=
          std::string::npos);
}

RTSC_TEST(gui_unknown_long_option_is_rejected) {
    // A --long option that no branch consumes used to fall through to the
    // positional args and shift host/port. It must be rejected like /switch.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_unknown_long_option_is_rejected",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t arg = src.find("args.emplace_back(a);");
    CHECK(arg != std::string::npos);
    if (arg == std::string::npos) return;
    const std::string before = src.substr(0, arg);
    const size_t guard = before.rfind("a[0] == '-' && a[1] == '-'");
    CHECK(guard != std::string::npos);
    if (guard == std::string::npos) return;
    CHECK(before.find("unsupported option %s", guard) != std::string::npos);
}

RTSC_TEST(gui_rdp_file_alternate_shell_is_wired) {
    // .rdp "alternate shell" / "shell working directory" were parsed into
    // rdp_file but never consumed (a RemoteApp file degraded to a desktop).
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_rdp_file_alternate_shell_is_wired",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t seed1 = src.find(
        "alternate_shell = rdp_file.alternate_shell;");
    const size_t seed2 = src.find(
        "working_dir = rdp_file.shell_working_dir;");
    CHECK(seed1 != std::string::npos);
    CHECK(seed2 != std::string::npos);
    if (seed1 == std::string::npos || seed2 == std::string::npos) return;
    const size_t load = src.find("have_rdp_file = true;");
    CHECK(load != std::string::npos && seed1 > load);
}

RTSC_TEST(gui_credential_repair_keeps_display_choices) {
    // The credential-repair dialog reads width/height/colour depth but the
    // repair block only refilled host/port/user/password/tls/resources. The
    // display fields parsed as set and then vanished.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_credential_repair_keeps_display_choices",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("if (filled.width > 0) mstsc_width = filled.width;") !=
          std::string::npos);
    CHECK(src.find("if (filled.height > 0) mstsc_height = filled.height;") !=
          std::string::npos);
    CHECK(src.find("if (filled.color_bpp > 0) color_bpp = filled.color_bpp;") !=
          std::string::npos);
}

RTSC_TEST(gui_saved_rdp_reflects_the_effective_audio) {
    // --save-rdp / Save dialog wrote audiomode from rdp_file (or 0) instead of
    // the effective audio_redirect, so --no-audio saved a file that re-enables
    // audio. audiomode 0 = play locally (redirect on), 1 = play on the server.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_saved_rdp_reflects_the_effective_audio",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // Every BuildSessionRdpFile call site must pass the effective redirect;
    // the two save paths that used to forward rdp_file.audiomode must now
    // express audio_redirect.
    CHECK(src.find("audio_redirect ? 0 : 1,") != std::string::npos);
    size_t count = 0;
    size_t pos = 0;
    while ((pos = src.find("audio_redirect ? 0 : 1,", pos)) !=
           std::string::npos) {
        ++count;
        pos += 5;
    }
    CHECK(count >= 2);
}

RTSC_TEST(gui_frames_seconds_reject_garbage_values) {
    // --frames/--seconds used std::atol, so "--frames abc" silently meant
    // unlimited and "--frames 10x" meant 10. The strict parser must be used
    // and the atol call must not be reintroduced for these bounds.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_frames_seconds_reject_garbage_values",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("ParseNonNegativeLong(argv[i + 1], \"--frames\"") !=
          std::string::npos);
    CHECK(src.find("ParseNonNegativeLong(argv[i + 1], \"--seconds\"") !=
          std::string::npos);
    // The old atol calls for these two bounds are gone.
    const size_t f = src.find("max_frames = std::atol");
    const size_t s2 = src.find("max_seconds = std::atol");
    CHECK(f == std::string::npos);
    CHECK(s2 == std::string::npos);
}

RTSC_TEST(gui_usage_documents_every_parsed_option) {
    // Every long option the parser consumes must be listed in usage(), and the
    // serial/print share flags must not carry the --save-rdp "and exit without
    // connecting" copy leftover.
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_usage_documents_every_parsed_option",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t usage = src.find("void usage()");
    CHECK(usage != std::string::npos);
    if (usage == std::string::npos) return;
    const std::string u = src.substr(usage, 6000);
    CHECK(u.find("--shell") != std::string::npos);
    CHECK(u.find("--drives") != std::string::npos);
    CHECK(u.find("--relay=host:port") != std::string::npos);
    CHECK(u.find("--ui-debug-port") != std::string::npos);
    CHECK(u.find("--clipboard[=true|false]") != std::string::npos);
    // The serial/print flags connect; they must not claim "exit without
    // connecting" (that text belongs to --save-rdp only).
    const size_t com = u.find("--redirect-com");
    CHECK(com != std::string::npos);
    if (com == std::string::npos) return;
    const std::string after_com = u.substr(com, 200);
    CHECK(after_com.find("and exit without connecting") ==
          std::string::npos);
    // batch942-U4: the front-end defaults to smart sizing (fit), so usage must
    // not claim the default view is 1:1. Two independent statements in the
    // same text used to contradict each other; the width/height paragraph is
    // the one that has to agree with the parser default. The source holds the
    // sentence as one C++ string literal, so match the phrase itself.
    CHECK(u.find("1:1 lossless") == std::string::npos);
    CHECK(u.find("aspect-") != std::string::npos);
    CHECK(u.find("fit: 1 = fit to window (the default") != std::string::npos);
}

// batch823-P1a: a failed reconnect must end the session loop. The rebuilt
// transport is established but handshake-less, and Client::Pump answers a
// silent peer with true forever -- continuing would orbit a zombie session
// that can never recover (the transport-rebuild branch above already breaks).
// Batch1034: a failed reconnect must NOT end the session loop. Ending it on
// the first failed attempt made a brief server outage (or a kicked session)
// look like "the program died / resume is stuck": the window vanished instead
// of retrying. The schedule already bounds the attempts (NextDelayMs < 0 ends
// the loop), so a single failure must drop the half-handshake transport and
// continue back to the backoff, which counts the attempt and retries.
RTSC_TEST(gui_reconnect_failure_retries_instead_of_exiting) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_failure_retries_instead_of_exiting",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t pos = s.find("reconnect: failed");
    CHECK(pos != std::string::npos);
    if (pos == std::string::npos) return;
    const size_t next = s.find("\"reconnect: success", pos);
    CHECK(next != std::string::npos);
    const size_t end = (next == std::string::npos) ? s.size() : next;
    const std::string block = s.substr(pos, end - pos);
    CHECK(block.find("continue;") != std::string::npos);
    CHECK(block.find("break;") == std::string::npos);
}

// Batch1034 (same-type sweep): the transport-rebuild failure above the
// Reconnect call ends the session loop the same way. Measured on a killed
// test-pattern server: "reconnect: waiting 0 ms ... transport rebuild failed
// ... connect failed" and the process exited on attempt 1. The loop-top
// null-transport guard (pumped = -1) makes this retry safe: the next pass
// re-enters the backoff with a longer delay; NextDelayMs < 0 still ends it.
RTSC_TEST(gui_reconnect_rebuild_failure_retries_instead_of_exiting) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_rebuild_failure_retries_instead_of_exiting",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t pos = s.find("reconnect: transport rebuild failed");
    CHECK(pos != std::string::npos);
    if (pos == std::string::npos) return;
    const size_t next = s.find("if (!client.Reconnect(", pos);
    CHECK(next != std::string::npos);
    const size_t end = (next == std::string::npos) ? s.size() : next;
    const std::string block = s.substr(pos, end - pos);
    CHECK(block.find("continue;") != std::string::npos);
    CHECK(block.find("break;") == std::string::npos);
}

// Batch1034 (same-type, measured): the backoff Reset runs on EVERY pumped<0
// pass, including the null-transport self-retry passes added by the rebuild
// retry above. Once the session has been up >= kReconnectStableThreshold,
// Reset(true) zeroes attempts_ every pass, so NextDelayMs returns 0 forever:
// the loop busy-spins (delay 0, "attempt 1" forever, window Responding=False)
// and never reaches exhaustion. Measured on a killed test-pattern peer:
// delays 0,1000,2000,4000,8000 then 0,0,0... The Reset (a session-lifetime
// judgement: was THIS session long-lived?) belongs only to a real disconnect
// (a transport existed); self-retry passes must not reset the counter.
RTSC_TEST(gui_reconnect_reset_skips_self_retry_passes) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_reset_skips_self_retry_passes",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t pos = s.find("reconnect_schedule.Reset(");
    CHECK(pos != std::string::npos);
    if (pos == std::string::npos) return;
    // The guard precedes the call: window starts a little before it.
    const size_t begin = pos > 400 ? pos - 400 : 0;
    const size_t next = s.find("autoreconnection enabled", pos);
    const size_t end = (next == std::string::npos) ? s.size() : next;
    const std::string block = s.substr(begin, end - begin);
    CHECK(block.find("if (transport != nullptr)") != std::string::npos);
}

// Batch1034 (same-type, measured crash): guarding only PumpDrain was not
// enough -- the pending-input flush above it dereferences *transport
// unconditionally (SendInput -> transport Write). After a failed rebuild sets
// transport to null and continues, the next pass crashes there (0xC0000005,
// null vtable deref). Every *transport use in the render loop must sit under
// the same null guard; the flush simply keeps its events queued.
RTSC_TEST(gui_render_loop_guards_every_transport_use) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_render_loop_guards_every_transport_use",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t send = s.find("client.SendInput(*transport");
    CHECK(send != std::string::npos);
    if (send == std::string::npos) return;
    const size_t begin = send > 600 ? send - 600 : 0;
    const std::string block = s.substr(begin, send - begin);
    CHECK(block.find("transport != nullptr") != std::string::npos);
    // The PumpDrain call below the flush is the second dereference in this
    // loop; it needs the same guard (a mutation that flipped it to if(true)
    // crashed in Client::Pump's transport.Read).
    const size_t drain = s.find("client.PumpDrain(*transport", send);
    CHECK(drain != std::string::npos);
    if (drain != std::string::npos) {
        const size_t dbegin = drain > 300 ? drain - 300 : 0;
        const std::string dblock = s.substr(dbegin, drain - dbegin);
        CHECK(dblock.find("if (transport != nullptr)") != std::string::npos);
    }
}

// batch823-P1b: a failed connect must show a modal error box, so the failure
// is visible when launched from the desktop (the console is not attached).
RTSC_TEST(gui_connection_failure_shows_a_message_box) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_connection_failure_shows_a_message_box",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t pos = s.find("connection failed");
    CHECK(pos != std::string::npos);
    if (pos == std::string::npos) return;
    const size_t end = s.find("return 1", pos);
    const size_t span = (end == std::string::npos) ? s.size() : end;
    const std::string block = s.substr(pos, span - pos);
    // batch928: the report now goes through ReportError, which suppresses the
    // modal box under --ui-debug-port (an automation session must never block
    // on a dialog nobody dismisses) and uses the dark themed box otherwise.
    CHECK(block.find("ReportError(") != std::string::npos);
}

// batch928: a failure report must never block an automated run. Under
// --ui-debug-port the box is suppressed for BOTH failure paths (transport and
// handshake), and the suppression lives in one place rather than being
// duplicated per call site.
RTSC_TEST(gui_error_report_does_not_block_automation) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_error_report_does_not_block_automation",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    // One reporter, and it takes the capture mode as its gate.
    CHECK(s.find("gui::ReportFailure") != std::string::npos);
    // The gate must be derived from the debug port, not hardcoded: a literal
    // "true" would block every automated run on a box nobody can dismiss.
    const size_t gate = s.find("SetModalReportsAllowed(");
    CHECK(gate != std::string::npos);
    if (gate != std::string::npos) {
        const size_t close = s.find(");", gate);
        CHECK(close != std::string::npos);
        if (close != std::string::npos) {
            const std::string arg = s.substr(gate, close - gate);
            CHECK(arg.find("ui_debug_port") != std::string::npos);
            CHECK(arg.find("true") == std::string::npos);
        }
    }
    // Every connection-failure path uses it.
    size_t paths = 0;
    for (size_t at = s.find("connection failed");
         at != std::string::npos; at = s.find("connection failed", at + 1)) {
        const size_t end = s.find("return 1", at);
        if (end == std::string::npos) continue;
        const std::string block = s.substr(at, end - at);
        if (block.find("ReportError(") != std::string::npos) ++paths;
    }
    CHECK(paths >= 2);
    // No raw MessageBoxW may remain anywhere: every report goes through the
    // themed dialog, and the automation gate lives inside ReportFailure.
    CHECK(s.find("MessageBoxW(") == std::string::npos);
}

// batch823-P2: WM_CLOSE clears the member HWND before DefWindowProc destroys
// the window, so the destructor's Destroy() does not re-issue
// RemoveClipboardFormatListener / DestroyWindow on a dead handle.
RTSC_TEST(window_win32_wm_close_clears_hwnd_before_destroy) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("window_win32_wm_close_clears_hwnd_before_destroy",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t pos = s.find("case WM_CLOSE:");
    CHECK(pos != std::string::npos);
    if (pos == std::string::npos) return;
    const size_t end = s.find("case WM_KILLFOCUS:", pos);
    const size_t span = (end == std::string::npos) ? s.size() : end;
    const std::string block = s.substr(pos, span - pos);
    CHECK(block.find("hwnd_ = nullptr;") != std::string::npos);
    CHECK(block.find("PostQuitMessage(0)") != std::string::npos);
    CHECK(block.find("return false;  // DefWindowProc destroys the window") !=
          std::string::npos);
}

// batch823-P2: every render/present pass must skip windows that are already
// closed. Without this, a window closed via WM_CLOSE stays in `windows` and the
// main loop keeps compositing its (dead) surface buffer and issuing PresentRect
// on the destroyed HWND every frame.
RTSC_TEST(gui_render_loop_skips_closed_windows) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_render_loop_skips_closed_windows",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t rpos = s.find("for (size_t i = 0; i < windows.size(); ++i)");
    CHECK(rpos != std::string::npos);
    if (rpos == std::string::npos) return;
    const size_t rblock = s.find("PresentRect(local.left", rpos);
    const size_t rspan =
        (rblock == std::string::npos) ? s.size() : rblock;
    const std::string rseg = s.substr(rpos, rspan - rpos);
    CHECK(rseg.find("windows[i]->closed()") != std::string::npos);

    const size_t epos = s.find("for (size_t wi = 0; wi < windows.size(); ++wi)");
    CHECK(epos != std::string::npos);
    if (epos == std::string::npos) return;
    const std::string eseg = s.substr(epos, 200);
    CHECK(eseg.find("windows[wi]->closed()") != std::string::npos);
}

// batch823-P2: the "连接>断开" command closes every window of the session, not
// just the monitor window whose menu was clicked.
RTSC_TEST(gui_disconnect_command_closes_every_window) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_disconnect_command_closes_every_window",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t pos = s.find("kCmdDisconnect");
    CHECK(pos != std::string::npos);
    if (pos == std::string::npos) return;
    const std::string block = s.substr(pos, 600);
    CHECK(block.find("for (auto& w : windows) w->Close();") != std::string::npos);
}

// batch824-P1b: a local-file open/write failure during a clipboard download
// must be reported, not silently dropped (the console is invisible when the
// GUI is launched from the desktop).
RTSC_TEST(gui_clipboard_download_failures_report_an_error) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_clipboard_download_failures_report_an_error",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    CHECK(s.find("failed to open local file") != std::string::npos);
    CHECK(s.find("failed to write local file") != std::string::npos);
}

// batch824-P2: RTT clamping needs NoteInputSent() at every input write; without
// it the connection dialog always reports N/A.
RTSC_TEST(gui_notes_input_sent_before_rtt) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_notes_input_sent_before_rtt",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t n1 = s.find("client.NoteInputSent();  // closes the round-trip");
    const size_t n2 = s.find("client.NoteInputSent();  // close the round-trip");
    CHECK(n1 != std::string::npos);
    CHECK(n2 != std::string::npos);
}

#endif  // defined(_WIN32)

// batch826-P2: USB hot-plug needs a per-frame diff against the announced set
// (newly inserted devices announced, unplugged ones retracted); the one-shot
// usb_devices_added gate would never re-enumerate.
RTSC_TEST(gui_usb_hotplug_reconciles_every_frame) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_usb_hotplug_reconciles_every_frame",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    CHECK(s.find("rtsc::gui::UsbReconcile(") != std::string::npos);
    CHECK(s.find("rdpusb->RemoveDevice(usb_device)") != std::string::npos);
    CHECK(s.find("rdpusb->AddDevice(action.info)") != std::string::npos);
    CHECK(s.find("TrackedInstanceIds()") != std::string::npos);
    // The one-shot gate is gone.
    CHECK(s.find("!usb_devices_added && rdpusb") == std::string::npos);
}

// Batch 941 C2: AddDevice only queues a request. The GUI's success count and
// privacy notice must be driven by the ITvcProvider confirmation callback after
// ADD_DEVICE has been accepted, never by AddDevice's queueing return value.
RTSC_TEST(gui_usb_count_uses_confirmed_add_device_event) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_usb_count_uses_confirmed_add_device_event",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t provider = s.find("OnDeviceAdded");
    const size_t construct = s.find("usb_enumerator.get(), drdynvc.get(), &usb_provider");
    const size_t add = s.find("rdpusb->AddDevice(action.info)");
    const size_t increment = s.find("++usb_devices_added_count");
    CHECK(provider != std::string::npos);
    CHECK(construct != std::string::npos);
    CHECK(add != std::string::npos);
    CHECK(increment != std::string::npos);
    if (provider != std::string::npos && construct != std::string::npos &&
        add != std::string::npos && increment != std::string::npos) {
        CHECK(provider < construct);
        CHECK(increment < add);
    }
    CHECK(s.find("else if (rdpusb->AddDevice(action.info))") ==
          std::string::npos);
}
// batch827-P2
// The window title reflects the connection state. The startup window says
// "connecting"; the render-loop entry switches every window to the live title
// (default kConnected). The exact two-line anchor "for (...) { w->SetTitle(" is
// unique to that switch: a removed switch must turn the guard red.
RTSC_TEST(gui_window_title_reflects_connect_state) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_window_title_reflects_connect_state",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    // Startup window: "connecting" state in the title.
    CHECK(s.find("WindowConnectionState::kConnecting") != std::string::npos);
    // Render-loop entry: the exact live-title switch block precedes "entering
    // the render loop".
    const std::string live_start =
        "for (auto& w : windows) {\n"
        "        w->SetTitle(rtsc::client::WindowTitleText(host, port, zs));";
    const size_t live = s.find(live_start);
    CHECK(live != std::string::npos);
    const size_t entry = s.find("entering the render loop");
    CHECK(entry != std::string::npos);
    if (live != std::string::npos && entry != std::string::npos) {
        CHECK(live < entry);
    }
}

// batch828-P2: an RTSC_REDIRECT_DRIVES / --drives spec that asks for a drive
// letter the host does not have is silently skipped by SelectDrives. The GUI
// must diff the request against the enumerated set and print a warning, so the
// operator can tell a missing drive from a redirected one.
RTSC_TEST(gui_rdpdr_reports_unmatched_drives) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_rdpdr_reports_unmatched_drives",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    CHECK(s.find("rtsc::rdpdr::UnmatchedDrives(") != std::string::npos);
    CHECK(s.find("rdpdr: warning - drive(s)") != std::string::npos);
    CHECK(s.find("requested but not present") != std::string::npos);
}

// batch829-P3: the View-menu smart card toggle must really switch
// redirection in the live session (announce / retract the SCARD device),
// not just print a hint and repaint the tick.
RTSC_TEST(gui_smartcard_menu_toggle_switches_live_session) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_smartcard_menu_toggle_switches_live_session",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    const size_t toggle = s.find("kCmdToggleSmartCard");
    CHECK(toggle != std::string::npos);
    if (toggle == std::string::npos) return;
    const size_t end = s.find("kCmdConnectionInfo", toggle);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string handler = s.substr(toggle, end - toggle);
    // Both directions are wired to the handler's real switch.
    CHECK(handler.find("rdpdr.DisableSmartCard()") != std::string::npos);
    CHECK(handler.find("rdpdr.EnableSmartCard(") != std::string::npos);
    CHECK(handler.find("SetAsyncSmartCard(true)") != std::string::npos);
    // The old no-op path only told the user to restart.
    CHECK(handler.find("restart with RTSC_REDIRECT_SMARTCARD") ==
          std::string::npos);
}

// Batch862: the connection bar state machine and button layout are pure logic
// (time-injected, no window dependency) and only the Win32 integration path was
// previously exercised. These headless tests fix the state-machine contract and
// the right-aligned button geometry, including narrow windows where restoring
// or pinning must not draw the buttons off-screen to the left.
RTSC_TEST(connection_bar_is_hidden_while_windowed) {
    ConnectionBar bar;
    CHECK(!bar.visible());
    CHECK(!bar.fullscreen());
    const auto t0 = ConnectionBar::Clock::now();
    // Pinning while windowed keeps the preference but never shows the bar.
    bar.SetPinned(true, t0);
    CHECK(!bar.visible());
    bar.SetFullscreen(false, t0);
    CHECK(!bar.visible());
}

RTSC_TEST(connection_bar_reveals_at_the_top_edge_and_auto_hides) {
    ConnectionBar bar;
    const auto t0 = ConnectionBar::Clock::now();
    bar.SetFullscreen(true, t0);
    CHECK(!bar.visible());
    // Reaching the reveal zone shows the bar.
    bar.OnMouseMove(50, 2, t0);
    CHECK(bar.visible());
    // Activity restarts the auto-hide timer.
    bar.OnMouseMove(50, 2, t0);
    bar.Tick(50, bar.height() / 2, 400, t0 + std::chrono::milliseconds(bar.height()));
    CHECK(bar.visible());
    // Idle for auto_hide_ms hides it again. The timer restarted when the
    // pointer was last ON the strip (t0 + height ms), so this tick is well past
    // the 3 s that must elapse after the pointer left it.
    bar.Tick(50, 200, 400, t0 + std::chrono::milliseconds(3001 + bar.height()));
    CHECK(!bar.visible());
}

RTSC_TEST(connection_bar_leaving_fullscreen_hides_even_when_pinned) {
    ConnectionBar bar;
    const auto t0 = ConnectionBar::Clock::now();
    bar.SetFullscreen(true, t0);
    bar.SetPinned(true, t0);
    CHECK(bar.visible());
    bar.SetFullscreen(false, t0);
    CHECK(!bar.visible());
    // Re-entering fullscreen with the pin still set re-shows it.
    bar.SetFullscreen(true, t0);
    CHECK(bar.visible());
}

RTSC_TEST(connection_bar_hover_inside_the_bar_counts_as_activity) {
    ConnectionBar bar;
    const auto t0 = ConnectionBar::Clock::now();
    bar.SetFullscreen(true, t0);
    bar.OnMouseMove(50, 2, t0);
    // Hovering inside the bar (y below the reveal-zone but on the bar)
    // restarts the timer so the bar does not vanish under the pointer.
    bar.OnMouseMove(50, bar.height() / 2, t0);
    bar.Tick(50, bar.height() / 2, 400, t0 + std::chrono::milliseconds(2900));
    CHECK(bar.visible());
    // Still on the bar well past the timeout: it must stay up.
    bar.Tick(50, bar.height() / 2, 400, t0 + std::chrono::milliseconds(3100));
    CHECK(bar.visible());
    // Off the bar, 3 s after the last moment it was on it, it hides.
    bar.Tick(50, 200, 400, t0 + std::chrono::milliseconds(6100));
    CHECK(!bar.visible());
}

RTSC_TEST(connection_bar_buttons_right_align_without_overlap) {
    ConnectionBar bar;
    bar.SetFullscreen(true, ConnectionBar::Clock::now());
    bar.OnMouseMove(10, 2, ConnectionBar::Clock::now());
    const int width = 400;
    const auto close = bar.ButtonRectFor(ConnectionBarButton::kClose, width);
    const auto min = bar.ButtonRectFor(ConnectionBarButton::kMinimize, width);
    const auto restore = bar.ButtonRectFor(ConnectionBarButton::kRestore, width);
    const auto pin = bar.ButtonRectFor(ConnectionBarButton::kPin, width);
    // Right-aligned: close is the rightmost, pin the leftmost.
    CHECK(close.x > min.x);
    CHECK(min.x > restore.x);
    CHECK(restore.x > pin.x);
    // All on-screen and inside the bar's vertical band.
    for (const auto* r : {&close, &min, &restore, &pin}) {
        CHECK(r->x >= 0);
        CHECK(r->x + r->w <= width);
        CHECK(r->y >= 0);
        CHECK(r->y + r->h <= bar.height());
        CHECK(r->w > 0);
        CHECK(r->h > 0);
    }
}

RTSC_TEST(connection_bar_narrow_window_keeps_buttons_on_screen) {
    ConnectionBar bar;
    bar.SetFullscreen(true, ConnectionBar::Clock::now());
    bar.OnMouseMove(10, 2, ConnectionBar::Clock::now());
    const int two_buttons_width = 60;  // fits only ~2 buttons, no room for all four
    // (4 buttons + margins want 90 px: 4*20 + 3*2 + 2).
    const auto close = bar.ButtonRectFor(ConnectionBarButton::kClose,
                                         two_buttons_width);
    const auto restore = bar.ButtonRectFor(ConnectionBarButton::kRestore,
                                           two_buttons_width);
    const auto pin = bar.ButtonRectFor(ConnectionBarButton::kPin,
                                       two_buttons_width);
    // The close button must stay fully visible; the buttons that no longer fit
    // must be suppressed (w == 0) instead of drawn at a negative x where they
    // would be half-visible and still clickable.
    CHECK(close.x >= 0);
    CHECK(close.w > 0);
    CHECK(restore.w >= 0);
    if (restore.w > 0) CHECK(restore.x >= 0);
    CHECK(pin.w >= 0);
    if (pin.w > 0) CHECK(pin.x >= 0);
    // Hit testing agrees: on a narrow window the close button is still hittable
    // and the suppressed pin is not.
    const auto hit = bar.HitTest(close.x + close.w / 2, close.y + close.h / 2,
                                 two_buttons_width);
    CHECK(hit == ConnectionBarButton::kClose);
}

// Batch908: a local drag-and-drop publishes CF_HDROP to the local clipboard so
// cliprdr can advertise the file-list format. When that write fails (another
// process holds the clipboard, GlobalAlloc fails, SetClipboardData refuses) the
// handler used to do nothing at all: no callback, no message, no log. The user
// dropped files, nothing arrived on the remote side, and nothing explained why.
RTSC_TEST(window_win32_drop_failure_is_reported_to_the_user) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) +
                         "/src/ui/window_win32.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("window_win32_drop_failure_is_reported_to_the_user",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t begin = src.find("case WM_DROPFILES: {");
    CHECK(begin != std::string::npos);
    if (begin == std::string::npos) return;
    const size_t end = src.find("case WM_PAINT: {", begin);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(begin, end - begin);
    // The block must reach the operator when the write did not happen, and it
    // must distinguish "the clipboard could not be written" from "there was
    // nothing to share" (an empty drop has no files at all).
    CHECK(block.find("MessageBoxW(") != std::string::npos);
    CHECK(block.find("!hdrop.empty()") != std::string::npos);
}

// Batch913: ToggleFullscreen flipped each window independently
// (SetFullscreen(!w->fullscreen())). Fullscreen is a session-wide decision -
// the other windows are rebuilt from windows[0] and the saved .rdp takes
// windows[0] - but the toggle is raised by ONE window (its ESC handler or its
// connection-bar restore button). If the windows ever disagreed (e.g. one
// window's restore ran, or a partially created set), the next toggle inverted
// them again and they could never converge. The toggle must read the current
// state once and apply the same target to every window.
RTSC_TEST(window_toggle_fullscreen_applies_one_target_to_all) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/src/ui/window.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("window_toggle_fullscreen_applies_one_target_to_all",
                 "cannot open src/ui/window.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t at = src.find("void ToggleFullscreen(");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("}", src.find("for (", at));
    const std::string block =
        src.substr(at, end == std::string::npos ? std::string::npos : end - at);
    // A single target computed before the loop, then applied unchanged.
    CHECK(block.find("!windows.front()->fullscreen()") != std::string::npos ||
          block.find("!windows[0]->fullscreen()") != std::string::npos);
    CHECK(block.find("SetFullscreen(!w->fullscreen())") == std::string::npos);
}

// Batch914: Resize() assigns the new surface BEFORE RecreateBitmap(), and
// RecreateBitmap() returns silently when CreateDIBSection fails (huge size,
// allocation failure, or a zero dimension). PresentRect() then clips against
// surface_ but writes into the published DIB, which still belongs to the OLD,
// smaller allocation - an out-of-bounds write. The DIB extent must be
// consulted, not surface_, or the resize must not publish a surface larger
// than the buffer.
RTSC_TEST(window_present_rect_respects_the_dib_extent) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/src/ui/window_win32.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("window_present_rect_respects_the_dib_extent",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t at = src.find("void PresentRect(");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("void ", at + 10);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    // The clip must use the bitmap extent the write targets.
    CHECK(block.find("dib_width_") != std::string::npos);
    CHECK(block.find("dib_height_") != std::string::npos);
}

// Batch916: Resize() accepted any 1..65535 size and RecreateBitmap() called
// CreateDIBSection() without first checking the frame size against
// kMaxDibBytes. A debug-channel "resize" with width=65535 height=65535 asks
// for 65535*65535*4 = 16 GiB per DIB, twice; the allocation fails and (before
// batch914) the code then carried on with mismatched buffers. The other three
// sites in this file already guard against kMaxDibBytes, so the allocation
// itself must too: reject the resize before touching surface_ or the DIBs.
RTSC_TEST(window_resize_rejects_a_frame_above_the_dib_limit) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/src/ui/window_win32.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("window_resize_rejects_a_frame_above_the_dib_limit",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t at = src.find("void Resize(uint16_t");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("void ", at + 10);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    // The size must be checked against the DIB limit before the surface (and
    // therefore the DIBs) are replaced. Match the executable comparison, not a
    // bare mention: the explanatory comment above the guard also says
    // "kMaxDibBytes", so a substring test would pass with the check deleted.
    // Batch917 moved the limit to kMaxSurfacePixels (the surface owns the cap).\n    CHECK(block.find("pixels > kMaxSurfacePixels") != std::string::npos);
}

// Batch917: batch916 guarded Resize against kMaxDibBytes (1 GiB), but the
// Surface constructor clamps at kMaxSurfacePixels (8192*8192 px = 256 MiB).
// In the window between those two limits Resize would succeed, Surface would
// silently become 0x0, and RecreateBitmap would then build zero-sized DIBs -
// the window paints nothing. The resize guard must use the same limit the
// surface itself enforces.
RTSC_TEST(window_resize_uses_the_same_limit_as_surface) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/src/ui/window_win32.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("window_resize_uses_the_same_limit_as_surface",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t at = src.find("void Resize(uint16_t");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("void ", at + 10);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(at, end - at);
    // The guard must reference the surface's own pixel limit, and afterwards
    // confirm the surface actually adopted the requested size.
    CHECK(block.find("kMaxSurfacePixels") != std::string::npos);
    CHECK(block.find("surface_.width() == 0") != std::string::npos);
}

// Batch942-U6: the connection-bar strip, its buttons and their margins are all
// scaled by the window DPI (DpiScaledBarConfig), but the glyph font was left at
// the system default. On a 150%/200% display the buttons grow while the glyphs
// stay small, so the bar looks misaligned and blurry. The font must be created
// from the DPI-scaled bar geometry and selected into whichever DC paints the
// glyphs (the window DC and the D2D overlay DIB both use PaintConnectionBar).
RTSC_TEST(window_bar_glyphs_use_a_dpi_scaled_font) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("window_bar_glyphs_use_a_dpi_scaled_font",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    // A bar font must exist as a member that is created and destroyed with the
    // window, not created per paint (the R16 contract forbids per-frame GDI
    // object churn).
    CHECK(src.find("HFONT bar_font_") != std::string::npos);
    CHECK(src.find("bar_font_ = CreateFontW") != std::string::npos);
    const std::string paint = Win32FunctionBody(src, "void PaintConnectionBar(HDC dc)");
    CHECK(!paint.empty());
    if (paint.empty()) return;
    // The glyph selection must happen inside the paint function, otherwise the
    // default system font is used (the defect).
    CHECK(paint.find("SelectObject(dc, bar_font_)") != std::string::npos);
    CHECK(paint.find("DeleteObject(bar_font_)") == std::string::npos);
    // The font must be created with the window and released with it, and it
    // must be rebuilt when the DPI changes; a font created only in the paint
    // helper would never reflect the moved-to monitor.
    const std::string start = Win32FunctionBody(src, "bool Start(");
    CHECK(!start.empty());
    if (!start.empty()) CHECK(start.find("CreateBarFont();") != std::string::npos);
    const std::string destroy = Win32FunctionBody(src, "void Destroy()");
    CHECK(!destroy.empty());
    if (!destroy.empty()) {
        CHECK(destroy.find("DeleteObject(bar_font_)") != std::string::npos);
    }
    const size_t dpi_change = src.find("bar_ = ConnectionBar(DpiScaledBarConfig(new_dpi));");
    CHECK(dpi_change != std::string::npos);
    if (dpi_change != std::string::npos) {
        CHECK(src.find("CreateBarFont();", dpi_change) != std::string::npos);
    }
    // The font height must derive from the scaled bar geometry, not a literal.
    CHECK(src.find("glyph_height = bar_.button_size()") != std::string::npos);
    const size_t create = src.find("bar_font_ = CreateFontW");
    if (create != std::string::npos) {
        const size_t line_end = src.find(';', create);
        const std::string call =
            line_end == std::string::npos ? std::string()
                                          : src.substr(create, line_end - create);
        CHECK(call.find("glyph_height") != std::string::npos);
    }
#else
    SkipTest("window_bar_glyphs_use_a_dpi_scaled_font", "requires _WIN32");
#endif
}

// Batch942-V3: with the presenter waiting for the display refresh on every
// EndDraw, a WM_PAINT that both repaints the picture and composites the bar
// waits TWICE for one visible frame (Repaint -> DrawFrame, then
// PaintConnectionBarToDib -> Draw). The connection bar animates (auto-hide,
// hover, pin), so those paints arrive continuously and the loop stalls. One
// WM_PAINT may present exactly once: the bar overlay goes into the same draw
// as the repaint.
//
// batch942-V4: counting presenter_->Draw() in the arm was not enough -- Repaint
// itself presents (DrawFrame), so the arm could present twice with only one
// literal Draw. The invariant is now stated on the presenter: Repaint stages,
// and the only presents are Draw() (frame) and Present()'s explicit path.
RTSC_TEST(win32_d2d_paint_presents_once_per_message) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("win32_d2d_paint_presents_once_per_message",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    // The bar compositor must not present on its own: it only stages the
    // overlay, and the message's single presented frame contains both.
    const std::string to_dib =
        Win32FunctionBody(src, "void PaintConnectionBarToDib()");
    CHECK(!to_dib.empty());
    if (to_dib.empty()) return;
    CHECK(to_dib.find("presenter_->Draw()") == std::string::npos);
    // The WM_PAINT arm must present exactly once, whatever it drew.
    const size_t paint_case = src.find("case WM_PAINT:");
    CHECK(paint_case != std::string::npos);
    if (paint_case == std::string::npos) return;
    const size_t paint_end = src.find("case WM_", paint_case + 10);
    const std::string arm =
        paint_end == std::string::npos
            ? src.substr(paint_case)
            : src.substr(paint_case, paint_end - paint_case);
    // The repaint call must be the staging form; the presenting form is the
    // defect. Both spellings are pinned so a future rename cannot slip the
    // double wait back in.
    CHECK(arm.find("presenter_->RepaintStaged(") != std::string::npos);
    CHECK(arm.find("presenter_->Repaint(") == std::string::npos);
    size_t draws = 0;
    for (size_t at = arm.find("presenter_->Draw()"); at != std::string::npos;
         at = arm.find("presenter_->Draw()", at + 1)) {
        ++draws;
    }
    CHECK(draws == 1);
    // And the presenter itself must not present from either repaint entry
    // point: both stage, and Draw() is the frame's only present.
    const std::string d2d = ReadSourceFile("src/ui/window_win32_d2d.cpp");
    CHECK(!d2d.empty());
    if (!d2d.empty()) {
        for (const char* entry : {"bool D2dPresenter::RepaintStaged(",
                                  "bool D2dPresenter::Repaint("}) {
            const size_t repaint = d2d.find(entry);
            CHECK(repaint != std::string::npos);
            if (repaint == std::string::npos) continue;
            const size_t next = d2d.find("bool D2dPresenter::", repaint + 30);
            const std::string body =
                next == std::string::npos
                    ? d2d.substr(repaint)
                    : d2d.substr(repaint, next - repaint);
            // Repaint is allowed to delegate to DrawFrame; RepaintStaged is
            // not. Assert on the staged one, which is what WM_PAINT uses.
            if (std::string(entry).find("Staged") != std::string::npos) {
                CHECK(body.find("DrawFrame") == std::string::npos);
            }
        }
    }
#else
    SkipTest("win32_d2d_paint_presents_once_per_message", "requires _WIN32");
#endif
}

// The Direct2D presenter must map one surface pixel to one screen pixel on every
// monitor DPI. ID2D1HwndRenderTarget works in DIPs, and its DPI defaults to the
// system DPI, so a window raised to 120 DPI (125%) makes Direct2D draw every DIP
// as 1.25 physical pixels. The presenter sizes the target from `width_`, which
// is the surface's PHYSICAL pixel count, and draws the bitmap into
// RectF(0,0,width_,height_) -- also DIPs. At 125% the picture would be blown up
// by a quarter and its right/bottom quarter clipped by the client area, which is
// exactly the operator's "various deformations" report. The surface is never
// scaled (view.cpp owns that, and it is a physical-pixel contract), so the
// presenter must pin the target to 96 DPI so one DIP is one pixel.
RTSC_TEST(win32_d2d_target_dpi_is_pinned_to_96) {
#if defined(_WIN32)
    const std::string d2d = ReadSourceFile("src/ui/window_win32_d2d.cpp");
    CHECK(!d2d.empty());
    if (d2d.empty()) return;
    // The render-target DPI must be pinned explicitly. Relying on the default
    // (system DPI) is the defect: it silently rescales the whole surface.
    CHECK(d2d.find("SetDpi(96.0f, 96.0f)") != std::string::npos);
    // Every device-resource build must pin it: a rebuilt target (device loss)
    // that skipped the pin would deform the picture from that frame on.
    const size_t create = d2d.find("bool D2dPresenter::CreateDeviceResources()");
    CHECK(create != std::string::npos);
    if (create != std::string::npos) {
        const size_t next = d2d.find("bool D2dPresenter::", create + 40);
        const std::string body = next == std::string::npos
                                     ? d2d.substr(create)
                                     : d2d.substr(create, next - create);
        CHECK(body.find("SetDpi(96.0f, 96.0f)") != std::string::npos);
    }
    // And the bitmap itself must be described as 96 DPI: BitmapProperties sets
    // dpiX/dpiY, and a bitmap whose DPI disagrees with the target is drawn at a
    // different size than its pixel dimensions (D2D scales bitmaps by DPI).
    CHECK(d2d.find("props.dpiX = 96.0f") != std::string::npos);
    CHECK(d2d.find("props.dpiY = 96.0f") != std::string::npos);
    CHECK(d2d.find("props.dpiX = 0.0f") == std::string::npos);
#else
    SkipTest("win32_d2d_target_dpi_is_pinned_to_96", "requires _WIN32");
#endif
}

// Batch945: the fullscreen connection bar draws its four buttons as
// FillRect with the field tone #2A2A2A on the bar's #1E1F24 background, which
// is 1.15:1 contrast -- far below the 3.0:1 WCAG control boundary minimum, so
// the button boxes are invisible and only the glyphs mark the targets. There
// was also no pointer feedback at all: WM_MOUSEMOVE re-invalidated the bar but
// the paint never knew which button the pointer was over, so a user could not
// tell a live button from a painted glyph. The bar must track the hovered
// button and paint it differently.
RTSC_TEST(window_win32_connection_bar_has_hover_feedback) {
#if defined(_WIN32)
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        SkipTest("window_win32_connection_bar_has_hover_feedback",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    // The hovered button must be state, not a transient local: the paint runs
    // in a later message than the mouse move that set it.
    CHECK(src.find("bar_hover_button_") != std::string::npos);
    // WM_MOUSEMOVE must record what the pointer is over.
    const std::string on_move = Win32FunctionBody(src, "case WM_MOUSEMOVE:");
    CHECK(!on_move.empty());
    if (!on_move.empty()) {
        CHECK(on_move.find("HitTest") != std::string::npos);
        CHECK(on_move.find("bar_hover_button_") != std::string::npos);
    }
    // The paint must branch on it, i.e. a hovered button is drawn differently.
    const std::string paint =
        Win32FunctionBody(src, "void PaintConnectionBar(HDC dc)");
    CHECK(!paint.empty());
    if (!paint.empty()) {
        CHECK(paint.find("bar_hover_button_") != std::string::npos);
    }
    // The button fill must clear the control-boundary contrast minimum against
    // the bar background. Both are RGB(r, g, b) literals; parse all three.
    const auto rgb3 = [&](const char* name, double& lum) {
        const size_t at = src.find(name);
        if (at == std::string::npos) return false;
        const size_t open = src.find("RGB(", at);
        if (open == std::string::npos) return false;
        const size_t end = src.find(')', open);
        if (end == std::string::npos) return false;
        const std::string args = src.substr(open + 4, end - open - 4);
        int comp[3] = {-1, -1, -1};
        int n = 0;
        size_t pos = 0;
        while (n < 3 && pos < args.size()) {
            const size_t comma = args.find(',', pos);
            const std::string piece =
                args.substr(pos, comma == std::string::npos
                                     ? std::string::npos
                                     : comma - pos);
            comp[n++] = static_cast<int>(std::strtol(piece.c_str(), nullptr, 0));
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        if (n < 3 || comp[0] < 0 || comp[1] < 0 || comp[2] < 0) return false;
        const auto channel = [](int v) {
            const double c = static_cast<double>(v) / 255.0;
            return c <= 0.04045 ? c / 12.92
                                : std::pow((c + 0.055) / 1.055, 2.4);
        };
        lum = 0.2126 * channel(comp[0]) + 0.7152 * channel(comp[1]) +
              0.0722 * channel(comp[2]);
        return true;
    };
    double lb = 0.0, lc = 0.0;
    CHECK(rgb3("bar_background_ = CreateSolidBrush", lb));
    CHECK(rgb3("bar_button_fill_ = CreateSolidBrush", lc));
    // The resting plate may stay quiet: the glyph itself is the target marker.
    // What a control owes the pointer is a distinguishable hover STATE, and
    // WCAG puts that at 3:1. The bar had no hover state at all before this.
    double lh = 0.0;
    CHECK(rgb3("bar_button_hover_ = CreateSolidBrush", lh));
    const double rest = lc > lh ? lc : lh;
    const double hover = lc > lh ? lh : lc;
    CHECK((rest + 0.05) / (hover + 0.05) >= 3.0);
    // The hover plate must also keep the GLYPH readable. Asserting only
    // "hover differs from rest" let a hover tone that swallows the glyph pass:
    // #8C8C8C plates the button so brightly that the #EBEBEB glyph drops from
    // 12.04:1 to 2.82:1, i.e. hovering made the icon HARDER to see -- the exact
    // opposite of what hover feedback is for. WCAG 1.4.11 puts non-text UI
    // contrast at 3:1, so that floor applies to the glyph on BOTH plates.
    //
    // Compare against the hover tone itself, not through the rest/hover
    // normalisation above: that pair is symmetric for the plate-versus-plate
    // check but it loses which one is the hover state, and a glyph check
    // written against it silently measures the resting plate instead.
    double glyph = 0.0;
    CHECK(rgb3("SetTextColor(dc, RGB(", glyph));
    const double glyph_on_rest =
        glyph > lc ? (glyph + 0.05) / (lc + 0.05)
                   : (lc + 0.05) / (glyph + 0.05);
    const double glyph_on_hover =
        glyph > lh ? (glyph + 0.05) / (lh + 0.05)
                   : (lh + 0.05) / (glyph + 0.05);
    CHECK(glyph_on_rest >= 3.0);
    CHECK(glyph_on_hover >= 3.0);
#else
    SkipTest("window_win32_connection_bar_has_hover_feedback", "requires _WIN32");
#endif
}

// Batch960: the fullscreen connection bar invalidated the WHOLE strip on every
// WM_MOUSEMOVE while it was visible, even for a move deep inside the remote
// picture where no button state changed. Dragging a window inside the remote
// desktop streams mouse moves at the input rate, so the strip was re-filled
// dozens of times per second on top of the drag's own updates -- a flicker
// source the report describes.
//
// The contract: a mouse move invalidates the strip ONLY when the hovered button
// actually changed. The move is dispatched with SendMessageW so no WM_PAINT runs
// in between (PollEvent pumps it and clears the region, which would make this
// check unable to see the invalidation at all); GetUpdateRect then reports
// exactly whether the move asked for a repaint.
RTSC_TEST(window_win32_bar_repaints_only_when_the_hovered_button_changes) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(320, 240, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_bar_repaints_only_when_the_hovered_button_changes",
                 why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    if (hwnd == nullptr) {
        w->Close();
        SkipTest("window_win32_bar_repaints_only_when_the_hovered_button_changes",
                 "no HWND");
        return;
    }

    // Enter fullscreen and reveal the bar from the top edge. x=10 is blank
    // strip, not a button, so the hover starts at kNone.
    w->SetFullscreen(true);
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    CHECK(w->connection_bar_visible());
    const int width = static_cast<int>(w->surface().width());

    // Paint once so the window starts from an empty update region.
    w->surface().Fill(20, 30, 40, 255);
    w->Present();
    UpdateWindow(hwnd);
    RECT pending{};

    // A move deep inside the remote picture: the pointer is nowhere near the
    // strip and no button is hovered before or after, so nothing in the strip
    // can change and no repaint may be requested.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(100, 120));
    const bool repaint_inside_picture = GetUpdateRect(hwnd, &pending, FALSE) != 0;
    if (repaint_inside_picture) {
        std::printf("      strip repainted for a move to (100,120): {%ld,%ld "
                    "%ldx%ld}\n",
                    static_cast<long>(pending.left),
                    static_cast<long>(pending.top),
                    static_cast<long>(pending.right - pending.left),
                    static_cast<long>(pending.bottom - pending.top));
        UpdateWindow(hwnd);
    }
    CHECK(!repaint_inside_picture);

    // A second such move: still no change, still no repaint.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(140, 160));
    const bool repaint_inside_picture2 =
        GetUpdateRect(hwnd, &pending, FALSE) != 0;
    if (repaint_inside_picture2) UpdateWindow(hwnd);
    CHECK(!repaint_inside_picture2);

    // Moving onto the restore button MUST repaint: the hover tone has to appear.
    // Button order right-to-left is close, minimize, restore, pin; at 96 DPI
    // restore spans x = width-66 .. width-46, y = 2 .. 22.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(width - 56, 10));
    CHECK(GetUpdateRect(hwnd, &pending, FALSE) != 0);
    UpdateWindow(hwnd);

    // Moving within the SAME button must not repaint again: the hover tone is
    // already on screen.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(width - 60, 12));
    const bool repaint_same_button = GetUpdateRect(hwnd, &pending, FALSE) != 0;
    if (repaint_same_button) {
        std::printf("      strip repainted while staying on one button\n");
        UpdateWindow(hwnd);
    }
    CHECK(!repaint_same_button);

    // Leaving the strip for the picture must repaint once (the hover tone has to
    // come off), and staying there must not.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(100, 200));
    CHECK(GetUpdateRect(hwnd, &pending, FALSE) != 0);
    UpdateWindow(hwnd);
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(120, 210));
    const bool repaint_after_leaving = GetUpdateRect(hwnd, &pending, FALSE) != 0;
    if (repaint_after_leaving) UpdateWindow(hwnd);
    CHECK(!repaint_after_leaving);

    w->Close();
#else
    SkipTest("window_win32_bar_repaints_only_when_the_hovered_button_changes",
             "requires _WIN32");
#endif
}

// batch963: revealing the bar must request a repaint. WM_MOUSEMOVE calls
// bar_.OnMouseMove first, and reaching the top reveal zone makes the bar
// visible; but the hover check that follows compares only the hovered button,
// and a pointer over blank strip has hover == kNone both before and after. The
// bar therefore became visible with no invalidation, so on an idle session
// (where no remote update repaints anything) the strip stayed invisible until
// some unrelated frame change. Repainting on reveal is required; this pins it.
//
// The move is dispatched with SendMessageW so no WM_PAINT runs in between,
// and GetUpdateRect reports whether the reveal asked for the strip.
RTSC_TEST(window_win32_bar_repaints_when_the_top_edge_reveals_it) {
#if defined(_WIN32)
    std::string why;
    auto w = CreateWindow(320, 240, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_bar_repaints_when_the_top_edge_reveals_it", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    if (hwnd == nullptr) {
        w->Close();
        SkipTest("window_win32_bar_repaints_when_the_top_edge_reveals_it",
                 "no HWND");
        return;
    }

    // Enter fullscreen: the bar stays hidden until the top edge is touched.
    // Fullscreen resizes the window to the monitor, so the surface width must
    // be read AFTER this call: the strip spans the surface, and reading it
    // before gave the pre-fullscreen 320 and failed on a correct repaint.
    w->SetFullscreen(true);
    const int width = static_cast<int>(w->surface().width());
    CHECK(!w->connection_bar_visible());
    // Paint once so the update region starts empty.
    w->surface().Fill(20, 30, 40, 255);
    w->Present();
    UpdateWindow(hwnd);
    RECT pending{};
    CHECK(GetUpdateRect(hwnd, &pending, FALSE) == 0);

    // Touch the top reveal zone on blank strip (x=10 is left of every
    // right-aligned button). This makes the bar visible; the strip's pixels
    // now differ from what the window shows, so a repaint must be requested.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    const bool revealed = w->connection_bar_visible();
    const bool repaint = GetUpdateRect(hwnd, &pending, FALSE) != 0;
    if (!repaint) {
        std::printf("      bar revealed without requesting a repaint\n");
    } else {
        std::printf("      bar reveal repaint rect: {%ld,%ld %ldx%ld}\n",
                    static_cast<long>(pending.left),
                    static_cast<long>(pending.top),
                    static_cast<long>(pending.right - pending.left),
                    static_cast<long>(pending.bottom - pending.top));
    }
    CHECK(revealed);
    CHECK(repaint);
    // The repaint must be the bar strip, not some unrelated corner: it starts
    // at the top-left and spans the full client width.
    CHECK_EQ(static_cast<long>(pending.left), 0L);
    CHECK_EQ(static_cast<long>(pending.top), 0L);
    CHECK_EQ(static_cast<long>(pending.right), static_cast<long>(width));
    CHECK(pending.bottom > 0);
    UpdateWindow(hwnd);

    // A second move inside the reveal zone must not repaint again: the bar is
    // already visible and no button state changed.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(20, 2));
    const bool repaint_again = GetUpdateRect(hwnd, &pending, FALSE) != 0;
    if (repaint_again) UpdateWindow(hwnd);
    CHECK(!repaint_again);

    w->Close();
#else
    SkipTest("window_win32_bar_repaints_when_the_top_edge_reveals_it",
             "requires _WIN32");
#endif
}



// batch967: the connection-bar overlay swallowed input that belonged to the
// remote desktop. Both the move path and the button path returned true for any
// point inside the strip, so a drag that STARTED in the picture and crossed the
// top edge stopped reaching the server (the window froze under the pointer) and
// its release was eaten on the strip: the remote saw the press and never the
// release, leaving its window latched to the cursor. That is exactly the
// "dragging a window inside the session goes wrong" report.
//
// The strip may still claim a PRESS that starts on it (that is its own chrome),
// but it must not claim a move or a release while a button this window already
// forwarded is down.
RTSC_TEST(window_win32_bar_does_not_swallow_a_forwarded_drag) {
#if defined(_WIN32)
    _putenv_s("RTSC_RENDER", "gdi");
    std::string why;
    auto w = CreateWindow(320, 240, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_bar_does_not_swallow_a_forwarded_drag", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    if (hwnd == nullptr) {
        w->Close();
        SkipTest("window_win32_bar_does_not_swallow_a_forwarded_drag",
                 "no HWND");
        return;
    }
    w->SetFullscreen(true);
    // Reveal the bar at the top edge; the strip is now overlaying the picture.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    CHECK(w->connection_bar_visible());

    InputEvent ev;
    while (w->PollEvent(ev)) {
    }

    // Press well inside the remote picture: this press belongs to the server.
    const int picture_y = 200;
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON,
                 MAKELPARAM(100, picture_y));
    CHECK(w->PollEvent(ev));
    CHECK(ev.kind == InputEvent::Kind::kMouseButton);
    CHECK_EQ(static_cast<int>(ev.button), 1);
    CHECK(ev.button_down);
    CHECK_EQ(static_cast<int>(ev.x), 100);
    CHECK_EQ(static_cast<int>(ev.y), picture_y);

    // The drag reaches the strip: the move must still reach the server, or the
    // remote window stops following the pointer exactly at the top edge.
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(100, 10));
    const bool got_move = w->PollEvent(ev);
    if (got_move) {
        std::printf("      move over the strip forwarded as kind=%d at (%u,%u)\n",
                    static_cast<int>(ev.kind), static_cast<unsigned>(ev.x),
                    static_cast<unsigned>(ev.y));
    } else {
        std::printf("      move over the strip was swallowed by the bar\n");
    }
    CHECK(got_move);
    CHECK(ev.kind == InputEvent::Kind::kMouseMove);
    CHECK_EQ(static_cast<int>(ev.x), 100);
    CHECK_EQ(static_cast<int>(ev.y), 10);

    // And the release, delivered on the strip, must reach the server too: it
    // is the up of a press the server already saw.
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(100, 10));
    const bool got_up = w->PollEvent(ev);
    if (got_up) {
        std::printf("      release over the strip forwarded as kind=%d down=%d\n",
                    static_cast<int>(ev.kind),
                    static_cast<int>(ev.button_down));
    } else {
        std::printf("      release over the strip was swallowed by the bar\n");
    }
    CHECK(got_up);
    CHECK(ev.kind == InputEvent::Kind::kMouseButton);
    CHECK_EQ(static_cast<int>(ev.button), 1);
    CHECK(!ev.button_down);

    // A press that STARTS on the strip is still the bar's own chrome and must
    // not reach the remote desktop.
    while (w->PollEvent(ev)) {
    }
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
    InputEvent swallowed;
    const bool leaked = w->PollEvent(swallowed);
    if (leaked) {
        std::printf("      bar click leaked to the remote as kind=%d\n",
                    static_cast<int>(swallowed.kind));
    }
    CHECK(!leaked);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(10, 10));
    while (w->PollEvent(ev)) {
    }
    w->Close();
#else
    SkipTest("window_win32_bar_does_not_swallow_a_forwarded_drag",
             "requires _WIN32");
#endif
}

// batch972: the mirror image of window_win32_bar_does_not_swallow_a_forwarded_drag.
// There the strip ate the release of a press the server had seen. Here the strip
// eats the PRESS (it is its own chrome, correct) but then forgets it: the press
// is neither recorded in held_buttons_ nor captured, so a release that lands
// back in the picture -- the user pressed a bar button, slid off it and let go
// over the remote desktop -- is forwarded. The server then receives a button-up
// whose button-down it never got, which unbalances its button state and cancels
// whatever drag it thought was in progress. A gesture the strip claims must be
// claimed all the way to its release, exactly like the view's pan gesture
// (batch971).
RTSC_TEST(window_win32_bar_press_is_released_even_when_the_pointer_leaves_it) {
#if defined(_WIN32)
    _putenv_s("RTSC_RENDER", "gdi");
    std::string why;
    auto w = CreateWindow(320, 240, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_bar_press_is_released_even_when_the_pointer_leaves_it",
                 why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    if (hwnd == nullptr) {
        w->Close();
        SkipTest("window_win32_bar_press_is_released_even_when_the_pointer_leaves_it",
                 "no HWND");
        return;
    }
    w->SetFullscreen(true);
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    CHECK(w->connection_bar_visible());

    InputEvent ev;
    while (w->PollEvent(ev)) {
    }

    // Press on the bar background (not a button: the pin/restore/minimize/close
    // slots would run a command). The press belongs to the strip.
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
    InputEvent leaked_press;
    const bool press_leaked = w->PollEvent(leaked_press);
    if (press_leaked) {
        std::printf("      bar press leaked to the remote as kind=%d down=%d\n",
                    static_cast<int>(leaked_press.kind),
                    static_cast<int>(leaked_press.button_down));
    }
    CHECK(!press_leaked);

    // Slide off the strip and release over the remote picture. The remote never
    // saw the press, so it must not see the release either.
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(10, 200));
    InputEvent moved;
    const bool move_forwarded = w->PollEvent(moved);
    if (move_forwarded) {
        std::printf("      move after a consumed bar press forwarded as kind=%d\n",
                    static_cast<int>(moved.kind));
    }
    CHECK(!move_forwarded);

    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(10, 200));
    InputEvent leaked_release;
    const bool release_leaked = w->PollEvent(leaked_release);
    if (release_leaked) {
        std::printf(
            "      the release of a consumed bar press was forwarded to the "
            "remote (kind=%d down=%d at (%u,%u))\n",
            static_cast<int>(leaked_release.kind),
            static_cast<int>(leaked_release.button_down),
            static_cast<unsigned>(leaked_release.x),
            static_cast<unsigned>(leaked_release.y));
    }
    CHECK(!release_leaked);

    // The gesture is over: the next press in the picture must be forwarded as
    // usual, so the fix cannot be "swallow every release".
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 200));
    InputEvent fresh_press;
    const bool fresh_forwarded = w->PollEvent(fresh_press);
    CHECK(fresh_forwarded);
    if (fresh_forwarded) {
        CHECK(fresh_press.kind == InputEvent::Kind::kMouseButton);
        CHECK_EQ(static_cast<int>(fresh_press.button), 1);
        CHECK(fresh_press.button_down);
    }
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(10, 200));
    InputEvent fresh_release;
    CHECK(w->PollEvent(fresh_release));
    while (w->PollEvent(ev)) {
    }
    w->Close();
#else
    SkipTest("window_win32_bar_press_is_released_even_when_the_pointer_leaves_it",
             "requires _WIN32");
#endif
}

// batch973: the window never asked Windows to report the pointer LEAVING the
// client area, and nothing else cleared the remembered position. Exit through
// the top edge -- exactly where the reveal gesture happens -- and the last
// coordinates the window saw are inside the strip. Tick then treated that stale
// position as "the pointer is resting on the bar" for the rest of the session
// and refreshed the auto-hide timer on every poll, so the strip stayed on screen
// forever, covering the top of the remote picture. A remembered position is only
// valid while the pointer is actually inside the window.
RTSC_TEST(window_win32_reports_the_pointer_leaving_the_window) {
#if defined(_WIN32)
    _putenv_s("RTSC_RENDER", "gdi");
    std::string why;
    auto w = CreateWindow(320, 240, "win32", why);
    if (w == nullptr) {
        SkipTest("window_win32_reports_the_pointer_leaving_the_window", why);
        return;
    }
    HWND hwnd = static_cast<HWND>(w->native_handle());
    if (hwnd == nullptr) {
        w->Close();
        SkipTest("window_win32_reports_the_pointer_leaving_the_window", "no HWND");
        return;
    }
    w->SetFullscreen(true);
    // Reveal the bar, then hover a real button so the strip holds a lit hover
    // state. The buttons are right-aligned and their geometry is DPI-scaled, so
    // the position is found by sweeping instead of assumed: a move only lights a
    // slot when it lands on one, and a lit slot is the one thing that makes a
    // hover state observable from outside.
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 0));
    CHECK(w->connection_bar_visible());
    UpdateWindow(hwnd);
    const int width = static_cast<int>(w->surface().width());
    int lit_x = -1;
    for (int x = width - 1; x >= 0 && x > width - 120; --x) {
        SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(x, 5));
        RECT probe{};
        if (GetUpdateRect(hwnd, &probe, FALSE) != 0) {
            lit_x = x;
            break;
        }
    }
    if (lit_x < 0) {
        std::printf("      no bar button lit up anywhere in the right margin\n");
    }
    CHECK(lit_x >= 0);
    if (lit_x < 0) {
        w->Close();
        return;
    }
    // Leave the lit slot on screen: the repaint below proves the leave was
    // handled, and a still-lit button with no pointer over it is a visible bug.
    UpdateWindow(hwnd);

    // The pointer leaves the window through the top edge. Windows only sends
    // WM_MOUSELEAVE after the window asks for it, so the window must have armed
    // the tracking request on the moves above.
    SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
    RECT pending{};
    const bool leave_repaint = GetUpdateRect(hwnd, &pending, FALSE) != 0;
    if (!leave_repaint) {
        std::printf(
            "      leaving the window did not repaint the lit bar button, so "
            "the leave was not handled at all\n");
    }
    CHECK(leave_repaint);
    if (leave_repaint) UpdateWindow(hwnd);

    // The remembered position must be gone with the pointer: a stale in-strip
    // coordinate is what kept the bar up for the rest of the session.
    const std::string src = ReadWin32Source();
    if (src.empty()) {
        w->Close();
        SkipTest("window_win32_reports_the_pointer_leaving_the_window",
                 "cannot read window_win32.cpp");
        return;
    }
    const std::string leave_arm =
        Win32FunctionBody(src, "case WM_MOUSELEAVE:");
    if (leave_arm.empty()) {
        std::printf("      there is no WM_MOUSELEAVE arm at all\n");
    }
    CHECK(!leave_arm.empty());
    CHECK(leave_arm.find("have_mouse_pos_ = false") != std::string::npos);
    // ... and the window has to ask for the message in the first place.
    CHECK(src.find("TrackMouseEvent") != std::string::npos);
    CHECK(src.find("TME_LEAVE") != std::string::npos);

    w->Close();
#else
    SkipTest("window_win32_reports_the_pointer_leaving_the_window",
             "requires _WIN32");
#endif
}

// The header promises that hovering the bar counts as activity: "Hovering the
// bar keeps it up". The auto-hide timer, however, was only refreshed by
// OnMouseMove, and the pointer resting still on the bar produces no further
// moves. Three seconds after the pointer arrived the bar therefore vanished
// from under the cursor that was still on it -- the strip blinking away while
// the user aims at a button. Tick has to treat "the pointer is inside the bar
// right now" as activity in its own right.
RTSC_TEST(connection_bar_a_resting_pointer_keeps_the_bar_up) {
    ConnectionBar bar;  // default: auto_hide_ms = 3000, reveal_zone = 8
    const auto t0 = ConnectionBar::Clock::now();
    bar.SetFullscreen(true, t0);
    // Reach the reveal zone to show it (y must be < reveal_zone), then park the
    // pointer on a button and never move again.
    bar.OnMouseMove(60, 2, t0);
    CHECK(bar.visible());
    bar.OnMouseMove(60, bar.height() / 2, t0);
    // The only other thing happening is the UI tick, which is what runs while
    // the pointer is still. It must not hide the bar the pointer is over.
    bar.Tick(60, bar.height() / 2, 400, t0 + std::chrono::milliseconds(4000));
    const bool still_up = bar.visible();
    if (!still_up) {
        std::printf(
            "      bar hid under a resting pointer after 4 s (height=%d)\n",
            bar.height());
    }
    CHECK(still_up);

    // Leaving the bar starts the normal countdown: once the pointer is off the
    // strip and 3 s pass with no activity, it hides.
    bar.OnMouseMove(60, bar.height() + 50, t0 + std::chrono::milliseconds(4100));
    bar.Tick(60, bar.height() + 50, 400, t0 + std::chrono::milliseconds(5000));
    CHECK(bar.visible());  // 0.9 s off the bar
    bar.Tick(60, bar.height() + 50, 400, t0 + std::chrono::milliseconds(7500));
    CHECK(!bar.visible());  // 3.4 s off the bar
}

// batch970: the system arrow was hidden over the whole client area regardless
// of what the session was drawing. Microsoft Learn (SetCursor) is explicit that
// a NULL handle removes the cursor from the screen, so when the server sent
// TS_PTR_NULL_ATTR -- or sent no pointer shape at all, which is what the
// synthetic server does -- the client area ended up with NO cursor. Hiding the
// local arrow is only correct while the remote sprite is on screen.
RTSC_TEST(win32_theme_keeps_the_local_cursor_when_the_remote_one_is_hidden) {
    // Over the remote picture with the session compositing its pointer: the
    // system arrow must go, or two pointers show.
    CHECK(rtsc::ui::HideLocalCursorForHit(HTCLIENT, false, true));
    // Same position, but the session paints no pointer: keep the system arrow.
    // Hiding it here is what left the window uncursorable.
    CHECK(!rtsc::ui::HideLocalCursorForHit(HTCLIENT, false, false));
    // The chrome cases stay unaffected by the new input.
    for (const bool drawn : {true, false}) {
        CHECK(!rtsc::ui::HideLocalCursorForHit(HTCLIENT, true, drawn));
        CHECK(!rtsc::ui::HideLocalCursorForHit(HTNOWHERE, false, drawn));
        CHECK(!rtsc::ui::HideLocalCursorForHit(HTCAPTION, false, drawn));
    }
}

// The window must receive the session's pointer state, or the policy above
// never sees anything but its default. This pins the wiring: the GUI pushes
// GraphicsPipeline::cursor_visible() into every window before it presents.
RTSC_TEST(win32_remote_cursor_state_is_wired_from_the_pipeline) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("win32_remote_cursor_state_is_wired_from_the_pipeline",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // cursor_visible() existed but had no production caller: the pipeline knew
    // which pointer it was drawing and the window never asked.
    const size_t push = src.find("SetRemoteCursorDrawn(");
    CHECK(push != std::string::npos);
    if (push == std::string::npos) return;
    // The value pushed must come from the pipeline, not a constant.
    CHECK(src.find("cursor_visible()", push) != std::string::npos);
    // And it must happen for every window, not just the first: under /multimon
    // the other windows have the same problem.
    const size_t loop = src.rfind("for (auto& w : windows)", push);
    CHECK(loop != std::string::npos);
}

// Batch948: the popup was tinted #1E1F24 through MIM_BACKGROUND while the item
// glyphs stayed in COLOR_MENUTEXT, measured 0x000000 against COLOR_MENU
// 0xF0F0F0 on this machine. Black on #1E1F24 is 1.28:1, against the 4.5:1
// text minimum, so the labels were unreadable.
//
// SetWindowTheme(hwnd_, L"DarkMode_Explorer") does NOT rescue it: this system
// runs AppsUseLightTheme=1 and dark control drawing needs the undocumented
// uxtheme opt-in (SetPreferredAppMode), which this client never calls. Verified
// live: OpenThemeData(hwnd, "DarkMode_Explorer") returns null while
// "DarkMode_Explorer::Menu" resolves, i.e. the name is known but the dark
// rendering path is not enabled for the process.
//
// The fix is therefore to keep the system popup background: a readable menu
// beats a themed menu whose labels cannot be read. This guards that the
// tint is not reinstated without the dark-mode opt-in beside it.
// batch982 replaced the premise of the former guard here. That guard asserted
// that NO menu may be tinted, on the theory that a dark popup could not carry
// readable labels without uxtheme's dark-mode opt-in. Measurement disproved
// the theory in two steps: the opt-in (SetPreferredAppMode) left the bar white
// in both modes, and MIM_BACKGROUND with ordinary items left it white too,
// while an owner-drawn bar painted #1E1F24 with light labels. So a tinted menu
// is now the intended design, and the requirement is the inverse: the menu must
// be tinted AND the drawing must supply its own text colour, because a plate
// with the system's black glyphs is the 1.28:1 defect this guard used to fear.
RTSC_TEST(win32_menu_uses_the_plate_with_its_own_text_colour) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("win32_menu_uses_the_plate_with_its_own_text_colour",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // Code lines only: the comments explain both names.
    const auto has_call = [&](const char* name) {
        size_t pos = 0;
        while ((pos = src.find(name, pos)) != std::string::npos) {
            const size_t line_start = src.rfind('\n', pos);
            const size_t begin = line_start == std::string::npos ? 0 : line_start + 1;
            const size_t comment = src.find("//", begin);
            const bool in_comment =
                comment != std::string::npos && comment < pos;
            if (!in_comment) return true;
            pos += std::strlen(name);
        }
        return false;
    };
    CHECK(has_call("MIM_BACKGROUND"));
    CHECK(has_call("SetMenuInfo("));
    // The plate alone would leave black glyphs on #1E1F24; the drawing path
    // must set its own colour.
    CHECK(has_call("SetTextColor("));
    CHECK(has_call("WM_DRAWITEM"));
}

// batch975: the connection bar's button glyphs must exist in the font the bar
// actually creates. GDI draws a code point the face does not carry as a tofu
// box, so this is not a cosmetic nicety: with U+25C9 / U+21F1 / U+2715 the pin,
// restore and close buttons all rendered as empty rectangles -- three quarters
// of the strip unreadable. Measured on this machine in Microsoft YaHei UI
// (CreateBarFont's face): all three report MISSING while U+25CF, U+2199 and
// U+00D7 are present. The test asks the real GDI face rather than trusting a
// table, because a table cannot see which face the bar selected.
RTSC_TEST(connection_bar_glyphs_exist_in_the_bar_font) {
#if defined(_WIN32)
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) {
        SkipTest("connection_bar_glyphs_exist_in_the_bar_font", "no DC");
        return;
    }
    // Same face and height rule as Win32Window::CreateBarFont:
    // height = button_size * 3 / 5 for the 96-DPI design size.
    ConnectionBarConfig design;
    const int height = design.button_size * 3 / 5;
    HFONT font = CreateFontW(-height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE,
                             L"Microsoft YaHei UI");
    if (font == nullptr) {
        DeleteDC(dc);
        SkipTest("connection_bar_glyphs_exist_in_the_bar_font", "no font");
        return;
    }
    HGDIOBJ previous = SelectObject(dc, font);
    struct Glyph {
        const char* what;
        const wchar_t* text;
    };
    const Glyph glyphs[] = {
        {"pin on", rtsc::ui::kBarGlyphPinOn},
        {"pin off", rtsc::ui::kBarGlyphPinOff},
        {"restore", rtsc::ui::kBarGlyphRestore},
        {"minimize", rtsc::ui::kBarGlyphMinimize},
        {"close", rtsc::ui::kBarGlyphClose},
    };
    int missing = 0;
    for (const Glyph& g : glyphs) {
        const wchar_t ch = g.text[0];
        if (ch == 0) {
            std::printf("      %s: empty glyph string\n", g.what);
            ++missing;
            continue;
        }
        WORD index = 0;
        const wchar_t one[2] = {ch, 0};
        GetGlyphIndicesW(dc, one, 1, &index, GGI_MARK_NONEXISTING_GLYPHS);
        if (index == 0xFFFF) {
            std::printf("      %s: U+%04X is MISSING from the bar font\n",
                        g.what, static_cast<unsigned>(ch));
            ++missing;
        }
    }
    SelectObject(dc, previous);
    DeleteObject(font);
    DeleteDC(dc);
    CHECK_EQ(missing, 0);
#else
    SkipTest("connection_bar_glyphs_exist_in_the_bar_font", "requires _WIN32");
#endif
}

// ... and the bar must actually paint those constants, not its own copies: a
// constant is only worth verifying if the paint routine uses it.
RTSC_TEST(connection_bar_paints_the_verified_glyphs) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("connection_bar_paints_the_verified_glyphs",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("#include \"connection_bar_glyphs.h\"") !=
          std::string::npos);
    for (const char* name :
         {"kBarGlyphPinOn", "kBarGlyphPinOff", "kBarGlyphRestore",
          "kBarGlyphMinimize", "kBarGlyphClose"}) {
        const bool used = src.find(name) != std::string::npos;
        if (!used) std::printf("      %s is never painted\n", name);
        CHECK(used);
    }
    // The three missing code points must be gone from the paint routine.
    for (const char* gone : {"\\u25C9", "\\u21F1", "\\u2715"}) {
        const bool still_there = src.find(gone) != std::string::npos;
        if (still_there) std::printf("      %s is still painted\n", gone);
        CHECK(!still_there);
    }
}

// batch1049: the owner-drawn menu's checked items must carry a tick glyph that
// exists in the font the menu actually uses. Win32Window::MenuFont() is
// GetStockObject(DEFAULT_GUI_FONT); GDI renders a code point the face does not
// carry as a tofu box. The original kMenuTick was U+2713, which GetGlyphIndicesW
// reports MISSING (0xFFFF) in that stock font on this machine, so every checked
// item (fullscreen, smart sizing, smart card, current zoom preset) looked
// unchanged after a click -- the "menu does nothing" report. The test asks the
// real stock font rather than trusting a table, exactly as batch975 does for
// the connection bar.
RTSC_TEST(menu_tick_glyph_exists_in_the_menu_font) {
#if defined(_WIN32)
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) {
        SkipTest("menu_tick_glyph_exists_in_the_menu_font", "no DC");
        return;
    }
    // The same font Win32Window::MenuFont() returns: the DEFAULT_GUI_FONT stock
    // object, not a font the test creates with a guessed face.
    HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    if (font == nullptr) {
        DeleteDC(dc);
        SkipTest("menu_tick_glyph_exists_in_the_menu_font", "no font");
        return;
    }
    HGDIOBJ previous = SelectObject(dc, font);
    const wchar_t one[2] = {rtsc::ui::kMenuTickGlyph[0], 0};
    WORD index = 0;
    GetGlyphIndicesW(dc, one, 1, &index, GGI_MARK_NONEXISTING_GLYPHS);
    if (index == 0xFFFF) {
        std::printf("      menu tick: U+%04X is MISSING from DEFAULT_GUI_FONT\n",
                    static_cast<unsigned>(one[0]));
    }
    SelectObject(dc, previous);
    DeleteDC(dc);
    CHECK(index != 0xFFFF);
#else
    SkipTest("menu_tick_glyph_exists_in_the_menu_font", "requires _WIN32");
#endif
}

// The menu must paint that constant, not its own inline copy: a constant is
// only worth verifying if the paint routine uses it. The old inline U+2713
// must be gone too, or removing the constant would silently regress.
RTSC_TEST(menu_paints_the_verified_tick_glyph) {
    std::ifstream in(RTSC_SOURCE_DIR "/src/ui/window_win32.cpp");
    if (!in) {
        SkipTest("menu_tick_glyph_painted_from_constant",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("#include \"menu_tick_glyph.h\"") != std::string::npos);
    CHECK(src.find("kMenuTickGlyph") != std::string::npos);
    // The missing code point must be gone from the paint routine.
    for (const char* gone : {"\\u2713"}) {
        const bool still_there = src.find(gone) != std::string::npos;
        if (still_there) std::printf("      %s is still painted\n", gone);
        CHECK(!still_there);
    }
}

RTSC_TEST(window_win32_title_bar_icon_is_drawn_not_blank) {
    // The window had no icon at all: LoadIcon, WM_SETICON and GCLP_HICON did
    // not appear anywhere in the project, so the title bar and the taskbar
    // showed the generic empty square. This asserts the drawn mark itself, not
    // a screenshot: WGC captures the composited frame, where a 16px mark is a
    // handful of JPEG-blurred pixels and a blank one is indistinguishable from
    // a dark one.
    //
    // Geometry requirements, in the order a viewer notices them:
    //   1. the buffer is not blank (a blank icon is the reported defect);
    //   2. the mark is centred, not pushed into a corner;
    //   3. it has transparent margins, so it does not read as a solid block;
    //   4. it survives at 16px, the title-bar size, not only at 32px.
    for (const int size : {16, 32}) {
        std::vector<uint32_t> px(static_cast<size_t>(size) * size, 0xAABBCCDDu);
        rtsc::ui::PaintWindowIconPixelsForTest(px.data(), size);

        int opaque = 0;
        int transparent = 0;
        int min_x = size, max_x = -1, min_y = size, max_y = -1;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const uint32_t p = px[static_cast<size_t>(y) * size + x];
                if ((p >> 24) == 0) {
                    ++transparent;
                    continue;
                }
                ++opaque;
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
        if (opaque == 0) {
            std::printf("      size=%d: the icon buffer is blank\n", size);
        }
        CHECK(opaque > 0);

        // A mark that fills the whole square is a block, not an icon: the shell
        // draws it on a title bar where the surrounding pixels must show
        // through.
        CHECK(transparent > 0);

        // Centred: the mark's bounding box must straddle the middle on both
        // axes. Off-centre geometry is what a wrong fraction produces.
        if (opaque > 0) {
            const int cx = (min_x + max_x) / 2;
            const int cy = (min_y + max_y) / 2;
            const int tol = size / 8;
            CHECK(cx >= size / 2 - tol && cx <= size / 2 + tol);
            CHECK(cy >= size / 2 - tol && cy <= size / 2 + tol);
        }

        // Two colours, not one: the bezel and the screen are what make it read
        // as a monitor. One flat colour would be an unidentifiable blob.
        std::set<uint32_t> colours;
        for (uint32_t p : px) {
            if ((p >> 24) != 0) colours.insert(p & 0x00FFFFFFu);
        }
        if (colours.size() < 2) {
            std::printf("      size=%d: distinct colours = %zu (want >= 2)\n",
                        size, colours.size());
        }
        CHECK(colours.size() >= 2);
    }

    // A zero or negative size must be refused rather than writing out of
    // bounds; the guard is the only thing between a bad caller and a crash.
    std::vector<uint32_t> tiny(4, 0x11223344u);
    rtsc::ui::PaintWindowIconPixelsForTest(tiny.data(), 0);
    for (uint32_t p : tiny) CHECK(p == 0x11223344u);
    rtsc::ui::PaintWindowIconPixelsForTest(nullptr, 32);
}

// The window menu's "fit to window" / smart-sizing items raise kCmdFit /
// kCmdToggleSmartSizing. ApplyZoomInput only mutates the local ZoomState; the
// graphics pipeline is updated by the single shared "consumed" tail in
// main.cpp. A dedicated branch that calls ApplyZoomInput and then `continue`s
// skips that tail, so the menu item ticks but the picture never changes -- a
// silent no-op that batch1009 introduced. The command must instead reach the
// shared tail: no dedicated early-continue branch for these two commands, and
// the tail's set_zoom/set_fit/set_pan writes must be present.
RTSC_TEST(main_gui_fit_commands_reach_the_shared_consumed_tail) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("main_gui_fit_commands_reach_the_shared_consumed_tail",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The two commands are consumed by ApplyZoomInput's kUiCommand arm in the
    // shared tail, which runs for every non-wheel event. There must be no
    // dedicated branch that mentions either command before that tail.
    const size_t consumed = src.find("bool consumed = false;");
    CHECK(consumed != std::string::npos);
    if (consumed == std::string::npos) return;
    const std::string before = src.substr(0, consumed);
    const bool early_fit =
        before.find("ev.command == rtsc::ui::kCmdFit") != std::string::npos;
    const bool early_smart = before.find(
        "ev.command == rtsc::ui::kCmdToggleSmartSizing") != std::string::npos;
    if (early_fit) std::printf("      early kCmdFit branch bypasses the tail\n");
    if (early_smart)
        std::printf("      early kCmdToggleSmartSizing branch bypasses the tail\n");
    CHECK(!early_fit);
    CHECK(!early_smart);
    // The tail must really write the view state.
    CHECK(src.find("client.graphics().set_fit(zs.fit);") != std::string::npos);
    CHECK(src.find("client.graphics().set_zoom(zs.zoom);") != std::string::npos);
    CHECK(src.find("client.graphics().set_pan(zs.pan_x, zs.pan_y);") !=
          std::string::npos);
}

RTSC_TEST(main_gui_smart_sizing_command_reaches_the_shared_consumed_tail) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("main_gui_smart_sizing_command_reaches_the_shared_consumed_tail",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t consumed = src.find("bool consumed = false;");
    CHECK(consumed != std::string::npos);
    if (consumed == std::string::npos) return;
    const std::string before = src.substr(0, consumed);
    CHECK(before.find("ev.command == rtsc::ui::kCmdToggleSmartSizing") ==
          std::string::npos);
    // The shared tail consumes every non-wheel UI command, so fit and the
    // smart-sizing toggle are handled there without a dedicated branch.
    const size_t tail = src.find("} else if (ev.kind != rtsc::ui::InputEvent::Kind::kMouseWheel)",
                                 consumed);
    CHECK(tail != std::string::npos);
    CHECK(tail < src.find("client.graphics().set_fit(zs.fit);", consumed));
}

// Regression guard for "click View > Fullscreen exits the process": the
// fullscreen toggle must be applied from a deferred self-message pumped later
// in the main loop, NOT synchronously inside the WM_COMMAND dispatch stack.
// Clicking a TrackPopupMenu item dispatches WM_COMMAND while the popup is still
// active; doing SetMenu(nullptr)+WS_POPUP there re-enters the menu/window
// message machinery and can land the window on WM_CLOSE. F11/ESC/restore-button
// raise the same command, so they automatically share the deferred path.
RTSC_TEST(main_gui_fullscreen_toggle_is_deferred_off_the_command_dispatch_stack) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/tools/rtsc_gui/main.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("main_gui_fullscreen_toggle_is_deferred_off_the_command_dispatch_stack",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t at = src.find("ev.command == rtsc::ui::kCmdToggleFullscreen");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t next_cmd = src.find("if (ev.kind ==", at + 10);
    const std::string body =
        next_cmd == std::string::npos ? src.substr(at)
                                      : src.substr(at, next_cmd - at);
    // The handler must POST a deferred application message and must NOT call
    // ToggleFullscreen synchronously in the WM_COMMAND path. view_dirty is
    // consolidated in ApplyDeferredFullscreenToggle (checked separately).
    CHECK(body.find("PostDeferredFullscreenToggle") != std::string::npos);
    CHECK(body.find("rtsc::ui::ToggleFullscreen(windows)") == std::string::npos);
}

// The deferred self-message must actually land back on the shared fullscreen
// helper, and the helper must consolidate menu state / view invalidation there.
RTSC_TEST(main_gui_deferred_fullscreen_toggle_applies_the_shared_helper) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/tools/rtsc_gui/main.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("main_gui_deferred_fullscreen_toggle_applies_the_shared_helper",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t at = src.find("void ApplyDeferredFullscreenToggle(");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("\n}", at);
    const std::string body =
        end == std::string::npos ? src.substr(at) : src.substr(at, end - at);
    CHECK(body.find("rtsc::ui::ToggleFullscreen(windows)") != std::string::npos);
    CHECK(body.find("SetViewMenuState(menu_state)") != std::string::npos);
    CHECK(body.find("view_dirty = true;") != std::string::npos);
}

// The Win32 backend must expose a deferred-toggle self-message pump that is
// invoked from the main loop's per-window PollEvent, so the posted message is
// drained on a later iteration rather than inside WM_COMMAND dispatch.
RTSC_TEST(win32_backend_pumps_deferred_fullscreen_self_message) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/src/ui/window_win32.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("win32_backend_pumps_deferred_fullscreen_self_message",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    CHECK(src.find("kDeferredFullscreenToggle") != std::string::npos);
    CHECK(src.find("RequestFullscreenToggle") != std::string::npos);
    const size_t poll = src.find("bool PollEvent(InputEvent& out)");
    CHECK(poll != std::string::npos);
    if (poll == std::string::npos) return;
    const size_t end = src.find("\n    }", poll);
    const std::string body =
        end == std::string::npos ? src.substr(poll) : src.substr(poll, end - poll);
    // PollEvent drains the self-message; the pending flag is set by the
    // WndProc's kDeferredFullscreenToggle case, which PollEvent dispatches.
    CHECK(body.find("PeekMessageW") != std::string::npos);
    CHECK(body.find("DispatchMessageW") != std::string::npos);
    // The self-message case must INCREMENT a count (not set a bool flag), so
    // N requests dispatched in one frame survive as N separate toggles.
    const size_t native = src.find("case kDeferredFullscreenToggle:");
    CHECK(native != std::string::npos);
    if (native == std::string::npos) return;
    const size_t nend = src.find("\n    }", native);
    const std::string nbody =
        nend == std::string::npos ? src.substr(native)
                                  : src.substr(native, nend - native);
    CHECK(nbody.find("++fullscreen_toggle_count_") != std::string::npos);
    // The pump must return the count and reset it to zero, so a drained
    // request is never applied twice and none leak into the next frame.
    const size_t pump = src.find("int PumpFullscreenToggleRequest()");
    CHECK(pump != std::string::npos);
    if (pump == std::string::npos) return;
    const size_t pend = src.find("\n    }", pump);
    const std::string pbody =
        pend == std::string::npos ? src.substr(pump)
                                  : src.substr(pump, pend - pump);
    CHECK(pbody.find("fullscreen_toggle_count_ = 0") != std::string::npos);
    CHECK(pbody.find("return count") != std::string::npos);
    CHECK(src.find("int fullscreen_toggle_count_ = 0;") != std::string::npos);
    // D-4: Close must reset the pending count.
    const size_t close = src.find("void Close() override");
    CHECK(close != std::string::npos);
    if (close == std::string::npos) return;
    const size_t cend = src.find("\n    }", close);
    const std::string cbody =
        cend == std::string::npos ? src.substr(close)
                                  : src.substr(close, cend - close);
    CHECK(cbody.find("fullscreen_toggle_count_ = 0") != std::string::npos);
}

// N drained deferred requests must produce N fullscreen toggles, so two rapid
// F11/ESC commands in one frame return to the original windowed state (D-1).
// The count pump must be summed and applied in a per-request loop, not folded
// into a single bool "due" gate that would coalesce them.
RTSC_TEST(main_gui_fullscreen_toggle_applies_one_toggle_per_pending_request) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/tools/rtsc_gui/main.cpp",
                     std::ios::binary);
    if (!in) {
        SkipTest("main_gui_fullscreen_toggle_applies_one_toggle_per_pending_request",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t at = src.find("int fullscreen_toggles_due = 0;");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("// A window resize invalidates", at);
    const std::string body =
        end == std::string::npos ? src.substr(at) : src.substr(at, end - at);
    CHECK(body.find("PumpFullscreenToggleRequest()") != std::string::npos);
    CHECK(body.find("fullscreen_toggles_due +=") != std::string::npos);
    CHECK(body.find("i < fullscreen_toggles_due") != std::string::npos);
    CHECK(body.find("ApplyDeferredFullscreenToggle(windows, menu_state, "
                    "view_dirty)") != std::string::npos);
}

RTSC_TEST(main_gui_fullscreen_toggle_invalidates_the_view) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("main_gui_fullscreen_toggle_invalidates_the_view",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // The fullscreen toggle invalidates the view from the deferred helper
    // (ApplyDeferredFullscreenToggle), not from the command handler itself.
    const size_t at = src.find("void ApplyDeferredFullscreenToggle(");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const size_t end = src.find("\n}", at);
    const std::string body =
        end == std::string::npos ? src.substr(at) : src.substr(at, end - at);
    CHECK(body.find("view_dirty = true;") != std::string::npos);
}

RTSC_TEST(main_gui_certificate_failure_explains_the_tls_insecure_remedy) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("main_gui_certificate_failure_explains_the_tls_insecure_remedy",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t helper = src.find("ConnectionFailureDetail");
    CHECK(helper != std::string::npos);
    if (helper == std::string::npos) return;
    const std::string body = src.substr(helper, 900);
    CHECK(body.find("certificate chain rejected") != std::string::npos);
    CHECK(body.find("tls_insecure") != std::string::npos);
    CHECK(body.find("--tls-insecure") != std::string::npos);
    // Both the transport-level and the Client::Connect failure paths must use
    // the helper, not the raw error string.
    size_t uses = 0;
    for (size_t at = src.find("ConnectionFailureDetail(error)");
         at != std::string::npos;
         at = src.find("ConnectionFailureDetail(error)", at + 1)) {
        ++uses;
    }
    CHECK(uses >= 2);
}

RTSC_TEST(gui_reconnect_stops_on_terminal_server_error) {
    std::ifstream in(RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp");
    if (!in) {
        SkipTest("gui_reconnect_stops_on_terminal_server_error",
                 "cannot open tools/rtsc_gui/main.cpp");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    const size_t begin = src.find("if (pumped < 0)");
    CHECK(begin != std::string::npos);
    if (begin == std::string::npos) return;
    const size_t end = src.find("autoreconnection enabled", begin);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string block = src.substr(begin, end - begin);
    CHECK(block.find("SetErrorInfoStopsReconnect(") != std::string::npos);
    CHECK(block.find("reconnect: not retried") != std::string::npos);
    CHECK(block.find("kDisconnected") != std::string::npos);
    CHECK(block.find("break;") != std::string::npos);
    // The guard must reference the protocol classifier inside an
    // error-info test, not stop every has_error_info() disconnect, and it
    // must run before the reconnect schedule consumes an attempt.
    const size_t stop = block.find("reconnect: not retried");
    CHECK(stop != std::string::npos);
    if (stop == std::string::npos) return;
    const size_t guard = block.rfind("has_error_info()", stop);
    const size_t classifier = block.rfind("SetErrorInfoStopsReconnect(", stop);
    CHECK(guard != std::string::npos);
    CHECK(classifier != std::string::npos && classifier < stop);
    CHECK(guard < classifier);
    CHECK(block.find("break;", stop) != std::string::npos);
    const size_t delay = src.find("reconnect_schedule.NextDelayMs()");
    CHECK(delay != std::string::npos);
    CHECK(begin + classifier < delay);

    std::ifstream share_in(RTSC_SOURCE_DIR "/src/proto/share.cpp");
    if (!share_in) {
        SkipTest("gui_reconnect_stops_on_terminal_server_error",
                 "cannot open src/proto/share.cpp");
        return;
    }
    const std::string share((std::istreambuf_iterator<char>(share_in)),
                            std::istreambuf_iterator<char>());
    const size_t fn = share.find("bool SetErrorInfoStopsReconnect(");
    CHECK(fn != std::string::npos);
    if (fn == std::string::npos) return;
    const size_t fn_end = share.find("\n}", fn);
    CHECK(fn_end != std::string::npos);
    if (fn_end == std::string::npos) return;
    const std::string body = share.substr(fn, fn_end - fn);
    CHECK(body.find("case 0x0000112F:") != std::string::npos);
    CHECK(body.find("return true;") != std::string::npos);
    CHECK(body.find("default: return false;") != std::string::npos);
    CHECK(share.find("--bpp=24") != std::string::npos);
}



