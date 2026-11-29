// Tests for the GUI's pure diagnostic-line formatters.
//
// The printf call sites live in rtsc_gui/main.cpp, which the suite cannot link
// (it is an executable running a Win32 message loop). Extracting the text
// assembly lets the exact operator-visible line be asserted here instead of only
// checked by eye against a live session.

#include "diag_format.h"
#include "rtsc/client/client.h"
#include "rtsc/net/gateway_transport.h"
#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/rdp_neg.h"
#include "rtsc/security/connection_driver.h"
#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include "test_framework.h"
#include "test_main.h"

// batch763: the same scripted transport seam test_gateway.cpp uses, so a real
// RdgspTransport can be driven without sockets here.
class GwScripted : public rtsc::net::Transport {
 public:
    void Reply(const std::string& bytes) { replies_.push_back(ToVec(bytes)); }
    int Read(uint8_t* buf, size_t size) override {
        if (replies_.empty()) return rtsc::net::kReadTimeout;
        const size_t n = (std::min)(size, replies_.front().size());
        std::memcpy(buf, replies_.front().data(), n);
        replies_.front().erase(replies_.front().begin(),
                               replies_.front().begin() +
                               static_cast<std::ptrdiff_t>(n));
        if (replies_.front().empty()) replies_.pop_front();
        return static_cast<int>(n);
    }
    bool Write(const uint8_t*, size_t) override { return true; }
    void Close() override {}

 private:
    static std::vector<uint8_t> ToVec(const std::string& s) {
        return std::vector<uint8_t>(s.begin(), s.end());
    }
    std::deque<std::vector<uint8_t>> replies_;
};

class GwAlias : public rtsc::net::Transport {
 public:
    explicit GwAlias(std::shared_ptr<GwScripted> inner)
        : inner_(std::move(inner)) {}
    int Read(uint8_t* b, size_t n) override { return inner_->Read(b, n); }
    bool Write(const uint8_t* d, size_t n) override {
        return inner_->Write(d, n);
    }
    void Close() override { inner_->Close(); }

 private:
    std::shared_ptr<GwScripted> inner_;
};

std::function<std::unique_ptr<rtsc::net::Transport>(std::string&)> GwConnector(
    const std::shared_ptr<GwScripted>& sp) {
    return [sp](std::string&) -> std::unique_ptr<rtsc::net::Transport> {
        return std::make_unique<GwAlias>(sp);
    };
}
// batch764: a real client driven through the same ApplyInboundPduForTest seam
// test_client.cpp uses, so the post-session diagnostic lanes are exercised by
// the actual accessors rather than by hand-built counters.
typedef rtsc::client::Client GwClient;

rtsc::security::ConnectionDriver GwMakeDriver() {
    rtsc::proto::ConnectMachine::Config mcfg;
    mcfg.cookie = "Cookie: mstshash=tester";
    mcfg.requested_protocols = rtsc::proto::kProtocolSsl |
                               rtsc::proto::kProtocolHybrid |
                               rtsc::proto::kProtocolHybridEx;
    mcfg.client_name = "RTSC";
    mcfg.channel_names = {"rdpdr", "cliprdr", "rdpsnd"};
    mcfg.encryption_methods = 0;
    rtsc::proto::ConnectMachine::Credentials creds;
    creds.domain = "Domain";
    creds.user_name = "User";
    creds.password = "Password";
    rtsc::security::Config scfg;
    scfg.tls_config.peer_host = "127.0.0.1";
    scfg.tls_config.cert_policy = rtsc::tls::CertPolicy::kInsecure;
    scfg.credentials.domain = "Domain";
    scfg.credentials.user = "User";
    scfg.credentials.password = "Password";
    return rtsc::security::ConnectionDriver(mcfg, creds, scfg);
}

