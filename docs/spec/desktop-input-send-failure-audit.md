# Desktop input send-failure audit

## Candidate

An input event is tracked in the per-session `pressed` set before the worker
calls Win32 `SendInput`. A failed `SendInput` could therefore appear capable of
leaving a key or button stuck.

## Path analysis

- `src/server/desktop_input_win32.cpp:182-190` sends accepted platform inputs
  through `EnqueueLocked`.
- `include/rtsc/server/desktop_input_map.h:317-340` and
  `src/server/desktop_input_map.cpp:214-227` track a press only when queue
  admission succeeds; a queue drop never creates a held-release exemption.
- `src/server/desktop_input_win32.cpp:762-768` counts a failed `SendInput` but
  does not mutate the pressed set. This is intentional: the set represents
  accepted events whose matching peer release still needs to be admitted.
- `src/server/desktop_input_win32.cpp:354-380` enumerates any remaining held
  keys/buttons during `ReleaseSession` and queues synthetic releases.
- A peer release is admitted as a held release before `Emit`; if that platform
  send also fails, `ReleaseSession` still sees the state only if the peer never
  delivered the release. The state is therefore not lost by the send-failure
  counter itself.

## Conclusion

The candidate is not a product defect. The state lifetime has a release path at
both the peer-release and session-teardown boundaries. No product change was
made in this audit batch.

## Verification

The existing desktop-input suite covers queue admission, worker failure
survival, teardown release generation, and session reuse. A physical Windows
`SendInput` failure injection remains unverified because the test seam injects
worker failures rather than altering the OS API result.
