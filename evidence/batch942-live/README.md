# Batch942 live GUI evidence (2026-11-08)

Loopback session: `rtsc_server_host.exe --port 339xx --allow-any-credentials
--test-pattern --no-enhanced` (test pattern = five-by-four colour tile grid),
client `rtsc_gui.exe 127.0.0.1 339xx - user pass 1280 1024 win32 <zoom> <fit>
--rdp`. `--rdp` is required because `--no-enhanced` makes the server choose
PROTOCOL_RDP; without it the client aborts with "server selected a security
protocol the client did not request" (observed, evidence in ../srv-920f*.log
and ../gui-920f*.txt).

## Frames

| File | Session state | What it proves |
|---|---|---|
| dialog-passwordless-tab.jpg | connect dialog, 免密远程 tab | tab layout, DPI-scaled fonts, no dead band under the hint lines |
| dialog-password-tab.jpg | connect dialog, 密码校验 tab | microphone/camera/drives/COM/printer toggles all present, owner-draw boxes uniform |
| live-1to1.jpg | 1280x1024 session, zoom 100%, fit off | pixel-exact render: 5 tiles across, no scrollbars, no tearing artefacts in a static frame |
| live-fit-bars.jpg | same session, window shrunk to 886x593, fit on | aspect ratio preserved, symmetric black bars left and right, no stretching |
| live-zoom200.jpg | same session, zoom 200%, window 746x593 | enlargement uses bilinear (smooth gradient edges, no nearest-neighbour blocks) |

## Limits (W5)

- A single still frame cannot prove the absence of tearing; tearing is a
  temporal defect. The tearing fix rests on the double-buffer contract
  (front buffer written directly, no swap) verified by
  `win32_front_buffer_is_a_complete_frame` plus mutation.
- Dragging a remote window inside the session was not exercised: the test
  pattern server does not host a desktop window manager. A real Windows
  remote desktop is still required for that exact gesture.
- The pan gesture at zoom 200% was attempted with a synthetic drag; the frame
  did not change, and the window lost focus between the two shots, so pan is
  NOT visually confirmed here. Pan correctness rests on
  `zoom_above_1_can_pan_to_far_corner` (graphics + view) and its clamp
  mutation.
