// Tests for tools/rtsc_gui/file_trace.cpp.
//
// The GUI's diagnostic evidence files (RTSC_PDU_REJECT_TRACE / RTSC_DVC_TRACE)
// are the only record of why a PDU was rejected or how a DVC exchange ran, so
// the ownership rules matter: an early return out of the session loop must still
// release the handle, and a closed guard must never be written to twice.

#include <cstdio>
#include <string>

#include "file_trace.h"
#include "test_framework.h"
#include "test_main.h"

using rtsc::gui::FileTrace;

namespace {

std::string ReadAll(const std::string& path) {
    std::FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || f == nullptr) return {};
    std::string out;
    char buf[256];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    std::fclose(f);
    return out;
}

}  // namespace

RTSC_TEST(file_trace_closes_on_destruction) {
    const std::string path = "rtsc_file_trace_close.tmp";
    {
        FileTrace t;
        std::FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "wb") != 0 || f == nullptr) {
            CHECK(false);
            return;
        }
        t = FileTrace(f);
        const unsigned char bytes[] = {0xAA, 0xBB};
        CHECK(t.WriteHexLine("rejected", bytes, sizeof(bytes)));
        CHECK(t.ok());
        // No explicit Close(): the destructor must release the handle. A second
        // fopen on the same path while it is still open would fail on some CRTs,
        // but the portable proof is that Close() after destruction is safe.
    }
    // Destroyed here; the file must exist with the flushed line.
    const std::string content = ReadAll(path);
    CHECK(content.find("rejected 2: aa bb\n") != std::string::npos);
    std::remove(path.c_str());
}

RTSC_TEST(file_trace_close_is_idempotent_and_null_safe) {
    FileTrace t;  // never opened
    CHECK(!t.ok());
    CHECK(static_cast<bool>(t) == false);
    t.Close();   // no-op, must not crash
    t.Close();   // still no-op
    CHECK(!t.ok());

    std::FILE* f = nullptr;
    if (fopen_s(&f, "rtsc_file_trace_idem.tmp", "wb") != 0 || f == nullptr) {
        CHECK(false);
        return;
    }
    t = FileTrace(f);
    t.Close();
    t.Close();  // second close must not fclose a null pointer
    CHECK(!t.ok());
    std::remove("rtsc_file_trace_idem.tmp");
}

RTSC_TEST(file_trace_write_reports_failure_without_a_file) {
    FileTrace t;
    const unsigned char bytes[] = {0x01};
    CHECK(!t.WriteHexLine("rejected", bytes, sizeof(bytes)));
}

// batch528: the RAII refactor replaced the DVC trace's 4096-char stack buffer
// with an unbounded fprintf. A large clipboard/rdpdr PDU would then render as
// one arbitrarily long line and re-size the stream buffer per call; the bound
// must keep the line finite while still reporting the TRUE size in the header.
RTSC_TEST(file_trace_bounds_long_lines_but_keeps_the_true_size) {
    const std::string path = "rtsc_file_trace_bound.tmp";
    std::string content;
    {
        FileTrace t;
        std::FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "wb") != 0 || f == nullptr) {
            CHECK(false);
            return;
        }
        t = FileTrace(f);
        std::vector<unsigned char> big(8192, 0xAB);
        CHECK(t.WriteHexLine("OUT", big.data(), big.size(),
                             rtsc::gui::kDefaultMaxBytesPerLine));
        // An explicit larger bound renders everything, no truncation marker.
        std::vector<unsigned char> small = {0x01, 0x02, 0x03};
        CHECK(t.WriteHexLine("IN", small.data(), small.size(), 0));
    }
    content = ReadAll(path);
    // Header reports the real payload size (8192), not the rendered count.
    CHECK(content.find("OUT 8192:") != std::string::npos);
    // The line is bounded and marked, so it never grows without limit.
    const size_t out_line = content.find("OUT 8192:");
    const size_t out_end = content.find('\n', out_line);
    const size_t out_len = out_end - out_line;
    CHECK(out_len < 4200);  // ~3 chars per byte of the bound + label
    CHECK(content.find("...") != std::string::npos);
    // The unbounded call emitted exactly the three bytes.
    CHECK(content.find("IN 3: 01 02 03\n") != std::string::npos);
    std::remove(path.c_str());
}

// batch528 follow-up: the rejected-PDU sink calls WriteHexLine with max_bytes=0
// (unbounded) because the whole value of that dump is the malformed tail. Pin
// both halves of the contract so a future "make it bounded" edit cannot silently
// drop bytes: the caller passes 0 and an explicit bound truncates.
RTSC_TEST(file_trace_explicit_bound_truncates_while_zero_is_unbounded) {
    const std::string path = "rtsc_file_trace_zero.tmp";
    std::string content;
    {
        FileTrace t;
        std::FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "wb") != 0 || f == nullptr) {
            CHECK(false);
            return;
        }
        t = FileTrace(f);
        std::vector<unsigned char> big(10, 0x7E);
        // max_bytes=0: every byte rendered, no truncation marker.
        CHECK(t.WriteHexLine("A", big.data(), big.size(), 0));
        // Explicit small bound: truncated with a marker.
        CHECK(t.WriteHexLine("B", big.data(), big.size(), 2));
    }
    content = ReadAll(path);
    CHECK(content.find("A 10: 7e 7e 7e 7e 7e 7e 7e 7e 7e 7e\n") !=
          std::string::npos);
    CHECK(content.find("B 10: 7e 7e ...\n") != std::string::npos);
    std::remove(path.c_str());
}

int main() { return ::rtsc::test::run_all("rtsc_file_trace_tests"); }
