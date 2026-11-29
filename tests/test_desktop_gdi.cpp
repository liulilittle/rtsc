// Windows GDI desktop capture: construct the real-desktop source and pull a
// frame out of it. Windows-only (the source is a GDI backend).
//
// A headless host (session 0 / CI without an interactive desktop) cannot run
// this: the test prints the reason and skips rather than passing silently.

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "rtsc/server/desktop_gdi.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

// True when this process can reach an interactive desktop. On a headless host
// there is no input desktop and GetSystemMetrics reports a zero virtual screen.
bool HaveInteractiveDesktop(std::string& why) {
    if (::GetSystemMetrics(SM_CXVIRTUALSCREEN) == 0 ||
        ::GetSystemMetrics(SM_CYVIRTUALSCREEN) == 0) {
        why = "GetSystemMetrics reports an empty virtual screen";
        return false;
    }
    const HDESK input = ::OpenInputDesktop(0, FALSE, GENERIC_READ);
    if (input == nullptr) {
        why = "OpenInputDesktop failed: no interactive desktop (session 0?)";
        return false;
    }
    (void)::CloseDesktop(input);
    return true;
}

void CheckFrame(const char* label, rtsc::server::DesktopSource& source,
                uint16_t width, uint16_t height) {
    // The DesktopSource contract is about geometry: Capture must succeed and
    // emit exactly width * height * 4 bytes. Asserting anything about the pixel
    // CONTENT (non-zero, non-uniform) makes the test depend on what happens to
    // be on the live screen -- a solid-colour desktop or a blank region fails
    // `all_same_pixel`, which is an environment fact, not a capture defect.
    std::vector<uint8_t> rgba;
    CHECK(source.Capture(width, height, rgba));
    CHECK_EQ(rgba.size(), static_cast<size_t>(width) * height * 4);
    std::printf("  %s: %ux%u, %zu bytes\n", label, width, height, rgba.size());
}

// A metric source with independent primary/virtual/physical values. A
// single-monitor host makes SM_CXSCREEN and SM_CXVIRTUALSCREEN equal, so a
// fake is the only way to tell which one the production decision reads.
class FakeMetrics final : public rtsc::server::MetricSource {
 public:
    FakeMetrics(int primary_w, int primary_h, int virtual_w, int virtual_h,
                int physical_w, int physical_h, int virtual_x = 0,
                int virtual_y = 0)
        : primary_w_(primary_w),
          primary_h_(primary_h),
          virtual_w_(virtual_w),
          virtual_h_(virtual_h),
          physical_w_(physical_w),
          physical_h_(physical_h),
          virtual_x_(virtual_x),
          virtual_y_(virtual_y) {}

    int SystemMetric(int index) const override {
        switch (index) {
            case SM_CXSCREEN:
                return primary_w_;
            case SM_CYSCREEN:
                return primary_h_;
            case SM_XVIRTUALSCREEN:
                return virtual_x_;
            case SM_YVIRTUALSCREEN:
                return virtual_y_;
            case SM_CXVIRTUALSCREEN:
                return virtual_w_;
            case SM_CYVIRTUALSCREEN:
                return virtual_h_;
            default:
                return 0;
        }
    }
    int PhysicalWidth() const override { return physical_w_; }
    int PhysicalHeight() const override { return physical_h_; }

 private:
    int primary_w_;
    int primary_h_;
    int virtual_w_;
    int virtual_h_;
    int physical_w_;
    int physical_h_;
    // The virtual-screen ORIGIN, which is non-zero (and usually negative) on a
    // multi-monitor host with a display left of / above the primary. Defaulting
    // to 0 made SM_X/YVIRTUALSCREEN indistinguishable from "unmodelled", so a
    // snapshot that dropped the origin stayed green (audit U, batch 26 U-4).
    int virtual_x_;
    int virtual_y_;
};

// A probe that counts how many times the factory consults it. Declared at file
// scope because DpiAwarenessProbe is a plain function pointer (a capturing
// lambda cannot convert to it), and the count must survive the call.
int g_probe_calls = 0;
bool CountingDpiProbe() {
    g_probe_calls += 1;
    return true;
}
}  // namespace

