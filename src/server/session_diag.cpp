// Session counter mapping ([MS-RDPEFS]/[MS-RDPECLIP]/[MS-RDPEA]) for the
// per-session diagnostic snapshot (batch546).
//
// This lives outside server.cpp because the mapping -- which channel counter
// lands in which snapshot field -- is the part worth testing. The session
// thread gathers; tests drive real channel objects with the same entry points
// the session uses.
#include "rtsc/server/session_diag.h"

#include "rtsc/channel/cliprdr_server.h"
#include "rtsc/channel/drdynvc_server.h"
#include "rtsc/channel/rdpdr_server.h"
#include "rtsc/channel/rdpgfx_server.h"
#include "rtsc/channel/rdpsnd_server.h"

namespace rtsc::server::diag {

void FillCliprdrCounters(const rtsc::channel::CliprdrServer& c,
                         CliprdrCounters& out) {
    out.monitor_ready = c.monitor_ready_count();
    out.clip_caps = c.clip_caps_count();
    out.client_caps = c.client_caps_count();
    out.remote_format_list = c.remote_format_list_count();
    out.local_format_list = c.local_format_list_count();
    out.format_data_request = c.format_data_request_count();
    out.format_data_applied = c.format_data_applied_count();
    out.format_data_apply_fail = c.format_data_apply_fail_count();
    out.format_list_response = c.format_list_response_count();
    out.format_list_response_received = c.format_list_response_received_count();
    out.temp_directory = c.temp_directory_count();
    out.lock_clipdata = c.lock_clipdata_count();
    out.unlock_clipdata = c.unlock_clipdata_count();
    out.req_timeouts = c.format_request_timeout_count();
    out.malformed_pdu = c.malformed_pdu_count();
    // batch754: request/answer halves of the clipboard sync (see header).
    out.format_data_request_sent = c.format_data_request_sent();
    out.format_data_response = c.format_data_response_sent();
    out.format_data_response_received = c.format_data_response_received();
    out.file_contents_request = c.file_contents_request_received();
    out.file_contents_rejected = c.file_contents_request_rejected();
    out.file_contents_response = c.file_contents_response_sent();
    out.file_contents_response_received = c.file_contents_response_received();
}

void FillRdpdrCounters(const rtsc::channel::RdpdrServer& c, RdpdrCounters& out) {
    out.server_announce = c.server_announce_count();
    out.server_capability = c.server_capability_count();
    out.client_announce = c.client_announce_count();
    out.client_name = c.client_name_count();
    out.clientid_confirm = c.clientid_confirm_count();
    out.user_loggedon = c.user_loggedon_count();
    out.client_capability = c.client_capability_count();
    out.device_list_announce = c.device_list_announce_count();
    out.device_reply = c.device_reply_count();
    out.device_io_request = c.device_io_request_count();
    out.device_io_completion = c.device_io_completion_count();
    out.device_io_timeout = c.device_io_timeout_count();
    out.unknown_completion = c.unknown_completion_count();
    out.out_of_order = c.out_of_order_count();
    out.malformed_pdu = c.malformed_pdu_count();
    out.outstanding = c.outstanding_count();
}

void FillRdpsndCounters(const rtsc::channel::RdpsndServer& c,
                        RdpsndCounters& out) {
    out.server_formats = c.server_formats_count();
    out.client_formats = c.client_formats_count();
    out.training_sent = c.training_sent_count();
    out.training_confirm = c.training_confirm_count();
    out.wave2 = c.wave2_count();
    out.wave_confirm = c.wave_confirm_count();
    out.quality_mode = c.quality_mode_count();
    out.quality_mode_timeout = c.quality_mode_timeout_count();
    out.close_sent = c.close_sent_count();
    out.out_of_order = c.out_of_order_count();
    out.malformed_pdu = c.malformed_pdu_count();
    out.in_flight = c.in_flight();
    out.dropped_blocks = c.dropped_blocks();
    out.bytes_sent = c.bytes_sent();
    // batch797: capture-source health, so a silent stream is attributable.
    out.capture_start_failed = c.capture_start_failed();
    out.capture_device_lost = c.capture_device_lost();
    out.capture_rejected = c.capture_rejected();
}

void FillRdpGfxServerCounters(const rtsc::channel::RdpGfxServer& gfx,
                              const rtsc::channel::DrdynvcServer& dvc,
                              RdpGfxServerCounters& out) {
    out.caps_request = dvc.caps_request_count();
    out.caps_response = dvc.caps_response_count();
    out.create_request = dvc.create_request_count();
    out.create_response = dvc.create_response_count();
    out.frames_sent = gfx.frame_send_count();
    out.advertise_received = gfx.advertise_count();
    out.confirm_sent = gfx.confirm_count();
    out.create_surface_sent = gfx.create_surface_count();
    out.map_surface_sent = gfx.map_surface_count();
    out.reset_graphics_sent = gfx.reset_graphics_count();
    out.frames_in_flight = gfx.frames_in_flight();
    out.client_queue_depth = gfx.client_queue_depth();
    out.acks_suspended = gfx.acknowledgements_suspended();
    out.frame_acknowledge_received = gfx.frame_acknowledge_count();
    out.qoe_frame_acknowledge_received = gfx.qoe_frame_acknowledge_count();
    out.cache_import_offer_received = gfx.cache_import_offer_count();
    out.cache_import_reply_sent = gfx.cache_import_reply_count();
    out.refused_data = dvc.refused_data_count();
    out.drdynvc_malformed = dvc.malformed_pdu_count();
    out.rdpgfx_malformed = gfx.malformed_pdu_count();
    out.drdynvc_close = dvc.close_count();
    out.client_channels = dvc.client_channel_count();
}

}  // namespace rtsc::server::diag
