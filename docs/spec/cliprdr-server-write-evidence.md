# CLIPRDR server write-failure evidence

## Problem

The server-side CLIPRDR handler ignored the return value of its injected local
clipboard `write()` call. A failed remote-to-local paste was therefore counted
as applied and armed the local-change echo suppressor with a sequence that did
not represent a successful write.

## Implementation

- `src/channel/cliprdr_server.cpp:432-440` now returns through a dedicated
  failure path, increments `format_data_apply_fail_count_`, clears the pending
  request, and only records the applied sequence after `write()` succeeds.
- `include/rtsc/channel/cliprdr_server.h:162-164,277` exposes the failure
  counter.
- `src/server/session_diag.cpp:27` and
  `tools/rtsc_server/diag_format.cpp:18-22` carry the counter to the operator
  diagnostic line as `apply_fail=`.

## Verification

- `tests/test_cliprdr_server.cpp:438-466` injects a failing clipboard write and
  asserts zero applied, one failure, cleared pending state, no write count, and
  visibility of a later genuine local change.
- `tests/test_server_diag_format.cpp:24-90` asserts the new diagnostic field.
- Mutation of the server success condition produced four failing tests; the
  restored condition returned the server suite to zero failures.
- Mutation of the diagnostic label produced one failing test; restoration
  returned the diagnostic suite to zero failures.
- Release and Debug builds completed with zero compiler errors/warnings, and
  ctest passed 116/116 in both configurations.

## Scope

The failure is tested with an injected clipboard double. A live desktop
clipboard failure remains unverified because the production clipboard backend
requires a real Windows clipboard and its implementation is private.