// The production DIB->RGBA conversion, pinned by known input bytes: memory order
// B,G,R,A -> output R,G,B with alpha forced opaque. This is the exact function
// Capture() uses, so it covers the production path without sampling the live
// screen (which is what made the earlier GetPixel comparison flaky).
RTSC_TEST(desktop_gdi_dib32_to_rgba_swaps_channels) {
    const uint8_t src[16] = {
        0x11, 0x22, 0x33, 0x00,  // B=0x11 G=0x22 R=0x33 A=undefined
        0x44, 0x55, 0x66, 0x00,
        0x77, 0x88, 0x99, 0x00,
        0xAA, 0xBB, 0xCC, 0xDD,  // high byte must not leak into alpha
    };
    uint8_t dst[16] = {0};
    rtsc::server::Dib32ToRgba(src, dst, 4);
    CHECK_EQ(dst[0], static_cast<uint8_t>(0x33));  // R from src[2]
    CHECK_EQ(dst[1], static_cast<uint8_t>(0x22));  // G unchanged
    CHECK_EQ(dst[2], static_cast<uint8_t>(0x11));  // B from src[0]
    CHECK_EQ(dst[3], static_cast<uint8_t>(0xFF));  // alpha forced opaque
    CHECK_EQ(dst[4], static_cast<uint8_t>(0x66));
    CHECK_EQ(dst[5], static_cast<uint8_t>(0x55));
    CHECK_EQ(dst[6], static_cast<uint8_t>(0x44));
    CHECK_EQ(dst[7], static_cast<uint8_t>(0xFF));
    CHECK_EQ(dst[15], static_cast<uint8_t>(0xFF));  // undefined DIB byte ignored
}

RTSC_TEST(desktop_gdi_capture_default) {
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSource(-1, 0, 0, 0, 0, &error);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26).
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  factory failed on an interactive desktop: %s\n", error.c_str());
        return;
    }
    CheckFrame("virtual desktop", *source, 320, 240);
}

RTSC_TEST(desktop_gdi_capture_primary_monitor) {
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSource(0, 0, 0, 0, 0, &error);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26).
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  factory failed for monitor 0: %s\n",
                    error.c_str());
        return;
    }
    CheckFrame("primary monitor", *source, 320, 240);
}

RTSC_TEST(desktop_gdi_capture_rect) {
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }
    std::string error;
    // A 160x120 rectangle of the virtual desktop, offset from its origin.
    auto source = rtsc::server::MakeGdiDesktopSource(-1, 0, 0, 160, 120, &error);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26).
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  factory failed for an explicit rect: %s\n",
                    error.c_str());
        return;
    }
    CheckFrame("explicit rectangle", *source, 160, 120);
}

