// Drive-enumeration policy tests (route B: rtsc_rdpdr/drive_enum.h).
//
// The selection policy is a pure function over a caller-supplied candidate list
// (letter + Windows drive type), so these cases never touch a real drive.

#include "rtsc/rdpdr/drive_enum.h"

#include <string>
#include <utility>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::rdpdr::DriveInfo;
using rtsc::rdpdr::kDriveCdrom;
using rtsc::rdpdr::kDriveFixed;
using rtsc::rdpdr::kDriveRamdisk;
using rtsc::rdpdr::kDriveRemote;
using rtsc::rdpdr::kDriveRemovable;
using rtsc::rdpdr::SelectDrives;

namespace {

// A representative host: two fixed drives plus every type that must not be
// redirected by default.
std::vector<std::pair<char, int>> MixedHost() {
    return {{'C', kDriveFixed}, {'D', kDriveRemovable}, {'E', kDriveRemote},
            {'F', kDriveCdrom}, {'R', kDriveRamdisk}, {'X', kDriveFixed}};
}

std::string Names(const std::vector<DriveInfo>& drives) {
    std::string out;
    for (const auto& drive : drives) {
        if (!out.empty()) out.push_back(',');
        out += drive.dos_name;
    }
    return out;
}

}  // namespace

// Opt-in only (user decision 2026-10-28): with no RTSC_REDIRECT_DRIVES the
// redirect surface is empty, so a plain rtsc_gui run never hands the remote
// peer access to a local disk. mstsc behaves the same way (drives are ticked
// explicitly).
RTSC_TEST(drive_enum_default_redirects_nothing) {
    const auto candidates = MixedHost();
    CHECK(SelectDrives(candidates, nullptr).empty());
    CHECK(SelectDrives(candidates, "").empty());
}

RTSC_TEST(drive_enum_whitelist_selects_listed_letters) {
    const auto candidates = MixedHost();
    const std::vector<DriveInfo> picked = SelectDrives(candidates, "C,E");
    CHECK(Names(picked) == "C:,E:");

    // Letters are case-insensitive and may name non-fixed drives explicitly.
    CHECK(Names(SelectDrives(candidates, "d,c")) == "C:,D:");

    // A letter the host does not expose is ignored.
    CHECK(Names(SelectDrives(candidates, "Q")) == "");
    CHECK(Names(SelectDrives(candidates, "C,Q")) == "C:");
}

RTSC_TEST(drive_enum_all_selects_every_drive) {
    const auto candidates = MixedHost();
    CHECK(Names(SelectDrives(candidates, "ALL")) == "C:,D:,E:,F:,R:,X:");
    CHECK(Names(SelectDrives(candidates, "all")) == "C:,D:,E:,F:,R:,X:");
}

RTSC_TEST(drive_enum_star_matches_the_documented_spec) {
    // Batch905: --drives=<spec> documents "spec like 'c', 'c,d', or '*'" in
    // the help text, but SelectDrives only recognised the literal "ALL".
    // "*" fell through to the letter-token branch, failed the single-letter
    // test and returned nothing, so following the help silently shared zero
    // drives. DriveRedirectToSpec already maps the .rdp "*" to "ALL", so the
    // CLI spelling must accept "*" too.
    const auto candidates = MixedHost();
    CHECK(Names(SelectDrives(candidates, "*")) == "C:,D:,E:,F:,R:,X:");
}

RTSC_TEST(drive_enum_invalid_spec_redirects_nothing) {
    const auto candidates = MixedHost();
    // Not a drive letter, wrong separator, empty items: every token is
    // invalid, so nothing is selected (a misconfiguration never widens the
    // redirect surface).
    CHECK(SelectDrives(candidates, "9").empty());
    CHECK(SelectDrives(candidates, "C;E").empty());
    CHECK(SelectDrives(candidates, ",").empty());
    CHECK(SelectDrives(candidates, "C,,E").empty());
    CHECK(SelectDrives(candidates, "CC").empty());
}

RTSC_TEST(drive_enum_names_and_roots_are_canonical) {
    // Candidate order must not leak into the result: the selection is sorted by
    // drive letter and each entry carries the DEVICE_ANNOUNCE dos name and the
    // local root.
    const std::vector<std::pair<char, int>> shuffled = {
        {'X', kDriveFixed}, {'C', kDriveFixed}};
    const std::vector<DriveInfo> picked = SelectDrives(shuffled, "ALL");
    CHECK_EQ(picked.size(), static_cast<size_t>(2));
    if (picked.size() == 2) {
        CHECK(picked[0].dos_name == "C:");
        CHECK(picked[0].local_root == "C:\\");
        CHECK(picked[1].dos_name == "X:");
        CHECK(picked[1].local_root == "X:\\");
    }
}

RTSC_TEST(drive_redirect_rdp_value_maps_to_spec) {
    using rtsc::rdpdr::DriveRedirectToSpec;
    CHECK(DriveRedirectToSpec("").empty());
    CHECK(DriveRedirectToSpec("*") == "ALL");
    CHECK(DriveRedirectToSpec("C:\\;E:\\;") == "C,E");
    CHECK(DriveRedirectToSpec("c:\\") == "C");
    CHECK(DriveRedirectToSpec("DynamicDrives") == "DYNAMIC");
    CHECK(DriveRedirectToSpec("C:\\;DynamicDrives") == "DYNAMIC");
    // Unknown tokens are ignored; a non-drive token never widens the set.
    CHECK(DriveRedirectToSpec("Zebra").empty());
    CHECK(DriveRedirectToSpec("C:\\;bogus") == "C");
}

