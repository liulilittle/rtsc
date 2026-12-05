// Screenshot save helper for the GUI.
//
// The remote desktop lives in an RGBA Surface (rtsc::ui::Surface). Saving it
// must not depend on the window backend or on a dialog, so the naming and the
// file write are platform-neutral and directly testable; the Win32 front-end
// only supplies the chosen path.

#pragma once

#include <ctime>
#include <string>

#include "rtsc/ui/surface.h"

namespace rtsc::gui {

// "rtsc-screenshot-YYYYMMDD-HHMMSS.bmp" for `now` interpreted as UTC. UTC is
// deliberate: the name is a stable identifier, not a local-time greeting, and
// a fixed input makes the format testable across time zones.
std::string DefaultScreenshotName(std::time_t now);

// Writes `surface` as a 32bpp BMP (BGRA, top-down) using the shared encoder in
// rtsc::debug. Returns false and fills `error` when `path` is empty or the file
// cannot be written; on failure no partial file is left behind.
bool SaveScreenshotBmp(const rtsc::ui::Surface& surface,
                       const std::string& path, std::string& error);

// Joins `directory` and `file_name` into the path a save command writes when the
// operator cannot be asked, i.e. when ModalReportsAllowed() is false: an
// automated run (--ui-debug-port) or a .rdp that said "do not prompt".
//
// The system file dialog (GetSaveFileNameW) runs its OWN modal message loop.
// The render loop is the only thing that drains the in-process debug queue, so
// while such a dialog is up every /debug request answers "ui thread did not
// answer" and is indistinguishable from a hung UI. An automated run therefore
// must never reach it and resolves the path here instead.
//
// A directory that already ends with a separator is not doubled. Returns an
// empty string when the directory or the file name is empty, which the caller
// treats as "do not save".
std::string DefaultSavePath(const std::string& directory,
                            const std::string& file_name);
}  // namespace rtsc::gui