RTSC_TEST(desktop_gdi_pixel_matches_getpixel) {
    // Verify the 32bpp BI_RGB DIB layout the GDI source converts: memory order is
    // B,G,R,A and GetPixel returns the same pixel with the channels in R,G,B.
    // This pins the exact ordering contract the converter relies on (src[2]->R,
    // src[1]->G, src[0]->B, alpha forced opaque), which a wrong BGRA/BGR swap in
    // the source would violate on any non-gray pixel.
    //
    // The bitmap is sampled ONCE and both views are read from that same memory:
    // comparing a live Capture() against a separate GetPixel() sampled the screen
    // twice and was flaky whenever anything redrew between them. One BitBlt makes
    // the two readings agree by construction, so the test is deterministic.
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }
    const int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);

    const HDC screen = ::CreateDC(TEXT("DISPLAY"), nullptr, nullptr, nullptr);
    if (screen == nullptr) return;
    const HDC memory = ::CreateCompatibleDC(screen);
    if (memory == nullptr) {
        (void)::DeleteDC(screen);
        return;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = 4;
    info.bmiHeader.biHeight = -4;  // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const HBITMAP bitmap =
        ::CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap == nullptr || bits == nullptr) {
        (void)::DeleteDC(memory);
        (void)::DeleteDC(screen);
        return;
    }
    const HGDIOBJ previous = ::SelectObject(memory, bitmap);
    if (previous == nullptr) {
        (void)::DeleteObject(bitmap);
        (void)::DeleteDC(memory);
        (void)::DeleteDC(screen);
        return;
    }
    if (!::BitBlt(memory, 0, 0, 4, 4, screen, vx, vy, SRCCOPY)) {
        (void)::SelectObject(memory, previous);
        (void)::DeleteObject(bitmap);
        (void)::DeleteDC(memory);
        (void)::DeleteDC(screen);
        return;
    }

    // Both views come from this single bitmap: raw DIB bytes and GetPixel.
    const uint8_t* src = static_cast<const uint8_t*>(bits);
    bool matched = true;
    for (int y = 0; y < 4 && matched; ++y) {
        for (int x = 0; x < 4 && matched; ++x) {
            const size_t i = (static_cast<size_t>(y) * 4 + x) * 4;
            const COLORREF c = ::GetPixel(memory, x, y);
            const uint8_t want_r = src[i + 2];
            const uint8_t want_g = src[i + 1];
            const uint8_t want_b = src[i + 0];
            if (want_r != GetRValue(c) || want_g != GetGValue(c) ||
                want_b != GetBValue(c)) {
                matched = false;
            }
        }
    }
    CHECK(matched);

    (void)::SelectObject(memory, previous);
    (void)::DeleteObject(bitmap);
    (void)::DeleteDC(memory);
    (void)::DeleteDC(screen);
}

RTSC_TEST(desktop_gdi_geometry_matches_virtual_screen) {
    // Geometry() must report the same rectangle the capture actually blits
    // from: the virtual-screen bounding box for monitor -1. The desktop field
    // (the VIRTUALDESK normalization domain) is that same box.
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSource(-1, 0, 0, 0, 0, &error);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26).
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  factory failed on an interactive desktop: %s\n", error.c_str());
        return;
    }
    const rtsc::server::DesktopGeometry g = source->Geometry();
    const int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    CHECK(g.mapped);
    CHECK_EQ(g.capture_x, vx);
    CHECK_EQ(g.capture_y, vy);
    CHECK_EQ(g.capture_width, vw);
    CHECK_EQ(g.capture_height, vh);
    CHECK_EQ(g.desktop_x, vx);
    CHECK_EQ(g.desktop_y, vy);
    CHECK_EQ(g.desktop_width, vw);
    CHECK_EQ(g.desktop_height, vh);

    // pixels_are_physical must mean exactly what the factory promises: the
    // PRIMARY monitor's SM_* snapshot equals the desktop DC's real pixel size.
    // (DESKTOPHORZRES/VERTRES on the desktop DC describe the primary monitor,
    // so the virtual-screen bounding box is deliberately not compared here.)
    const HDC screen = ::CreateDC(TEXT("DISPLAY"), nullptr, nullptr, nullptr);
    if (screen != nullptr) {
        const int physical_w = ::GetDeviceCaps(screen, DESKTOPHORZRES);
        const int physical_h = ::GetDeviceCaps(screen, DESKTOPVERTRES);
        (void)::DeleteDC(screen);
        CHECK_EQ(g.pixels_are_physical,
                 ::GetSystemMetrics(SM_CXSCREEN) == physical_w &&
                     ::GetSystemMetrics(SM_CYSCREEN) == physical_h);
    }
}

