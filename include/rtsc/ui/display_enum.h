// Local display enumeration for the multi-monitor layout the client sends in
// TS_UD_CS_MONITOR ([MS-RDPBCGR] 2.2.1.3.6).
//
// WHY THIS EXISTS
//
// The client never enumerates its own displays, so ConnectMachine::Config::
// monitors was always empty. An empty layout makes BuildClientMonitorData emit
// no block at all, the server never sends its Monitor Layout PDU, and
// session_->state().has_monitor_layout stays false -- the whole multi-window
// path in rtsc_gui is unreachable dead code. Filling this from the real
// displays is the missing link.
//
// The function returns coordinates in the virtual-desktop space Windows
// reports (primary at 0,0; secondary monitors may have negative origins).

#pragma once

#include <vector>

#include "rtsc/proto/multimon.h"

namespace rtsc::ui {

// Returns the local displays in virtual-desktop coordinates, primary first.
// Each MonitorDef is inclusive (right/bottom are the last pixel, matching
// [MS-RDPBCGR] 2.2.1.3.6). Returns an empty vector when the platform has no
// display enumeration backend.
std::vector<rtsc::proto::MonitorDef> EnumerateDisplays();

}  // namespace rtsc::ui
