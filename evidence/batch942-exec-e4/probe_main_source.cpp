// E4 source-assertion probe for tools/rtsc_gui/main.cpp (batch942 H4/U4/C2).
// Reads the GUI main from argv[1] (or the worktree path) and asserts the
// anchors the contract requires. Exit code 0 = all present, 1 = red.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace {

int failures = 0;

void Require(bool cond, const char* what) {
    if (!cond) {
        std::printf("FAIL %s\n", what);
        ++failures;
    } else {
        std::printf("ok   %s\n", what);
    }
}

size_t Find(const std::string& s, const char* needle) {
    return s.find(needle);
}

}  // namespace

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "F:/rtsc/tools/rtsc_gui/main.cpp";
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::printf("cannot open %s\n", path);
        return 1;
    }
    const std::string s((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());

    // U4: usage must describe the real default (aspect-preserving fit) and the
    // fit=0 opt-out, and must not claim 1:1 is the default.
    Require(Find(s, "zoom: 1.0 = 1:1. fit: 1 = fit to window (the default: "
                   "aspect-") != std::string::npos,
            "usage states fit is the default");
    Require(Find(s, "fit=0 selects the exact 1:1 view") != std::string::npos,
            "usage documents fit=0");
    Require(Find(s, "zoom: 1.0 = 1:1 (the default)") == std::string::npos,
            "stale 'zoom 1.0 is the default' text is gone");

    // C2: confirmed-event plumbing.
    const size_t provider = Find(s, "OnDeviceAdded");
    const size_t construct =
        Find(s, "usb_enumerator.get(), drdynvc.get(), &usb_provider");
    const size_t add = Find(s, "rdpusb->AddDevice(action.info)");
    const size_t increment = Find(s, "++usb_devices_added_count");
    Require(provider != std::string::npos, "provider OnDeviceAdded present");
    Require(construct != std::string::npos, "client constructed with provider");
    Require(add != std::string::npos, "AddDevice(action.info) present");
    Require(increment != std::string::npos,
            "confirmed increment present");
    Require(Find(s, "TakeConfirmedEvents") != std::string::npos,
            "TakeConfirmedEvents drain present");
    Require(provider < construct, "provider defined before construction");
    Require(increment < add, "increment precedes AddDevice");
    Require(Find(s, "else if (rdpusb->AddDevice(action.info))") ==
                std::string::npos,
            "AddDevice return value is not the success gate");

    // H4: multi-rectangle dirty consumption in the single-window path.
    Require(Find(s, "client.graphics().dirty_regions()") != std::string::npos,
            "dirty_regions() consumed");
    Require(Find(s, "for (const rtsc::client::Rect& r : regions)") !=
                std::string::npos,
            "per-rectangle loop present");
    Require(Find(s, "RenderTo(windows[0]->surface(), r,") !=
                std::string::npos,
            "RenderTo called per rectangle");
    Require(Find(s, "windows[0]->PresentRect(") != std::string::npos,
            "PresentRect call present");
    // The file is CRLF; anchor on tokens that do not span a newline.
    Require(Find(s, "present_rect.width(),\r\n") != std::string::npos ||
                Find(s, "present_rect.width(),\n") != std::string::npos,
            "PresentRect receives the per-rectangle target size");

    // H2/H4: pan wiring.
    Require(Find(s, "client.graphics().set_pan(zs.pan_x, zs.pan_y);") !=
                std::string::npos,
            "set_pan wired from ZoomState");

    std::printf("%s: %d failure(s)\n", failures == 0 ? "GREEN" : "RED",
                failures);
    return failures == 0 ? 0 : 1;
}