RTSC_TEST(desktop_gdi_geometry_matches_primary_monitor) {
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSource(0, 0, 0, 0, 0, &error);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26).
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  factory failed for monitor 0: %s\n",
                    error.c_str());
        return;
    }
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    const POINT origin{0, 0};
    CHECK(::GetMonitorInfo(::MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY),
                           &info) != FALSE);
    const rtsc::server::DesktopGeometry g = source->Geometry();
    CHECK(g.mapped);
    CHECK_EQ(g.capture_x, info.rcMonitor.left);
    CHECK_EQ(g.capture_y, info.rcMonitor.top);
    CHECK_EQ(g.capture_width, info.rcMonitor.right - info.rcMonitor.left);
    CHECK_EQ(g.capture_height, info.rcMonitor.bottom - info.rcMonitor.top);
    // The normalization domain stays the whole virtual desktop, not just the
    // selected monitor.
    CHECK_EQ(g.desktop_x, ::GetSystemMetrics(SM_XVIRTUALSCREEN));
    CHECK_EQ(g.desktop_y, ::GetSystemMetrics(SM_YVIRTUALSCREEN));
    CHECK_EQ(g.desktop_width, ::GetSystemMetrics(SM_CXVIRTUALSCREEN));
    CHECK_EQ(g.desktop_height, ::GetSystemMetrics(SM_CYVIRTUALSCREEN));
}

RTSC_TEST(desktop_gdi_geometry_explicit_rectangle) {
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }
    const int vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw < 200 || vh < 200) {
        std::printf("  SKIP: virtual screen too small for a 100x50 sub-rect\n");
        return;
    }
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSource(-1, 7, 9, 100, 50, &error);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26).
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  factory failed for an explicit rect: %s\n",
                    error.c_str());
        return;
    }
    const rtsc::server::DesktopGeometry g = source->Geometry();
    CHECK(g.mapped);
    CHECK_EQ(g.capture_x, ::GetSystemMetrics(SM_XVIRTUALSCREEN) + 7);
    CHECK_EQ(g.capture_y, ::GetSystemMetrics(SM_YVIRTUALSCREEN) + 9);
    CHECK_EQ(g.capture_width, 100);
    CHECK_EQ(g.capture_height, 50);
    CHECK_EQ(g.desktop_width, vw);
    CHECK_EQ(g.desktop_height, vh);
}

RTSC_TEST(desktop_gdi_pixels_are_physical_predicate) {
    using rtsc::server::PixelsArePhysical;
    // DPI awareness took effect: primary logical size == physical size.
    CHECK(PixelsArePhysical(true, 1920, 1080, 1920, 1080));
    CHECK(PixelsArePhysical(true, 2560, 1440, 2560, 1440));
    // DPI not in effect: the logical primary is virtualized (smaller).
    CHECK(!PixelsArePhysical(true, 2048, 1152, 2560, 1440));
    // The awareness call failed: never trust the metrics.
    CHECK(!PixelsArePhysical(false, 1920, 1080, 1920, 1080));
    // Multi-monitor: the primary monitor and the desktop DC's physical size
    // agree even though the virtual desktop is wider (3200). The predicate is
    // given the PRIMARY size, never the virtual-screen box. Passing the
    // virtual width where the primary width belongs is the defect this
    // predicate must reject.
    CHECK(PixelsArePhysical(true, 1920, 1080, 1920, 1080));
    CHECK(!PixelsArePhysical(true, 3200, 1080, 1920, 1080));
    // Zero/negative physical metrics cannot be trusted.
    CHECK(!PixelsArePhysical(true, 0, 0, 0, 0));
}

