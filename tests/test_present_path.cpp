// Present hot path: the RGBA->BGRA conversion the Win32 backend runs inside
// PresentRect, plus structural guards on PresentRect itself.
//
// Why this suite exists: PresentRect measured 0.47-0.60 ms per full-screen
// frame at 1280x1024 and the conversion was the whole of it (a standalone
// measurement put the conversion at ~0.35 ms of that). The test below pins the
// conversion to a measured budget relative to a scalar reference loop in the
// same process, so the claim survives a loaded host (both sides slow equally)
// and a rollback to the scalar loop cannot satisfy it.

#include "rtsc/ui/surface.h"
#include "rtsc/ui/window.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::ui;

namespace {

// The old per-pixel reference: swaps bytes 0 and 2 of every pixel. Written
// through a volatile pointer so no compiler can auto-vectorise it into the
// fast path and make the baseline unfairly fast.
void ScalarRgbaToBgra(uint8_t* dst, const uint8_t* src, size_t pixel_count) {
    volatile uint8_t* d = dst;
    for (size_t i = 0; i + 3 < pixel_count * 4; i += 4) {
        d[i + 0] = src[i + 2];
        d[i + 1] = src[i + 1];
        d[i + 2] = src[i + 0];
        d[i + 3] = src[i + 3];
    }
}

[[maybe_unused]] void SkipTest(const char* test_name, const std::string& why) {
    CHECK(!why.empty());
    std::printf("  SKIP %s: %s\n", test_name, why.c_str());
}

std::string ReadSource(const char* relative) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/" + relative);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

}  // namespace

// Byte-identical conversion at every alignment and length the backend can hand
// it: PresentRect calls RgbaToBgra once per clipped row, so the row width after
// clipping is an arbitrary pixel count and the row start is only 4-byte
// aligned. The block path must not assume 16-byte alignment anywhere.
RTSC_TEST(rgba_to_bgra_is_bit_identical_at_arbitrary_offsets_and_lengths) {
    constexpr size_t kPixels = 67;
    std::vector<uint8_t> src(kPixels * 4);
    for (size_t i = 0; i < src.size(); ++i) {
        src[i] = static_cast<uint8_t>(i * 37 + 11);
    }
    for (size_t offset = 0; offset < 8; ++offset) {
        for (size_t pixels = 0; pixels <= 64; ++pixels) {
            if (offset + pixels * 4 > src.size()) continue;
            std::vector<uint8_t> ref(src.size(), 0);
            std::vector<uint8_t> got(src.size(), 0);
            ScalarRgbaToBgra(ref.data() + offset, src.data() + offset, pixels);
            RgbaToBgra(got.data() + offset, src.data() + offset, pixels);
            if (ref != got) {
                std::printf("  mismatch at offset %zu pixels %zu\n", offset,
                            pixels);
                CHECK(ref == got);
                return;
            }
        }
    }
    CHECK(true);
}

// The conversion is the dominant cost of PresentRect on a fit-scaled frame
// (measured 0.35 ms of a 0.51 ms present), so the present-path budget is
// expressed against the scalar reference: the vectorised path must stay well
// under half of it. A regression that falls back to the scalar loop runs at
// ratio 1.0 and fails; the vectorised path measures ~0.16-0.20.
RTSC_TEST(present_conversion_meets_the_full_frame_budget) {
    constexpr size_t kPx = 1280 * 1024;
    constexpr size_t kBytes = kPx * 4;
    std::vector<uint8_t> src(kBytes);
    std::vector<uint8_t> dst_vec(kBytes);
    std::vector<uint8_t> dst_ref(kBytes);
    for (size_t i = 0; i < src.size(); ++i) {
        src[i] = static_cast<uint8_t>(i * 5 + 1);
    }

#if defined(NDEBUG)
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
        ScalarRgbaToBgra(dst_ref.data(), src.data(), kPx);
    });
    const double vec_us = median_us([&] {
        RgbaToBgra(dst_vec.data(), src.data(), kPx);
    });
    std::printf(
        "  present conversion 1280x1024: scalar %.1f us, vectorised %.1f us "
        "(ratio %.2f, limit 0.30)\n",
        ref_us, vec_us, vec_us / ref_us);
    CHECK(vec_us <= 0.30 * ref_us);
    CHECK(vec_us < 5000.0);
#else
    std::printf("  skipped: budget requires an optimized build (NDEBUG)\n");
#endif  // NDEBUG
}

