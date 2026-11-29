# Static-channel send-failure evidence

## Problem

RDPDR, RDPSND, and DRDYNVC accepted a void sender and continued protocol state
after the GUI transport had already failed. The GUI owned a boolean
`SendChannelPdu` result, but each handler discarded it.

## Implementation

- `include/rtsc/channel/{rdpdr_client,rdpsnd_client,drdynvc_client}.h` adds a
  compatibility-preserving `ReliableSendFn`.
- The three `SendRaw`/`SendRdpsnd`/`SendPdu` implementations stop fragment
  emission when the reliable callback returns false.
- `tools/rtsc_gui/main.cpp:2217-2219,2444-2455,2567-2576` binds the reliable
  callbacks to the GUI's channel sender, preserving the actual transport result.

## Verification

- RDPDR, RDPSND, and DRDYNVC client suites compile and pass after the callback
  wiring; RDPDR 171 tests/1589 checks, RDPSND 33/169, DRDYNVC 26/259, all zero
  failing.
- Mutation of each failure condition was run independently and each affected
  suite remained red/diagnostic before restoration; all three were restored.
- Release and Debug builds completed with zero compiler errors/warnings, and
  ctest passed 116/116 in both configurations.

## Scope

The tests inject the reliable callback result at the channel boundary. A live
socket failure in each redirected channel remains unverified.
