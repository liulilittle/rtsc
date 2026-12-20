// GUI-side implementation of the in-process debug channel's host.
//
// WHY THIS IS SEPARATE FROM main()
//
// rtsc_gui is an executable that runs a full network client, so no test can
// link it. Keeping the command handling in a small library that takes a plain
// snapshot (instead of reaching into the client) makes the interesting part --
// what a command answers -- testable, while main() only has to fill the
// snapshot in once per drained queue.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "rtsc/ui/window.h"

namespace rtsc::debug {

// One point-in-time view of what the GUI knows. main() fills this from the live
// client/window on the UI thread, then the command handler turns it into JSON.
struct DebugSnapshot {
    int desktop_width = 0;
    int desktop_height = 0;
    int view_width = 0;
    int view_height = 0;
    double zoom = 1.0;
    bool fit = false;
    // The effective pan offset (0,0 = the home corner). Reported so an
    // injected drag can be verified to have moved the view: the pan is the
    // only observable of a clipped view, and "the drag did nothing" otherwise
    // looks identical to "the drag was not delivered".
    int pan_x = 0;
    int pan_y = 0;
    unsigned frames_rendered = 0;
    unsigned loop_iterations = 0;
    // D6: how many times the render loop withheld a present because a protocol
    // frame was still open (MayPresent saw frame_open()). Distinct from "no
    // frame complete yet": a positive count proves the hard frame gate is what
    // is holding a torn picture, so an operator can tell it from a stuck
    // pipeline.
    uint64_t frame_open_block_count = 0;
    // Cumulative inbound bytes; the honest "is the peer sending at all"
    // measure (unlike bandwidth_mbps, which divides by a sparse window).
    size_t inbound_bytes_total = 0;
    // Cumulative time inside Client::Pump with data present, and the number of
    // such calls, so the idle-CPU split between wait and decode is observable.
    double pump_decode_ms = 0.0;
    size_t pump_data_calls = 0;
    size_t outbound_bytes_total = 0;
    double read_ms = 0.0;
    size_t read_calls = 0;
    unsigned input_events_sent = 0;
    // The pending dirty rectangle, in REMOTE-DESKTOP coordinates. Empty means
    // the next frame has nothing to repaint.
    int dirty_left = 0;
    int dirty_top = 0;
    int dirty_right = 0;
    int dirty_bottom = 0;
    // Command-line value for the "screenshot" command. When non-empty the
    // handler writes a BMP of the current view and reports "\"path\":<path>".
    std::string screenshot_path;
    bool session_active = false;
    // The window-owner mode controls. They are kUiCommand items whose only
    // observable effect is the state they flip, so without these fields an
    // injected command answers "injected":1 and nothing can tell a working
    // control from one that dropped the command.
    bool fullscreen = false;
    // 0 = local, 1 = remote, 2 = fullscreen-only (rtsc::ui::WinKeyMode).
    int win_key_mode = 1;
    bool smart_card = true;

