#pragma once

// Tracks the client-area size of every window the session presents into.
//
// Why this exists: the render loop keeps ONE "last view size" pair and compares
// it against each window in turn. That is only correct while there is one
// window. Under /multimon each window is a different monitor with a different
// size, so the pair is overwritten by window 0 and then disagrees with window 1
// on the very next iteration -- and vice versa. The comparison therefore reports
// a change every single loop and the full-source repaint (re-composite the whole
// virtual desktop, re-upload it) runs at the frame cap forever, on a session
// that is not changing at all. That is a permanent CPU burn and a continuous
// stream of presents: exactly the "UI is slow / the picture keeps flickering"
// report, and it also keeps the Display Control channel fed with the wrong
// width.
//
// The rule is one remembered size per window, which is what this type is.

#include <cstddef>
#include <vector>

namespace rtsc::gui {

// Whether the window should be resized to the desktop size the server granted.
//
// A forced viewport (the viewport_w/viewport_h positional arguments) is an
// explicit request to present into a surface of that size, so the automatic
// "adopt the server's desktop size" step must not overwrite it. Without this
// rule the forced size was applied before the session started and then silently
// replaced by the negotiated desktop once it came up: the documented "force the
// window surface size" behaviour never survived a real connection, and nothing
// ever exercised it end to end.
inline bool ShouldAdoptDesktopSize(int forced_viewport_w, int forced_viewport_h,
                            int desktop_w, int desktop_h) {
    // Zero means "not forced" (the viewport arguments are optional).
    const bool forced = forced_viewport_w > 0 && forced_viewport_h > 0;
    if (forced) return false;
    if (desktop_w <= 0 || desktop_h <= 0) return false;
    return true;
}


class ViewSizeTracker {
 public:
    // Reports the current size of window `index` and returns true when it
    // differs from the size last reported for THAT window (a new window, a
    // resize, or the first report). Each window keeps its own remembered size,
    // so the windows cannot overwrite each other's.
    bool Observe(size_t index, int width, int height) {
        if (index >= sizes_.size()) sizes_.resize(index + 1, Size{-1, -1});
        Size& slot = sizes_[index];
        if (slot.width == width && slot.height == height) return false;
        slot.width = width;
        slot.height = height;
        return true;
    }

    // The size last reported for `index`, or (-1,-1) when it was never seen.
    int last_width(size_t index) const {
        return index < sizes_.size() ? sizes_[index].width : -1;
    }
    int last_height(size_t index) const {
        return index < sizes_.size() ? sizes_[index].height : -1;
    }

    size_t window_count() const { return sizes_.size(); }

    // Forgets every remembered size. Used when the window set is replaced (the
    // /multimon rebuild), so the new windows are reported as changed instead of
    // inheriting the destroyed ones' sizes.
    void Reset() { sizes_.clear(); }

 private:
    struct Size {
        int width = -1;
        int height = -1;
    };
    std::vector<Size> sizes_;
};

}  // namespace rtsc::gui
