// Process-wide multimedia timer resolution (batch547).
//
// Why this exists: the GUI forwards RDP input from the same loop that waits for
// server data, and that wait is a bounded select()/poll() timeout. Windows
// quantizes such timeouts to the system timer tick -- 15.6 ms at the default
// 64 Hz -- so a 2 ms request actually blocks for a whole tick and interactive
// input visibly lags. Raising the resolution to 1 ms is what mstsc does.
//
// The resolution is a process-global setting with reference-counted semantics:
// two windows (or two sessions) each raising it must not restore it while the
// other is still alive.
#ifndef RTSC_UTIL_TIMER_RESOLUTION_H_
#define RTSC_UTIL_TIMER_RESOLUTION_H_

namespace rtsc::util {

// Raises the process timer resolution to `period_ms` for the lifetime of this
// object and restores it on destruction. Nested scopes are reference counted:
// the period is restored only when the last scope at that period is destroyed.
class ScopedHighResolutionTimer {
 public:
    explicit ScopedHighResolutionTimer(unsigned period_ms);
    ~ScopedHighResolutionTimer();

    ScopedHighResolutionTimer(const ScopedHighResolutionTimer&) = delete;
    ScopedHighResolutionTimer& operator=(const ScopedHighResolutionTimer&) =
        delete;

 private:
    unsigned period_ms_ = 0;
    bool raised_ = false;
};

// The period the process is currently set to, in milliseconds. Non-Windows
// builds have no setting, so they always report the default.
unsigned TimerResolutionPeriodMs();

}  // namespace rtsc::util

#endif  // RTSC_UTIL_TIMER_RESOLUTION_H_
