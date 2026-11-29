#include "rtsc/ui/display_enum.h"

#if defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace rtsc::ui {
namespace {

struct MonitorEntry {
    rtsc::proto::MonitorDef def;
    bool primary = false;
};

BOOL CALLBACK CollectMonitor(HMONITOR monitor, HDC, LPRECT area, LPARAM data) {
    (void)monitor;
    (void)area;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (::GetMonitorInfoW(monitor, &mi) == 0) return TRUE;
    MonitorEntry entry;
    entry.def.left = mi.rcMonitor.left;
    entry.def.top = mi.rcMonitor.top;
    entry.def.right = mi.rcMonitor.right - 1;   // inclusive
    entry.def.bottom = mi.rcMonitor.bottom - 1;  // inclusive
    entry.def.flags = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0
                          ? rtsc::proto::MonitorDef::kPrimary
                          : 0;
    entry.primary = entry.def.flags != 0;
    reinterpret_cast<std::vector<MonitorEntry>*>(data)->push_back(entry);
    return TRUE;
}

}  // namespace

std::vector<rtsc::proto::MonitorDef> EnumerateDisplays() {
    std::vector<MonitorEntry> entries;
    ::EnumDisplayMonitors(nullptr, nullptr, CollectMonitor,
                          reinterpret_cast<LPARAM>(&entries));
    // Primary first; remaining entries keep their enumeration order.
    std::vector<rtsc::proto::MonitorDef> out;
    out.reserve(entries.size());
    for (const auto& e : entries) {
        if (e.primary) out.push_back(e.def);
    }
    for (const auto& e : entries) {
        if (!e.primary) out.push_back(e.def);
    }
    return out;
}

}  // namespace rtsc::ui

#else  // !_WIN32

namespace rtsc::ui {

std::vector<rtsc::proto::MonitorDef> EnumerateDisplays() { return {}; }

}  // namespace rtsc::ui

#endif  // _WIN32