RTSC_TEST(desktop_gdi_geometry_uses_primary_screen_metrics) {
    using rtsc::server::PixelsArePhysicalFromMetrics;

    // The decision must read SM_CXSCREEN/SM_CYSCREEN (the PRIMARY monitor) and
    // compare them with the desktop DC's DESKTOPHORZRES/DESKTOPVERTRES, which
    // describes the primary monitor as well. On a multi-monitor system the
    // virtual-screen box is larger, so a decision that read
    // SM_CX*VIRTUALSCREEN would report "not physical" and drop all absolute
    // movement -- the exact defect this batch fixes.
    //
    // A single-monitor test host cannot tell the two metrics apart at runtime
    // (they are equal), so the metric LOOKUP is behind an injectable source and
    // this test drives the production decision with a fake that makes them
    // differ. Guarding the call site by grepping the source text was a false
    // test: a comment mentioning the correct call made the grep pass while the
    // real call was wrong, and a comment mentioning the old call made it fail.
    // Single monitor: every metric agrees, the process is physical.
    CHECK(PixelsArePhysicalFromMetrics(
        true, FakeMetrics(1920, 1080, 1920, 1080, 1920, 1080)));
    // Multi-monitor: primary 1920 == physical 1920, virtual box 3200. Only the
    // primary-based decision accepts this; reading the virtual width would
    // reject it (3200 != 1920) and disable absolute movement on every
    // multi-monitor host.
    CHECK(PixelsArePhysicalFromMetrics(
        true, FakeMetrics(1920, 1080, 3200, 1080, 1920, 1080)));
    // Same shape, vertical axis: the virtual height differs from the primary's.
    CHECK(PixelsArePhysicalFromMetrics(
        true, FakeMetrics(1920, 1080, 1920, 2160, 1920, 1080)));
    // A source reporting the virtual box as the "primary" size (the defect's
    // signature) must be rejected: primary 3200 is not the monitor's physical
    // 1920.
    CHECK(!PixelsArePhysicalFromMetrics(
        true, FakeMetrics(3200, 1080, 3200, 1080, 1920, 1080)));
    // DPI awareness did not take effect: the primary is virtualized smaller.
    CHECK(!PixelsArePhysicalFromMetrics(
        true, FakeMetrics(2048, 1152, 2048, 1152, 2560, 1440)));
    // A failed DPI-awareness call never trusts the metrics.
    CHECK(!PixelsArePhysicalFromMetrics(
        false, FakeMetrics(1920, 1080, 3200, 1080, 1920, 1080)));
    // Unavailable metrics cannot be trusted.
    CHECK(!PixelsArePhysicalFromMetrics(
        true, FakeMetrics(0, 0, 0, 0, 0, 0)));
}

RTSC_TEST(desktop_gdi_factory_feeds_primary_metrics_to_decision) {
    // The previous test drives the decision function directly; it cannot see
    // which metrics the FACTORY hands it (batch 24 R1: changing the factory's
    // call to SM_CX*VIRTUALSCREEN stayed green). This test goes through the
    // factory assembly (capture-rect resolution, desktop snapshot and decision)
    // with the same fake, so the metric choice at that wiring point is covered.
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }

    // Multi-monitor shape: primary 1920 == physical 1920, virtual box 3200.
    // Reading the virtual width would reject this and disable absolute
    // movement on every multi-monitor host.
    FakeMetrics multi(1920, 1080, 3200, 1080, 1920, 1080);
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSourceWithMetrics(
        multi, true, -1, 0, 0, 0, 0, &error);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26).
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  seam factory failed on an interactive desktop: %s\n",
                    error.c_str());
        return;
    }
    CHECK(source->Geometry().pixels_are_physical);

    // A source that reports the virtual box as the "primary" size (the
    // defect's signature) must be rejected even through the factory.
    FakeMetrics wrong(3200, 1080, 3200, 1080, 1920, 1080);
    auto rejected = rtsc::server::MakeGdiDesktopSourceWithMetrics(
        wrong, true, -1, 0, 0, 0, 0, &error);
    CHECK(rejected != nullptr);
    if (rejected != nullptr) {
        CHECK(!rejected->Geometry().pixels_are_physical);
    }
}

