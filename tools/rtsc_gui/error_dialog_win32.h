// Dark themed message box for the GUI's own failure reports.
//
// Why this exists: MessageBoxW draws with the system theme. In a dark session
// it produced a bright white panel with a red system icon, which the user
// rejected as visually broken. This dialog uses the same palette as the
// connection dialog (kRgbBackground / kRgbCard / kRgbErrorFill) so a failure
// looks like part of the application.
//
// It is a normal modal loop (the caller blocks until OK), so callers must
// decide whether a modal report is appropriate at all; the automation path
// suppresses it entirely rather than opening this.

#pragma once

#include <string>

namespace rtsc::gui {

// Shows `detail` under `title`. `warning` selects the amber accent instead of
// the error red. Returns immediately on non-Windows builds.
void ShowThemedMessage(const char* title, const std::string& detail,
                       bool warning);

// Whether a modal report may be shown at all. Set once at start-up: an
// automated run (--ui-debug-port, or a .rdp that said "do not prompt") must
// never block on a dialog nobody will dismiss.
void SetModalReportsAllowed(bool allowed);
bool ModalReportsAllowed();

// The one failure-report entry point. Always writes the message to stdout;
// shows the themed box only when modal reports are allowed. Every former
// MessageBoxW call site goes through this so the automation rule cannot be
// forgotten at a new call site.
void ReportFailure(const char* title, const std::string& detail, bool warning);

}  // namespace rtsc::gui