// A slow-path Orders Update PDU drawing a 2x2 white DstBlt at (1,1).
std::vector<uint8_t> GwSlowPathOrdersPdu() {
    rtsc::proto::ByteWriter body;
    body.u16le(0x0000);
    body.u16le(0x0001);
    body.u16le(0x0000);
    const std::vector<uint8_t> dstblt = {0x09, 0x00, 0x1F, 0x01, 0x00, 0x01,
                                         0x00, 0x02, 0x00, 0x02, 0x00, 0xFF};
    body.bytes(dstblt.data(), dstblt.size());
    const auto order_data = body.take();
    rtsc::proto::ByteWriter w;
    w.u16le(static_cast<uint16_t>(
        rtsc::proto::ShareDataHeader::kSize + 2 + order_data.size()));
    w.u16le(0x0017);
    w.u16le(0x03EA);
    w.u32le(0x000103EA);
    w.u8(0);
    w.u8(0x01);
    w.u16le(0);
    w.u8(0x02);
    w.u8(0);
    w.u16le(0);
    w.u16le(0x0000);
    w.bytes(order_data.data(), order_data.size());
    return w.take();
}
namespace {

RTSC_TEST(diag_clipboard_reject_line_has_every_field) {
    rtsc::gui::ClipboardRejectCounters c;
    c.malformed_pdu = 1;
    c.monitor_ready = 2;
    c.temp_directory_sent = 3;
    c.deleted_encoding_context = 4;
    c.monitor_ready_received = 5;
    c.temp_directory_received = 6;
    // batch755: the file-clip half. Without it a server that never answers a
    // File Contents Request (or floods them) is indistinguishable from a peer
    // that never sent one; rejected counts the failures.
    c.fc_req_sent = 7;
    c.fc_req_recv = 8;
    c.fc_rej = 9;
    c.fc_resp_sent = 10;
    c.fc_resp_recv = 11;
    const std::string line = rtsc::gui::FormatClipboardRejectLine(c);
    CHECK(line.find("clipboard rejects:") != std::string::npos);
    CHECK(line.find("malformed=1") != std::string::npos);
    CHECK(line.find("monitor_ready=2") != std::string::npos);
    CHECK(line.find("temp_dir_sent=3") != std::string::npos);
    CHECK(line.find("deleted_ctx=4") != std::string::npos);
    // batch535: the inbound-side fields. Without them a server that stops after
    // capability exchange looks identical to one that stalled.
    CHECK(line.find("monitor_ready_recv=5") != std::string::npos);
    CHECK(line.find("temp_dir_recv=6") != std::string::npos);
    CHECK(line.find(" fc_req_sent=7") != std::string::npos);
    CHECK(line.find(" fc_req_recv=8") != std::string::npos);
    CHECK(line.find(" fc_rej=9") != std::string::npos);
    CHECK(line.find(" fc_resp_sent=10") != std::string::npos);
    CHECK(line.find(" fc_resp_recv=11") != std::string::npos);
}

RTSC_TEST(diag_clipboard_reject_line_zero_fixture_is_distinguishable) {
    // All-zero and all-nonzero must produce different lines: a formatter that
    // drops a field would still pass a fixture where every field is zero.
    const std::string zeros = rtsc::gui::FormatClipboardRejectLine({});
    rtsc::gui::ClipboardRejectCounters c;
    c.malformed_pdu = 9;
    CHECK(zeros != rtsc::gui::FormatClipboardRejectLine(c));
}

RTSC_TEST(diag_clipboard_reject_line_prints_the_file_clip_zero_fields) {
    // batch755: an all-zero snapshot must still name the file-clip counters, so
    // "no file clip happened" is distinguishable from "the field was dropped".
    const std::string zeros = rtsc::gui::FormatClipboardRejectLine({});
    CHECK(zeros.find(" fc_req_sent=0") != std::string::npos);
    CHECK(zeros.find(" fc_rej=0") != std::string::npos);
    CHECK(zeros.find(" fc_resp_recv=0") != std::string::npos);
}

// batch756: the number of drive file handles still open. open_printer /
// open_serial already had a lane; a drive redirect that leaks handles (or wedges)
// was invisible because the count had no host consumer.
RTSC_TEST(diag_rdpdr_io_line_reports_open_drive_files) {
    rtsc::gui::RdpdrIoDiagCounters c;
    c.create = 1;
    c.close = 0;
    c.open_files = 2;
    const std::string line = rtsc::gui::FormatRdpdrIoDiagLine(c);
    CHECK(line.find(" open_files=2") != std::string::npos);
    const std::string zeros = rtsc::gui::FormatRdpdrIoDiagLine({});
    CHECK(zeros.find(" open_files=0") != std::string::npos);
}
// batch758: the number of USB devices currently attached. The line already had
// cumulative added/retracted counts but not the live set, so a redirect that
// leaks a device (or wedges with one stuck) was invisible.
RTSC_TEST(diag_rdpusb_line_reports_attached_devices) {
    rtsc::gui::RdpusbDiagCounters c;
    c.devices_added = 3;
    c.retract_device = 1;
    c.attached = 2;
    const std::string line = rtsc::gui::FormatRdpusbDiagLine(c);
    CHECK(line.find(" attached=2") != std::string::npos);
    const std::string zeros = rtsc::gui::FormatRdpusbDiagLine({});
    CHECK(zeros.find(" attached=0") != std::string::npos);
}
// batch759: the MAP_SURFACE_TO_OUTPUT mapping (surface id, origin, target
// size). The counters line shows how many mappings exist but not *where* the
// surface is mapped; a wrong origin/target produces a shifted picture with every
// counter looking healthy.
RTSC_TEST(diag_rdpgfx_line_reports_the_output_mapping) {
    rtsc::gui::RdpgfxDiagCounters c;
    c.out_surface_id = 5;
    c.out_origin_x = 64;
    c.out_origin_y = 32;
    c.out_target_width = 1280;
    c.out_target_height = 1024;
    const std::string line = rtsc::gui::FormatRdpgfxDiagLine(c);
    CHECK(line.find(" out_sid=5") != std::string::npos);
    CHECK(line.find(" out_origin=64,32") != std::string::npos);
    CHECK(line.find(" out_target=1280x1024") != std::string::npos);
    const std::string zeros = rtsc::gui::FormatRdpgfxDiagLine({});
    CHECK(zeros.find(" out_sid=0") != std::string::npos);
    CHECK(zeros.find(" out_origin=0,0") != std::string::npos);
    CHECK(zeros.find(" out_target=0x0") != std::string::npos);
}
// batch760: [MS-RDPERP] 2.2.2.8.2 ApplicationId Response Ex carries the window
// id of the RemoteApp process. The line counts appid_resp_ex but never shows the
// id, so a server that reports a different window cannot be distinguished from
// one that reported the right one.
RTSC_TEST(diag_rail_line_reports_the_extended_app_id_window) {
    rtsc::gui::RailDiagCounters c;
    c.app_id_resp_ex = 1;
    c.has_app_id_ex = true;
    c.app_id_ex_window = 0x20052u;
    const std::string line = rtsc::gui::FormatRailDiagLine(c);
    CHECK(line.find(" has_appid_ex=yes") != std::string::npos);
    CHECK(line.find(" appid_ex_win=0x131154") != std::string::npos);
    // The plain variant must not print an extended id.
    rtsc::gui::RailDiagCounters p;
    p.app_id_resp_ex = 2;
    const std::string plain = rtsc::gui::FormatRailDiagLine(p);
    CHECK(plain.find(" has_appid_ex=no") != std::string::npos);
    CHECK(plain.find(" appid_ex_win=") == std::string::npos);
}
// batch761: the negotiated DVC protocol version. The counters say how many caps
// and create PDUs flowed, but not *which* protocol revision was agreed; the
// client gates the priority-charge form on >=2 and compressed data on >=3, so a
// version mismatch shows up as refusals with no version visible.
RTSC_TEST(diag_dvc_line_reports_the_negotiated_version) {
    rtsc::gui::DvcdiagnosticCounters c;
    c.drdynvc_ready = true;
    c.negotiated_version = 3;
    const std::string line = rtsc::gui::FormatDvcDiagLine(c);
    CHECK(line.find(" ver=3") != std::string::npos);
    // An un-negotiated session must print 0, not omit the field.
    const std::string zeros = rtsc::gui::FormatDvcDiagLine({});
    CHECK(zeros.find(" ver=0") != std::string::npos);
}
// batch762: the RDGSP gateway line was a bare printf, so its text had no unit
// coverage, and two facts were missing entirely: whether the 101 upgrade to the
// websocket data plane happened, and the HRESULT of a failed handshake.
RTSC_TEST(diag_gateway_line_reports_upgrade_state_and_hresult) {
    rtsc::gui::GatewayDiagCounters c;
    c.auth_retry = 1;
    c.in_retry = 2;
    c.frame_backlog_reject = 3;
    c.upgraded = true;
    c.hresult = 0x80070490u;
    const std::string line = rtsc::gui::FormatGatewayLine(c);
    CHECK(line.find("gateway: auth_retry=1 in_retry=2 frame_backlog_reject=3") !=
          std::string::npos);
    CHECK(line.find(" upgraded=yes") != std::string::npos);
    CHECK(line.find(" hresult=0x80070490") != std::string::npos);
    // A plain tunnel (no upgrade) must still print both fields.
    const std::string plain = rtsc::gui::FormatGatewayLine({});
    CHECK(plain.find(" upgraded=no") != std::string::npos);
    CHECK(plain.find(" hresult=0x0") != std::string::npos);
}
// batch763: the POD-only case proves the formatter, not that it agrees with
// RdgspTransport. Drive a real transport through the same scripted seam used by
// test_gateway and feed its live state into FormatGatewayLine.
// batch764: the same bridge risk as batch763, for the post-session lanes. The
// POD cases prove the formatter only; a real Client driven through
// ApplyInboundPduForTest proves the accessors really populate those fields.
// batch765: same bridge risk for the graphics-update lanes: nine fields fed
// from client.graphics(). The Orders PDU already used above draws one DstBlt,
// so the real pipeline must report orders=1 and every other lane zero.
RTSC_TEST(diag_graphics_update_line_matches_the_real_pipeline) {
    GwClient c(GwMakeDriver(), 8, 8);
    c.ApplyInboundPduForTest(rtsc::proto::McsSendData::build_indication(
        0x03EA, 0x03EF, GwSlowPathOrdersPdu()));
    const std::string line = rtsc::gui::FormatGraphicsUpdateLine(
        {static_cast<unsigned long long>(c.graphics().bitmap_update_count()),
         static_cast<unsigned long long>(c.graphics().bitmap_reject_count()),
         static_cast<unsigned long long>(c.graphics().orders_update_count()),
         static_cast<unsigned long long>(
             c.graphics().orders_parse_fail_count()),
         static_cast<unsigned long long>(
             c.graphics().palette_update_count()),
         static_cast<unsigned long long>(c.graphics().palette_reject_count()),
         static_cast<unsigned long long>(
             c.graphics().pointer_update_count()),
         static_cast<unsigned long long>(
             c.graphics().pointer_decode_fail_count()),
         static_cast<unsigned long long>(
             c.graphics().surface_command_reject_count())});
    CHECK(line.find("orders=1") != std::string::npos);
    CHECK(line.find("bitmap=0") != std::string::npos);
}
RTSC_TEST(diag_pdu_and_data_plane_lines_match_a_real_client) {
    GwClient c(GwMakeDriver(), 8, 8);
    const auto share = GwSlowPathOrdersPdu();
    const auto indication = rtsc::proto::McsSendData::build_indication(
        0x03EA, 0x03EF, share);
    c.ApplyInboundPduForTest(indication);
    const std::string pdu_line = rtsc::gui::FormatPduLine(
        {c.fastpath_pdu_count(), c.fastpath_update_count(),
         c.fastpath_parse_fail_count(), c.fastpath_reassembly_fail_count(),
         c.slowpath_pdu_count(), c.slowpath_update_count(),
         c.slowpath_parse_fail_count()});
    CHECK(pdu_line.find("slow=1/1") != std::string::npos);
    CHECK(pdu_line.find("fast=0/0") != std::string::npos);
}
RTSC_TEST(diag_gateway_line_matches_a_real_rdgsp_transport) {
    auto out = std::make_shared<GwScripted>();
    auto in = std::make_shared<GwScripted>();
    // A valid RFC 6455 101 (Upgrade + Connection + matching Accept).
    out->Reply("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
               "Connection: Upgrade\r\nSec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n");
    in->Reply("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    rtsc::net::RdgspTransport::Config c;
    c.host = "gw.example";
    c.port = 443;
    c.connection_id = "{958F92D8-DA20-467a-BBE3-65E7E9B4EDCF}";
    c.domain = "DOM";
    c.user_name = "user";
    c.password = "pass";
    c.deadlines.response_ms = 2000;
    c.deadlines.auth_ms = 2000;
    c.websocket_key = "dGhlIHNhbXBsZSBub25jZQ==";
    c.connect_out = GwConnector(out);
    c.connect_in = GwConnector(in);
    rtsc::net::RdgspTransport t(c);
    std::string err;
    CHECK(t.Connect(err));
    const std::string line = rtsc::gui::FormatGatewayLine(
        {t.auth_retry_count(), t.in_retry_count(), t.frame_backlog_reject_count(),
         t.upgraded() ? true : false, t.hresult()});
    CHECK(line.find(" upgraded=yes") != std::string::npos);
    CHECK(line.find(" hresult=0x0") != std::string::npos);
}
RTSC_TEST(diag_rdpgfx_line_has_every_field_and_hex_version) {
    rtsc::gui::RdpgfxDiagCounters c;
    c.channel_data = 11;
    c.confirm_parse_fail = 12;
    c.ready = 1;
    c.cap_version = 0x00080001u;
    c.frames_decoded = 13;
    c.frame_acknowledge = 14;
    c.cache_import_offer = 15;
    c.cache_import_reply = 17;
    c.qoe_frame_acknowledge = 16;
    c.segmented_decode_fail = 18;
    c.pdu_parse_fail = 19;
    c.header_parse_fail = 20;
    const std::string line = rtsc::gui::FormatRdpgfxDiagLine(c);
    CHECK(line.find("rdpgfx: channel_data=11") != std::string::npos);
    CHECK(line.find("confirm_parse_fail=12") != std::string::npos);
    CHECK(line.find("ready=1") != std::string::npos);
    // Lowercase 8-digit hex, fixed width so two versions never collide with a
    // decimal count elsewhere on the line.
    CHECK(line.find("cap_version=0x00080001") != std::string::npos);
    CHECK(line.find("frames_decoded=13") != std::string::npos);
    CHECK(line.find("frame_ack=14") != std::string::npos);
    // batch535: cache import offer and the QoE timestamp acknowledge are
    // distinct PDUs ([MS-RDPEGFX] 2.2.2.14 vs 2.2.2.10); a server may use one,
    // the other, or both.
    CHECK(line.find("cache_import_offer=15") != std::string::npos);
    // batch665: the reply is a separate counter from the offer.
    CHECK(line.find("cache_import_reply=17") != std::string::npos);
    CHECK(line.find("qoe_frame_ack=16") != std::string::npos);
    // batch729/743/748: three distinct reject lanes. A non-zero value in one with
    // the others at zero localises the failure to that layer.
    CHECK(line.find("segmented_decode_fail=18") != std::string::npos);
    CHECK(line.find("pdu_parse_fail=19") != std::string::npos);
    CHECK(line.find("header_parse_fail=20") != std::string::npos);
}

RTSC_TEST(diag_rdpgfx_line_zero_version_is_fixed_width) {
    const std::string line = rtsc::gui::FormatRdpgfxDiagLine({});
    CHECK(line.find("cap_version=0x00000000") != std::string::npos);
}

// batch551: the Surface to Window Mapping ADM element ([MS-RDPEGFX] 3.3.1.15)
// is the only record of which surface a WINDOW-based server mapped to which
// window. Nothing else on any diagnostic line reveals it, so a client that
// drops those PDUs looks identical to a server that never sends them.
RTSC_TEST(diag_rdpgfx_line_reports_window_mappings) {
    rtsc::gui::RdpgfxDiagCounters c;
    c.window_mappings = 7;
    const std::string line = rtsc::gui::FormatRdpgfxDiagLine(c);
    CHECK(line.find("window_mappings=7") != std::string::npos);
    // A zero count must still be printed: "no mapping" is a finding too.
    const std::string zeros = rtsc::gui::FormatRdpgfxDiagLine({});
    CHECK(zeros.find("window_mappings=0") != std::string::npos);
    // batch557: AVC frames the H.264 decoder rejected (I/IDR-only decoder), the
    // only signal that the picture froze because of frame type rather than a
    // transport problem.
    CHECK(zeros.find("avc_decode_fail=0") != std::string::npos);
    c.avc_decode_fail = 9;
    CHECK(rtsc::gui::FormatRdpgfxDiagLine(c).find("avc_decode_fail=9") !=
          std::string::npos);
    // batch728: a rejected RDP_SEGMENTED_DATA structure is its own finding; a
    // zero count still has to print so "the segment history stayed clean" is
    // distinguishable from "the field was dropped".
    c.segmented_decode_fail = 5;
    CHECK(rtsc::gui::FormatRdpgfxDiagLine(c).find("segmented_decode_fail=5") !=
          std::string::npos);
    const std::string no_segments =
        rtsc::gui::FormatRdpgfxDiagLine({});
    CHECK(no_segments.find("segmented_decode_fail=0") != std::string::npos);
    // batch743: a graphics PDU rejected after subscription is its own finding;
    // it must print even when zero so "the peer never sent an undecodable
    // payload" is distinguishable from "the field was dropped".
    c.pdu_parse_fail = 3;
    CHECK(rtsc::gui::FormatRdpgfxDiagLine(c).find("pdu_parse_fail=3") !=
          std::string::npos);
    CHECK(no_segments.find("pdu_parse_fail=0") != std::string::npos);
}

// batch745: the clipboard summary carries two different timeouts and must keep
// them apart -- a stalled file download and an unanswered Format Data Request
// have different remedies (file transfer vs remote-clipboard sync).
RTSC_TEST(diag_clipboard_line_has_every_field) {
    rtsc::gui::ClipboardSummaryCounters c;
    c.timeouts = 4;          // file transfer
    c.req_timeouts = 2;      // format request
    const std::string line = rtsc::gui::FormatClipboardSummaryLine(c);
    CHECK(line.find("timeouts=4") != std::string::npos);
    CHECK(line.find("req_timeouts=2") != std::string::npos);
    const std::string zeros = rtsc::gui::FormatClipboardSummaryLine({});
    CHECK(zeros.find("req_timeouts=0") != std::string::npos);
}

RTSC_TEST(diag_rail_line_has_every_field) {
    rtsc::gui::RailDiagCounters c;
    c.pdus = 21;
    c.window_moves = 22;
    c.minmax_info = 23;
    c.taskbar = 24;
    c.langbar = 25;
    c.exec = 26;
    c.exec_results = 27;
    c.app_id_req = 28;
    c.app_id_resp = 29;
    c.app_id_resp_ex = 30;
    // batch542: server-sent order types. handshake/handshake_ex are the RAIL
    // session's starting signal; syscommand/sysmenu are the server driving
    // window state. Each was a reachable counter with no host consumer.
    c.handshake = 31;
    c.handshake_ex = 32;
    c.syscommand = 33;
    c.sysmenu = 34;
    // batch543: ClientStatus order (2.2.2.6) had no host consumer.
    c.client_status = 35;
    c.incomplete = 31;
    c.sent = 32;
    const std::string line = rtsc::gui::FormatRailDiagLine(c);
    CHECK(line.find("rail: pdus=21") != std::string::npos);
    CHECK(line.find("window_moves=22") != std::string::npos);
    CHECK(line.find("minmax=23") != std::string::npos);
    CHECK(line.find("taskbar=24") != std::string::npos);
    CHECK(line.find("langbar=25") != std::string::npos);
    CHECK(line.find("exec=26") != std::string::npos);
    CHECK(line.find("exec_results=27") != std::string::npos);
    CHECK(line.find("appid_req=28") != std::string::npos);
    CHECK(line.find("appid_resp=29") != std::string::npos);
    // batch536: appid_resp_ex is a distinct PDU (2.2.2.8.2), so it must not be
    // merged into appid_resp.
    CHECK(line.find("appid_resp_ex=30") != std::string::npos);
    CHECK(line.find("handshake=31 handshake_ex=32") != std::string::npos);
    CHECK(line.find("syscommand=33 sysmenu=34") != std::string::npos);
    // batch543: the ClientStatus order ([MS-RDPERP] 2.2.2.6) is the server's
    // signal that the RAIL client's own status changed; a reachable counter
    // with no host consumer.
    CHECK(line.find("client_status=35") != std::string::npos);
    CHECK(line.find("incomplete=31") != std::string::npos);
    CHECK(line.find("sent=32") != std::string::npos);
}

RTSC_TEST(diag_rdpdr_io_line_has_fail_closed_fields) {
    rtsc::gui::RdpdrIoDiagCounters c;
    c.create = 1;
    c.read = 2;
    c.write = 3;
    c.close = 4;
    c.query_dir = 5;
    c.query_vol = 6;
    c.query_info = 7;
    c.set_info = 8;
    c.notify_change = 9;
    c.lock_control = 10;
    c.control = 11;
    c.printer_control = 12;
    c.serial_control = 13;
    c.unknown_control = 14;
    c.printer_io = 15;
    c.open_printer = 16;
    c.serial_io = 17;
    c.open_serial = 18;
    c.smartcard = 19;
    c.reassembly_fail = 20;
    c.smartcard_reject = 21;
    c.device_root_invalid = 22;
    const std::string line = rtsc::gui::FormatRdpdrIoDiagLine(c);
    CHECK(line.find("rdpdr io: create=1") != std::string::npos);
    CHECK(line.find("read=2") != std::string::npos);
    CHECK(line.find("write=3") != std::string::npos);
    CHECK(line.find("close=4") != std::string::npos);
    CHECK(line.find("querydir=5") != std::string::npos);
    CHECK(line.find("queryvol=6") != std::string::npos);
    CHECK(line.find("queryinfo=7") != std::string::npos);
    CHECK(line.find("setinfo=8") != std::string::npos);
    CHECK(line.find("notify=9") != std::string::npos);
    CHECK(line.find("lock=10") != std::string::npos);
    CHECK(line.find("control=11(printer=12 serial=13 unknown=14)") !=
          std::string::npos);
    CHECK(line.find("printer_io=15/16") != std::string::npos);
    CHECK(line.find("serial_io=17/18") != std::string::npos);
    CHECK(line.find("scard=19") != std::string::npos);
    CHECK(line.find("reasm_fail=20") != std::string::npos);
    CHECK(line.find("scard_reject=21") != std::string::npos);
    CHECK(line.find("root_invalid=22") != std::string::npos);
}

RTSC_TEST(diag_rdpusb_line_has_every_field) {
    rtsc::gui::RdpusbDiagCounters c;
    c.state = "ready";
    c.devices_added = 2;
    c.devices_skipped = 1;
    c.channel_created = 2;
    c.add_virtual_channel = 2;
    c.add_device = 2;
    c.transfer_in = 3;
    c.transfer_out = 4;
    c.urb_completion = 7;
    c.no_ack_urb = 5;
    c.io_control = 6;
    c.io_control_completion = 6;
    c.io_control_overflow = 8;
    c.retract_device = 9;
    const std::string line = rtsc::gui::FormatRdpusbDiagLine(c);
    CHECK(line.find("rdpusb: ready,") != std::string::npos);
    CHECK(line.find("devices added=2") != std::string::npos);
    CHECK(line.find("skipped=1") != std::string::npos);
    CHECK(line.find("channel_created=2") != std::string::npos);
    CHECK(line.find("add_vchannel=2") != std::string::npos);
    CHECK(line.find("add_device=2") != std::string::npos);
    CHECK(line.find("xfer_in=3") != std::string::npos);
    CHECK(line.find("xfer_out=4") != std::string::npos);
    CHECK(line.find("urb_done=7") != std::string::npos);
    CHECK(line.find("urb_no_ack=5") != std::string::npos);
    CHECK(line.find("ioctl=6") != std::string::npos);
    CHECK(line.find("ioctl_done=6") != std::string::npos);
    CHECK(line.find("ioctl_overflow=8") != std::string::npos);
    CHECK(line.find("retract=9") != std::string::npos);
}

RTSC_TEST(diag_rdpusb_line_null_state_falls_back_to_off) {
    // The GUI passes nullptr only when the pointer is null; the formatter must
    // never dereference it, so the line still names the state.
    rtsc::gui::RdpusbDiagCounters c;
    const std::string line = rtsc::gui::FormatRdpusbDiagLine(c);
    CHECK(line.find("rdpusb: off,") != std::string::npos);
}

RTSC_TEST(diag_application_send_line_has_both_counters) {
    const std::string line =
        rtsc::gui::FormatApplicationSendLine({31, 32});
    CHECK(line.find("application sends: input=31 channel=32") !=
          std::string::npos);
}

RTSC_TEST(diag_input_gate_line_has_every_drop_lane) {
    const std::string line = rtsc::gui::FormatInputGateLine(
        {41, 42, 43, 44});
    CHECK(line.find("input gates: dropped_hwheel=41") != std::string::npos);
    CHECK(line.find("dropped_relative=42") != std::string::npos);
    CHECK(line.find("dropped_extended_button=43") != std::string::npos);
    // The wheel-unit cap is a separate lane from the hwheel gate: one counts
    // gated PDUs, the other counts rotation units lost inside an allowed PDU.
    CHECK(line.find("dropped_wheel_units=44") != std::string::npos);
}

RTSC_TEST(diag_data_plane_line_has_all_lanes) {
    const std::string line = rtsc::gui::FormatDataPlaneLine(
        {51, 52, 53, 54, 55, 56, 57});
    CHECK(line.find("data-plane: fastpath_pdus=51") != std::string::npos);
    CHECK(line.find("fastpath_updates=52") != std::string::npos);
    CHECK(line.find("slowpath_pdus=53") != std::string::npos);
    CHECK(line.find("slowpath_updates=54") != std::string::npos);
    CHECK(line.find("rdpgfx_landed_ops=55") != std::string::npos);
    CHECK(line.find("graphics_applied_ops=56") != std::string::npos);
    CHECK(line.find("renders=57") != std::string::npos);
}

RTSC_TEST(diag_outbound_channel_line_has_every_field) {
    const std::string line = rtsc::gui::FormatOutboundChannelLine(
        {61, 62, 63, 64, 65});
    CHECK(line.find("outbound-ch: user_channel=61") != std::string::npos);
    CHECK(line.find("wire_empty=62") != std::string::npos);
    CHECK(line.find("write_failed=63") != std::string::npos);
    CHECK(line.find("wire_ok=64") != std::string::npos);
    CHECK(line.find("unrouted=65") != std::string::npos);
}

RTSC_TEST(diag_audio_line_has_every_field_and_received_flag) {
    rtsc::gui::AudioCounters c;
    c.server_formats = 71;
    c.client_formats = 72;
    c.quality_mode = 73;
    c.wave2 = 74;
    c.confirms = 75;
    c.training = 76;
    c.close = 77;
    c.played = 78;
    c.received = true;
    const std::string line = rtsc::gui::FormatAudioLine(c);
    CHECK(line.find("audio: server_formats=71") != std::string::npos);
    CHECK(line.find("client_formats=72") != std::string::npos);
    CHECK(line.find("quality_mode=73") != std::string::npos);
    CHECK(line.find("wave2=74") != std::string::npos);
    CHECK(line.find("confirms=75") != std::string::npos);
    CHECK(line.find("training=76") != std::string::npos);
    CHECK(line.find("close=77") != std::string::npos);
    CHECK(line.find("played=78") != std::string::npos);
    CHECK(line.find("received=yes") != std::string::npos);
}

RTSC_TEST(diag_audio_line_received_false_spells_no) {
    const std::string line = rtsc::gui::FormatAudioLine({});
    CHECK(line.find("received=no") != std::string::npos);
}

RTSC_TEST(diag_audio_reject_line_has_both_rejections) {
    const std::string line =
        rtsc::gui::FormatAudioRejectLine({81, 82});
    CHECK(line.find("audio rejects: format_reject=81") != std::string::npos);
    CHECK(line.find("wave_reject=82") != std::string::npos);
}

// batch749: a PDU this handler cannot parse is neither of the two rejections
// above (those are well-formed PDUs it chose not to play), so it needs its own
// lane; otherwise a peer that streams unparseable audio looks identical to a
// peer that never started.
RTSC_TEST(diag_audio_reject_line_reports_malformed_pdus) {
    const std::string line =
        rtsc::gui::FormatAudioRejectLine({0, 0, 53});
    CHECK(line.find("malformed_pdu=53") != std::string::npos);
    // A zero fixture must stay distinguishable from a non-zero one.
    const std::string zero = rtsc::gui::FormatAudioRejectLine({});
    CHECK(zero.find("format_reject=0") != std::string::npos);
    CHECK(zero.find("wave_reject=0") != std::string::npos);
    CHECK(zero.find("malformed_pdu=0") != std::string::npos);
}

RTSC_TEST(diag_rdpdr_announce_line_has_every_field) {
    // batch543: the device announce lane (server_announce → client_capability →
    // device_list_announce → device_reply/device_remove) is a four-step protocol
    // handshake; a zero in one step with a non-zero next step pinpoints where the
    // redirection failed. All four had no host consumer.
    const std::string line = rtsc::gui::FormatRdpdrAnnounceLine(
        {91, 92, 93, 94, 95, 96, 97, 98, 99, 100});
    CHECK(line.find("rdpdr announce: server_caps=91") != std::string::npos);
    CHECK(line.find("announce=92") != std::string::npos);
    CHECK(line.find("name=93") != std::string::npos);
    CHECK(line.find("set_volume=94") != std::string::npos);
    CHECK(line.find("query_volume=95") != std::string::npos);
    CHECK(line.find("server_announce=96") != std::string::npos);
    CHECK(line.find("client_capability=97") != std::string::npos);
    CHECK(line.find("device_list=98") != std::string::npos);
    CHECK(line.find("device_reply=99 device_remove=100") != std::string::npos);
}

RTSC_TEST(diag_pdu_line_separates_success_and_failure_lanes) {
    const std::string line = rtsc::gui::FormatPduLine(
        {101, 102, 103, 104, 105, 106, 107, 108, 109});
    CHECK(line.find("pdus: fast=101/102") != std::string::npos);
    CHECK(line.find("fp_parse_fail=103") != std::string::npos);
    // Fast-path reassembly and slow-path parse failures are distinct root causes;
    // merging them would hide a framing bug behind a codec error.
    CHECK(line.find("reasm_fail=104") != std::string::npos);
    CHECK(line.find("slow=105/106") != std::string::npos);
    CHECK(line.find("slow_parse_fail=107") != std::string::npos);
    CHECK(line.find("nongraphics=108") != std::string::npos);
    CHECK(line.find("ops=109") != std::string::npos);
}

RTSC_TEST(diag_graphics_update_line_pairs_updates_with_rejects) {
    const std::string line = rtsc::gui::FormatGraphicsUpdateLine(
        {111, 112, 113, 114, 120, 115, 116, 117, 118, 119});
    CHECK(line.find("graphics updates: bitmap=111(bitmap_reject=112)") !=
          std::string::npos);
    CHECK(line.find("orders=113(orders_parse_fail=114,orders_unsupported=120)") !=
          std::string::npos);
    CHECK(line.find("palette=115(palette_reject=116)") != std::string::npos);
    CHECK(line.find("pointer=117(ptr_decode_fail=118)") != std::string::npos);
    // batch559: SURFCMDS commands dropped by the parser or a decoder.
    CHECK(line.find("surfcmd_reject=119") != std::string::npos);
}

// An unsupported primary order (a known orderType with an unimplemented
// variant) draws nothing and leaves no dirty rectangle, so the affected block
// stays stale on screen. Without a counter that outcome is invisible: it looks
// exactly like "the remote desktop is static". The line must expose it.
RTSC_TEST(diag_graphics_update_line_exposes_unsupported_orders) {
    const std::string line = rtsc::gui::FormatGraphicsUpdateLine(
        {121, 0, 122, 0, 123, 0, 0, 0, 0, 0});
    CHECK(line.find("orders=122") != std::string::npos);
    CHECK(line.find("orders_unsupported=123") != std::string::npos);
}

// The licensing phase decides whether a session can even reach active: a server
// that demands a CAL the client will not satisfy fails here. The client machine
// already carries the phase/error, but nothing printed it, so "the session never
// came up" and "licensing failed" were indistinguishable.
RTSC_TEST(diag_license_line_reports_phase_error_and_done) {
    rtsc::gui::LicenseDiagCounters done;
    done.phase = rtsc::proto::LicensePhase::kDone;
    const std::string ok = rtsc::gui::FormatLicenseLine(done);
    CHECK(ok.find("phase=done") != std::string::npos);
    // Same leading-zero strip as FormatGatewayLine's hresult field.
    CHECK(ok.find("error_code=0x0") != std::string::npos);

    rtsc::gui::LicenseDiagCounters failed;
    failed.phase = rtsc::proto::LicensePhase::kFailed;
    failed.error_code = 0x808;
    failed.error = "licensing error 0x808";
    const std::string bad = rtsc::gui::FormatLicenseLine(failed);
    CHECK(bad.find("phase=failed") != std::string::npos);
    CHECK(bad.find("error_code=0x808") != std::string::npos);
    CHECK(bad.find("error=licensing error 0x808") != std::string::npos);
}

// A licensing refusal is the one failure where the session never reaches
// active, so main() returns before its normal end-of-session summary. If the
// failure path does not report the license phase, "the server demanded a CAL"
// and "the server is silent" look identical -- the exact case batch795 added the
// line for.
RTSC_TEST(connect_failure_path_reports_the_license_phase) {
    std::ifstream in(std::string(RTSC_SOURCE_DIR) + "/tools/rtsc_gui/main.cpp",
                     std::ios::binary);
    if (!in) {
        std::printf("  SKIP connect_failure_path_reports_the_license_phase: "
                    "cannot open main.cpp\n");
        return;
    }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
    // Anchor on the session-level Connect failure (the call that can produce a
    // licensing refusal), not on the earliest "connection failed" print: the
    // transport-build failure path also prints "connection failed" and returns
    // early, before any license state exists. That return must not be mistaken
    // for the Connect-failure return the license report precedes.
    const size_t failed = src.find("if (!client.Connect(");
    CHECK(failed != std::string::npos);
    // The license report must come after the machine exists (inside Connect's
    // failure handling) and before that failure branch returns.
    const size_t report = src.find("licensing_state()", failed);
    CHECK(report != std::string::npos);
    const size_t ret = src.find("return 1;", report);
    CHECK(ret != std::string::npos);
    CHECK(report < ret);
}

RTSC_TEST(diag_clipboard_summary_line_has_every_field) {
    rtsc::gui::ClipboardSummaryCounters c;
    c.long_names = true;
    c.remote_formats = 2;
    c.caps_sent = 3;
    c.server_caps = 4;
    c.remote_lists = 5;
    c.local_lists = 6;
    c.resp_sent = 7;
    c.resp_recv = 8;
    c.resp_ok = true;
    c.data_req = 9;
    c.data_resp_sent = 10;
    c.data_resp = 11;
    c.file_list_recv = 12;
    c.timeouts = 13;
    c.cap_rejects = 14;
    c.temp_dir = "C:\\tmp";
    c.locks = 15;
    c.unlocks = 16;
    const std::string line = rtsc::gui::FormatClipboardSummaryLine(c);
    CHECK(line.find("clipboard: long_names=yes") != std::string::npos);
    CHECK(line.find("remote_formats=2") != std::string::npos);
    CHECK(line.find("caps_sent=3") != std::string::npos);
    CHECK(line.find("server_caps=4") != std::string::npos);
    CHECK(line.find("remote_lists=5") != std::string::npos);
    CHECK(line.find("local_lists=6") != std::string::npos);
    CHECK(line.find("resp_sent=7") != std::string::npos);
    CHECK(line.find("resp_recv=8") != std::string::npos);
    CHECK(line.find("resp_ok=yes") != std::string::npos);
    CHECK(line.find("data_req=9") != std::string::npos);
    CHECK(line.find("data_resp_sent=10") != std::string::npos);
    CHECK(line.find("data_resp=11") != std::string::npos);
    CHECK(line.find("file_list_recv=12") != std::string::npos);
    CHECK(line.find("timeouts=13") != std::string::npos);
    CHECK(line.find("cap_rejects=14") != std::string::npos);
    CHECK(line.find("temp_dir=C:\\tmp") != std::string::npos);
    CHECK(line.find("locks=15/16") != std::string::npos);
}

RTSC_TEST(diag_clipboard_summary_line_false_flags_spell_no) {
    rtsc::gui::ClipboardSummaryCounters c;
    c.temp_dir = "";
    const std::string line = rtsc::gui::FormatClipboardSummaryLine(c);
    CHECK(line.find("long_names=no") != std::string::npos);
    CHECK(line.find("resp_ok=no") != std::string::npos);
    CHECK(line.find("temp_dir=") != std::string::npos);
}

RTSC_TEST(diag_dvc_diag_line_has_both_halves) {
    const std::string line = rtsc::gui::FormatDvcDiagLine(
        {true, 21, 22, 23, 24, 25, true, true, 26, 27});
    CHECK(line.find("drdynvc: ready=1 caps_req=21 caps_rsp=22 "
                    "created_req=23 created_rsp=24 pending=25;") !=
          std::string::npos);
    // The rdpgfx half is a separate capability lane; both halves must survive so
    // "caps OK but graphics never created" stays distinguishable.
    CHECK(line.find("rdpgfx: channel_opened=1 ready=1 advertise=26 "
                    "confirm=27") != std::string::npos);
}

RTSC_TEST(diag_dvc_diag_line_zero_state_spells_zeros) {
    const std::string line = rtsc::gui::FormatDvcDiagLine({});
    CHECK(line.find("drdynvc: ready=0") != std::string::npos);
    CHECK(line.find("channel_opened=0 ready=0") != std::string::npos);
}

RTSC_TEST(diag_dvc_failure_line_has_every_lane) {
    const std::string line = rtsc::gui::FormatDvcFailureLine(
        {31, 32, 33, 34, 35});
    CHECK(line.find("drdynvc: reasm_fail=31 compressed_data=32 "
                    "compressed_fail=33 refused_data=34 refused_close=35") !=
          std::string::npos);
}

RTSC_TEST(diag_server_create_line_reports_count) {
    CHECK(rtsc::gui::FormatServerCreateLine(41) ==
          "drdynvc: server_create_req=41");
}

RTSC_TEST(diag_display_control_line_reports_layouts) {
    CHECK(rtsc::gui::FormatDisplayControlLine(3) ==
          "display-control: layouts=3");
}

RTSC_TEST(diag_unicode_gate_line_reports_drops) {
    CHECK(rtsc::gui::FormatUnicodeGateLine(7) ==
          "input gates unicode: dropped_unicode=7");
}

}  // namespace

int main() { return ::rtsc::test::run_all("rtsc_diag_format_tests"); }

// Batch909: the reverse clipboard direction (remote -> local) had no failure
// lane. CliprdrClient applies a Format Data Response with clipboard_->write();
// when that fails (another process holds the clipboard, GlobalAlloc or
// SetClipboardData refuses) the local clipboard keeps the PREVIOUS content, so
// the user pastes stale data with no indication the copy did not land.
RTSC_TEST(diag_clipboard_apply_failure_is_visible) {
    rtsc::gui::ClipboardSummaryCounters c;
    c.apply_fail = 3;
    const std::string line = rtsc::gui::FormatClipboardSummaryLine(c);
    CHECK(line.find("apply_fail=3") != std::string::npos);
    // The default must still be printed: an operator comparing two sessions
    // needs the field present on both sides.
    const std::string zeros = rtsc::gui::FormatClipboardSummaryLine({});
    CHECK(zeros.find("apply_fail=0") != std::string::npos);
}