// The Win32 backend cannot be linked into this suite (it creates a real
// window and reads the native message queue), so PresentRect's clipping is
// guarded structurally: the row loop must be bounded by the clipped y1 (not the
// unclipped height), the row start must use the clipped x0, and the
// invalidation must carry the clipped rectangle. Removing the dirty-row clip
// converts and blits the whole surface for a caret-sized update, which is the
// regression this guard exists for.
RTSC_TEST(win32_present_rect_clips_conversion_to_the_dirty_rows) {
    const std::string src = ReadSource("src/ui/window_win32.cpp");
    if (src.empty()) {
        SkipTest("win32_present_rect_clips_conversion_to_the_dirty_rows",
                 "cannot open src/ui/window_win32.cpp");
        return;
    }
    const size_t present = src.find("void PresentRect(int x, int y, int w, int h)");
    CHECK(present != std::string::npos);
    if (present == std::string::npos) return;
    const size_t end = src.find("bool PollEvent(InputEvent& out)", present);
    CHECK(end != std::string::npos);
    if (end == std::string::npos) return;
    const std::string body = src.substr(present, end - present);

    // The clip must be computed and used as the loop bound.
    CHECK(body.find("const int y0 = y > 0 ? y : 0;") != std::string::npos);
    CHECK(body.find("for (int row = y0; row < y1; ++row)") != std::string::npos);
    // Both the destination and the source row start must skip the clipped x0.
    CHECK(body.find("static_cast<size_t>(x0) * 4") != std::string::npos);
    // Only the clipped rectangle is invalidated.
    CHECK(body.find("r.left = x0;") != std::string::npos);
    CHECK(body.find("r.right = x1;") != std::string::npos);
    CHECK(body.find("InvalidateRect(hwnd_, &r, FALSE);") != std::string::npos);
    // A direct synchronous paint inside PresentRect would block the render
    // loop; the window's own message pump owns WM_PAINT. (The comment there
    // names UpdateWindow while explaining why it is absent, so this looks for
    // the call form.)
    CHECK(body.find("UpdateWindow(hwnd_)") == std::string::npos);
}

// batch942 A-2: RenderTo's reported present rectangle must cover the cleared
// letterbox bars, not just the scaled image. The old code intersected each bar
// with the image destination rectangle (empty by construction, so nothing was
// cleared) and reported only the image mapping, so a stale bar stayed on screen
// after a resize. This is a structural guard because the suite cannot link the
// client pipeline (it would pull in the protocol stack).
RTSC_TEST(render_present_rect_covers_cleared_bars) {
    const std::string src = ReadSource("src/client/graphics.cpp");
    if (src.empty()) {
        SkipTest("render_present_rect_covers_cleared_bars",
                 "cannot open src/client/graphics.cpp");
        return;
    }
    // The bar clearing must not be clipped to the image destination rectangle.
    CHECK(src.find("clear_if_hit") == std::string::npos);
    // A full-source frame clears the bars ...
    CHECK(src.find("const bool full_source_frame =") != std::string::npos);
    CHECK(src.find("dst.FillRect(0, 0, ix0, dst.height(), 0, 0, 0, 255)") !=
          std::string::npos);
    // ... and reports the whole viewport as presented.
    CHECK(src.find("Rect{0, 0, dst.width(), dst.height()}") !=
          std::string::npos);
    // The pointer overlay is clipped to the rectangle that is presented, so no
    // cursor pixel is painted outside the upload.
    CHECK(src.find("DrawCursor(dst, vt, presented)") != std::string::npos);
}

// batch942 R14: RenderTo resamples destination-row bands on parallel threads,
// with the count clamped to [4, 16] and small dirty rectangles kept serial.
// Structural because this suite does not link rtsc_client.
RTSC_TEST(render_scaling_is_banded_and_thread_capped) {
    const std::string src = ReadSource("src/client/graphics.cpp");
    if (src.empty()) {
        SkipTest("render_scaling_is_banded_and_thread_capped",
                 "cannot open src/client/graphics.cpp");
        return;
    }
    CHECK(src.find("#include <thread>") != std::string::npos);
    CHECK(src.find("hardware_concurrency") != std::string::npos);
    // The clamp: fewer than 4 -> 4, more than 16 -> 16.
    CHECK(src.find("hw < 4u ? 4u : (hw > 16u ? 16u : hw)") !=
          std::string::npos);
    // A small dirty rectangle falls back to one band.
    CHECK(src.find("dirty_pixels < kParallelMinPixels") != std::string::npos);
    // Bands are joined before RenderTo returns (no detached writer survives).
    CHECK(src.find("for (std::thread& t : workers) t.join();") !=
          std::string::npos);
}

int main() { return ::rtsc::test::run_all("rtsc_present_path_tests"); }
