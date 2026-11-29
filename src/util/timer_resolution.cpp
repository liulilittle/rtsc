// Process-wide multimedia timer resolution (batch547). See the header for why
// the GUI needs this: the read poll's timeout is quantized to the Windows timer
// tick, and a 15.6 ms tick is what makes forwarded input feel laggy.
#include "rtsc/util/timer_resolution.h"

#include <atomic>

#if defined(_WIN32)
#include <windows.h>

#include <mmsystem.h>
#endif

namespace rtsc::util {
namespace {

// Period the process is currently set to. Zero means "never raised", i.e. the
// platform default. Kept as one authoritative counter rather than per-object
// flags so a nested scope cannot restore early (D1: single writer).
std::atomic<unsigned> g_period_ms{0};

#if defined(_WIN32)
// Nesting depth for the raised period. Only the outermost raise/reset pair
// touches the OS; the inner scopes just count.
std::atomic<unsigned> g_depth{0};
unsigned g_saved_period_ms = 0;
#endif

}  // namespace

ScopedHighResolutionTimer::ScopedHighResolutionTimer(unsigned period_ms)
    : period_ms_(period_ms) {
    if (period_ms_ == 0) return;
#if defined(_WIN32)
    if (g_depth.fetch_add(1, std::memory_order_acq_rel) == 0) {
        TIMECAPS caps{};
        if (::timeGetDevCaps(&caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            unsigned period = period_ms_;
            if (period < caps.wPeriodMin) period = caps.wPeriodMin;
            if (period > caps.wPeriodMax) period = caps.wPeriodMax;
            if (::timeBeginPeriod(period) == TIMERR_NOERROR) {
                g_saved_period_ms = period;
                g_period_ms.store(period, std::memory_order_release);
                raised_ = true;
            }
        }
    } else {
        // A nested scope inherits the period the outer one established.
        raised_ = true;
    }
#else
    // POSIX poll() honours sub-millisecond timeouts, so there is nothing to
    // raise; report the requested period so callers can still assert on it.
    raised_ = true;
    g_period_ms.store(period_ms_, std::memory_order_release);
#endif
}

ScopedHighResolutionTimer::~ScopedHighResolutionTimer() {
#if defined(_WIN32)
    if (g_depth.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        if (raised_) ::timeEndPeriod(g_saved_period_ms);
        g_saved_period_ms = 0;
        g_period_ms.store(0, std::memory_order_release);
    }
#else
    if (raised_) g_period_ms.store(0, std::memory_order_release);
    raised_ = false;
#endif
}

unsigned TimerResolutionPeriodMs() {
    return g_period_ms.load(std::memory_order_acquire);
}

}  // namespace rtsc::util
