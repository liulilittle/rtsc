#include "diag_format.h"

#include <string>

namespace rtsc::gui {

std::string FormatClipboardRejectLine(const ClipboardRejectCounters& c) {
    return std::string("clipboard rejects: malformed=") +
           std::to_string(c.malformed_pdu) + " monitor_ready=" +
           std::to_string(c.monitor_ready) + " temp_dir_sent=" +
           std::to_string(c.temp_directory_sent) + " deleted_ctx=" +
           std::to_string(c.deleted_encoding_context) +
           " monitor_ready_recv=" +
           std::to_string(c.monitor_ready_received) + " temp_dir_recv=" +
           std::to_string(c.temp_directory_received) +
           // batch755: the file-clip half (see ClipboardRejectCounters).
           " fc_req_sent=" + std::to_string(c.fc_req_sent) +
           " fc_req_recv=" + std::to_string(c.fc_req_recv) +
           " fc_rej=" + std::to_string(c.fc_rej) +
           " fc_resp_sent=" + std::to_string(c.fc_resp_sent) +
           " fc_resp_recv=" + std::to_string(c.fc_resp_recv);
}

std::string FormatRdpgfxDiagLine(const RdpgfxDiagCounters& c) {
    // cap_version is the only hexadecimal field in this block; every other
    // field is decimal, so a reader can tell a version from a count.
    std::string version = "0x";
    static const char* kHex = "0123456789abcdef";
    for (int shift = 28; shift >= 0; shift -= 4) {
        version.push_back(kHex[(c.cap_version >> shift) & 0xFu]);
    }
    return std::string("rdpgfx: channel_data=") +
           std::to_string(c.channel_data) + " confirm_parse_fail=" +
           std::to_string(c.confirm_parse_fail) + " ready=" +
           std::to_string(c.ready) + " cap_version=" + version +
           " frames_decoded=" + std::to_string(c.frames_decoded) +
           " frame_ack=" + std::to_string(c.frame_acknowledge) +
             " cache_import_offer=" + std::to_string(c.cache_import_offer) +
           " cache_import_reply=" + std::to_string(c.cache_import_reply) +
             " qoe_frame_ack=" + std::to_string(c.qoe_frame_acknowledge) +
             " window_mappings=" + std::to_string(c.window_mappings) +
              " avc_decode_fail=" + std::to_string(c.avc_decode_fail) +
            " segmented_decode_fail=" +
            std::to_string(c.segmented_decode_fail) + " pdu_parse_fail=" +
           std::to_string(c.pdu_parse_fail) + " header_parse_fail=" +
           std::to_string(c.header_parse_fail) +
           // batch759: the MAP_SURFACE_TO_OUTPUT mapping (see the header).
           " out_sid=" + std::to_string(c.out_surface_id) +
           " out_origin=" + std::to_string(c.out_origin_x) + "," +
           std::to_string(c.out_origin_y) +
           " out_target=" + std::to_string(c.out_target_width) + "x" +
           std::to_string(c.out_target_height);
}

std::string FormatRailDiagLine(const RailDiagCounters& c) {
    return std::string("rail: pdus=") + std::to_string(c.pdus) +
           " window_moves=" + std::to_string(c.window_moves) +
           " minmax=" + std::to_string(c.minmax_info) +
           " taskbar=" + std::to_string(c.taskbar) +
           " langbar=" + std::to_string(c.langbar) +
           " exec=" + std::to_string(c.exec) +
           " exec_results=" + std::to_string(c.exec_results) +
           " appid_req=" + std::to_string(c.app_id_req) +
           " appid_resp=" + std::to_string(c.app_id_resp) +
           // A distinct PDU ([MS-RDPERP] 2.2.2.8.2): the server that returns
           // the RemoteApp process image name. Merging it into appid_resp would
           // hide whether real RemoteApp support was exercised.
           " appid_resp_ex=" + std::to_string(c.app_id_resp_ex) +
           // batch760: the extended id's target window (see the header).
           (c.has_app_id_ex ? " has_appid_ex=yes" : " has_appid_ex=no") +
           (c.has_app_id_ex ? " appid_ex_win=0x" + [&] {
               std::string s = std::to_string(c.app_id_ex_window);
               return s;
           }() : std::string()) +
           " handshake=" + std::to_string(c.handshake) + " handshake_ex=" +
           std::to_string(c.handshake_ex) + " client_status=" +
           std::to_string(c.client_status) + " syscommand=" +
           std::to_string(c.syscommand) + " sysmenu=" +
           std::to_string(c.sysmenu) +
           " incomplete=" + std::to_string(c.incomplete) +
           " sent=" + std::to_string(c.sent);
}

std::string FormatRdpdrIoDiagLine(const RdpdrIoDiagCounters& c) {
    return std::string("rdpdr io: create=") + std::to_string(c.create) +
           " read=" + std::to_string(c.read) + " write=" +
           std::to_string(c.write) + " close=" + std::to_string(c.close) +
           " querydir=" + std::to_string(c.query_dir) +
           " queryvol=" + std::to_string(c.query_vol) +
           " queryinfo=" + std::to_string(c.query_info) +
           " setinfo=" + std::to_string(c.set_info) +
           " notify=" + std::to_string(c.notify_change) +
           " lock=" + std::to_string(c.lock_control) +
           " control=" + std::to_string(c.control) +
           "(printer=" + std::to_string(c.printer_control) +
           " serial=" + std::to_string(c.serial_control) +
           " unknown=" + std::to_string(c.unknown_control) + ") " +
           "printer_io=" + std::to_string(c.printer_io) + "/" +
           std::to_string(c.open_printer) +
           " serial_io=" + std::to_string(c.serial_io) + "/" +
           std::to_string(c.open_serial) +
           " scard=" + std::to_string(c.smartcard) +
           " reasm_fail=" + std::to_string(c.reassembly_fail) +
           // Smart card rejections and unroutable device roots are the two
           // fail-closed paths: a non-zero value means an I/O request was
           // answered with nothing rather than with a wrong result.
           " scard_reject=" + std::to_string(c.smartcard_reject) +
           " root_invalid=" + std::to_string(c.device_root_invalid) +
           // batch756: open drive file handles (see RdpdrIoDiagCounters).
           " open_files=" + std::to_string(c.open_files);
}

std::string FormatRdpusbDiagLine(const RdpusbDiagCounters& c) {
    return std::string("rdpusb: ") + (c.state != nullptr ? c.state : "off") +
           ", devices added=" + std::to_string(c.devices_added) +
           " skipped=" + std::to_string(c.devices_skipped) +
           " channel_created=" + std::to_string(c.channel_created) +
           " add_vchannel=" + std::to_string(c.add_virtual_channel) +
           " add_device=" + std::to_string(c.add_device) +
           " xfer_in=" + std::to_string(c.transfer_in) +
           " xfer_out=" + std::to_string(c.transfer_out) +
           " urb_done=" + std::to_string(c.urb_completion) +
           " urb_no_ack=" + std::to_string(c.no_ack_urb) +
           " ioctl=" + std::to_string(c.io_control) +
           " ioctl_done=" + std::to_string(c.io_control_completion) +
           " ioctl_overflow=" + std::to_string(c.io_control_overflow) +
           " retract=" + std::to_string(c.retract_device) +
           // batch758: live attached set (see RdpusbDiagCounters).
           ", attached=" + std::to_string(c.attached);
}

std::string FormatApplicationSendLine(const ApplicationSendCounters& c) {
    return std::string("application sends: input=") +
           std::to_string(c.input) + " channel=" + std::to_string(c.channel);
}

std::string FormatInputGateLine(const InputGateCounters& c) {
    return std::string("input gates: dropped_hwheel=") +
           std::to_string(c.dropped_hwheel) + " dropped_relative=" +
           std::to_string(c.dropped_relative) +
           " dropped_extended_button=" +
           std::to_string(c.dropped_extended_button) +
           " dropped_wheel_units=" + std::to_string(c.dropped_wheel_units);
}

std::string FormatDataPlaneLine(const DataPlaneCounters& c) {
    return std::string("data-plane: fastpath_pdus=") +
           std::to_string(c.fastpath_pdus) + " fastpath_updates=" +
           std::to_string(c.fastpath_updates) + " slowpath_pdus=" +
           std::to_string(c.slowpath_pdus) + " slowpath_updates=" +
           std::to_string(c.slowpath_updates) + " rdpgfx_landed_ops=" +
           std::to_string(c.rdpgfx_landed_ops) + " graphics_applied_ops=" +
           std::to_string(c.graphics_applied_ops) + " renders=" +
           std::to_string(c.renders);
}

std::string FormatOutboundChannelLine(const OutboundChannelCounters& c) {
    return std::string("outbound-ch: user_channel=") +
           std::to_string(c.user_channel) + " wire_empty=" +
           std::to_string(c.wire_empty) + " write_failed=" +
           std::to_string(c.write_failed) + " wire_ok=" +
           std::to_string(c.wire_ok) + " unrouted=" +
           std::to_string(c.unrouted);
}

std::string FormatAudioLine(const AudioCounters& c) {
    return std::string("audio: server_formats=") +
           std::to_string(c.server_formats) + " client_formats=" +
           std::to_string(c.client_formats) + " quality_mode=" +
           std::to_string(c.quality_mode) + " wave2=" +
           std::to_string(c.wave2) + " confirms=" +
           std::to_string(c.confirms) + " training=" +
           std::to_string(c.training) + " close=" + std::to_string(c.close) +
           " played=" + std::to_string(c.played) +
           std::string(" received=") + (c.received ? "yes" : "no");
}

std::string FormatAudioRejectLine(const AudioRejectCounters& c) {
    return std::string("audio rejects: format_reject=") +
           std::to_string(c.format_reject) + " wave_reject=" +
           std::to_string(c.wave_reject) + " malformed_pdu=" +
           std::to_string(c.malformed_pdu);
}

std::string FormatRdpdrAnnounceLine(const RdpdrAnnounceCounters& c) {
       return std::string("rdpdr announce: server_caps=") +
              std::to_string(c.server_caps) + " announce=" +
              std::to_string(c.announce) + " name=" + std::to_string(c.name) +
              " set_volume=" + std::to_string(c.set_volume) +
              " query_volume=" + std::to_string(c.query_volume) +
              " server_announce=" + std::to_string(c.server_announce) +
              " client_capability=" + std::to_string(c.client_capability) +
              " device_list=" + std::to_string(c.device_list) +
              " device_reply=" + std::to_string(c.device_reply) +
              " device_remove=" + std::to_string(c.device_remove);
   }

std::string FormatPduLine(const PduCounters& c) {
    return std::string("pdus: fast=") + std::to_string(c.fast_pdus) + "/" +
           std::to_string(c.fast_updates) + " fp_parse_fail=" +
           std::to_string(c.fp_parse_fail) + " reasm_fail=" +
           std::to_string(c.fp_reassembly_fail) + " slow=" +
           std::to_string(c.slow_pdus) + "/" + std::to_string(c.slow_updates) +
           " slow_parse_fail=" + std::to_string(c.slow_parse_fail) +
           " nongraphics=" + std::to_string(c.slow_nongraphics) +
           " ops=" + std::to_string(c.applied_ops);
}

std::string FormatGraphicsUpdateLine(const GraphicsUpdateCounters& c) {
    return std::string("graphics updates: bitmap=") +
           std::to_string(c.bitmap) + "(bitmap_reject=" +
           std::to_string(c.bitmap_reject) + ") orders=" +
           std::to_string(c.orders) + "(orders_parse_fail=" +
           std::to_string(c.orders_parse_fail) +
           ",orders_unsupported=" + std::to_string(c.orders_unsupported) + ")" +
           " palette=" +
           std::to_string(c.palette) + "(palette_reject=" +
           std::to_string(c.palette_reject) + ") pointer=" +
              std::to_string(c.pointer) + "(ptr_decode_fail=" +
              std::to_string(c.pointer_decode_fail) + ") surfcmd_reject=" +
              std::to_string(c.surface_command_reject);
   }

std::string FormatClipboardSummaryLine(const ClipboardSummaryCounters& c) {
    return std::string("clipboard: long_names=") +
           (c.long_names ? "yes" : "no") +
           " remote_formats=" + std::to_string(c.remote_formats) +
           " caps_sent=" + std::to_string(c.caps_sent) +
           " server_caps=" + std::to_string(c.server_caps) +
           " remote_lists=" + std::to_string(c.remote_lists) +
           " local_lists=" + std::to_string(c.local_lists) +
           " resp_sent=" + std::to_string(c.resp_sent) +
           " resp_recv=" + std::to_string(c.resp_recv) +
           " resp_ok=" + (c.resp_ok ? "yes" : "no") +
           " data_req=" + std::to_string(c.data_req) +
           " data_resp_sent=" + std::to_string(c.data_resp_sent) +
           " data_resp=" + std::to_string(c.data_resp) +
           " file_list_recv=" + std::to_string(c.file_list_recv) +
           " timeouts=" + std::to_string(c.timeouts) +
           " req_timeouts=" + std::to_string(c.req_timeouts) +
           " cap_rejects=" + std::to_string(c.cap_rejects) +
           " apply_fail=" + std::to_string(c.apply_fail) +
           " temp_dir=" + c.temp_dir + " locks=" + std::to_string(c.locks) +
           "/" + std::to_string(c.unlocks);
}

std::string FormatDvcDiagLine(const DvcdiagnosticCounters& c) {
    return std::string("drdynvc: ready=") +
           (c.drdynvc_ready ? "1" : "0") + " caps_req=" +
           std::to_string(c.caps_req) + " caps_rsp=" +
           std::to_string(c.caps_rsp) + " created_req=" +
           std::to_string(c.created_req) + " created_rsp=" +
           std::to_string(c.created_rsp) + " pending=" +
           std::to_string(c.pending) +
           "; rdpgfx: channel_opened=" +
           (c.rdpgfx_channel_opened ? "1" : "0") + " ready=" +
           (c.rdpgfx_ready ? "1" : "0") + " advertise=" +
           std::to_string(c.advertise) + " confirm=" +
           std::to_string(c.confirm) +
           // batch761: the negotiated protocol version (see the header).
           " ver=" + std::to_string(c.negotiated_version);
}

std::string FormatDvcFailureLine(const DvcFailureCounters& c) {
    return std::string("drdynvc: reasm_fail=") +
           std::to_string(c.reassembly_fail) + " compressed_data=" +
           std::to_string(c.compressed_data) + " compressed_fail=" +
           std::to_string(c.compressed_failure) + " refused_data=" +
           std::to_string(c.refused_data) + " refused_close=" +
           std::to_string(c.refused_close);
}

std::string FormatServerCreateLine(unsigned server_create_req) {
    return std::string("drdynvc: server_create_req=") +
           std::to_string(server_create_req);
}

std::string FormatDisplayControlLine(unsigned layouts) {
    return std::string("display-control: layouts=") + std::to_string(layouts);
}

std::string FormatUnicodeGateLine(size_t dropped_unicode) {
    return std::string("input gates unicode: dropped_unicode=") +
           std::to_string(dropped_unicode);
}

std::string FormatGatewayLine(const GatewayDiagCounters& c) {
    return std::string("gateway: auth_retry=") +
           std::to_string(c.auth_retry) + " in_retry=" +
           std::to_string(c.in_retry) + " frame_backlog_reject=" +
           std::to_string(c.frame_backlog_reject) +
           // batch762: whether the 101 websocket upgrade completed, and the
           // mapped HRESULT (0 when the handshake did not fail).
           (c.upgraded ? " upgraded=yes" : " upgraded=no") +
           " hresult=0x" + [&] {
               static const char* kHex = "0123456789abcdef";
               std::string s;
               for (int shift = 28; shift >= 0; shift -= 4) {
                   s.push_back(kHex[(c.hresult >> shift) & 0xFu]);
               }
               size_t first = s.find_first_not_of('0');
               return first == std::string::npos ? std::string("0") : s.substr(first);
           }();
}

std::string FormatLicenseLine(const LicenseDiagCounters& c) {
    return std::string("license: phase=") + rtsc::proto::to_string(c.phase) +
           " error_code=0x" + [&] {
               static const char* kHex = "0123456789abcdef";
               std::string s;
               for (int shift = 28; shift >= 0; shift -= 4) {
                   s.push_back(kHex[(c.error_code >> shift) & 0xFu]);
               }
               size_t first = s.find_first_not_of('0');
               return first == std::string::npos ? std::string("0") : s.substr(first);
           }() +
           (c.error.empty() ? std::string() : " error=" + c.error);
}

}  // namespace rtsc::gui
