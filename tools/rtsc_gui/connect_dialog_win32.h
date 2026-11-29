// Win32 connection dialog (mstsc parity).
//
// NOT part of the public rtsc API: it is a Win32-only helper used by
// tools/rtsc_gui. mstsc opens this dialog when the user starts the client with
// no target; the front-end turns the result into the same positional arguments
// the command line accepts (see ConnectionRequestToArgs in mstsc_args.h), so
// there is exactly one connection path.
//
// The dialog only collects connection fields. It does not store, log or
// transmit the password: the front-end hands it to the credential store or the
// session, matching the command-line behaviour.

#pragma once

#include <string>

#include "mstsc_args.h"

namespace rtsc::debug {
class PendingCommandQueue;
}

namespace rtsc::gui {

// Shows the modal connection dialog. Returns true when the user confirmed and
// fills `out`; returns false when the dialog was cancelled or could not be
// created. `initial` seeds the fields (the front-end passes the .rdp values so
// a .rdp double-click opens the dialog with the file's host/user pre-filled).
//
// `commands`, when non-null, is the UI debug queue: the dialog drains it while
// it is open so a CDP-style client can set fields and click the buttons
// without driving the window (the in-session debug commands run on the render
// loop, which does not exist yet while this dialog is up).
bool ShowConnectionDialog(void* parent, const ConnectionRequest& initial,
                          ConnectionRequest& out,
                          rtsc::debug::PendingCommandQueue* commands = nullptr);

}  // namespace rtsc::gui