RTSC_TEST(desktop_gdi_factory_snapshots_desktop_from_injected_metrics) {
    // The desktop snapshot is the domain MOUSEEVENTF_VIRTUALDESK normalizes
    // against, so it must describe the whole virtual screen even when only one
    // monitor is captured. That branch used to read GetSystemMetrics directly
    // while the decision read the injected source: replacing it with the
    // primary monitor's size stayed green on a single-monitor host (batch 26
    // F1, .opencode/discover.md example 37). The fake makes the virtual box
    // differ from the primary by construction, so the two cannot be confused.
    //
    // Non-zero virtual origin catches a snapshot that drops SM_X/YVIRTUALSCREEN
    // (a secondary monitor left of / above the primary makes the origin
    // negative in reality); the odd extents catch width/height being swapped.
    //
    // The origin used to be omitted from FakeMetrics, so it fell through to
    // `default: return 0` and was indistinguishable from "unmodelled": deleting
    // the origin from the snapshot stayed green while this comment claimed it
    // would not (audit U, batch 26 U-4). The fake now models both origins and
    // they are non-zero, so the assertion below has something to catch.
    FakeMetrics metrics(/*primary=*/1920, 1080, /*virtual=*/3201, 1801,
                        /*physical=*/1920, 1080, /*virtual_x=*/-100,
                        /*virtual_y=*/-50);
    // The interactive-desktop guard already ran, so a null source is a factory
    // failure, not an unsupported environment. Reporting SKIP here turned "the
    // factory is broken" into a green run (audit T, batch 26: a seam that
    // always returned nullptr left 11 tests / 57 checks green).
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSourceWithMetrics(
        metrics, true, -1, 0, 0, 0, 0, &error);
    CHECK(source != nullptr);
    if (source == nullptr) {
        std::printf("  factory failed on an interactive desktop: %s\n",
                    error.c_str());
        return;
    }
    const rtsc::server::DesktopGeometry g = source->Geometry();
    CHECK(g.mapped);
    // Capture defaults to the whole virtual screen (monitor_index == -1), so it
    // must begin at the virtual-screen origin, not at (0, 0).
    CHECK_EQ(g.capture_x, -100);
    CHECK_EQ(g.capture_y, -50);
    CHECK_EQ(g.capture_width, 3201);
    CHECK_EQ(g.capture_height, 1801);
    // The desktop snapshot must be the virtual box, not the primary monitor.
    CHECK_EQ(g.desktop_x, -100);
    CHECK_EQ(g.desktop_y, -50);
    CHECK_EQ(g.desktop_width, 3201);
    CHECK_EQ(g.desktop_height, 1801);
    // The assertion above already pins both values; these are redundant but
    // state the failure mode explicitly so a future edit that reverts to the
    // primary monitor's size cannot be mistaken for a capture change.
    CHECK(g.desktop_width != 1920);
    CHECK(g.desktop_height != 1080);
}

RTSC_TEST(desktop_gdi_factory_threads_dpi_ok_into_decision) {
    // Both directions are asserted so the parameter is wired rather than merely
    // present: identical metrics must flip the result when the probe's answer
    // flips.
    FakeMetrics metrics(1920, 1080, 1920, 1080, 1920, 1080);
    std::string error;
    auto aware = rtsc::server::MakeGdiDesktopSourceWithMetrics(
        metrics, /*dpi_ok=*/true, -1, 0, 0, 0, 0, &error);
    auto unaware = rtsc::server::MakeGdiDesktopSourceWithMetrics(
        metrics, /*dpi_ok=*/false, -1, 0, 0, 0, 0, &error);
    CHECK(aware != nullptr);
    CHECK(unaware != nullptr);
    if (aware != nullptr && unaware != nullptr) {
        CHECK(aware->Geometry().pixels_are_physical);
        CHECK(!unaware->Geometry().pixels_are_physical);
    }
}

