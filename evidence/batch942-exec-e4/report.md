# Batch 942 E4 execution report (GUI main loop + full-build unlock)

## Scope and authorization

Write domain: `tools/rtsc_gui/main.cpp`, `tests/test_gui_debug.cpp` (does not exist
in this tree), `include/rtsc/channel/rdpusb_client.h`,
`src/channel/rdpusb_client.cpp` (only `pending_channels()` — explicitly
authorized by the parent for the build unblock).

No changes were made to `src/ui/**`, `src/client/view.cpp`,
`src/client/resample.*`, `src/client/graphics.cpp`,
`include/rtsc/client/**`, `tests/test_rdpusb.cpp`, or `tests/test_ui.cpp`.

Backups: `.opencode/backups/batch942-e4-20261202/` (`main.cpp.bak`,
`rdpusb_client.h.bak`, `rdpusb_client.cpp.bak`, plus `*.green.cpp` snapshots).

## 0. Build-blocking defect (first priority) — FIXED

### Red

```
[1/2] Building CXX object CMakeFiles\rtsc_rdpusb_tests.dir\tests\test_rdpusb.cpp.obj
FAILED: [code=2] ...
F:\rtsc\tests\test_rdpusb.cpp(1761): error C2039: "pending_channels": 不是 "rtsc::channel::RdpUsbClient" 的成员
F:\rtsc\tests\test_rdpusb.cpp(1787): error C2039: ...
F:\rtsc\tests\test_rdpusb.cpp(1820): error C2039: ...
F:\rtsc\tests\test_rdpusb.cpp(1828): error C2039: ...
ninja: build stopped: subcommand failed.
```

Confirmed at HEAD too: `git show HEAD:include/rtsc/channel/rdpusb_client.h`
has 0 `pending` matches while `git show HEAD:tests/test_rdpusb.cpp` has 13
`pending_channels` uses.

### Implementation

`include/rtsc/channel/rdpusb_client.h:78-84` declares
`size_t pending_channels() const;` with the semantics documented inline.
`src/channel/rdpusb_client.cpp:357-369`:

```cpp
size_t RdpUsbClient::pending_channels() const {
    size_t pending = 0;
    for (const auto& entry : devices_) {
        if (!entry.second.channel_open) ++pending;
    }
    return pending;
}
```

Semantics (derived from the actual assertions, not guessed):
- `AddDevice` accepted the ADD_VIRTUAL_CHANNEL send and `CreateChannel`
  returned an id -> the device is tracked with `channel_open == false` until
  `OnChannelCreated` sends ADD_DEVICE successfully -> `pending_channels() == 1`
  (`test_rdpusb.cpp:1820`).
- CREATE response arrives and ADD_DEVICE send succeeds -> `channel_open` true
  -> 0 (`1828`; also `rdpusb_client_add_device_announces_over_new_channel`).
- ADD_DEVICE send fails -> the rollback erases the device/channel mapping ->
  0 (`rdpusb_client_add_device_send_failure_rolls_back_open_channel`).
- `CloseChannel`/`RemoveDevice`/`Reset` erase the mapping -> 0.
- None of the pre-existing `RdpUsbClient` tests assert a non-zero value for the
  control channel; the member mirrors
  `DrdynvcClient::pending_channels()` (`drdynvc_client.h:160`), which counts a
  `CreateChannel` until its CREATE_RSP arrives.

### Green

```
[1/4] Building CXX object CMakeFiles\rtsc_urbrdc.dir\src\channel\rdpusb_client.cpp.obj
[2/4] Linking CXX static library rtsc_urbrdc.lib
[3/4] Building CXX object CMakeFiles\rtsc_rdpusb_tests.dir\tests\test_rdpusb.cpp.obj
[4/4] Linking CXX executable rtsc_rdpusb_tests.exe
```

### Mutation (must be red)

`(void)entry;` replacing `if (!entry.second.channel_open) ++pending;`:

```
[ RUN  ] rdpusb_client_add_device_send_failure_rolls_back_open_channel
  FAIL F:\rtsc\tests\test_rdpusb.cpp:1820  client.pending_channels() == static_cast<size_t>(1) (got 0, want 1)
[ FAIL ] rdpusb_client_add_device_send_failure_rolls_back_open_channel
1 tests, 13 checks, 1 failing tests, 1 failed checks
```

Restored -> `1 tests, 13 checks, 0 failing` (see
`evidence/batch942-exec-e4/probe_mut_pending.txt`).

## 1. Multi-rectangle dirty consumption (H4) — IMPLEMENTED

`tools/rtsc_gui/main.cpp` single-window path now splits:
- `view_dirty` (first frame / resize / zoom / fit / pan) renders the whole
  SOURCE rectangle exactly once (unchanged behaviour, no duplicate passes).
- Otherwise it iterates `client.graphics().dirty_regions()` and calls
  `RenderTo(windows[0]->surface(), r, &present_rect)` + `PresentRect(...)` with
  the actual `present_rect` returned by the renderer. Empty `present_rect`
  skips the present (a dirty rect fully clipped away).
- A defensive `regions.empty()` fallback paints the bounding box so an older
  pipeline cannot strand a frame.

`view_dirty` still uses the whole source surface (unchanged contract).

## 2. Pan wiring (H2/H4) — IMPLEMENTED

`client.graphics().set_pan(zs.pan_x, zs.pan_y);` is called on every consumed
view input, next to `set_zoom`/`set_fit`
(`main.cpp:4237-4243`). `view_transform()` already forwards
`pan_x_/pan_y_` (`graphics.cpp:2352`), so drag/wheel pan now reaches the
renderer. No interface change was needed.

