// Dark themed message box for the GUI's own failure reports.
//
// Why this exists: MessageBoxW draws with the system theme. In a dark session
// it produced a bright white panel with a red system icon, which the user
// rejected as visually broken. This dialog uses the same palette as the
// connection dialog (kRgbBackground / kRgbCard / kRgbErrorFill) so a failure
// looks like part of the application.
//
// The dialog is MODELESS (batch1045): opening returns a handle immediately and
// the render loop pumps it every frame, so a failure report announced during a
// live session (screenshot/save/smart-card/input failure) never freezes the
// session -- the frozen-window symptom that the help and connection-info
// dialogs had before their own modeless conversion. The automation path
// suppresses it entirely rather than opening this.

#pragma once

#include <string>

namespace rtsc::gui {

// Opens a modeless error dialog showing `detail` under `title` and returns an
// opaque handle, or nullptr on failure. Non-blocking: the caller keeps pumping
// the session loop, which drives this dialog once per iteration. `warning`
// selects the amber accent instead of the error red. Safe to call repeatedly
// while a previous dialog is still up: the previous one is replaced (there is
// never more than one error box at a time).
void* OpenErrorDialog(const char* title, const std::string& detail,
                      bool warning);

// Drives an open error dialog: dispatches its queued window messages. Returns
// true while the dialog is still open (the caller keeps pumping), false once
// it was dismissed (the caller then calls CloseErrorDialog). Must be called
// with the handle returned by OpenErrorDialog.
bool PumpErrorDialog(void* handle);

// Destroys an open error dialog. Safe on a null handle. Close is idempotent.
void CloseErrorDialog(void* handle);

// Pumps the process-wide modeless error dialog (the one ShowThemedMessage
// /ReportFailure opened, if any). The render loop calls this once per
// iteration so a failure report never blocks the session. When the dialog is
// dismissed the internal handle is cleared.
void PumpOpenErrorDialogs();

// Whether a modal report may be shown at all. Set once at start-up: an
// automated run (--ui-debug-port, or a .rdp that said "do not prompt") must
// never block on a dialog nobody will dismiss.
void SetModalReportsAllowed(bool allowed);
bool ModalReportsAllowed();

// The one failure-report entry point. Always writes the message to stdout;
// shows the themed box only when modal reports are allowed. Every former
// MessageBoxW call site goes through this so the automation rule cannot be
// forgotten at a new call site. The dialog is modeless: ShowThemedMessage
// opens it asynchronously and returns immediately, so the caller (which may be
// in the middle of a live session) never freezes.
void ReportFailure(const char* title, const std::string& detail, bool warning);

// (legacy name, now forwarded to OpenErrorDialog / the modeless pump)
void ShowThemedMessage(const char* title, const std::string& detail,
                       bool warning);

}  // namespace rtsc::gui
