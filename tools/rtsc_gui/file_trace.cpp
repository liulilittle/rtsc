// Implementation of tools/rtsc_gui/file_trace.h. Kept separate so the helper can
// be compiled into a test target without pulling in the whole GUI executable.

#include "file_trace.h"

namespace rtsc::gui {

bool FileTrace::WriteHexLine(const char* label, const unsigned char* data,
                             size_t size, size_t max_bytes) {
    if (f_ == nullptr) return false;
    std::fprintf(f_, "%s %zu:", label, size);
    // Batch528: bound the rendered bytes. A PDU larger than the bound is still
    // recorded with its true size in the header, and a "..." marker shows the
    // line was truncated rather than silently dropping the tail.
    const size_t render =
        max_bytes == 0 ? size : (size < max_bytes ? size : max_bytes);
    for (size_t i = 0; i < render; ++i) {
        std::fprintf(f_, " %02x", data[i]);
    }
    if (render < size) std::fputs(" ...", f_);
    std::fputc('\n', f_);
    std::fflush(f_);
    return true;
}

}  // namespace rtsc::gui
