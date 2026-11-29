// Client fast-path input events ([MS-RDPBCGR] 2.2.8.1.2).
//
// Reference: docs/spec/share-data.md section 3.6.
//
// A fast-path input PDU replaces the TPKT / X.224 / MCS / security headers with
// a 1-byte fpInputHeader, a length, and a packed array of events. Under Enhanced
// RDP Security the fipsInformation and dataSignature fields are absent and the
// flags field is zero.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rtsc::proto {

// eventFlags for TS_FP_KEYBOARD_EVENT ([MS-RDPBCGR] 2.2.8.1.2.2.1).
enum FastPathKbdFlag : uint8_t {
    kKbdRelease = 0x01,    // key-up (absence = key-down)
    kKbdExtended = 0x02,   // extended scancode (right ALT/CTRL, nav cluster...)
    kKbdExtended1 = 0x04,  // used by the PAUSE key sequence
};

// eventFlags for TS_FP_SYNC_EVENT ([MS-RDPBCGR] 2.2.8.1.2.2.5).
enum FastPathSyncFlag : uint8_t {
    kSyncScrollLock = 0x01,
    kSyncNumLock = 0x02,
    kSyncCapsLock = 0x04,
    kSyncKanaLock = 0x08,
};

// pointerFlags for TS_FP_POINTER_EVENT / TS_FP_POINTERX_EVENT
// ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.3).
enum PointerFlag : uint16_t {
    kPtrDown = 0x8000,
    kPtrButton3 = 0x4000,
    kPtrButton2 = 0x2000,
    kPtrButton1 = 0x1000,
    kPtrMove = 0x0800,
    kPtrHwheel = 0x0400,
    kPtrWheel = 0x0200,
    // kPtrWheelNegative is the sign bit INSIDE the 9-bit two's-complement
    // kPtrWheelRotationMask field, not a separate "negative" flag: it MUST NOT
    // be OR'ed in independently of the rotation value ([MS-RDPBCGR]
    // 2.2.8.1.1.3.1.1.1). Kept under its historical name for source
    // compatibility.
    kPtrWheelNegative = 0x0100,
    kPtrWheelRotationMask = 0x01FF,
};

// pointerFlags for TS_FP_POINTERX_EVENT ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.4): the
// button bits are PTRXFLAGS, NOT the PTRFLAGS above. X1/X2 are 0x0001/0x0002;
// a 0x1000/0x2000 X event would be decoded as left/right by a PTRFLAGS reader.
enum PointerXFlag : uint16_t {
    kPtrXButton1 = 0x0001,
    kPtrXButton2 = 0x0002,
};

// ---- individual event encoders --------------------------------------------
// Each returns the complete event bytes (eventHeader included).

// TS_FP_KEYBOARD_EVENT: eventHeader(1) + keyCode(1) = 2 bytes. `extended1`
// sets FASTPATH_INPUT_KBDFLAGS_EXTENDED1 (0x04), which the PAUSE key sequence
// carries on its CTRL events ([MS-RDPBCGR] 2.2.8.1.2.2.1).
std::vector<uint8_t> EncodeKeyboardEvent(uint8_t key_code, bool release,
                                         bool extended, bool extended1 = false);

// TS_FP_UNICODE_KEYBOARD_EVENT: eventHeader(1) + unicodeCode(2) = 3 bytes.
std::vector<uint8_t> EncodeUnicodeEvent(uint16_t unicode_code, bool release);

// TS_FP_POINTER_EVENT / TS_FP_POINTERX_EVENT: eventHeader(1) + pointerFlags(2)
// + xPos(2) + yPos(2) = 7 bytes. `extended` selects MOUSEX (code 2).
std::vector<uint8_t> EncodeMouseEvent(uint16_t pointer_flags, uint16_t x,
                                      uint16_t y, bool extended = false);

// TS_FP_RELPOINTER_EVENT: eventHeader(1) + pointerFlags(2) + xDelta(2) +
// yDelta(2) = 7 bytes. The deltas are SIGNED, unlike the absolute positions.
std::vector<uint8_t> EncodeRelativeMouseEvent(uint16_t pointer_flags,
                                              int16_t dx, int16_t dy);

// TS_FP_SYNC_EVENT: eventHeader(1) = 1 byte.
std::vector<uint8_t> EncodeSyncEvent(uint8_t toggle_flags);

// TS_FP_QOETIMESTAMP_EVENT: eventHeader(1) + timestamp(4) = 5 bytes.
std::vector<uint8_t> EncodeQoeTimestampEvent(uint32_t timestamp);

// ---- slow-path input events ([MS-RDPBCGR] 2.2.8.1.1.3) --------------------
// A slow-path TS_INPUT_EVENT is eventTime(4) + messageType(2) + a 6-byte body,
// so every defined event is exactly 12 bytes. The client uses these when the
// server did not advertise INPUT_FLAG_FASTPATH_INPUT2 in its Input Capability
// Set ([MS-RDPBCGR] 2.2.7.1.4); sending fast-path then is undecodable by the
// peer.

// TS_KEYBOARD_EVENT: keyboardFlags(2) + keyCode(2) + pad2Octets(2).
std::vector<uint8_t> EncodeSlowPathKeyboardEvent(uint8_t key_code, bool release,
                                                 bool extended,
                                                 bool extended1 = false);

