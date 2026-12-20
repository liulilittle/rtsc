// Win32 help/about dialog.
//
// NOT part of the public rtsc API: it is a Win32-only helper used by
// tools/rtsc_gui, shown when the window menu raises kCmdHelp ("帮助(H)").
//
// SCOPE / NO mstsc CLAIM: mstsc's Help item opens the Windows Help viewer with
// the Remote Desktop help content. This project ships no help content, and the
// reverse-engineering discipline forbids inventing mstsc behaviour that has no
// binary evidence (see memory.md "本工程最顶级纪律"). What this dialog does
// instead is state plainly what THIS program is and which build it is, which is
// verifiable from the binary itself. It deliberately does not pretend to be a
// help viewer.

#pragma once

namespace rtsc::debug {
class PendingCommandQueue;
}

namespace rtsc::gui {

// MODELESS help/about dialog. Opening returns an opaque handle immediately;
// the render loop pumps it every frame with PumpHelpDialog, and the session
// (network pump, rendering, automation commands) keeps running underneath --
// the client must not freeze while the box is open. `parent` may be nullptr.
// `version` is the full version line (e.g. "rtsc_gui 0.1.0"). The dialog owns
// no state: it is built from the strings passed in, so it can be exercised
// without a client.
//
// `commands` is the in-process debug channel's queue. While the dialog is up
// the render loop keeps running (it pumps the dialog), so the normal debug
// answer path stays live; the dialog answers its own queued commands from its
// pump.
void* OpenHelpDialog(void* parent, const char* version,
                     rtsc::debug::PendingCommandQueue* commands);

// Drives an open help dialog: dispatches its queued window messages. Returns
// true while the dialog is still open (the caller keeps pumping), false once
// it was dismissed (the caller then calls CloseHelpDialog). Must be called
// with the handle returned by OpenHelpDialog.
bool PumpHelpDialog(void* handle);

// Destroys an open help dialog. Safe on a null handle. Close is idempotent.
void CloseHelpDialog(void* handle);

}  // namespace rtsc::gui
