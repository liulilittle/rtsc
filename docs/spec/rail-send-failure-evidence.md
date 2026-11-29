# RAIL send-failure evidence

## Problem

`RailClient::SendRaw` previously called a `void` sender and incremented
`send_count_` unconditionally. The higher-level `Client::SetRailSender` already
had a boolean transport contract, but the result was discarded. A failed RAIL
channel write therefore looked successful to the RAIL state machine and GUI.

## Implementation

- `include/rtsc/channel/rail_client.h` adds `ReliableSendFn` and
  `SetReliableSendFn` while preserving the old void callback for existing
  channel users.
- `src/channel/rail_client.cpp:336-343` selects the reliable callback when
  installed, returns false on transport failure, and increments `send_count_`
  only after success.
- `include/rtsc/client/client.h:95-105` routes the existing boolean
  `SetRailSender` contract through the reliable callback.
- `tools/rtsc_gui/main.cpp:2063-2085` now returns the actual channel-send result
  and logs a failed channel write instead of always returning true.

## Verification

- `tests/test_rail_client.cpp:614-623` injects a failing reliable sender and
  asserts `SendExec` returns false, `send_count_` stays zero, and the callback
  is recognized by `has_send_fn()`.
- Mutation of the failure condition caused one failing test; restoring it made
  the RAIL suite green.
- Release and Debug builds completed with zero compiler errors/warnings, and
  ctest passed 116/116 in both configurations.

## Scope

The test injects the transport result at the RAIL boundary. A live RemoteApp
connection with a socket write failure remains unverified.