// TS_UNICODE_KEYBOARD_EVENT: keyboardFlags(2) + unicodeCode(2) + pad(2).
std::vector<uint8_t> EncodeSlowPathUnicodeEvent(uint16_t unicode_code,
                                                bool release);

// TS_POINTER_EVENT / TS_POINTERX_EVENT: pointerFlags(2) + xPos(2) + yPos(2).
std::vector<uint8_t> EncodeSlowPathPointerEvent(uint16_t pointer_flags,
                                                uint16_t x, uint16_t y,
                                                bool mouse_x);

// TS_POINTERX_EVENT carrying relative deltas (messageType 0x8004): same
// 6-byte body as the absolute form, but the position fields are signed.
std::vector<uint8_t> EncodeSlowPathRelativeMouseEvent(uint16_t pointer_flags,
                                                      int16_t dx, int16_t dy);

// TS_SYNC_EVENT: pad2Octets(2) + toggleFlags(4). The toggle bits match the
// fast-path eventFlags values ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.6).
std::vector<uint8_t> EncodeSlowPathSyncEvent(uint8_t toggle_flags);

// KBDFLAGS bits used by the slow-path keyboard events
// ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.1): RELEASE 0x8000, EXTENDED 0x0100 and
// EXTENDED1 0x0200 are the only ones this client emits.
constexpr uint16_t kKbdReleaseSlow = 0x8000;
constexpr uint16_t kKbdExtendedSlow = 0x0100;
constexpr uint16_t kKbdExtended1Slow = 0x0200;

// ---- named scancodes -------------------------------------------------------
// The RDP keyCode is the low byte of the 8042 set-1 scancode. For the extended
// keys the 0xE0 prefix is NOT a separate byte: it is implied by kKbdExtended
// ([MS-RDPBCGR] 2.2.8.1.2.2.1). So the left/right Windows keys are 0x5B / 0x5C
// with kKbdExtended set, matching the 0xE0 0x5B / 0xE0 0x5C hardware scancodes.
constexpr uint8_t kScancodeLControl = 0x1D;
constexpr uint8_t kScancodeLShift = 0x2A;
constexpr uint8_t kScancodeLAlt = 0x38;
constexpr uint8_t kScancodePause = 0x45;   // shares the NumLock scancode
constexpr uint8_t kScancodeEnd = 0x4F;     // extended (0xE0 0x4F)
constexpr uint8_t kScancodeDelete = 0x53;  // extended (0xE0 0x53)
constexpr uint8_t kScancodeLWin = 0x5B;    // extended (0xE0 0x5B)
constexpr uint8_t kScancodeRWin = 0x5C;    // extended (0xE0 0x5C)

// The Secure Attention Sequence (Ctrl+Alt+Del) as a Fast-Path keyboard event
// sequence. [MS-RDPBCGR] defines no dedicated SAS input event: the client sends
// the same six scancode events a real keyboard would (Ctrl down, Alt down,
// Delete down, Delete up, Alt up, Ctrl up) and the server injects them into the
// session, where winlogon raises the SAS. Raising this from Ctrl+Alt+End is a
// product requirement, NOT mstsc binary evidence (input-evidence.md leaves that
// mapping unverified).
std::vector<std::vector<uint8_t>> EncodeCtrlAltDel();

// The SAS as slow-path TS_KEYBOARD_EVENTs ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.1),
// the same six scancodes with the KBDFLAGS_* (0x8000/0x0100/0x0200) layout.
// Needed when the server did not advertise INPUT_FLAG_FASTPATH_INPUT2.
std::vector<std::vector<uint8_t>> EncodeSlowPathCtrlAltDel();

// Pause/Break as the CTRL(EXTENDED1) + NUMLOCK two-key sequence
// ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.1; docs/spec/share-data.md 3.6.1): CTRL down,
// NUMLOCK down, CTRL up, NUMLOCK up. Pause shares NumLock's set-1 scancode
// 0x45, so a bare 0x45 event is NOT a Pause press.
std::vector<std::vector<uint8_t>> EncodePauseKey();

// Pause/Break as slow-path TS_KEYBOARD_EVENTs: the same four events carrying
// KBDFLAGS_EXTENDED1 on both CTRL events.
std::vector<std::vector<uint8_t>> EncodeSlowPathPauseKey();

// ---- PDU framing -----------------------------------------------------------

// Encodes a complete fast-path input PDU: fpInputHeader, length, and the
// concatenated `events`. `events` must hold 1..255 events (a count above 15
// uses the extended numEvents byte). The flags field is zero (Enhanced RDP
// Security has no per-PDU signature).
std::vector<uint8_t> EncodeFastPathInputPdu(
    const std::vector<std::vector<uint8_t>>& events);

// Encodes a complete slow-path TS_INPUT_PDU_DATA: numEvents(2) + pad2Octets(2)
// followed by `events.size()` x TS_INPUT_EVENT ([MS-RDPBCGR] 2.2.8.1.1.3.1).
// Used for multi-event sequences (SAS / Pause) that must also reach a server
// without INPUT_FLAG_FASTPATH_INPUT2. Returns empty for an empty or >65535
// event list.
std::vector<uint8_t> EncodeSlowPathInputPdu(
    const std::vector<std::vector<uint8_t>>& events);

}  // namespace rtsc::proto
