#pragma once

// RAII owner for a std::FILE* opened by the GUI's diagnostics paths.
//
// Why this exists: RTSC_PDU_REJECT_TRACE and RTSC_DVC_TRACE open an evidence
// file with fopen_s/fopen and write hex as the session runs. Neither handle was
// ever closed, so every early return out of the session loop (connection
// failure, no window backend, bounded --seconds run) leaked the descriptor and
// relied on the CRT to flush at process exit. The flush happens on a normal
// exit, but a crash/kill mid-session loses the tail, and a leaked handle is
// still a leak regardless of when the buffer happens to be written.
//
// The guard owns the pointer and closes it exactly once on destruction, so any
// return path releases it (D9: destroy must be idempotent).

#include <cstdio>

namespace rtsc::gui {

// Default per-line payload bound for WriteHexLine: 4096 chars of hex ("xx " per
// byte) matches the buffer the DVC trace used before the RAII refactor, so a
// large PDU is recorded as a truncated but bounded line rather than one
// arbitrarily long record.
constexpr size_t kDefaultMaxBytesPerLine = 1365;

class FileTrace {
 public:
    FileTrace() = default;
    explicit FileTrace(std::FILE* f) : f_(f) {}
    ~FileTrace() { Close(); }

    FileTrace(const FileTrace&) = delete;
    FileTrace& operator=(const FileTrace&) = delete;

    FileTrace(FileTrace&& other) noexcept : f_(other.f_) { other.f_ = nullptr; }
    FileTrace& operator=(FileTrace&& other) noexcept {
        if (this != &other) {
            Close();
            f_ = other.f_;
            other.f_ = nullptr;
        }
        return *this;
    }

    // True when a file is open and writes go somewhere.
    bool ok() const { return f_ != nullptr; }
    explicit operator bool() const { return ok(); }

    // Writes one line of "label size: xx xx ..." and flushes immediately, so the
    // evidence survives a later crash in the same session. Returns false when no
    // file is open or the write fails.
    //
    // `max_bytes` bounds how many payload bytes are rendered into the line (0 =
    // unbounded). The old DVC trace capped its buffer at 4096 chars (~1365
    // bytes); an unbounded fprintf on a large clipboard/rdpdr PDU re-allocated
    // the stream buffer per line and could flood the evidence file with one
    // line. A bound keeps one PDU's record to one readable line.
    bool WriteHexLine(const char* label, const unsigned char* data,
                      size_t size, size_t max_bytes = kDefaultMaxBytesPerLine);

    void Close() {
        if (f_ != nullptr) {
            std::fclose(f_);
            f_ = nullptr;  // idempotent: a second Close is a no-op
        }
    }

 private:
    std::FILE* f_ = nullptr;
};

}  // namespace rtsc::gui
