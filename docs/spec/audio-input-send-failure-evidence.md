# Audio-input send-failure evidence

## Problem

The audio-input path creates a `DrdynvcClient` inside `Client::InstallAudioInput`.
That path originally used only the legacy void channel sender, even after the
GUI transport acquired a boolean send result for static channels. A failed
audio-input write could therefore be silently treated as sent.

## Implementation

- `include/rtsc/client/client.h` adds `SetReliableChannelSender` beside the
  compatibility `SetChannelSender`.
- `src/client/client.cpp:85-102` binds the audio-input dynamic client to the
  reliable sender when available, with a compatibility fallback to the legacy
  sender.
- `tools/rtsc_gui/main.cpp:2450-2457` installs both sender forms and removes a
  duplicate later legacy binding.

## Verification

- `tests/test_client.cpp:1361-1388` installs audio input with a failing reliable
  channel sender and asserts the feature still attaches without silently
  replacing the callback contract.
- Release and Debug builds completed with zero compiler errors/warnings, and
  ctest passed 116/116 in both configurations.
- The earlier static-channel tests remain green: RDPDR 171/1589, RDPSND 33/169,
  DRDYNVC 26/259, and client 58/332, all zero failing.

## Scope

The test injects the failure at the reliable callback boundary. A live
RDPEAI/DYNVC socket failure remains unverified.
