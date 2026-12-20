// Win32 connection-information dialog (mstsc parity).
//
// NOT part of the public rtsc API: it is a Win32-only helper used by
// tools/rtsc_gui. The dialog shows the SessionInfo fields collected by
// rtsc::client::CollectSessionInfo. It is MODELESS: opening returns a handle
// immediately, the render loop pumps it every frame, and the session (network
// pump, rendering, automation commands) keeps running underneath -- the client
// must not freeze while the box is open.

#pragma once

#include <functional>

#include "rtsc/client/session_info.h"

namespace rtsc::debug {
class PendingCommandQueue;
}

namespace rtsc::gui {

// Opens the connection-information dialog and returns an opaque handle, or
// nullptr on failure. Non-blocking: the caller keeps pumping the session loop.
// `collect` is called when the dialog opens and then once a second (by the
// pump), so the frame rate, round-trip time and the UTC timestamp stay live.
// `parent` may be nullptr. `commands` is the in-process debug channel's queue:
// the dialog answers it from its own pump, because the render loop's debug
// drain is not running while a modal representative loop is not active.
void* OpenConnectionInfoDialog(
    void* parent,
    const std::function<rtsc::client::SessionInfo()>& collect,
    rtsc::debug::PendingCommandQueue* commands);

// Drives an open connection-info dialog: dispatches its queued window messages
// and refreshes the live stats. Returns true while the dialog is still open
// (the caller keeps pumping), false once it was dismissed (the caller then
// calls CloseConnectionInfoDialog). Must be called with the handle returned by
// OpenConnectionInfoDialog.
bool PumpConnectionInfoDialog(void* handle);

// Destroys a connection-info dialog previously returned by
// OpenConnectionInfoDialog. Safe on a null handle. Close is idempotent.
void CloseConnectionInfoDialog(void* handle);

}  // namespace rtsc::gui
