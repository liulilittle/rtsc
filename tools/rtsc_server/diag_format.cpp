// Per-session diagnostic formatting for the RTSC server. The host prints one
// line per live session; the text lives here so it is unit-tested and the call
// site stays a thin printf.
#include "diag_format.h"

namespace rtsc::server::diag {

std::string FormatSessionDiagLine(const SessionDiagSample& s) {
    std::string line = "session " + std::to_string(s.session_id) + ":";
    if (s.has_cliprdr) {
        line += " cliprdr(monitor_ready=" +
                std::to_string(s.cliprdr.monitor_ready) + " caps=" +
                std::to_string(s.cliprdr.clip_caps) + "/" +
                std::to_string(s.cliprdr.client_caps) +
                " remote_lists=" + std::to_string(s.cliprdr.remote_format_list) +
                " local_lists=" + std::to_string(s.cliprdr.local_format_list) +
                " data_req=" + std::to_string(s.cliprdr.format_data_request) +
                " data_applied=" +
                std::to_string(s.cliprdr.format_data_applied) +
                " apply_fail=" +
                std::to_string(s.cliprdr.format_data_apply_fail) +
                " resp=" + std::to_string(s.cliprdr.format_list_response) +
                "/" + std::to_string(s.cliprdr.format_list_response_received) +
                " temp_dir=" + std::to_string(s.cliprdr.temp_directory) +
                " locks=" + std::to_string(s.cliprdr.lock_clipdata) + "/" +
                std::to_string(s.cliprdr.unlock_clipdata) +
                " req_timeouts=" + std::to_string(s.cliprdr.req_timeouts) +
                // batch754: request/answer halves of the clipboard sync.
                " data_req_sent=" +
                std::to_string(s.cliprdr.format_data_request_sent) +
                " data_resp=" + std::to_string(s.cliprdr.format_data_response) +
                " data_resp_recv=" +
                std::to_string(s.cliprdr.format_data_response_received) +
                " fc_req=" + std::to_string(s.cliprdr.file_contents_request) +
                " fc_rej=" + std::to_string(s.cliprdr.file_contents_rejected) +
                " fc_resp=" +
                std::to_string(s.cliprdr.file_contents_response) +
                " fc_resp_recv=" +
                std::to_string(s.cliprdr.file_contents_response_received) +
                " malformed=" + std::to_string(s.cliprdr.malformed_pdu) + ")";
    }
    if (s.has_rdpdr) {
        line += " rdpdr(announce=" + std::to_string(s.rdpdr.server_announce) +
                " srv_caps=" + std::to_string(s.rdpdr.server_capability) +
                " client_announce=" + std::to_string(s.rdpdr.client_announce) +
                " name=" + std::to_string(s.rdpdr.client_name) +
                " confirm=" + std::to_string(s.rdpdr.clientid_confirm) +
                " user_loggedon=" + std::to_string(s.rdpdr.user_loggedon) +
                " caps=" + std::to_string(s.rdpdr.client_capability) +
                " list=" + std::to_string(s.rdpdr.device_list_announce) +
                " reply=" + std::to_string(s.rdpdr.device_reply) +
                " io=" + std::to_string(s.rdpdr.device_io_request) + "/" +
                std::to_string(s.rdpdr.device_io_completion) +
                " io_timeout=" + std::to_string(s.rdpdr.device_io_timeout) +
                " unknown_completion=" +
                std::to_string(s.rdpdr.unknown_completion) +
                " out_of_order=" + std::to_string(s.rdpdr.out_of_order) +
                " outstanding=" + std::to_string(s.rdpdr.outstanding) +
                " malformed=" + std::to_string(s.rdpdr.malformed_pdu) + ")";
    }
    if (s.has_rdpsnd) {
        line += " rdpsnd(formats=" + std::to_string(s.rdpsnd.server_formats) +
                "/" + std::to_string(s.rdpsnd.client_formats) +
                " training=" + std::to_string(s.rdpsnd.training_sent) + "/" +
                std::to_string(s.rdpsnd.training_confirm) +
                " wave2=" + std::to_string(s.rdpsnd.wave2) +
                " wave_confirm=" + std::to_string(s.rdpsnd.wave_confirm) +
                " qm=" + std::to_string(s.rdpsnd.quality_mode) + "/" +
                std::to_string(s.rdpsnd.quality_mode_timeout) +
                " close=" + std::to_string(s.rdpsnd.close_sent) +
                " out_of_order=" + std::to_string(s.rdpsnd.out_of_order) +
                " malformed=" + std::to_string(s.rdpsnd.malformed_pdu) +
                " in_flight=" + std::to_string(s.rdpsnd.in_flight) +
                " dropped=" + std::to_string(s.rdpsnd.dropped_blocks) +
                " bytes_sent=" + std::to_string(s.rdpsnd.bytes_sent) +
                // batch797: why the stream is silent when it is.
                " capture(start_failed=" +
                std::to_string(s.rdpsnd.capture_start_failed) +
                " device_lost=" +
                std::to_string(s.rdpsnd.capture_device_lost) +
                " rejected=" + std::to_string(s.rdpsnd.capture_rejected) + ")";
    }
    if (s.has_rdpgfx) {
        line += " rdpgfx(caps=" + std::to_string(s.rdpgfx.caps_request) +
                "/" + std::to_string(s.rdpgfx.caps_response) +
                " create=" + std::to_string(s.rdpgfx.create_request) +
                "/" + std::to_string(s.rdpgfx.create_response) +
                " advertise=" + std::to_string(s.rdpgfx.advertise_received) +
                " confirm=" + std::to_string(s.rdpgfx.confirm_sent) +
                " create_surface=" + std::to_string(s.rdpgfx.create_surface_sent) +
                " map_surface=" + std::to_string(s.rdpgfx.map_surface_sent) +
                " reset_gfx=" + std::to_string(s.rdpgfx.reset_graphics_sent) +
                " frames=" + std::to_string(s.rdpgfx.frames_sent) +
                " ack=" + std::to_string(s.rdpgfx.frame_acknowledge_received) +
                "/" + std::to_string(s.rdpgfx.qoe_frame_acknowledge_received) +
                " cache_import=" +
                std::to_string(s.rdpgfx.cache_import_offer_received) + "/" +
                std::to_string(s.rdpgfx.cache_import_reply_sent) +
                " in_flight=" + std::to_string(s.rdpgfx.frames_in_flight) +
                " qdepth=" + std::to_string(s.rdpgfx.client_queue_depth) +
                (s.rdpgfx.acks_suspended ? " suspended" : "") +
                " refused_data=" + std::to_string(s.rdpgfx.refused_data) +
                " drdynvc_malformed=" +
                std::to_string(s.rdpgfx.drdynvc_malformed) +
                " close=" + std::to_string(s.rdpgfx.drdynvc_close) +
                " client_channels=" +
                std::to_string(s.rdpgfx.client_channels) +
                " malformed=" + std::to_string(s.rdpgfx.rdpgfx_malformed) + ")";
    }
    return line;
}

}  // namespace rtsc::server::diag