// Microsoft RDP properties (drivestoredirect): "*" redirects every present
// drive AND ones connected later; "DynamicDrives" redirects ONLY drives that
// appear after the session starts. The two must not collapse to one spec:
// conflating them would hand a remote peer every currently-connected disk when
// the user asked for later-only. SelectDrives matches no present candidate for
// "DYNAMIC", so a dynamic-only spec redirects nothing at connect time.
RTSC_TEST(drive_redirect_dynamic_drives_is_not_all) {
    using rtsc::rdpdr::DriveRedirectToSpec;
    CHECK(DriveRedirectToSpec("*") == "ALL");
    CHECK(DriveRedirectToSpec("DynamicDrives") == "DYNAMIC");
    CHECK(DriveRedirectToSpec("C:\\;DynamicDrives") == "DYNAMIC");
    const auto candidates = MixedHost();
    CHECK(Names(rtsc::rdpdr::SelectDrives(candidates, "ALL")) ==
          "C:,D:,E:,F:,R:,X:");
    // A dynamic-only spec selects nothing among the drives present at connect.
    CHECK(rtsc::rdpdr::SelectDrives(candidates, "DYNAMIC").empty());
}

RTSC_TEST(drive_redirect_spec_to_rdp_round_trip) {
    using rtsc::rdpdr::DriveRedirectToSpec;
    using rtsc::rdpdr::SpecToDriveRedirect;
    // The internal spec must map back to the mstsc file syntax so a saved
    // session carries the same redirection it actually used.
    CHECK(SpecToDriveRedirect("").empty());
    CHECK(SpecToDriveRedirect("ALL") == "*");
    CHECK(SpecToDriveRedirect("DYNAMIC") == "DynamicDrives");
    CHECK(SpecToDriveRedirect("C,E") == "C:\\;E:\\");
    CHECK(SpecToDriveRedirect("c,e") == "C:\\;E:\\");
    // Round trip: file -> spec -> file is stable for every documented form.
    CHECK(SpecToDriveRedirect(DriveRedirectToSpec("C:\\;E:\\;")) == "C:\\;E:\\");
    CHECK(SpecToDriveRedirect(DriveRedirectToSpec("*")) == "*");
    CHECK(SpecToDriveRedirect(DriveRedirectToSpec("DynamicDrives")) ==
          "DynamicDrives");
    CHECK(SpecToDriveRedirect(DriveRedirectToSpec("")) == "");
}

RTSC_TEST(drive_enum_spec_to_redirect_round_trips_star) {
    // Batch907 sibling of #34: SelectDrives now accepts "*" (the spelling the
    // help documents), but SpecToDriveRedirect still only mapped the internal
    // "ALL". A session started with --drives='*' therefore saved an .rdp file
    // with an EMPTY drivestoredirect, silently dropping the redirection the
    // user is looking at. The CLI spelling must survive the save path.
    using rtsc::rdpdr::SpecToDriveRedirect;
    CHECK(SpecToDriveRedirect("*") == "*");
}

RTSC_TEST(unmatched_drives_reports_absent_requested_letters) {
    // spec asks for C and E; the host has C. E must be reported as missing so
    // the GUI can tell the user instead of silently skipping it.
    const auto missing = rtsc::rdpdr::UnmatchedDrives("C,E", {"C:"});
    CHECK(missing.size() == 1);
    if (missing.size() == 1) CHECK(missing[0] == 'E');
    // Everything present: nothing missing.
    CHECK(rtsc::rdpdr::UnmatchedDrives("C,E", {"C:", "E:"}).empty());
    // Nothing present and a specific request: every requested letter is missing.
    const auto all_missing = rtsc::rdpdr::UnmatchedDrives("C,E", {});
    CHECK(all_missing.size() == 2);
    // Case-insensitive request, sorted result: E,F (not F,E).
    const auto sorted =
        rtsc::rdpdr::UnmatchedDrives("f,e", {"E:"});
    CHECK(sorted.size() == 1);
    if (sorted.size() == 1) CHECK(sorted[0] == 'F');
}

RTSC_TEST(unmatched_drives_treats_all_dynamic_and_invalid_as_no_opinion) {
    // ALL can only select what the host has; DYNAMIC means later hot-plug.
    CHECK(rtsc::rdpdr::UnmatchedDrives("ALL", {}).empty());
    CHECK(rtsc::rdpdr::UnmatchedDrives("DYNAMIC", {}).empty());
    // An empty spec (opt-in off) has no opinion.
    CHECK(rtsc::rdpdr::UnmatchedDrives("", {"C:"}).empty());
    CHECK(rtsc::rdpdr::UnmatchedDrives(nullptr, {"C:"}).empty());
    // An invalid token fails closed (never widens, never guesses).
    CHECK(rtsc::rdpdr::UnmatchedDrives("C,XYZ", {"C:"}).empty());
    CHECK(rtsc::rdpdr::UnmatchedDrives("1A", {"C:"}).empty());
}

int main() { return rtsc::test::run_all("rtsc_drive_enum_tests"); }

