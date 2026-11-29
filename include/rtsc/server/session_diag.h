// Per-session diagnostic counters for the RTSC server (batch545).
//
// The session thread is the sole writer: it snapshots its own cliprdr/rdpdr/
// rdpsnd handlers into one of these PODs. The host reads a copy, so every
// field is trivially copyable and no atomic is needed per field.
#ifndef RTSC_SERVER_SESSION_DIAG_H_
#define RTSC_SERVER_SESSION_DIAG_H_

#include <cstddef>
#include <cstdint>

namespace rtsc::channel {
class CliprdrServer;
class RdpdrServer;
class RdpsndServer;
class DrdynvcServer;
class RdpGfxServer;
}  // namespace rtsc::channel

namespace rtsc::server::diag {

struct CliprdrCounters {
    unsigned monitor_ready = 0;
    unsigned clip_caps = 0;
    unsigned client_caps = 0;
    unsigned remote_format_list = 0;
    unsigned local_format_list = 0;
    unsigned format_data_request = 0;
    unsigned format_data_applied = 0;
    unsigned format_data_apply_fail = 0;
    unsigned format_list_response = 0;
    unsigned format_list_response_received = 0;
    unsigned temp_directory = 0;
    unsigned lock_clipdata = 0;
unsigned unlock_clipdata = 0;
   // Format Data Requests released by a timeout: the single request slot was
   // freed without an answer, so the remote clipboard never arrived. Distinct
   // from a slow client, which shows data_applied>0 eventually.
unsigned req_timeouts = 0;
    unsigned malformed_pdu = 0;
    // batch754: the request/answer halves of the clipboard sync. data_req alone
    // cannot tell "the client never answered" from "the answer arrived and was
    // dropped"; a flood of FILECONTENTS requests is likewise invisible.
    unsigned format_data_request_sent = 0;
    unsigned format_data_response = 0;
    unsigned format_data_response_received = 0;
    unsigned file_contents_request = 0;
    unsigned file_contents_rejected = 0;
    unsigned file_contents_response = 0;
    unsigned file_contents_response_received = 0;
};

struct RdpdrCounters {
    unsigned server_announce = 0;
    unsigned server_capability = 0;
    unsigned client_announce = 0;
    unsigned client_name = 0;
    unsigned clientid_confirm = 0;
    // DR_CORE_USER_LOGGEDON ([MS-RDPEFS] 2.2.2.4): the server tells the client
    // the user session is ready. Counted by RdpdrServer::SendUserLoggedOn;
    // without a snapshot field the line could not show whether it was sent.
    unsigned user_loggedon = 0;
    unsigned client_capability = 0;
    unsigned device_list_announce = 0;
    unsigned device_reply = 0;
    unsigned device_io_request = 0;
    unsigned device_io_completion = 0;
    unsigned device_io_timeout = 0;
    unsigned unknown_completion = 0;
    unsigned out_of_order = 0;
    unsigned malformed_pdu = 0;
    size_t outstanding = 0;
};

struct RdpsndCounters {
    unsigned server_formats = 0;
    unsigned client_formats = 0;
    unsigned training_sent = 0;
    unsigned training_confirm = 0;
    unsigned wave2 = 0;
    unsigned wave_confirm = 0;
    unsigned quality_mode = 0;
    unsigned quality_mode_timeout = 0;
    unsigned close_sent = 0;
    unsigned out_of_order = 0;
    unsigned malformed_pdu = 0;
    // batch751: the streaming window ([MS-RDPEA] design 7.1 FP3). A peer that
    // stops answering Wave Confirm fills the window while a silent capture
    // source never reaches it; wave2>0 with wave_confirm==0 is ambiguous without
    // these.
    size_t in_flight = 0;
    unsigned dropped_blocks = 0;
    size_t bytes_sent = 0;
    // batch797: the health of the capture source itself. wave2==0 with a
    // started handler is ambiguous between "the engine gave no data" and
    // "the source was refused / lost its device"; these three lanes separate
    // them. Counted by RdpsndServer from the source's CaptureStats.
    unsigned capture_start_failed = 0;
    unsigned capture_device_lost = 0;
    unsigned capture_rejected = 0;
};

// RDPGFX / drdynvc server-side counters ([MS-RDPEGFX] / [MS-RDPEDYC]). Without
// these a session that streamed no graphics was indistinguishable from one whose
// Graphics channel never opened.
struct RdpGfxServerCounters {
    unsigned caps_request = 0;
    unsigned caps_response = 0;
    unsigned create_request = 0;
    unsigned create_response = 0;
    unsigned frames_sent = 0;
    unsigned advertise_received = 0;
    unsigned confirm_sent = 0;
    // CREATE_SURFACE / MAP_SURFACE_TO_OUTPUT sent for the primary surface. Both
    // are zero on a session whose frames the client silently dropped.
    unsigned create_surface_sent = 0;
    unsigned map_surface_sent = 0;
    // RESET_GRAPHICS sent for this channel session, and the flow-control state
    // ([MS-RDPEGFX] 3.2.1.2): frames awaiting acknowledgement plus the client's
    // last reported queue depth. A server that ignored FRAME_ACKNOWLEDGE left
    // these at zero forever.
    unsigned reset_graphics_sent = 0;
    uint32_t frames_in_flight = 0;
    uint32_t client_queue_depth = 0;
    bool acks_suspended = false;
    unsigned frame_acknowledge_received = 0;
    unsigned qoe_frame_acknowledge_received = 0;
    unsigned cache_import_offer_received = 0;
    // CACHE_IMPORT_REPLY sent in answer ([MS-RDPEGFX] 3.2.5.16 MUST respond).
    unsigned cache_import_reply_sent = 0;
    unsigned refused_data = 0;
    // The two reject counters come from different protocol layers and must stay
    // separate: [MS-RDPEDYC] framing / unknown-command drops happen in the DVC
    // transport, while RDPGFX PDU rejects happen in the graphics handler. One
    // folded number cannot tell a broken channel from a broken payload.
    unsigned drdynvc_malformed = 0;
    unsigned rdpgfx_malformed = 0;
    // CLOSE PDUs this server received ([MS-RDPEDYC] 2.2.4), including those for
    // a channel it never opened. Zero means the peer closed channels exactly as
    // negotiated; a non-zero value with create_request==create_response means
    // the peer is driving a channel state that differs from ours.
    unsigned drdynvc_close = 0;
    // Dynamic channels the *peer* opened through our create handler. Distinct
    // from create_request/create_response, which count the ones this server
    // opened; without it a client-pushed channel is invisible.
    unsigned client_channels = 0;
};

struct SessionDiagSample {
    uint32_t session_id = 0;
    bool has_cliprdr = false;
    bool has_rdpdr = false;
    bool has_rdpsnd = false;
    bool has_rdpgfx = false;
    CliprdrCounters cliprdr;
    RdpdrCounters rdpdr;
    RdpsndCounters rdpsnd;
    RdpGfxServerCounters rdpgfx;
};

// Counter mapping. Defined in src/server/session_diag.cpp so the mapping --
// not only the text -- is covered by rtsc_server_diag_format_tests.
void FillCliprdrCounters(const rtsc::channel::CliprdrServer& c,
                         CliprdrCounters& out);
void FillRdpdrCounters(const rtsc::channel::RdpdrServer& c, RdpdrCounters& out);
void FillRdpsndCounters(const rtsc::channel::RdpsndServer& c,
                        RdpsndCounters& out);
void FillRdpGfxServerCounters(const rtsc::channel::RdpGfxServer& t,
                              const rtsc::channel::DrdynvcServer& d,
                              RdpGfxServerCounters& out);

}  // namespace rtsc::server::diag

#endif  // RTSC_SERVER_SESSION_DIAG_H_
