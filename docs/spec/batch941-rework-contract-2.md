# Batch 941 rework contract, round 2

## Why round 2 exists

Round 1 (contract: `batch941-rework-contract.md`) produced isolated C2 work and
shared C1 work, but the dual audit unanimously refused integration and
acceptance because `confirmed` was ambiguous, the GUI counted confirmations
across frames incorrectly, failed-close/control recovery had no retry entry
point, `ADD_VIRTUAL_CHANNEL` had no defined failure handling, the B rebind
failure returns were ignored, and the C1 consumers had no retry/pending
contract. This round defines those behaviors before any code changes.

## Decision: `confirmed ADD_DEVICE`

MS-RDPEUSB has no explicit ADD_DEVICE response. Section 2.2.4.2 sends the
message; sections 2.2.6.2/2.2.6.3 and 1.3.1.2 show the server becomes ready
and drives the device channel by sending `REGISTER_REQUEST_CALLBACK`, then
`IO_CONTROL`/`TRANSFER_*` requests carrying the `UsbDevice` InterfaceId.

Therefore `confirmed` means: **the first server message received on the
device's dynamic channel whose `InterfaceId` equals the `UsbDevice` value
sent in ADD_DEVICE.** Reliable-sender acceptance of ADD_DEVICE is *not*
confirmation and must not be reported as success.

Consequences that must hold:

- `ITvcProvider::OnDeviceAdded` fires only at confirmation, once per device.
- A device that was never confirmed must not produce `OnDeviceRemoved`.
- Confirmed devices produce exactly one `OnDeviceAdded` and at most one
  `OnDeviceRemoved`, and the pair must cover reset, control-channel close,
  device-channel close, retract, remove, and IO_CONTROL overflow termination.

## GUI contract (write domain: `tools/rtsc_gui/main.cpp`)

- The GUI must not derive the privacy notice from a `confirmed_before` /
  frame-delta snapshot. The transport between the client and the GUI must be
  a single-consumer, monotonic event drain: the GUI-side provider appends a
  confirmed event per device and the frame loop drains the queue once.
- Drained confirmed events drive the "redirected N newly inserted USB
  device(s)" notice, independent of the frame in which `AddDevice` was called.
- `usb_devices_added_count` must count drained confirmed events, never
  `AddDevice` return values.
- Removal notice and `usb_removed_this_frame` must count only `RemoveDevice`
  calls that actually released the mapping. A failed RemoveDevice must not
  print a retraction or increment the removal count.
- `none could be opened` must only print when no device is tracked, no
  confirmed event was drained, and no pending retry exists; it must not print
  while a confirmed or pending device exists.
- A confirmation that arrives in the same frame before reconcile must still be
  consumed, not lost.

## RDPUSB recovery contract (write domain: isolated source tree)

- Retry entry point: add one explicit idempotent API (for example
  `RetryPendingOperations()`), called by the GUI each frame, which:
  - retries `CloseChannel` for devices whose ADD_DEVICE send failed and whose
    close was refused, erasing the mapping only after a successful close so
    reconcile can re-announce;
  - retries `CloseChannel` for devices terminated by IO_CONTROL overflow
    whose close was refused, with the same erase-after-success rule;
  - retries the retained control channel CHANNEL_CREATED when the previous
    send failed and close was refused, guarded so it cannot spin when the
    sender keeps failing.
- `ADD_VIRTUAL_CHANNEL` succeeded and `CreateChannel` returned 0: the client
  must not insert a mapping, must count the failed attempt observably, and
  must leave the device untracked so reconcile retries. MS-RDPEUSB has no
  retract for a virtual-channel announcement; duplicate announce behavior is
  unverified and must be recorded as such, not assumed.
- Failed `CloseChannel` must always increment an observable counter; the
  mapping must not be silently dropped.
- All counters reset on `Reset()` and control-channel close, and no counter
  may carry session state across reconnect.

## C1 consumer contract

- RDPGFX: a failed `FRAME_ACK` send must not advance the acknowledged/decoded
  frame state; the next `OnEndFrame` must retry the same acknowledgement.
- DisplayControl: a failed pending send must retain the pending command and
  retry from the next consumer entry point; it must not report success.
- RDPEI: sticky fail-stop until device-channel close or reset is the defined
  contract; it must remain tested and documented. No automatic retry inside
  the failed session.

## B contract

- On reconnect success, `rebind_static_channels()` and `rebind_drdynvc()`
  return values must be checked. A failure must be observable to the operator
  (log line with the channel name and failure) without aborting the restored
  session; downstream resets must not claim successful re-arming.

## Required evidence (unchanged)

- Red test observed before implementation, minimal green, a compilable
  mutation that turns the test red, restored green.
- Isolated C2 work continues in `build/batch941-C2-isolated/source`.
- Shared build verification stays serialized; live USB, peer/socket, and
  GUI timing remain W5 until explicitly exercised.