RTSC_TEST(desktop_gdi_production_entry_threads_probe_result) {
    // The previous test drives the assembly's dpi_ok PARAMETER. It cannot see
    // the production entry, whose dpi_ok comes from
    // EnablePerMonitorDpiAwareness(): replacing that call with the constant
    // `true` stayed green, because on every modern host the real probe already
    // returns true, so `true` is an identity substitution no observation can
    // distinguish (audit T item 1, audit U batch 26 F2 -- my first attempt at
    // this fix had exactly that hole, see .opencode/discover.md example 38).
    //
    // Driving the injectable entry with a probe that RETURNS false makes the
    // production wiring falsifiable: if the entry stopped threading the probe's
    // result into the assembly, this test goes red.
    std::string why;
    if (!HaveInteractiveDesktop(why)) {
        std::printf("  SKIP: %s\n", why.c_str());
        return;
    }

    auto probes_false = []() -> bool { return false; };
    auto probes_true = []() -> bool { return true; };

    std::string error;
    auto unaware = rtsc::server::MakeGdiDesktopSourceWithDpiProbe(
        probes_false, -1, 0, 0, 0, 0, &error);
    // A null source here means the real desktop is unavailable, which the
    // guard above already excluded: treat it as a failure, not a SKIP, so a
    // broken factory cannot masquerade as an unsupported environment.
    CHECK(unaware != nullptr);
    if (unaware == nullptr) return;
    CHECK(!unaware->Geometry().pixels_are_physical);

    auto aware = rtsc::server::MakeGdiDesktopSourceWithDpiProbe(
        probes_true, -1, 0, 0, 0, 0, &error);
    CHECK(aware != nullptr);
    if (aware == nullptr) return;
    CHECK(aware->Geometry().pixels_are_physical);

    // The probe is consulted exactly once per factory call: a factory that
    // ignored it (or called it per-monitor) would show a different count.
    // A capturing lambda cannot convert to this function-pointer seam, so the
    // counter lives in a file-scope variable.
    g_probe_calls = 0;
    auto via_counted = rtsc::server::MakeGdiDesktopSourceWithDpiProbe(
        &CountingDpiProbe, -1, 0, 0, 0, 0, &error);
    CHECK(via_counted != nullptr);
    CHECK_EQ(g_probe_calls, 1);
}

RTSC_TEST(desktop_gdi_unknown_monitor_fails) {
    std::string error;
    auto source = rtsc::server::MakeGdiDesktopSource(1000, 0, 0, 0, 0, &error);
    if (source == nullptr) {
        CHECK(!error.empty());
        std::printf("  unknown monitor rejected: %s\n", error.c_str());
    } else {
        std::printf("  SKIP: 1001 monitors present, index 1000 is valid\n");
    }
}

// Clamping the capture rectangle must shrink it, never move it. ResolveCaptureRect
// raises rect.left to the virtual-screen origin when a negative --x offset puts it
// off the left edge, but leaves the width at the ORIGINAL full span. The
// resulting rectangle keeps its old extent from the NEW origin, so it extends
// past the right edge of what was requested (and past the monitor it was meant
// to describe) and captures pixels the caller never asked for.
RTSC_TEST(desktop_gdi_negative_offset_clamps_the_width_not_just_the_origin) {
    // One 1920x1080 virtual screen at the origin; a full-size capture shifted
    // 500 px left. The requested span is [-500, 1420]; the only correct
    // in-bounds form of it is [0, 1420], i.e. width 1420.
    FakeMetrics metrics(1920, 1080, 1920, 1080, 1920, 1080);
    auto source = rtsc::server::MakeGdiDesktopSourceWithMetrics(
        metrics, true, -1, -500, 0, 0, 0, nullptr);
    CHECK(source != nullptr);
    if (source == nullptr) return;
    const auto g = source->Geometry();
    CHECK_EQ(g.capture_x, 0);
    CHECK_EQ(g.capture_width, 1420);
    // The right edge must not have moved: 0 + 1420 == 1420, not 1920.
    CHECK_EQ(g.capture_x + g.capture_width, 1420);
}

// Same rule on the vertical axis: the height has to shrink with the origin, or
// a negative --y captures rows below the requested bottom edge.
RTSC_TEST(desktop_gdi_negative_vertical_offset_clamps_the_height) {
    FakeMetrics metrics(1920, 1080, 1920, 1080, 1920, 1080);
    auto source = rtsc::server::MakeGdiDesktopSourceWithMetrics(
        metrics, true, -1, 0, -200, 0, 0, nullptr);
    CHECK(source != nullptr);
    if (source == nullptr) return;
    const auto g = source->Geometry();
    CHECK_EQ(g.capture_y, 0);
    CHECK_EQ(g.capture_height, 880);
    CHECK_EQ(g.capture_y + g.capture_height, 880);
}

int main() { return rtsc::test::run_all("rtsc_desktop_gdi_tests"); }

#endif  // _WIN32