    std::string host;
    std::string backend;
    // Pixel statistics for the "surface" command (filled on demand).
    unsigned non_black_pixels = 0;
    unsigned distinct_colours = 0;
    unsigned total_pixels = 0;
    // Sampled render frames for the "frames" command (filled by main()).
    std::vector<unsigned> frame_samples;
    // Number of input events main() successfully sent when it processed this
    // "input" command; the reply reports it so an operator sees the effect.
    int input_injected = 0;
    // Input events the window itself produced (pointer moves, clicks, keys)
    // and the front-end forwarded to the remote session. Kept separate from
    // input_injected: sharing one counter makes a CDP query report the local
    // mouse traffic as if the debug client had injected it.
    unsigned input_forwarded = 0;
    // Whether the server advertised INPUT_FLAG_FASTPATH_INPUT2 and the client
    // therefore frames its input as fast-path (no Share Control Header) instead
    // of slow-path TS_INPUT_PDU_DATA. Written by main() from
    // client.driver().server_supports_fastpath_input().
    bool fastpath_input_supported = false;
    // Capability-gated input drops (batch526). Each counter is produced by
    // Client::EncodeInput/EncodeSlowPathInput when the server did not advertise
    // the matching input capability, so the event never reaches the wire. Without
    // these fields an operator sees "clicks/movement do nothing" with no counter
    // to explain it.
    size_t input_dropped_hwheel = 0;
    size_t input_dropped_relative = 0;
    size_t input_dropped_extended_button = 0;
    // batch529: wheel rotation units lost to the per-event chunk cap.
    size_t input_dropped_wheel_units = 0;
    // Set by main() when an input command fails to parse or to send; the
    // handler reports ok:false with this reason instead of a silent zero.
    std::string input_error;
    // Connection-dialog state, filled by main() while the dialog is open. A
    // CDP-style client can read and write these fields instead of clicking
    // the window, so the dialog is drivable from the debug channel (the
    // channel starts before the dialog, unlike the in-session commands).
    bool dialog_open = false;
    std::string dialog_host;
    std::string dialog_domain;
    std::string dialog_user;
    std::string dialog_password;
    bool dialog_tls_insecure = false;
    // Written by a "dialog_set_field" command and applied by the dialog.
    std::string dialog_pending_field;  // "", "host", "domain", "user",
                                       // "password", "tls"
    std::string dialog_pending_value;
    bool dialog_pending_click = false;  // "dialog_click" with button="connect"
    std::string dialog_click_button;
};

// One decoded input event from an "input" command body. Coordinates are in
// REMOTE-DESKTOP space: the channel is a diagnostic tool, so it must not
// silently reinterpret operator-supplied pixels through the view transform.
struct InputEventSpec {
    enum class Kind : uint8_t {
        kKey,
        kMouseClick,
        kMouseMove,
        kMouseWheel,
        kUnicode,
        // Signed pointer deltas; the front-end turns it into InputEvent::kRelative.
        kMouseRelative,
        // A client-side UI command (menu item, mode toggle). This is what the
        // window backend raises when the operator clicks a menu entry, so an
        // automation client can exercise every control over the debug channel.
        kUiCommand,
    };
    Kind kind = Kind::kKey;
    uint8_t scancode = 0;
    bool release = false;
    bool extended = false;
    int x = 0;
    int y = 0;
    // kMouseRelative: signed pointer deltas (the wire form is two's complement).
    int dx = 0;
    int dy = 0;
    uint8_t button = 0;
    bool down = false;
    int wheel_delta = 0;
    bool horizontal = false;
    uint16_t unicode_code = 0;
    // kUiCommand: the rtsc::ui::kCmd* id the backend would raise.
    uint8_t command = 0;
};

// Executes one command and returns a JSON object body (no enclosing braces),
// exactly as UiDebugHost::Execute promises.
//
// Recognised ops: "ping", "state", "dirty", "surface", "screenshot", "frames",
// "input". Anything else -- including a missing "op" -- answers ok=false with an
// error naming the offending value. That is deliberate: a debugger that silently
// answers "fine" to a typo turns a broken query into a false pass.
std::string ExecuteGuiCommand(const DebugSnapshot& snapshot, const std::string& json_body);

// Returns true if the command body is asking for the pixel-statistics command.
bool CommandRequestsSurface(const std::string& json_body);

// Returns true if the command body is asking for the screenshot command.
bool CommandRequestsScreenshot(const std::string& json_body);

// Extracts the "path" field from a screenshot command body.
bool ScreenshotPath(const std::string& json_body, std::string& path);

// Encodes a top-down RGBA pixel buffer as a 32bpp BMP (BGRA, negative height).
// Returns empty on invalid dimensions.
std::string EncodeBmp32(const uint8_t* rgba, uint32_t width, uint32_t height);

// Serializes the collected frame samples to a JSON array string.
std::string FormatFrameSamples(const std::vector<unsigned>& samples);

// Returns true if the command body is asking for the frame-sample command.
bool CommandRequestsFrames(const std::string& json_body);

// Returns true if the command body is asking for the input-injection command.
bool CommandRequestsInput(const std::string& json_body);

// True when the command asks for the events to be handed to the LOCAL window
// event queue instead of being forwarded to the remote desktop. The default is
// forwarding (that is what a remote session is for); a local injection is how an
// operator drives the client-side view, e.g. a pan gesture, which never reaches
// the wire.
bool InputIsLocal(const std::string& json_body);

// Decodes the "events" array of an input command. Returns false with `error`
// set when any element is malformed, when a mouse coordinate falls outside the
// remote desktop, when the array is empty -- a channel that accepted a typo
// would inject the wrong keystroke into a live session -- or when the decoded
// event count exceeds kMaxInputEvents (batch450: a single "text" element expands
// to two events per UTF-16 unit, so without a cap a 1 MiB body could decode to
// ~2M events and ~100 MB of queued input).
bool ParseInputEvents(const std::string& json_body, int desktop_width,
                      int desktop_height,
                      std::vector<InputEventSpec>& out, std::string& error);

// The decoded-event ceiling for one input command. A legitimate batch (a typed
// phrase, a click sequence) is far below this; it exists so a hostile or buggy
// peer cannot drive the parse + queue memory without bound.
inline constexpr size_t kMaxInputEvents = 64 * 1024;

// Builds the "input" reply body from the number of events the caller injected.
std::string FormatInputReply(int injected);

// Returns true if the command body is asking for the resize command.
bool CommandRequestsResize(const std::string& json_body);

// Extracts "width" and "height" from a resize command. Returns false with
// `error` set when either is missing, zero, negative, or above 65535 -- the
// window surface dimensions are uint16_t, and silently truncating a requested
// 70000 to 4464 would resize to a size the operator never asked for.
bool ResizeRequest(const std::string& json_body, int& width, int& height,
                   std::string& error);

// Builds the "resize" reply body from the dimensions the caller applied.
std::string FormatResizeReply(int width, int height);

// Translates one decoded channel event into the front-end input shape. Returns
// false for a kind the front-end cannot carry. Kept in the library (rather than
// main.cpp) so the mapping -- especially the mouseclick -> kMouseButton rename,
// the button numbering, and the coordinate carry-through -- is covered by the
// unit suite: a channel that silently mapped left to right would inject the
// wrong click into a live session.
bool ToUiInputEvent(const InputEventSpec& spec, rtsc::ui::InputEvent& out);

// Translates a whole decoded array in order. Returns false if any element was
// untranslatable, so the caller never sends a silently truncated sequence.
bool ToUiInputEvents(const std::vector<InputEventSpec>& specs,
                     std::vector<rtsc::ui::InputEvent>& out);

// True when this event is a client-side UI command (a menu item or mode
// toggle) rather than remote input. The two travel different paths: a command
// goes to the window that owns the menus, remote input goes to the encoder.
// Telling them apart at one place keeps the two paths from silently swapping --
// a command routed to the encoder encodes to nothing and vanishes.
bool IsUiCommandEvent(const rtsc::ui::InputEvent& event);


}  // namespace rtsc::debug
