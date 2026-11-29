# Win32 clipboard write evidence

## Problem

`Win32Clipboard::write` must not publish a partially prepared block, must not
leak a `HGLOBAL` after `SetClipboardData` rejects it, and must use an owner
window when calling `EmptyClipboard` before `SetClipboardData`.

## Evidence

- Microsoft Learn `OpenClipboard` documents that `OpenClipboard(NULL)` followed
  by `EmptyClipboard` assigns a null owner and causes `SetClipboardData` to
  fail.
- Microsoft Learn `SetClipboardData` documents that ownership transfers to the
  system only after success; a failed call returns `NULL`, so the caller keeps
  ownership and must free the handle.
- Microsoft Learn `EmptyClipboard` documents that it returns zero on failure.

## Implementation and verification

- `src/clipboard/clipboard.cpp:136` opens the clipboard with
  `GetDesktopWindow()` for the write path.
- `src/clipboard/clipboard.cpp:137-155` allocates and fills the movable block
  before clearing the clipboard.
- `src/clipboard/clipboard.cpp:156-160` rejects an `EmptyClipboard` failure
  and frees the caller-owned block; the `SetClipboardData` failure path also
  frees it.
- `tests/test_drop_files.cpp:596-634` is the red/green source guard. It checks
  the owner, allocation order, `EmptyClipboard` failure handling, and
  `GlobalFree` after publication failure.
- Mutation evidence: replacing the write owner, inverting the
  `EmptyClipboard` condition, or removing the publish-failure `GlobalFree`
  each produced a failing test; restoring each mutation returned the test to
  green.

## Scope

The test is a source-level guard because the production class is private and
requires a live Windows clipboard. A live clipboard failure-injection run is
not available in the current automated suite and remains unverified.
