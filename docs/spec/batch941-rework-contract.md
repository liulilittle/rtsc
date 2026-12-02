# Batch 941 rework contract

## Scope

- B must remove stale static-channel handler keys, not merely replace their callables with empty functions; a fake old/new ID route test must fail before the change and pass after it.
- C1 must consume reliable-send failures at the RDPEI, RDPGFX, and DisplayControl callers identified by the dual review; each caller must preserve or enter an explicit failure state before reporting progress.
- C2 remains separate because its GUI commit-point and control-channel recovery changes share `tools/rtsc_gui/main.cpp` with B. It must use confirmed `ADD_DEVICE` completion as the GUI success source and define observable behavior for failed close and failed `CHANNEL_CREATED` responses.

## Write domains

- Rework B may write only its assigned product/header/test files and validation artifacts.
- Rework C1 may write only its assigned product/header/test files and validation artifacts.
- Rework C2 may not start until B/C1 release the shared GUI scope.
- Reviewers and acceptance agents must not edit product or test files.

## Required evidence

- Each rework must provide a red test observed before implementation, a minimal green result, a mutation that turns the test red, and a restored green result.
- Shared build verification remains serialized; live peer, socket, USB, and GUI timing behavior remains unverified until explicitly exercised.
