#pragma once

// Pure formatting for the GUI's per-session diagnostic block.
//
// Why this exists: rtsc_gui is an executable that runs a Win32 message loop, so
// its printf statements cannot be linked into a unit-test target (the suite links
// selected front-end .cpp files explicitly; see CMakeLists.txt). That made every
// new diagnostic field UNVERIFIED against mutation. Extracting only the text
// assembly into this header keeps the printf sites thin and makes the exact
// operator-visible line assertable, following the same split already used by
// rtsc::server::FormatInputStats and tools/rtsc_gui/file_trace.cpp.

#include <cstddef>
#include <string>
#include <cstdint>

#include "rtsc/proto/licensing_machine.h"

namespace rtsc::gui {

struct ClipboardRejectCounters {
    unsigned malformed_pdu = 0;
    unsigned monitor_ready = 0;
    unsigned temp_directory_sent = 0;
    size_t deleted_encoding_context = 0;
    // Inbound-side clipboard PDUs ([MS-RDPECLIP] 2.2.1.3 / 2.2.4.2). A server
    // that stops after capability exchange leaves both at zero, which is
    // indistinguishable from a stall without them.
    unsigned monitor_ready_received = 0;
    unsigned temp_directory_received = 0;
    // batch755: the file-clip half of the clipboard channel ([MS-RDPECLIP]
    // 2.2.4/2.2.5). A server that never answers a File Contents Request, or one
    // whose requests are all rejected, is indistinguishable from a peer that
    // never sent any without these.
    unsigned fc_req_sent = 0;
    unsigned fc_req_recv = 0;
    unsigned fc_rej = 0;
    unsigned fc_resp_sent = 0;
    unsigned fc_resp_recv = 0;
};

std::string FormatClipboardRejectLine(const ClipboardRejectCounters& c);

struct RdpgfxDiagCounters {
    unsigned channel_data = 0;
    unsigned confirm_parse_fail = 0;
    int ready = 0;
    uint32_t cap_version = 0;
    unsigned frames_decoded = 0;
    unsigned frame_acknowledge = 0;
    // [MS-RDPEGFX] 2.2.2.14 cache import offer, and the separate QoE timestamp
    // acknowledge of 2.2.2.10 (a server may send this instead of the plain
    // Frame Acknowledge).
    unsigned cache_import_offer = 0;
    // batch665: CACHE_IMPORT_REPLY ([MS-RDPEGFX] 2.2.2.15). Pairs with the offer
    // above: offer>0 with reply==0 means the server ignored the request.
    unsigned cache_import_reply = 0;
    unsigned qoe_frame_acknowledge = 0;
    // batch551: entries in the Surface to Window Mapping ADM element
    // ([MS-RDPEGFX] 3.3.1.15). The only operator-visible record of
    // window-based surface mapping; zero with a window-based server means the
    // MAP_SURFACE_TO_WINDOW family never reached the client.
    size_t window_mappings = 0;
    // batch557: AVC access units the H.264 decoder rejected. The decoder
    // implements I/IDR slices only, so a real server's P/B frames land here and
    // the picture freezes with every other counter looking healthy.
    size_t avc_decode_fail = 0;
    // RDP_SEGMENTED_DATA structures the bulk decompressor rejected
    // ([MS-RDPEGFX] 2.1). Distinct from confirm_parse_fail: a corrupt segment
    // history versus an unacceptable capability set, with opposite remedies.
    unsigned segmented_decode_fail = 0;
    // Graphics PDUs this client subscribed to but could not decode (declared
    // length disagrees with the body). Distinct from segmented_decode_fail: the
    // channel framing and segment history were fine, so the peer sent an
    // unparseable RDPGFX payload.
    unsigned pdu_parse_fail = 0;
    // RDPGFX headers that could not be identified at all (unknown command id or a
    // pduLength contradicting the buffer). Distinct from pdu_parse_fail: no PDU
    // reaches the payload parser, and every PDU packed behind it in the same
    // channel message is dropped with it.
    unsigned header_parse_fail = 0;
    // batch759: the MAP_SURFACE_TO_OUTPUT mapping ([MS-RDPEGFX] 3.3.1.13).
    // window_mappings counts entries but says nothing about where the surface is
    // mapped; a wrong origin/target shifts the picture with every count healthy.
    uint16_t out_surface_id = 0;
    uint32_t out_origin_x = 0;
    uint32_t out_origin_y = 0;
    uint32_t out_target_width = 0;
    uint32_t out_target_height = 0;
};

std::string FormatRdpgfxDiagLine(const RdpgfxDiagCounters& c);

struct RailDiagCounters {
    unsigned pdus = 0;
    unsigned window_moves = 0;
    unsigned minmax_info = 0;
    unsigned taskbar = 0;
    unsigned langbar = 0;
    unsigned exec = 0;
    unsigned exec_results = 0;
    unsigned app_id_req = 0;
    unsigned app_id_resp = 0;
    // [MS-RDPERP] 2.2.2.8.2 ApplicationId Response Ex: the server that supplies
    // the process image name, i.e. real RemoteApp support.
    unsigned app_id_resp_ex = 0;
    // Server-sent RAIL order types ([MS-RDPERP] 2.2.2.x): Handshake/HandshakeEx
    // mark the session as past the handshake, Syscommand/Sysmenu are the server
    // driving window state. Zero handshake with a non-zero pdu count means the
    // server never started the RAIL session.
    unsigned handshake = 0;
    unsigned handshake_ex = 0;
    // [MS-RDPERP] 2.2.2.6 ClientStatus: the server telling the client its own
    // status changed (e.g. taskbar/minmax state). Zero over a whole session with
    // a non-zero pdu count means the RAIL channel carried orders but the server
    // never exercised the ClientStatus order.
    unsigned client_status = 0;
    unsigned syscommand = 0;
    unsigned sysmenu = 0;
    unsigned incomplete = 0;
    unsigned sent = 0;
    // batch760: the window id that came with ApplicationId Response Ex
    // ([MS-RDPERP] 2.2.2.8.2). The counter only says one arrived; this is where
    // it pointed, which distinguishes a correct RemoteApp mapping.
    bool has_app_id_ex = false;
    uint32_t app_id_ex_window = 0;
};

std::string FormatRailDiagLine(const RailDiagCounters& c);

struct RdpdrIoDiagCounters {
    unsigned create = 0;
    unsigned read = 0;
    unsigned write = 0;
    unsigned close = 0;
    unsigned query_dir = 0;
    unsigned query_vol = 0;
    unsigned query_info = 0;
    unsigned set_info = 0;
    unsigned notify_change = 0;
    unsigned lock_control = 0;
    unsigned control = 0;
    unsigned printer_control = 0;
    unsigned serial_control = 0;
    unsigned unknown_control = 0;
    unsigned printer_io = 0;
    size_t open_printer = 0;
    unsigned serial_io = 0;
    size_t open_serial = 0;
    unsigned smartcard = 0;
    unsigned reassembly_fail = 0;
    // Requests rejected by the smart card backend (fail closed), and devices
    // whose configured local_root does not exist so they are never served.
    unsigned smartcard_reject = 0;
    unsigned device_root_invalid = 0;
    // batch756: drive file handles currently open ([MS-RDPEFS] 3.3.5.1.2). The
    // printer/serial lanes already expose their handle counts; without this a
    // drive redirect that leaks or wedges handles is invisible.
    size_t open_files = 0;
};

std::string FormatRdpdrIoDiagLine(const RdpdrIoDiagCounters& c);

struct RdpusbDiagCounters {
    const char* state = "off";
    unsigned devices_added = 0;
    unsigned devices_skipped = 0;
    unsigned channel_created = 0;
    unsigned add_virtual_channel = 0;
    unsigned add_device = 0;
    unsigned transfer_in = 0;
    unsigned transfer_out = 0;
    unsigned urb_completion = 0;
    unsigned no_ack_urb = 0;
    unsigned io_control = 0;
    unsigned io_control_completion = 0;
    unsigned io_control_overflow = 0;
    unsigned retract_device = 0;
    // batch758: devices currently attached. The added/retracted counts are
    // cumulative, so the live set is what proves a device was released again.
    size_t attached = 0;
};

std::string FormatRdpusbDiagLine(const RdpusbDiagCounters& c);

// batch762: RDGSP gateway tunnel state. The line was a bare printf in main.cpp
// and omitted the two facts that distinguish "tunnel only" from "websocket data
// plane": whether the 101 upgrade completed, and the mapped HRESULT.
struct GatewayDiagCounters {
    int auth_retry = 0;
    int in_retry = 0;
    unsigned frame_backlog_reject = 0;
    bool upgraded = false;
    uint32_t hresult = 0;
};

std::string FormatGatewayLine(const GatewayDiagCounters& c);

// batch795: the licensing phase, which decides whether a session can reach
// active at all. The client machine carries it; before this line nothing did.
struct LicenseDiagCounters {
    rtsc::proto::LicensePhase phase = rtsc::proto::LicensePhase::kInit;
    uint32_t error_code = 0;   // from a failing LICENSE_ERROR_MESSAGE
    std::string error;
};

std::string FormatLicenseLine(const LicenseDiagCounters& c);

struct ApplicationSendCounters {
    unsigned input = 0;
    unsigned channel = 0;
};

std::string FormatApplicationSendLine(const ApplicationSendCounters& c);

struct InputGateCounters {
    size_t dropped_hwheel = 0;
    size_t dropped_relative = 0;
    size_t dropped_extended_button = 0;
    size_t dropped_wheel_units = 0;
};

std::string FormatInputGateLine(const InputGateCounters& c);

struct DataPlaneCounters {
    size_t fastpath_pdus = 0;
    size_t fastpath_updates = 0;
    size_t slowpath_pdus = 0;
    size_t slowpath_updates = 0;
    unsigned rdpgfx_landed_ops = 0;
    uint64_t graphics_applied_ops = 0;
    unsigned renders = 0;
};

std::string FormatDataPlaneLine(const DataPlaneCounters& c);

struct OutboundChannelCounters {
    unsigned user_channel = 0;
    size_t wire_empty = 0;
    size_t write_failed = 0;
    size_t wire_ok = 0;
    size_t unrouted = 0;
};

std::string FormatOutboundChannelLine(const OutboundChannelCounters& c);

struct AudioCounters {
    unsigned server_formats = 0;
    unsigned client_formats = 0;
    unsigned quality_mode = 0;
    unsigned wave2 = 0;
    unsigned confirms = 0;
    unsigned training = 0;
    unsigned close = 0;
    size_t played = 0;
    bool received = false;
};

std::string FormatAudioLine(const AudioCounters& c);

struct AudioRejectCounters {
    unsigned format_reject = 0;
    unsigned wave_reject = 0;
    // batch749: PDUs the handler could not parse at all (short Server Formats /
    // Training / Wave2 bodies, a WaveInfo that does not fit). Distinct from both
    // rejections above: those are well-formed PDUs this client chose not to play.
    unsigned malformed_pdu = 0;
};

std::string FormatAudioRejectLine(const AudioRejectCounters& c);

struct RdpdrAnnounceCounters {
       unsigned server_caps = 0;
       unsigned announce = 0;
       unsigned name = 0;
       unsigned set_volume = 0;
       unsigned query_volume = 0;
       // The RDPDR device-announce handshake ([MS-RDPDR] 2.2.3): the server
       // announces itself (server_announce), the client answers with its
       // capabilities (client_capability), then announces the device list
       // (device_list). The server's per-device reply and the client's
       // DeviceListRemove complete the lane.
       unsigned server_announce = 0;
       unsigned client_capability = 0;
       unsigned device_list = 0;
       unsigned device_reply = 0;
       unsigned device_remove = 0;
   };

std::string FormatRdpdrAnnounceLine(const RdpdrAnnounceCounters& c);

struct PduCounters {
    size_t fast_pdus = 0;
    size_t fast_updates = 0;
    size_t fp_parse_fail = 0;
    size_t fp_reassembly_fail = 0;
    size_t slow_pdus = 0;
    size_t slow_updates = 0;
    size_t slow_parse_fail = 0;
    size_t slow_nongraphics = 0;
    uint64_t applied_ops = 0;
};

std::string FormatPduLine(const PduCounters& c);

struct GraphicsUpdateCounters {
    uint64_t bitmap = 0;
    uint64_t bitmap_reject = 0;
    uint64_t orders = 0;
    uint64_t orders_parse_fail = 0;
    // batch794: primary orders whose variant is unimplemented. They draw
    // nothing and report no dirty rectangle, so the affected block stays stale
    // -- the residual/garbled-frame signal that "the desktop is static" hides.
    uint64_t orders_unsupported = 0;
    uint64_t palette = 0;
    uint64_t palette_reject = 0;
    uint64_t pointer = 0;
    uint64_t pointer_decode_fail = 0;
    // batch559: SURFCMDS commands dropped by the parser or by a decode failure
    // (unknown codecID, truncated TS_BITMAP_DATA_EX). The counter that separates
    // "the server switched codecs" from "the desktop is static".
    uint64_t surface_command_reject = 0;
};

std::string FormatGraphicsUpdateLine(const GraphicsUpdateCounters& c);

struct ClipboardSummaryCounters {
    bool long_names = false;
    size_t remote_formats = 0;
    unsigned caps_sent = 0;
    unsigned server_caps = 0;
    unsigned remote_lists = 0;
    unsigned local_lists = 0;
    unsigned resp_sent = 0;
    unsigned resp_recv = 0;
    bool resp_ok = false;
    unsigned data_req = 0;
    unsigned data_resp_sent = 0;
    unsigned data_resp = 0;
    unsigned file_list_recv = 0;
unsigned timeouts = 0;
   unsigned cap_rejects = 0;
    // Format Data Requests released by a timeout: the single request slot was
    // freed without an answer, so the local clipboard did not follow the remote
    // content. Distinct from `timeouts`, which counts stalled file transfers.
    unsigned req_timeouts = 0;
    // Remote clipboard content that could not be written to the local
    // clipboard, so a paste returns the previous content. Non-zero means
    // the copy from the remote session did not land.
    unsigned apply_fail = 0;
    std::string temp_dir;
    unsigned locks = 0;
    unsigned unlocks = 0;
};

std::string FormatClipboardSummaryLine(const ClipboardSummaryCounters& c);

struct DvcdiagnosticCounters {
    bool drdynvc_ready = false;
    unsigned caps_req = 0;
    unsigned caps_rsp = 0;
    unsigned created_req = 0;
    unsigned created_rsp = 0;
    size_t pending = 0;
    bool rdpgfx_channel_opened = false;
    bool rdpgfx_ready = false;
    unsigned advertise = 0;
    unsigned confirm = 0;
    // batch761: the protocol revision both sides agreed on. gates the priority
    // charge form (>=2) and compressed DVC data (>=3), so a mismatch shows up as
    // refusals with no version visible.
    uint16_t negotiated_version = 0;
};

std::string FormatDvcDiagLine(const DvcdiagnosticCounters& c);

struct DvcFailureCounters {
    unsigned reassembly_fail = 0;
    unsigned compressed_data = 0;
    unsigned compressed_failure = 0;
    unsigned refused_data = 0;
    unsigned refused_close = 0;
};

std::string FormatDvcFailureLine(const DvcFailureCounters& c);

std::string FormatServerCreateLine(unsigned server_create_req);

std::string FormatDisplayControlLine(unsigned layouts);

std::string FormatUnicodeGateLine(size_t dropped_unicode);

}  // namespace rtsc::gui
