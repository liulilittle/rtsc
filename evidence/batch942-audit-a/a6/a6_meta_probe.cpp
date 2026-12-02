// A-6 meta-probe: does the D2D colour test DISCRIMINATE?
//
// Defect under audit: test_d2d_render_path.cpp:312-316 turns "readback returned
// the wrong colour" into SKIP, and :326-331 prints only a NOTE for the D2D
// half. A channel swap therefore passes the suite.
//
// This probe runs a given test binary and compares its exit code against an
// expectation, so it is NOT tautological:
//   expect=red   : the binary must exit non-zero (the regression must be caught)
//   expect=green : the binary must exit 0 (the control must stay green)
//
// IMPORTANT: the first version of this probe used std::system(), which returned
// a wrong code for every child (all three cases read "1"), so it could not be
// used as evidence. This version uses CreateProcess and reads the child's exit
// code directly.
//
// usage: a6_meta_probe.exe <test-binary> <red|green> <log-path>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace {

bool RunChild(const std::string& exe, const std::string& log, DWORD* exit_code) {
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;

    HANDLE h = CreateFileA(log.c_str(), GENERIC_WRITE | GENERIC_READ,
                           FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        std::printf("A6_META cannot_open_log=%s err=%lu\n", log.c_str(),
                    GetLastError());
        return false;
    }

    STARTUPINFOA si;
    std::memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = h;
    si.hStdError = h;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi;
    std::memset(&pi, 0, sizeof(pi));

    std::string cmdline = "\"" + exe + "\"";
    std::string mutable_cmd = cmdline;  // CreateProcessA writes into this buffer

    const BOOL ok = CreateProcessA(nullptr, &mutable_cmd[0], nullptr,
                                   nullptr, TRUE, 0, nullptr, nullptr, &si,
                                   &pi);
    CloseHandle(h);
    if (!ok) {
        std::printf("A6_META create_process_failed err=%lu\n", GetLastError());
        return false;
    }

    WaitForSingleObject(pi.hProcess, 180000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    *exit_code = code;
    return true;
}

}  // namespace
#endif

int main(int argc, char** argv) {
    if (argc < 4) {
        std::printf("usage: a6_meta_probe <test-binary> <red|green> <log-path>\n");
        return 2;
    }
    const std::string exe = argv[1];
    const std::string want = argv[2];
    const std::string log = argv[3];
    const bool want_red = (want == "red");

    std::printf("A6_META target=%s expect=%s\n", exe.c_str(), want.c_str());

    DWORD code = 0;
    if (!RunChild(exe, log, &code)) return 3;
    std::printf("A6_META child_exit=%lu\n", code);

    const bool child_red = (code != 0);
    if (want_red) {
        if (!child_red) {
            std::printf(
                "ASSERT colour_regression_fails_the_test: FAIL -> the binary "
                "exited 0 although the presenter painted the wrong colour "
                "(false green: test_d2d_render_path.cpp:312-316 SKIPs a wrong "
                "colour, :326-331 only NOTEs the D2D half)\n");
            return 1;
        }
        std::printf("ASSERT colour_regression_fails_the_test: PASS\n");
        return 0;
    }
    if (child_red) {
        std::printf("ASSERT control_stays_green: FAIL -> exited %lu\n", code);
        return 1;
    }
    std::printf("ASSERT control_stays_green: PASS\n");
    return 0;
}