## 3. U4 usage text — FIXED

`main.cpp:239-240`:

```
"  zoom: 1.0 = 1:1. fit: 1 = fit to window (the default: aspect-\n"
"  preserving smart sizing); fit=0 selects the exact 1:1 view.\n"
```

This matches `main.cpp:1631-1633` (`fit_arg` defaults to true unless the .rdp
file says `smart sizing:i:0`) and the batch942 owner ruling (default fit).

## 4. batch941 C2 residual — FIXED

`main.cpp` now contains:
- `UsbConfirmationProvider : ITvcProvider` with `OnDeviceAdded` appending to a
  `std::deque<uint32_t> confirmed_usb_events` AND incrementing
  `usb_devices_added_count`, plus `TakeConfirmedEvents()` (single-consumer,
  monotonic drain).
- Construction: `RdpUsbClient(usb_enumerator.get(), drdynvc.get(), &usb_provider)`.
- Reconcile: `rdpusb->AddDevice(action.info);` (plain call, return value not a
  success gate), then `usb_provider.TakeConfirmedEvents()` once per frame; the
  privacy notice counts drained events; the fallback branches require
  `confirmed_events.empty()` and `rdpusb->device_count() == 0`.
- Reconnect clears `confirmed_usb_events` with the counters so a stale event
  cannot be replayed into the new session.

No `else if (rdpusb->AddDevice(action.info))` remains.

Green: `RTSC_TEST_FILTER=gui_usb_count_uses_confirmed_add_device_event` ->
`1 tests, 7 checks, 0 failing`.
Mutation: restoring the `else if (AddDevice(...)) ++count;` form ->
`FAIL test_ui.cpp:3738 ... s.find("else if (rdpusb->AddDevice(action.info))") == npos`
(see `probe_mut_c2.txt`).

## Acceptance evidence (E4)

Executable source probe `evidence/batch942-exec-e4/probe_main_source.cpp`
(compiled with `/W4 /WX`) asserts every E4 anchor against the real
`main.cpp`:

- GREEN: 17/17 checks, exit 0 (`probe_green.txt`).
- Mutations, each must turn the probe red and does:
  - C2 `AddDevice` return-value gate -> `probe_mut_c2.txt` (RED 1).
  - H4 single bounding box -> `probe_mut_h4.txt` (RED 1).
  - U4 stale usage text -> `probe_mut_u4.txt` (RED 3).
  - missing `set_pan` -> `probe_mut_pan.txt` (RED 1).
- Restored: `probe_green.txt` GREEN 0 failures.

## C0 build

```
cmake --build F:\rtsc\build\ui-main --target rtsc_rdpusb_tests rtsc_ui_tests rtsc_gui -j 8
...
[1/2] Building CXX object CMakeFiles\rtsc_gui.dir\tools\rtsc_gui\main.cpp.obj
[2/2] Linking CXX executable rtsc_gui.exe
BUILD_EXIT=0
```

Zero errors, zero warnings (`/W4 /WX` on all three targets).

## Final test counts

| Suite | Result |
|---|---|
| `rtsc_rdpusb_tests` | 143 tests, 772 checks, **0 failing** (exit 0) |
| `rtsc_ui_tests` | 140 tests, 814 checks, **0 failing** (exit 0) |
| `rtsc_view_tests` | 79 / 7889 / 0 |
| `rtsc_graphics_tests` | 176 / 6552 / 0 (second run; first run had one transient `fit_frame_under_16_7ms` timing miss that passed on isolation and on rerun) |
| `rtsc_present_path_tests` | 5 / 22 / 0 |
| `rtsc_surface_tests` | 20 / 945 / 0 |
| `rtsc_gui_debug_tests` | 72 / 296 / 0 |
| `rtsc_gui_send_tests` | 4 / 68 / 0 |
| `rtsc_usb_reconcile_tests` | 6 / 13 / 0 |

Note: during this work another agent concurrently landed `close_failure_count`
plumbing in `src/channel/rdpusb_client.cpp` (IO_CONTROL overflow close-refusal
counter). I did not author that change; it is outside my authorization and was
left intact. With it present, `rdpusb_client_io_control_overflow_close_failure_is_observable`
is green.

## Skipped / unverified (W5)

- `tests/test_gui_debug.cpp` does not exist in this tree and no contract file
  names it; no test was created there (would require a CMake target edit outside
  my domain).
- No live-session run: per-rectangle present and wheel/drag pan are verified by
  source assertions and the real `rtsc_gui` build, not by a real RDP desktop
  (`fit_frame_under_16_7ms` observed one transient timing failure under full
  suite load; isolated and rerun green — GPU/CPU contention, not logic).
- `multi_window` (`RenderMonitorTo`) still consumes only the bounding-box
  `dirty`; the contract's H4 consumer requirement is stated for the
  single-window path. Multi-monitor per-rect consumption is left for a later
  batch.
- The confirmed-event producer lives in `RdpUsbClient`, which another agent is
  actively extending (`close_pending`, `RetryPendingOperations`,
  `HasPendingOperations` appear/disappear in the worktree). My `main.cpp` wiring
  uses only `ITvcProvider::OnDeviceAdded` and `TakeConfirmedEvents`, so it is
  compatible either way, but the final shared-tree state of `rdpusb_client.cpp`
  is not exclusively mine.
