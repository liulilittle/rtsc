// Local drive enumeration for RDPDR drive redirection (route B).
//
// The selection policy is a pure function over a caller-supplied candidate list
// (drive letter + Windows drive type), so it can be unit-tested without a real
// drive list. EnumerateLocalDrives() is the thin host wrapper: on Windows it
// reads GetLogicalDrives() and GetDriveTypeW(); elsewhere it yields no drives.

#pragma once

#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rtsc::rdpdr {

// Windows drive types (GetDriveTypeW), mirrored here so the filter itself stays
// platform neutral and testable.
enum DriveType : int {
    kDriveUnknown = 0,
    kDriveNoRootDir = 1,
    kDriveRemovable = 2,
    kDriveFixed = 3,
    kDriveRemote = 4,
    kDriveCdrom = 5,
    kDriveRamdisk = 6,
};

// One redirected drive. `dos_name` is the DEVICE_ANNOUNCE preferred DOS name
// (e.g. "C:"); `local_root` is the local directory the drive maps to (e.g.
// "C:\\").
struct DriveInfo {
    std::string dos_name;
    std::string local_root;
};

// Pure drive-selection policy. `candidates` pairs each present drive letter
// with its DriveType. `spec` is the RTSC_REDIRECT_DRIVES value:
//   * nullptr / ""  -> no drives (redirection is opt-in, like mstsc's
//                      per-drive tick boxes)
//   * "ALL"         -> every candidate
//   * "DYNAMIC"     -> drives connected after the session starts only; no
//                      present candidate matches, so connect-time enumeration
//                      selects nothing (the dynamic set is picked up later)
//   * "C,E"         -> exactly the listed letters (case-insensitive)
// A whitelist token that is not a single letter invalidates the whole spec and
// selects nothing, so a misconfiguration never widens the redirect surface.
// The result is ordered by drive letter.
std::vector<DriveInfo> SelectDrives(
    const std::vector<std::pair<char, int>>& candidates, const char* spec);

// Converts an .rdp "drivestoredirect" value into the RTSC_REDIRECT_DRIVES
// spec accepted by SelectDrives:
//   * ""                         -> "" (nothing)
//   * "*"                        -> "ALL" (every present drive + later ones)
//   * any DynamicDrives          -> "DYNAMIC" (drives connected later only)
//   * "C:\;E:\;"                 -> "C,E"
// Unknown tokens are ignored; a token that is not a drive root never widens
// the selection. The result is uppercase and comma separated.
std::string DriveRedirectToSpec(const std::string& value);

// The inverse of DriveRedirectToSpec: converts an internal spec back to the
// mstsc "drivestoredirect" file syntax, so a session started with --drives can
// be saved with the same redirection it actually used.
//   * "" / "ALL"  -> "*"
//   * "DYNAMIC"   -> "DynamicDrives"
//   * "C,E"       -> "C:\;E:\;"
// An empty input yields an empty string (nothing shared).
std::string SpecToDriveRedirect(const std::string& spec);

// Enumerates the host's local drives and applies SelectDrives. Windows uses
// GetLogicalDrives() + GetDriveTypeW(); any other platform returns an empty
// list (there is no redirectable local-drive concept there yet).
std::vector<DriveInfo> EnumerateLocalDrives(const char* spec);

// Returns the drive letters requested by `spec` that the host does not have.
// Without this the GUI would silently skip "E" when the machine only has C:
// and the user would believe the drive was shared. ALL and DYNAMIC request no
// specific letter (DYNAMIC means "connected later"), so they never report
// missing drives; an invalid token selects nothing, the same fail-closed
// policy as SelectDrives. The result is sorted by letter.
inline std::vector<char> UnmatchedDrives(
    const char* spec, const std::vector<std::string>& present_dos_names) {
    if (spec == nullptr || spec[0] == '\0') return {};
    std::string whole(spec);
    const auto trim = [](std::string t) {
        const size_t b = t.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string{};
        const size_t e = t.find_last_not_of(" \t\r\n");
        return t.substr(b, e - b + 1);
    };
    whole = trim(whole);
    for (char& c : whole) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    if (whole == "ALL" || whole == "DYNAMIC") return {};

    std::set<char> wanted;
    size_t start = 0;
    while (true) {
        const size_t comma = whole.find(',', start);
        const std::string token =
            trim(whole.substr(start, comma == std::string::npos
                                          ? std::string::npos
                                          : comma - start));
        if (token.size() != 1 || token[0] < 'A' || token[0] > 'Z') {
            return {};  // invalid token: fail closed
        }
        wanted.insert(token[0]);
        if (comma == std::string::npos) break;
        start = comma + 1;
    }

    std::set<char> present;
    for (const auto& name : present_dos_names) {
        if (!name.empty()) {
            present.insert(static_cast<char>(
                std::toupper(static_cast<unsigned char>(name[0]))));
        }
    }
    std::vector<char> missing;
    for (const char letter : wanted) {
        if (present.count(letter) == 0) missing.push_back(letter);
    }
    return missing;
}

}  // namespace rtsc::rdpdr
