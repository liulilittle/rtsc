// Clipboard virtual channel (cliprdr) structure layer ([MS-RDPECLIP] 2.2).

#include "rtsc/channel/cliprdr_client.h"
#include "rtsc/clipboard/clipboard.h"
#include "rtsc/clipboard/drop_files.h"
#include "rtsc/clipboard/file_list.h"
#include "rtsc/proto/cliprdr.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

RTSC_TEST(cliprdr_header_parses) {
    // msgType = CB_FORMAT_LIST (2), flags = 0, dataLen = 8.
    const std::vector<uint8_t> h = {0x02, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00,
                                    0x00};
    CliprdrHeader out;
    CHECK(CliprdrHeader::parse(h.data(), h.size(), out) == Status::Ok);
    CHECK(out.msg_type == CliprdrMsgType::kFormatList);
    CHECK_EQ(out.msg_flags, static_cast<uint16_t>(0));
    CHECK_EQ(out.data_len, static_cast<uint32_t>(8));
    CHECK(CliprdrHeader::parse(h.data(), 7, out) == Status::NeedMoreData);
}

RTSC_TEST(cliprdr_monitor_ready_pdu_round_trip) {
    const auto pdu = BuildCliprdrPdu(CliprdrMsgType::kMonitorReady, 0, {});
    CHECK_EQ(pdu.size(), static_cast<size_t>(8));
    CliprdrPdu out;
    CHECK(CliprdrPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK(out.header.msg_type == CliprdrMsgType::kMonitorReady);
    CHECK(out.data.empty());
}

RTSC_TEST(cliprdr_format_list_round_trip) {
    CliprdrFormatList list;
    list.formats = {kCfUnicodeText, kCfDib, kCfHdrop};
    const auto payload = list.encode();
    CHECK_EQ(payload.size(), static_cast<size_t>(12));

    const auto pdu = BuildCliprdrPdu(CliprdrMsgType::kFormatList, 0, payload);
    CliprdrPdu out;
    CHECK(CliprdrPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.header.data_len, static_cast<uint32_t>(12));

    CliprdrFormatList parsed;
    CHECK(CliprdrFormatList::parse(out.data, parsed) == Status::Ok);
    CHECK_EQ(parsed.formats.size(), static_cast<size_t>(3));
    CHECK_EQ(parsed.formats[0], static_cast<uint32_t>(kCfUnicodeText));
    CHECK_EQ(parsed.formats[2], static_cast<uint32_t>(kCfHdrop));
}

RTSC_TEST(cliprdr_format_list_rejects_ragged_length) {
    const std::vector<uint8_t> bad = {1, 0, 0, 0, 2, 0};  // 6 bytes, not a multiple of 4
    CliprdrFormatList list;
    CHECK(CliprdrFormatList::parse(bad, list) == Status::InvalidLength);
}

RTSC_TEST(cliprdr_format_data_request_round_trip) {
    CliprdrFormatDataRequest req;
    req.format_id = kCfUnicodeText;
    const auto payload = req.encode();

    const auto pdu =
        BuildCliprdrPdu(CliprdrMsgType::kFormatDataRequest, 0, payload);
    CliprdrPdu out;
    CHECK(CliprdrPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);

    CliprdrFormatDataRequest parsed;
    CHECK(CliprdrFormatDataRequest::parse(out.data, parsed) == Status::Ok);
    CHECK_EQ(parsed.format_id, static_cast<uint32_t>(kCfUnicodeText));
}

// CLIPRDR_FORMAT_DATA_REQUEST carries exactly one 4-byte formatId
// ([MS-RDPECLIP] 2.2.5.4); trailing bytes are a framing error.
RTSC_TEST(cliprdr_format_data_request_body_is_exact) {
    CliprdrFormatDataRequest req;
    CHECK(CliprdrFormatDataRequest::parse({1, 0, 0, 0}, req) == Status::Ok);
    CHECK_EQ(req.format_id, static_cast<uint32_t>(1));
    CHECK(CliprdrFormatDataRequest::parse({1, 0, 0}, req) ==
          Status::NeedMoreData);
    CHECK(CliprdrFormatDataRequest::parse({1, 0, 0, 0, 0}, req) ==
          Status::InvalidLength);
}

RTSC_TEST(cliprdr_format_data_response_carries_payload) {
    // A Unicode text response: "Hi\0" in UTF-16LE.
    const std::vector<uint8_t> text = {0x48, 0x00, 0x69, 0x00, 0x00, 0x00};
    const auto pdu = BuildCliprdrPdu(CliprdrMsgType::kFormatDataResponse,
                                     kClipResponseOk, text);
    CliprdrPdu out;
    CHECK(CliprdrPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK(out.header.msg_type == CliprdrMsgType::kFormatDataResponse);
    CHECK_EQ(out.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    CHECK(out.data == text);
}

RTSC_TEST(cliprdr_pdu_rejects_truncated_payload) {
    // dataLen = 10 but only 4 bytes of payload follow.
    const std::vector<uint8_t> pdu = {0x02, 0x00, 0x00, 0x00, 0x0A, 0x00,
                                      0x00, 0x00, 0x01, 0x02, 0x03, 0x04};
    CliprdrPdu out;
    CHECK(CliprdrPdu::parse(pdu.data(), pdu.size(), out) == Status::NeedMoreData);
}

// ---- client channel handler ([MS-RDPECLIP] 1.3) ---------------------------

namespace {

// A test double for the local clipboard: it records writes and serves the
// formats/data the test configures.
class FakeClipboard final : public rtsc::clipboard::Clipboard {
 public:
    std::vector<uint32_t> formats() override { return formats_; }
    bool read(uint32_t format, std::vector<uint8_t>& out) override {
        if (read_fails_) {
            out.clear();
            return false;
        }
        auto it = data_.find(format);
        if (it == data_.end()) return false;
        out = it->second;
        return true;
    }
bool write(uint32_t format, const std::vector<uint8_t>& data) override {
    ++write_count_;
    if (write_fails_) return false;
    data_[format] = data;
    // The platform clipboard exposes a written format through formats(), so a
    // remote-applied write becomes part of what this client would advertise.
    if (std::find(formats_.begin(), formats_.end(), format) == formats_.end()) {
        formats_.push_back(format);
    }
    return true;
}

    bool read_fails_ = false;
    bool write_fails_ = false;
    std::vector<uint32_t> formats_;
    std::map<uint32_t, std::vector<uint8_t>> data_;
    unsigned write_count_ = 0;
};

// Decodes one sent channel chunk (CHANNEL_PDU_HEADER + cliprdr PDU) into the
// cliprdr PDU.
CliprdrPdu DecodeChunk(const std::vector<uint8_t>& chunk) {
    CliprdrPdu pdu;
    CHECK_EQ(chunk.size() >= ChannelPduHeader::kSize, true);
    const uint8_t* p = chunk.data() + ChannelPduHeader::kSize;
    const size_t n = chunk.size() - ChannelPduHeader::kSize;
    CHECK(CliprdrPdu::parse(p, n, pdu) == Status::Ok);
    return pdu;
}

// Wraps a cliprdr PDU in a channel message and feeds it to the client.
void FeedPdu(rtsc::channel::CliprdrClient& client, CliprdrMsgType type,
             uint16_t flags, const std::vector<uint8_t>& body) {
    const auto pdu = BuildCliprdrPdu(type, flags, body);
    for (const auto& chunk : FragmentChannelMessage(pdu)) {
        client.OnChannelData(chunk.data(), chunk.size());
    }
}

// Builds the payload of a server CB_CLIP_CAPS PDU with the given general flags.
std::vector<uint8_t> ServerCapsBody(uint32_t flags) {
    ByteWriter w;
    w.u16le(1);  // cCapabilitiesSets
    w.u16le(0);  // pad1
    w.u16le(1);  // capabilitySetType = CB_CAPSTYPE_GENERAL
    w.u16le(12);  // lengthCapability
    w.u32le(2);  // CB_CAPS_VERSION_2
    w.u32le(flags);
    return w.take();
}

void FeedServerCaps(rtsc::channel::CliprdrClient& client, uint32_t flags) {
    FeedPdu(client, CliprdrMsgType::kClipCaps, 0, ServerCapsBody(flags));
}

// Feeds the server Monitor Ready PDU ([MS-RDPECLIP] 2.2.2.2): it is sent by
// the server, and receiving it is what drives the client's initialization
// sequence ([MS-RDPECLIP] 1.3.2.1 step 3).
void FeedMonitorReady(rtsc::channel::CliprdrClient& client) {
    FeedPdu(client, CliprdrMsgType::kMonitorReady, 0, {});
}

// The message types of the PDUs the client sent, in order.
std::vector<CliprdrMsgType> SentTypes(
    const std::vector<std::vector<uint8_t>>& sent) {
    std::vector<CliprdrMsgType> types;
    types.reserve(sent.size());
    for (const auto& chunk : sent) {
        types.push_back(DecodeChunk(chunk).header.msg_type);
    }
    return types;
}

bool HasSentType(const std::vector<std::vector<uint8_t>>& sent,
                 CliprdrMsgType type) {
    for (const auto& chunk : sent) {
        if (DecodeChunk(chunk).header.msg_type == type) return true;
    }
    return false;
}

uint32_t ReadU32Le(const std::vector<uint8_t>& d) {
    return static_cast<uint32_t>(d[0]) | (static_cast<uint32_t>(d[1]) << 8) |
           (static_cast<uint32_t>(d[2]) << 16) |
           (static_cast<uint32_t>(d[3]) << 24);
}

}  // namespace

// Regression for S6: the old code made Start() send a CB_MONITOR_READY PDU
// first. That violates [MS-RDPECLIP] 1.3.2.1 step 2 and 2.2.2.2, which define
// the Monitor Ready PDU as a server-to-client PDU.
// A Format List Response has no data payload; the verdict travels in msgFlags
// ([MS-RDPECLIP] 2.2.3.2), so a body makes the PDU malformed.
RTSC_TEST(cliprdr_format_list_response_must_be_empty) {
    FakeClipboard clip;
    rtsc::channel::CliprdrClient client(
        &clip, [](const std::vector<uint8_t>&) {});
    FeedPdu(client, CliprdrMsgType::kFormatListResponse, kClipResponseOk,
            {0x00});
    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(0));

    FeedPdu(client, CliprdrMsgType::kFormatListResponse, kClipResponseOk, {});
    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(1));
    CHECK(client.last_format_list_response_ok());
}

// Lock/Unlock Clip Data carry exactly one 4-byte clipDataId.
RTSC_TEST(cliprdr_lock_clip_data_body_is_exact) {
    FakeClipboard clip;
    rtsc::channel::CliprdrClient client(
        &clip, [](const std::vector<uint8_t>&) {});
    FeedPdu(client, CliprdrMsgType::kLockClipData, 0,
            {0x34, 0x12, 0x00, 0x00, 0xFF});
    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0));
    CHECK_EQ(client.lock_clipdata_count(), static_cast<unsigned>(0));

    FeedPdu(client, CliprdrMsgType::kLockClipData, 0, {0x34, 0x12, 0x00, 0x00});
    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0x1234));
    CHECK_EQ(client.lock_clipdata_count(), static_cast<unsigned>(1));
}

// The Monitor Ready PDU has no data payload ([MS-RDPECLIP] 2.2.2.2); a body
// makes it malformed and it must not trigger the initialization sequence.
RTSC_TEST(cliprdr_client_monitor_ready_must_be_empty) {
    FakeClipboard clip;
    rtsc::channel::CliprdrClient client(
        &clip, [](const std::vector<uint8_t>) {});
    FeedPdu(client, CliprdrMsgType::kMonitorReady, 0, {0x00});
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(0));
    // The PDU is malformed, so the rejection is counted: silently dropping it
    // would leave the clipboard diagnostic blind to a peer that pads the PDU.
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    FeedPdu(client, CliprdrMsgType::kMonitorReady, 0, {});
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
}

// The capabilities body is header(4) + cCapabilitiesSets * (type,length,data);
// bytes after the last declared set are a framing error and must not update
// the negotiated flags.
RTSC_TEST(cliprdr_client_caps_trailing_bytes_rejected) {
    FakeClipboard clip;
    rtsc::channel::CliprdrClient client(
        &clip, [](const std::vector<uint8_t>&) {});

    auto body = ServerCapsBody(rtsc::channel::kClipCapsUseLongFormatNames);
    body.push_back(0xFF);
    body.push_back(0xFF);
    FeedPdu(client, CliprdrMsgType::kClipCaps, 0, body);
    CHECK_EQ(client.server_caps_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.server_flags(), static_cast<uint32_t>(0));

    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    CHECK_EQ(client.server_caps_count(), static_cast<unsigned>(1));
    CHECK((client.server_flags() &
           rtsc::channel::kClipCapsUseLongFormatNames) != 0);
}
// A long format list whose entry has no NUL terminator is malformed: the whole
// list is rejected, nothing is committed and no Format List Response is sent
// (mirroring the server-side fail-closed parser).
RTSC_TEST(cliprdr_client_format_list_rejects_unterminated_name) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);

    ByteWriter body;
    body.u32le(kCfUnicodeText);
    body.u16le(static_cast<uint16_t>(u'A'));  // no terminator
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, body.take());

    CHECK_EQ(client.remote_format_list_count(), static_cast<unsigned>(0));
    CHECK(client.remote_formats().empty());
    CHECK_EQ(client.format_list_response_count(), static_cast<unsigned>(0));
    // The server side counts the same defect (cliprdr_server OnFormatList);
    // the client must too, so "clipboard rejects: malformed" is not blind to a
    // peer whose list cannot be parsed.
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // A well-formed long list still works.
    ByteWriter good;
    good.u32le(kCfUnicodeText);
    good.u16le(static_cast<uint16_t>(u'X'));
    good.u16le(0);
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, good.take());
    CHECK_EQ(client.remote_format_list_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.remote_formats().size(), static_cast<size_t>(1));
    CHECK_EQ(client.format_list_response_count(), static_cast<unsigned>(1));
}

// In short-name mode entries are fixed-size; a ragged tail is a framing error
// and must not yield a partial accepted list.
RTSC_TEST(cliprdr_client_format_list_rejects_ragged_tail) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u32le(kCfUnicodeText);
    body.u16le(0x00);
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, body.take());

    CHECK_EQ(client.remote_format_list_count(), static_cast<unsigned>(0));
    CHECK(client.remote_formats().empty());
    CHECK_EQ(client.format_list_response_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
}
RTSC_TEST(cliprdr_client_start_does_not_send_monitor_ready) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText, kCfDib};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();

    // [MS-RDPECLIP] 2.2.2.2: "The Monitor Ready PDU is sent from the server to
    // the client". The client must never send one.
    CHECK_EQ(HasSentType(sent, CliprdrMsgType::kMonitorReady), false);
    CHECK_EQ(client.monitor_ready_count(), static_cast<unsigned>(0));
    // Nothing is sent before the server Monitor Ready PDU arrives: capabilities
    // and the format list answer it ([MS-RDPECLIP] 1.3.2.1 step 3).
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
}

// [MS-RDPECLIP] 1.3.2.1 steps 3-5: on the server Monitor Ready PDU the client
// sends Clipboard Capabilities, then the Temporary Directory, then a Format
// List.
RTSC_TEST(cliprdr_client_monitor_ready_triggers_initialization_sequence) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText, kCfDib};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");

    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
    FeedMonitorReady(client);

    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(1));
    // The exact message-type sequence, independent of the payloads.
    const std::vector<CliprdrMsgType> want = {CliprdrMsgType::kClipCaps,
                                              CliprdrMsgType::kTempDirectory,
                                              CliprdrMsgType::kFormatList};
    CHECK(SentTypes(sent) == want);
    CHECK_EQ(sent.size(), static_cast<size_t>(3));

    const CliprdrPdu caps = DecodeChunk(sent[0]);
    CHECK_EQ(caps.header.data_len, static_cast<uint32_t>(16));
    // cCapabilitiesSets=1, pad1=0, type=1, length=12, version=2, flags=LONG.
    CHECK_BYTES(caps.data, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x0C, 0x00, 0x02,
                0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00);
    CHECK_EQ(client.clip_caps_count(), static_cast<unsigned>(1));

    // [MS-RDPECLIP] 2.2.2.3: wszTempDir is a fixed 520-byte block holding a
    // null-terminated path; the unused space is filled with null characters.
    const CliprdrPdu temp = DecodeChunk(sent[1]);
    CHECK_EQ(temp.header.data_len, static_cast<uint32_t>(520));
    CHECK_EQ(temp.data.size(), static_cast<size_t>(520));
    const std::string path = "C:\\temp\\clipdata";
    const auto want_path = std::vector<uint8_t>([&] {
        std::vector<uint8_t> v;
        for (const char c : path) {
            v.push_back(static_cast<uint8_t>(c));
            v.push_back(0x00);
        }
        return v;
    }());
    CHECK(temp.data.size() >= want_path.size());
    CHECK(std::equal(want_path.begin(), want_path.end(), temp.data.begin()));
    CHECK_EQ(temp.data[want_path.size()], static_cast<uint8_t>(0));
    bool padding_is_null = true;
    for (size_t i = want_path.size() + 2; i < temp.data.size(); ++i) {
        if (temp.data[i] != 0) padding_is_null = false;
    }
    CHECK(padding_is_null);
    CHECK(client.local_temp_directory() == path);
    CHECK_EQ(client.temp_directory_sent_count(), static_cast<unsigned>(1));

    const CliprdrPdu list = DecodeChunk(sent[2]);
    // Two long format names (the server advertised CB_USE_LONG_FORMAT_NAMES):
    // formatId(4) + a single null wchar(2) each.
    CHECK_EQ(list.data.size(), static_cast<size_t>(2 * 6));
    CHECK_EQ(ReadU32Le(list.data), static_cast<uint32_t>(kCfUnicodeText));
}

// The initialization sequence runs once even if the server repeats the Monitor
// Ready PDU.
RTSC_TEST(cliprdr_client_initialization_sequence_runs_once) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");

    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    FeedMonitorReady(client);
    const size_t after_first = sent.size();
    FeedMonitorReady(client);
    CHECK_EQ(sent.size(), after_first);
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(2));
    CHECK_EQ(client.clip_caps_count(), static_cast<unsigned>(1));
}

// A Monitor Ready PDU that arrives before Start() (the channel is joined) is
// still answered, but only once Start() arms the client.
RTSC_TEST(cliprdr_client_monitor_ready_before_start_is_answered_on_start) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");

    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    FeedMonitorReady(client);
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(1));

    client.Start();
    const std::vector<CliprdrMsgType> want = {CliprdrMsgType::kClipCaps,
                                              CliprdrMsgType::kTempDirectory,
                                              CliprdrMsgType::kFormatList};
    CHECK(SentTypes(sent) == want);
}

// [MS-RDPECLIP] 2.2.3.2: the Format List Response carries the server's verdict
// in msgFlags (CB_RESPONSE_OK 0x0001 / CB_RESPONSE_FAIL 0x0002). It must be
// observable and must not be confused with the response this client sends.
RTSC_TEST(cliprdr_client_format_list_response_is_observable) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(0));

    FeedPdu(client, CliprdrMsgType::kFormatListResponse, kClipResponseOk, {});
    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(1));
    CHECK_EQ(client.last_format_list_response_ok(), true);
    // The send-side counter (the responses this client sends to the server)
    // must not move because of an inbound response.
    CHECK_EQ(client.format_list_response_count(), static_cast<unsigned>(0));

    FeedPdu(client, CliprdrMsgType::kFormatListResponse, kClipResponseFail, {});
    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(2));
    CHECK_EQ(client.last_format_list_response_ok(), false);
    CHECK_EQ(client.format_list_response_count(), static_cast<unsigned>(0));
}

// [MS-RDPECLIP] 2.2.2.1.1.1: CB_USE_LONG_FORMAT_NAMES must be set by both
// endpoints for the long format name variant to be used. Until the server
// capabilities arrive the client must not assume long names.
RTSC_TEST(cliprdr_client_long_format_names_defaults_to_short) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    CHECK_EQ(client.server_caps_received(), false);
    CHECK_EQ(client.long_format_names(), false);
}

RTSC_TEST(cliprdr_client_long_format_names_follow_server_capabilities) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    // The server does not advertise long format names: the negotiated variant
    // is the short one even though this client advertises the capability.
    FeedServerCaps(client, 0);
    CHECK_EQ(client.server_caps_received(), true);
    CHECK_EQ(client.long_format_names(), false);

    // A General Capability Set without the flag keeps it off.
    FeedServerCaps(client, rtsc::channel::kClipCapsCanLockClipData);
    CHECK_EQ(client.long_format_names(), false);
}

RTSC_TEST(cliprdr_client_long_format_names_negotiated_when_both_agree) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    CHECK_EQ(client.server_caps_received(), true);
    CHECK_EQ(client.long_format_names(), true);
    CHECK_EQ(client.server_flags(),
             static_cast<uint32_t>(rtsc::channel::kClipCapsUseLongFormatNames |
                                   rtsc::channel::kClipCapsStreamFileClip));
}

RTSC_TEST(cliprdr_client_short_format_list_responds_ok) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    FeedServerCaps(client, 0);
    CHECK_EQ(client.long_format_names(), false);

    ByteWriter body;
    body.u32le(kCfText);
    for (int i = 0; i < 32; ++i) body.u8(0);
    body.u32le(kCfUnicodeText);
    for (int i = 0; i < 32; ++i) body.u8(0);
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, body.take());

    CHECK_EQ(client.remote_formats().size(), static_cast<size_t>(2));
    CHECK_EQ(client.remote_formats()[0], static_cast<uint32_t>(kCfText));
    CHECK_EQ(client.remote_formats()[1], static_cast<uint32_t>(kCfUnicodeText));
    // Eager sync: the response is followed by a data request for the preferred
    // format (CF_UNICODETEXT).
    CHECK_EQ(sent.size(), static_cast<size_t>(2));
    const CliprdrPdu resp = DecodeChunk(sent[0]);
    CHECK(resp.header.msg_type == CliprdrMsgType::kFormatListResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    const CliprdrPdu req = DecodeChunk(sent[1]);
    CHECK(req.header.msg_type == CliprdrMsgType::kFormatDataRequest);
    CHECK_EQ(req.data.size(), static_cast<size_t>(4));
    CHECK_EQ(ReadU32Le(req.data), static_cast<uint32_t>(kCfUnicodeText));
}

RTSC_TEST(cliprdr_client_long_format_list_parses_names) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);

    ByteWriter body;
    // formatId = 0xC004, name = "Native" (UTF-16LE, null-terminated).
    body.u32le(0xC004);
    for (char16_t c : std::u16string(u"Native")) {
        body.u16le(static_cast<uint16_t>(c));
    }
    body.u16le(0);
    // formatId = 3 (Metafile), no name (a single null wchar).
    body.u32le(kCfBitmap);
    body.u16le(0);
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, body.take());

    CHECK_EQ(client.remote_formats().size(), static_cast<size_t>(2));
    CHECK_EQ(client.remote_formats()[0], static_cast<uint32_t>(0xC004));
    CHECK_EQ(client.remote_formats()[1], static_cast<uint32_t>(kCfBitmap));
    CHECK_EQ(sent.size(), static_cast<size_t>(2));  // response + data request
    const CliprdrPdu resp = DecodeChunk(sent[0]);
    CHECK(resp.header.msg_type == CliprdrMsgType::kFormatListResponse);
}

RTSC_TEST(cliprdr_client_format_data_request_reads_local) {
    FakeClipboard clip;
    const std::vector<uint8_t> text = {0x48, 0x00, 0x69, 0x00, 0x00, 0x00};
    clip.data_[kCfUnicodeText] = text;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u32le(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataRequest, 0, body.take());

    CHECK_EQ(sent.size(), static_cast<size_t>(1));
    const CliprdrPdu resp = DecodeChunk(sent[0]);
    CHECK(resp.header.msg_type == CliprdrMsgType::kFormatDataResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    CHECK(resp.data == text);
}

// [MS-RDPECLIP] 2.2.3.1: a Format Data Request is one 4-byte format id; a body
// of any other length cannot be parsed and must not be served. The server side
// counts it (cliprdr_server OnFormatDataRequest); this client must too.
RTSC_TEST(cliprdr_client_format_data_request_body_is_malformed) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
    CHECK_EQ(sent.size(), static_cast<size_t>(0));

    // Three bytes cannot name a format id; nothing may be answered.
    FeedPdu(client, CliprdrMsgType::kFormatDataRequest, 0, {0x0D, 0x00, 0x00});
    CHECK_EQ(client.format_data_request_count(), static_cast<unsigned>(0));
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // A well-formed request still works.
    ByteWriter body;
    body.u32le(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataRequest, 0, body.take());
    CHECK_EQ(client.format_data_request_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
}

RTSC_TEST(cliprdr_client_format_data_request_reports_fail_when_absent) {
    FakeClipboard clip;  // empty clipboard
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u32le(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataRequest, 0, body.take());

    CHECK_EQ(sent.size(), static_cast<size_t>(1));
    const CliprdrPdu resp = DecodeChunk(sent[0]);
    CHECK(resp.header.msg_type == CliprdrMsgType::kFormatDataResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

RTSC_TEST(cliprdr_client_format_data_response_writes_local) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    const std::vector<uint8_t> text = {0x48, 0x00, 0x69, 0x00, 0x00, 0x00};
    client.RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, text);

    CHECK(clip.data_[kCfUnicodeText] == text);
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(1));
}

// A failed write fires no WM_CLIPBOARDUPDATE, so the swallow guard must not be
// armed: the next genuine local change has to be reported ([MS-RDPECLIP]
// 1.3.2.2.1).
RTSC_TEST(cliprdr_client_failed_remote_write_does_not_swallow_local_change) {
    FakeClipboard clip;
    clip.write_fails_ = true;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, 0);
    client.Start();
    FeedMonitorReady(client);
    client.RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            {0x41, 0x00, 0x00, 0x00});
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(1));
    CHECK(clip.data_.empty());
    // Batch909: the failed apply must be counted. Without it a paste returns
    // the previous clipboard with no trace that the remote copy did not land.
    CHECK_EQ(client.local_apply_fail_count(), static_cast<unsigned>(1));
    const size_t after_write = sent.size();

    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_write + 1);
    const CliprdrPdu list = DecodeChunk(sent.back());
    CHECK(list.header.msg_type == CliprdrMsgType::kFormatList);
}

// OK and FAIL are mutually exclusive; both set is ambiguous and must be
// treated as a failure (fail-close, matching the file-contents path).
RTSC_TEST(cliprdr_client_format_data_response_ok_and_fail_is_failure) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse,
            kClipResponseOk | kClipResponseFail, {0x41, 0x00, 0x00, 0x00});
    CHECK(clip.data_.empty());
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(0));
}

RTSC_TEST(cliprdr_client_format_list_response_ok_and_fail_is_failure) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    FeedPdu(client, CliprdrMsgType::kFormatListResponse,
            kClipResponseOk | kClipResponseFail, {});
    CHECK(!client.last_format_list_response_ok());
}

// [MS-RDPECLIP] 2.2.3.2: the Format List Response carries its verdict in
// msgFlags and has no payload, so a body makes the PDU malformed. The server
// side counts it (cliprdr_server OnFormatListResponse); this client must too.
RTSC_TEST(cliprdr_client_format_list_response_body_is_malformed) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));

    FeedPdu(client, CliprdrMsgType::kFormatListResponse, kClipResponseOk,
            {0x41});
    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // An empty-body response is still processed normally.
    FeedPdu(client, CliprdrMsgType::kFormatListResponse, kClipResponseOk, {});
    CHECK(client.last_format_list_response_ok());
    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(1));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
}

// A malformed CB_CLIP_CAPS body is counted, matching the server's diagnostics.
RTSC_TEST(cliprdr_client_malformed_clip_caps_counted) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    FeedPdu(client, CliprdrMsgType::kClipCaps, 0, {1, 2, 3});  // too short
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // A declared capability set that runs past the body is malformed too.
    FeedPdu(client, CliprdrMsgType::kClipCaps, 0,
            {1, 0, 0, 0, 1, 0, 0xFF, 0xFF});
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(2));

    // Trailing bytes after the last declared set are a framing error.
    FeedPdu(client, CliprdrMsgType::kClipCaps, 0,
            {0, 0, 0, 0, 0xAA});
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(3));
}
// batch747: WM_CLIPBOARDUPDATE is system-wide -- any process on the desktop
// writing the clipboard raises it. Reporting every event made the client resend
// a Format List identical to the previous one, so the server ran an eager sync
// for nothing. A repeat with the same advertised formats and bytes is silent.
RTSC_TEST(cliprdr_client_repeated_event_without_a_content_change_is_silent) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    clip.data_[kCfUnicodeText] = {0x41, 0x00};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    FeedMonitorReady(client);
    const size_t after_start = sent.size();

    // First observation establishes the baseline and is reported.
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_start + 1);

    // Another process copies text: the event fires, what we advertise has not
    // moved. Nothing goes out.
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_start + 1);

    // The advertised payload really changing is reported again.
    clip.data_[kCfUnicodeText] = {0x42, 0x00};
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_start + 2);
    CHECK(DecodeChunk(sent.back()).header.msg_type ==
          CliprdrMsgType::kFormatList);

    // So is the format set.
    clip.formats_.push_back(kCfDib);
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_start + 3);

    // Installing/clearing the file-list provider changes what we offer too.
    struct NullProvider final : rtsc::clipboard::FileListProvider {
        uint32_t file_count() const override { return 0; }
        bool file_info(uint32_t, rtsc::clipboard::FileInfo&) const override {
            return false;
        }
        bool read_range(uint32_t, uint64_t, uint32_t,
                        std::vector<uint8_t>& out) override {
            out.clear();
            return false;
        }
    } provider;
    client.SetFileListProvider(&provider);
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_start + 4);
    client.SetFileListProvider(nullptr);
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_start + 5);
}

RTSC_TEST(cliprdr_client_local_change_sends_format_list) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    // The initialization sequence must complete before a local change is
    // reported ([MS-RDPECLIP] 1.3.2.1: the capability exchange comes first).
    FeedMonitorReady(client);
    const size_t after_start = sent.size();
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_start + 1);
    const CliprdrPdu list = DecodeChunk(sent.back());
    CHECK(list.header.msg_type == CliprdrMsgType::kFormatList);
}

RTSC_TEST(cliprdr_client_local_change_before_init_is_not_sent) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.Start();
    // No server Monitor Ready yet: a Format List may not be sent before the
    // capability exchange completes ([MS-RDPECLIP] 1.3.2.1).
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
}

RTSC_TEST(cliprdr_client_remote_write_swallows_local_change) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.RequestRemoteFormat(kCfUnicodeText);
    const size_t after_request = sent.size();
    const std::vector<uint8_t> text = {0x41, 0x00, 0x00, 0x00};
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, text);
    CHECK_EQ(sent.size(), after_request);
    // The WM_CLIPBOARDUPDATE fired by applying the remote data must not be
    // echoed back to the server.
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_request);
}

RTSC_TEST(cliprdr_client_remote_write_swallows_repeated_local_change) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, 0);
    client.Start();
    FeedMonitorReady(client);
    const std::vector<uint8_t> text = {0x41, 0x00, 0x00, 0x00};
    client.RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, text);
    const size_t after_write = sent.size();
    // A single write can fire several WM_CLIPBOARDUPDATE events; every one
    // caused by our own write must be swallowed.
    client.OnLocalClipboardChanged();
    client.OnLocalClipboardChanged();
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_write);
    // A genuinely different local clipboard is then reported.
    clip.data_[kCfUnicodeText] = {0x42, 0x00, 0x00, 0x00};
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_write + 1);
    const CliprdrPdu list = DecodeChunk(sent.back());
    CHECK(list.header.msg_type == CliprdrMsgType::kFormatList);
}

RTSC_TEST(cliprdr_client_remote_write_reports_when_format_set_changes) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, 0);
    client.Start();
    FeedMonitorReady(client);
    const std::vector<uint8_t> text = {0x41, 0x00, 0x00, 0x00};
    client.RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, text);
    const size_t after_write = sent.size();
    client.OnLocalClipboardChanged();  // our own write: swallowed
    CHECK_EQ(sent.size(), after_write);
    // A genuinely different clipboard (a new format appears) is reported even
    // when the previously written data is unchanged.
    clip.formats_ = {kCfDib};
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_write + 1);
    const CliprdrPdu list = DecodeChunk(sent.back());
    CHECK(list.header.msg_type == CliprdrMsgType::kFormatList);
}

RTSC_TEST(cliprdr_client_remote_write_keeps_guard_on_read_failure) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, 0);
    client.Start();
    FeedMonitorReady(client);
    const std::vector<uint8_t> text = {0x41, 0x00, 0x00, 0x00};
    client.RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, text);
    const size_t after_write = sent.size();
    // If the clipboard cannot be read the guard must stay armed (no echo).
    clip.read_fails_ = true;
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_write);
}

RTSC_TEST(cliprdr_client_zero_length_write_does_not_loop) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, 0);
    client.Start();
    FeedMonitorReady(client);
    // A remote zero-length write must still arm the guard.
    client.RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, {});
    const size_t after_write = sent.size();
    // The WM_CLIPBOARDUPDATE from our own (empty) write is swallowed.
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_write);
    // A genuinely different non-empty clipboard is then reported.
    clip.data_[kCfUnicodeText] = {0x42, 0x00};
    client.OnLocalClipboardChanged();
    CHECK_EQ(sent.size(), after_write + 1);
    const CliprdrPdu list = DecodeChunk(sent.back());
    CHECK(list.header.msg_type == CliprdrMsgType::kFormatList);
}

RTSC_TEST(cliprdr_client_temp_directory_recorded) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    for (char16_t c : std::u16string(u"C:\\temp\\clipdata")) {
        body.u16le(static_cast<uint16_t>(c));
    }
    body.u16le(0);
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0, body.take());

    CHECK(client.temp_directory() == std::string("C:\\temp\\clipdata"));
    CHECK_EQ(client.temp_directory_count(), static_cast<unsigned>(1));
}

// [MS-RDPECLIP] 2.2.5.7: wszTempDir is a fixed 520-byte field holding a
// NUL-terminated UTF-16LE string. A field without the terminator is malformed
// and must not be recorded as the peer's temporary directory.
RTSC_TEST(cliprdr_client_temp_directory_requires_terminator) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u16le(static_cast<uint16_t>(u'A'));
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0, body.take());

    CHECK(client.temp_directory().empty());
    CHECK_EQ(client.temp_directory_count(), static_cast<unsigned>(0));
    // Same verdict, same count as the server side: a rejected payload is
    // visible in "clipboard rejects: malformed" (C7).
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
}

// The field is an array of UTF-16 code units; a trailing odd byte cannot form
// a code unit and must make the whole PDU malformed (no silent truncation).
RTSC_TEST(cliprdr_client_temp_directory_rejects_odd_length) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0,
            std::vector<uint8_t>{0x41, 0x00, 0x00, 0x00, 0x42});

    CHECK(client.temp_directory().empty());
    CHECK_EQ(client.temp_directory_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
}

// The field is fixed at 520 bytes; a longer body is not a Temporary Directory
// PDU and must be rejected rather than parsed up to the first NUL.
RTSC_TEST(cliprdr_client_temp_directory_rejects_oversized_field) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    std::vector<uint8_t> body(520, 0x41);
    body.push_back(0x00);
    body.push_back(0x00);
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0, body);

    CHECK(client.temp_directory().empty());
    CHECK_EQ(client.temp_directory_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));
}

// The field is NUL-padded: bytes after the first terminator must be zero
// ([MS-RDPECLIP] 2.2.2.3).
RTSC_TEST(cliprdr_client_temp_directory_rejects_embedded_nul) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0,
            {0x41, 0x00, 0x00, 0x00, 0x42, 0x00});
    CHECK(client.temp_directory().empty());
    CHECK_EQ(client.temp_directory_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // Proper NUL padding is accepted.
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0,
            {0x41, 0x00, 0x00, 0x00, 0x00, 0x00});
    CHECK(client.temp_directory() == std::string("A"));
    CHECK_EQ(client.temp_directory_count(), static_cast<unsigned>(1));
}
// A UTF-16 surrogate pair is a single code point and must become one 4-byte
// UTF-8 sequence; emitting two 3-byte halves (CESU-8) is not valid UTF-8.
RTSC_TEST(cliprdr_client_temp_directory_decodes_surrogate_pair) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u16le(0xD83Du);  // U+1F600 GRINNING FACE, high surrogate
    body.u16le(0xDE00u);  // low surrogate
    body.u16le(0);
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0, body.take());

    CHECK(client.temp_directory() == std::string("\xF0\x9F\x98\x80"));
}

// An unpaired surrogate cannot be encoded in UTF-8; it must become U+FFFD so
// the recorded string is always valid UTF-8.
RTSC_TEST(cliprdr_client_temp_directory_replaces_unpaired_surrogate) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u16le(0xD83Du);  // lone high surrogate
    body.u16le(0);
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0, body.take());

    CHECK(client.temp_directory() == std::string("\xEF\xBF\xBD"));
}

// A LOCK/UNLOCK whose body is not exactly one clipDataId is rejected, and the
// rejection must be observable. The server side counts it (cliprdr_server
// OnLockClipData), and this client already counts an undersized CLIPRDR_CAPS
// payload as malformed, so silently dropping it here leaves the operator
// diagnostic blind to a peer that cannot express a lock id at all.
RTSC_TEST(cliprdr_client_counts_a_malformed_lock_body) {
    FakeClipboard clip;
    rtsc::channel::CliprdrClient client(
        &clip, [](const std::vector<uint8_t>) {});
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));

    // One byte too many: not a clipDataId.
    FeedPdu(client, CliprdrMsgType::kLockClipData, 0,
            {0x34, 0x12, 0x00, 0x00, 0xFF});
    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0));
    CHECK_EQ(client.lock_clipdata_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(1));

    // Too short: also rejected and counted.
    FeedPdu(client, CliprdrMsgType::kUnlockClipData, 0, {0x34, 0x12});
    CHECK_EQ(client.unlock_clipdata_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(2));

    // The well-formed form still works after the rejects.
    FeedPdu(client, CliprdrMsgType::kLockClipData, 0,
            {0x34, 0x12, 0x00, 0x00});
    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0x1234));
    CHECK_EQ(client.lock_clipdata_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(2));
}

RTSC_TEST(cliprdr_client_lock_unlock_tracked) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u32le(0x1234);
    FeedPdu(client, CliprdrMsgType::kLockClipData, 0, body.take());
    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0x1234));
    CHECK_EQ(client.lock_clipdata_count(), static_cast<unsigned>(1));
    ByteWriter unlock;
    unlock.u32le(0x1234);
    FeedPdu(client, CliprdrMsgType::kUnlockClipData, 0, unlock.take());
    CHECK_EQ(client.unlock_clipdata_count(), static_cast<unsigned>(1));
}

// [MS-RDPECLIP] 2.2.5.9: Unlock Clipboard Data releases the outstanding lock.
// After the unlock the old clipDataId must no longer gate file serves.
RTSC_TEST(cliprdr_client_unlock_releases_locked_id) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter lock;
    lock.u32le(0x1234);
    FeedPdu(client, CliprdrMsgType::kLockClipData, 0, lock.take());
    ByteWriter unlock;
    unlock.u32le(0x1234);
    FeedPdu(client, CliprdrMsgType::kUnlockClipData, 0, unlock.take());

    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0));
    CHECK_EQ(client.lock_clipdata_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.unlock_clipdata_count(), static_cast<unsigned>(1));
}

// An unlock naming a different id must not release (or replace) the
// outstanding lock.
RTSC_TEST(cliprdr_client_unlock_with_other_id_keeps_lock) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter lock;
    lock.u32le(0x1234);
    FeedPdu(client, CliprdrMsgType::kLockClipData, 0, lock.take());
    ByteWriter unlock;
    unlock.u32le(0x9999);
    FeedPdu(client, CliprdrMsgType::kUnlockClipData, 0, unlock.take());

    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0x1234));
}

RTSC_TEST(cliprdr_client_truncated_pdu_is_buffered) {
    FakeClipboard clip;
    clip.data_[kCfUnicodeText] = {0x41, 0x00};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter body;
    body.u32le(kCfUnicodeText);
    const std::vector<uint8_t> pdu =
        BuildCliprdrPdu(CliprdrMsgType::kFormatDataRequest, 0, body.take());
    const size_t half = pdu.size() / 2;
    {
        ByteWriter w;
        w.u32le(static_cast<uint32_t>(pdu.size()));
        w.u32le(static_cast<uint32_t>(rtsc::proto::kChannelFirst));
        w.bytes(pdu.data(), half);
        const auto chunk = w.take();
        client.OnChannelData(chunk.data(), chunk.size());
    }
    CHECK_EQ(sent.size(), static_cast<size_t>(0));  // incomplete
    {
        ByteWriter w;
        w.u32le(static_cast<uint32_t>(pdu.size()));
        w.u32le(static_cast<uint32_t>(rtsc::proto::kChannelLast));
        w.bytes(pdu.data() + half, pdu.size() - half);
        const auto chunk = w.take();
        client.OnChannelData(chunk.data(), chunk.size());
    }
    CHECK_EQ(sent.size(), static_cast<size_t>(1));
    const CliprdrPdu resp = DecodeChunk(sent[0]);
    CHECK(resp.header.msg_type == CliprdrMsgType::kFormatDataResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
}

RTSC_TEST(cliprdr_client_short_format_list_sent_when_not_negotiated) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, 0);
    client.Start();
    FeedMonitorReady(client);
    const CliprdrPdu list = DecodeChunk(sent.back());
    CHECK(list.header.msg_type == CliprdrMsgType::kFormatList);
    // Short format name: formatId(4) + formatName(32).
    CHECK_EQ(list.data.size(), static_cast<size_t>(36));
}

RTSC_TEST(cliprdr_client_maps_bitmap_and_drops_handle_formats) {
    FakeClipboard clip;
    clip.formats_ = {kCfBitmap, rtsc::clipboard::kCfPalette, kCfUnicodeText,
                     rtsc::clipboard::kCfMetafilepict};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(client, 0);
    client.Start();
    FeedMonitorReady(client);
    const CliprdrPdu list = DecodeChunk(sent.back());
    CHECK(list.header.msg_type == CliprdrMsgType::kFormatList);
    // Two 36-byte short entries: CF_DIB (mapped from CF_BITMAP) and
    // CF_UNICODETEXT. CF_PALETTE / CF_METAFILEPICT have no byte form and are
    // not promised to the peer.
    CHECK_EQ(list.data.size(), static_cast<size_t>(72));
    if (list.data.size() < 72) return;
    CHECK_EQ(ReadU32Le(list.data), static_cast<uint32_t>(kCfDib));
    CHECK_EQ(ReadU32Le(std::vector<uint8_t>(list.data.begin() + 36,
                                            list.data.end())),
             static_cast<uint32_t>(kCfUnicodeText));
}

// ---- file contents structures ([MS-RDPECLIP] 2.2.4) ------------------------

namespace {

void WriteU64Le(ByteWriter& w, uint64_t v) {
    w.u32le(static_cast<uint32_t>(v & 0xFFFFFFFFu));
    w.u32le(static_cast<uint32_t>(v >> 32));
}

uint64_t ReadU64Le(const std::vector<uint8_t>& d) {
    return ReadU32Le(d) |
           (static_cast<uint64_t>(ReadU32Le(
                std::vector<uint8_t>(d.begin() + 4, d.end()))) << 32);
}

// Builds a provider that serves `bytes` from the first FileInfo.
class FakeProvider final : public rtsc::clipboard::FileListProvider {
 public:
    uint32_t file_count() const override {
        return static_cast<uint32_t>(files.size());
    }
    bool file_info(uint32_t index, rtsc::clipboard::FileInfo& out) const override {
        if (index >= files.size()) return false;
        if (fail_info_) {
            out = rtsc::clipboard::FileInfo{};
            return false;
        }
        out = files[index];
        return true;
    }
    bool read_range(uint32_t index, uint64_t offset, uint32_t count,
                    std::vector<uint8_t>& out) override {
        if (index >= files.size()) return false;
        if (fail_reads_) {
            out.clear();
            return false;
        }
        const auto& b = blocks[index];
        if (offset >= b.size()) {
            out.clear();
            return true;
        }
        const size_t n = std::min<size_t>(count, b.size() - static_cast<size_t>(offset));
        out.assign(b.begin() + static_cast<ptrdiff_t>(offset),
                   b.begin() + static_cast<ptrdiff_t>(offset + n));
        return true;
    }

    bool fail_reads_ = false;
    bool fail_info_ = false;
    std::vector<rtsc::clipboard::FileInfo> files;
    std::vector<std::vector<uint8_t>> blocks;
};

// A CliprdrClient factory. The client holds a copy of the lambda, so `sent`
// must outlive the client.
std::unique_ptr<rtsc::channel::CliprdrClient> MakeClient(
    FakeClipboard* clip, std::vector<std::vector<uint8_t>>& sent) {
    return std::make_unique<rtsc::channel::CliprdrClient>(
        clip, [&sent](const std::vector<uint8_t>& m) { sent.push_back(m); });
}

std::vector<uint8_t> FcrBody(uint32_t stream_id, int32_t lindex,
                             uint32_t dw_flags, uint64_t position,
                             uint32_t cb_requested) {
    CliprdrFileContentsRequest req;
    req.stream_id = stream_id;
    req.lindex = lindex;
    req.dw_flags = dw_flags;
    req.n_position_low = static_cast<uint32_t>(position & 0xFFFFFFFFu);
    req.n_position_high = static_cast<uint32_t>(position >> 32);
    req.cb_requested = cb_requested;
    return req.encode();
}

std::vector<uint8_t> FcrBodyLocked(uint32_t stream_id, int32_t lindex,
                                   uint32_t dw_flags, uint64_t position,
                                   uint32_t cb_requested, uint32_t clip_data_id) {
    CliprdrFileContentsRequest req;
    req.stream_id = stream_id;
    req.lindex = lindex;
    req.dw_flags = dw_flags;
    req.n_position_low = static_cast<uint32_t>(position & 0xFFFFFFFFu);
    req.n_position_high = static_cast<uint32_t>(position >> 32);
    req.cb_requested = cb_requested;
    req.has_clip_data_id = true;
    req.clip_data_id = clip_data_id;
    return req.encode();
}

std::vector<uint8_t> FcRespBody(uint32_t stream_id,
                                const std::vector<uint8_t>& data) {
    CliprdrFileContentsResponse resp;
    resp.stream_id = stream_id;
    resp.data = data;
    return resp.encode(true);
}

// Arms a client for file-clip serving: provider set, stream file clip enabled,
// and a (successful) server capability exchange so the serve gates are open.
std::unique_ptr<rtsc::channel::CliprdrClient> MakeServeClient(
    FakeClipboard* clip, FakeProvider* provider,
    std::vector<std::vector<uint8_t>>& sent) {
    auto client = MakeClient(clip, sent);
    client->EnableFileClip();
    client->SetFileListProvider(provider);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    return client;
}

}  // namespace

// kFileContentsSize / kFileContentsRange ([MS-RDPECLIP] 2.2.4.1).
RTSC_TEST(cliprdr_file_contents_flags_values) {
    uint32_t size_flag = 0x00000001u;
    uint32_t range_flag = 0x00000002u;
    CHECK_EQ(static_cast<uint32_t>(kFileContentsSize), size_flag);
    CHECK_EQ(static_cast<uint32_t>(kFileContentsRange), range_flag);
}

RTSC_TEST(cliprdr_file_contents_request_parses_minimal) {
    ByteWriter w;
    w.u32le(0x01020304);  // streamID
    w.u32le(3);           // lindex
    w.u32le(kFileContentsSize);
    w.u32le(0);  // nPositionLow
    w.u32le(0);  // nPositionHigh
    w.u32le(8);  // cbRequested
    CliprdrFileContentsRequest out;
    CHECK(CliprdrFileContentsRequest::parse(w.take(), out) == Status::Ok);
    CHECK_EQ(out.stream_id, static_cast<uint32_t>(0x01020304));
    CHECK_EQ(out.lindex, 3);
    CHECK_EQ(out.dw_flags, static_cast<uint32_t>(kFileContentsSize));
    CHECK_EQ(out.cb_requested, static_cast<uint32_t>(8));
    CHECK_EQ(out.has_clip_data_id, false);
    CHECK_EQ(out.clip_data_id, static_cast<uint32_t>(0));
}

RTSC_TEST(cliprdr_file_contents_request_parses_clip_data_id) {
    // Canonical 28-byte request: the fixed header followed by clipDataId.
    // There is NO presence field on the wire ([MS-RDPECLIP] 2.2.5.3).
    ByteWriter w;
    w.u32le(5);
    w.u32le(1);
    w.u32le(kFileContentsRange);
    w.u32le(0x100);
    w.u32le(0);
    w.u32le(64 * 1024);
    w.u32le(0x11223344);  // clipDataId
    CliprdrFileContentsRequest out;
    CHECK(CliprdrFileContentsRequest::parse(w.take(), out) == Status::Ok);
    CHECK_EQ(out.stream_id, static_cast<uint32_t>(5));
    CHECK_EQ(out.has_clip_data_id, true);
    CHECK_EQ(out.clip_data_id, static_cast<uint32_t>(0x11223344));
}

// F1/r4: only 24 (no clipDataId) and 28 (id present) are legal; every other
// length in 20..40 is InvalidLength.
RTSC_TEST(cliprdr_file_contents_request_rejects_invalid_lengths) {
    std::vector<uint8_t> body;
    {
        ByteWriter w;
        w.u32le(1);
        w.u32le(0);
        w.u32le(1);
        w.u32le(0);
        w.u32le(0);
        w.u32le(8);
        body = w.take();
    }
    CliprdrFileContentsRequest out;
    CHECK(CliprdrFileContentsRequest::parse(body, out) == Status::Ok);
    for (size_t n = 20; n <= 40; ++n) {
        if (n == 24 || n == 28) continue;  // the two legal sizes
        std::vector<uint8_t> bad = body;
        bad.resize(n);
        CHECK(CliprdrFileContentsRequest::parse(bad, out) == Status::InvalidLength);
    }
}

// r2: a bare 24-byte RANGE request round-trips.
RTSC_TEST(cliprdr_file_contents_request_range_24b_round_trip) {
    CliprdrFileContentsRequest req;
    req.stream_id = 2;
    req.lindex = 0;
    req.dw_flags = kFileContentsRange;
    req.n_position_low = 0x1000;
    req.n_position_high = 0;
    req.cb_requested = 1024;
    const auto blob = req.encode();
    CHECK_EQ(blob.size(), static_cast<size_t>(24));
    CliprdrFileContentsRequest out;
    CHECK(CliprdrFileContentsRequest::parse(blob, out) == Status::Ok);
    CHECK_EQ(out.dw_flags, static_cast<uint32_t>(kFileContentsRange));
    CHECK_EQ(out.has_clip_data_id, false);
    CHECK_EQ(out.cb_requested, static_cast<uint32_t>(1024));
}

RTSC_TEST(cliprdr_file_contents_request_encode_round_trip) {
    CliprdrFileContentsRequest req;
    req.stream_id = 7;
    req.lindex = 2;
    req.dw_flags = kFileContentsSize;
    req.n_position_low = 0x1000;
    req.n_position_high = 0x2000;
    req.cb_requested = 8;
    req.has_clip_data_id = true;
    req.clip_data_id = 0x55;
    const auto blob = req.encode();
    CHECK_EQ(blob.size(), static_cast<size_t>(28));
    CliprdrFileContentsRequest out;
    CHECK(CliprdrFileContentsRequest::parse(blob, out) == Status::Ok);
    CHECK_EQ(out.stream_id, static_cast<uint32_t>(7));
    CHECK_EQ(out.n_position_low, static_cast<uint32_t>(0x1000));
    CHECK_EQ(out.n_position_high, static_cast<uint32_t>(0x2000));
    CHECK_EQ(out.clip_data_id, static_cast<uint32_t>(0x55));
}

RTSC_TEST(cliprdr_file_contents_response_encode_ok) {
    CliprdrFileContentsResponse resp;
    resp.stream_id = 9;
    resp.data = {1, 2, 3, 4};
    const auto blob = resp.encode(true);
    // streamID(4) + data; the PDU header carries the flags.
    CHECK_EQ(blob.size(), static_cast<size_t>(8));
    CHECK_EQ(ReadU32Le(blob), static_cast<uint32_t>(9));
}

RTSC_TEST(cliprdr_file_contents_response_parse) {
    ByteWriter w;
    w.u32le(9);
    w.u8(0xAA);
    w.u8(0xBB);
    CliprdrFileContentsResponse out;
    CHECK(CliprdrFileContentsResponse::parse(w.take(), true, out) == Status::Ok);
    CHECK_EQ(out.stream_id, static_cast<uint32_t>(9));
    CHECK_EQ(out.data.size(), static_cast<size_t>(2));
    CHECK_EQ(out.data[0], static_cast<uint8_t>(0xAA));
    CHECK_EQ(out.data[1], static_cast<uint8_t>(0xBB));
}

// A FAIL response carries no useful payload ([MS-RDPECLIP] 2.2.4.2).
RTSC_TEST(cliprdr_file_contents_response_parse_drops_payload_on_fail) {
    ByteWriter w;
    w.u32le(9);
    w.u32le(0xAA);
    CliprdrFileContentsResponse out;
    CHECK(CliprdrFileContentsResponse::parse(w.take(), false, out) == Status::Ok);
    CHECK_EQ(out.stream_id, static_cast<uint32_t>(9));
    CHECK(out.data.empty());
}

RTSC_TEST(cliprdr_file_descriptor_parse) {
    std::vector<uint8_t> raw(CliprdrFileDescriptor::kSize, 0);
    {
        ByteWriter w;
        w.u32le(kFileDescriptorSize | kFileDescriptorAttributes);
        for (size_t i = 0; i < 32; ++i) w.u8(0);
        w.u32le(0x10);  // dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY
        for (size_t i = 0; i < 16; ++i) w.u8(0);
        WriteU64Le(w, 0x1F2A0B3C);
        w.u32le(0x00000001);  // nFileSizeHigh
        w.u32le(0x23456789);  // nFileSizeLow
        for (char16_t c : std::u16string(u"docs\\report.txt")) {
            w.u16le(static_cast<uint16_t>(c));
        }
        w.u16le(0);
        const auto head = w.take();
        CHECK(head.size() <= raw.size());
        std::copy(head.begin(), head.end(), raw.begin());
    }
    ByteReader r(raw.data(), raw.size());
    CliprdrFileDescriptor out;
    CHECK(CliprdrFileDescriptor::parse(r, out) == Status::Ok);
    CHECK_EQ(out.dw_flags,
             static_cast<uint32_t>(kFileDescriptorSize |
                                   kFileDescriptorAttributes));
    CHECK_EQ(out.file_attributes, static_cast<uint32_t>(0x10));
    CHECK(out.is_directory());
    CHECK_EQ(out.last_write_time, static_cast<uint64_t>(0x1F2A0B3C));
    CHECK_EQ(out.file_size, static_cast<uint64_t>(0x0000000123456789ULL));
    CHECK(out.file_name == std::u16string(u"docs\\report.txt"));
}

// r13: without FD_FILESIZE the size fields are not meaningful and must not be
// misread.
RTSC_TEST(cliprdr_file_descriptor_only_reads_size_with_flag) {
    std::vector<uint8_t> raw(CliprdrFileDescriptor::kSize, 0);
    {
        ByteWriter w;
        w.u32le(kFileDescriptorAttributes);  // no FD_FILESIZE
        for (size_t i = 0; i < 32; ++i) w.u8(0);
        w.u32le(0);
        for (size_t i = 0; i < 16; ++i) w.u8(0);
        WriteU64Le(w, 0);
        w.u32le(0x00000002);
        w.u32le(0x34567890);
        for (char16_t c : std::u16string(u"n.txt")) {
            w.u16le(static_cast<uint16_t>(c));
        }
        w.u16le(0);
        const auto head = w.take();
        std::copy(head.begin(), head.end(), raw.begin());
    }
    ByteReader r(raw.data(), raw.size());
    CliprdrFileDescriptor out;
    CHECK(CliprdrFileDescriptor::parse(r, out) == Status::Ok);
    CHECK_EQ(out.file_size, static_cast<uint64_t>(0));
    // The same byte layout with FD_FILESIZE set is read as the real size.
    ByteWriter w2;
    w2.u32le(kFileDescriptorSize | kFileDescriptorAttributes);
    for (size_t i = 0; i < 32; ++i) w2.u8(0);
    w2.u32le(0);
    for (size_t i = 0; i < 16; ++i) w2.u8(0);
    WriteU64Le(w2, 0);
    w2.u32le(0x00000002);
    w2.u32le(0x34567890);
    for (char16_t c : std::u16string(u"n.txt")) {
        w2.u16le(static_cast<uint16_t>(c));
    }
    w2.u16le(0);
    std::vector<uint8_t> raw2(CliprdrFileDescriptor::kSize, 0);
    const auto head2 = w2.take();
    std::copy(head2.begin(), head2.end(), raw2.begin());
    ByteReader r2(raw2.data(), raw2.size());
    CliprdrFileDescriptor out2;
    CHECK(CliprdrFileDescriptor::parse(r2, out2) == Status::Ok);
    CHECK_EQ(out2.file_size, static_cast<uint64_t>(0x0000000234567890ULL));
}

// r12: a truncated descriptor cannot be parsed.
RTSC_TEST(cliprdr_file_descriptor_rejects_truncated) {
    std::vector<uint8_t> raw(CliprdrFileDescriptor::kSize, 0);
    raw.resize(100);  // header plus a handful of name bytes
    ByteReader r(raw.data(), raw.size());
    CliprdrFileDescriptor out;
    CHECK(CliprdrFileDescriptor::parse(r, out) == Status::NeedMoreData);
}

// cFileName is 520 bytes (260 UTF-16 code units including the null): no null
// terminator within the field is a malformed descriptor.
RTSC_TEST(cliprdr_file_descriptor_rejects_unterminated_name) {
    ByteWriter w;
    w.u32le(0);
    for (size_t i = 0; i < 32; ++i) w.u8(0);
    w.u32le(0);
    for (size_t i = 0; i < 16; ++i) w.u8(0);
    WriteU64Le(w, 0);
    w.u32le(0);
    w.u32le(0);
    for (size_t i = 0; i < 260; ++i) w.u16le(static_cast<uint16_t>(0x41));
    const auto raw = w.take();
    CHECK_EQ(raw.size(), static_cast<size_t>(CliprdrFileDescriptor::kSize));
    ByteReader r(raw.data(), raw.size());
    CliprdrFileDescriptor out;
    CHECK(CliprdrFileDescriptor::parse(r, out) == Status::InvalidField);
}

RTSC_TEST(cliprdr_file_descriptor_encode_round_trip) {
    CliprdrFileDescriptor d;
    d.dw_flags = kFileDescriptorSize | kFileDescriptorAttributes;
    d.file_attributes = 0x20;
    d.last_write_time = 12345;
    d.file_size = 0x123456789ABCULL;
    d.file_name = u"照片.png";
    ByteWriter w;
    CHECK_EQ(d.write(w), true);
    CHECK_EQ(w.size(), CliprdrFileDescriptor::kSize);
    ByteReader r(w.data().data(), w.size());
    CliprdrFileDescriptor out;
    CHECK(CliprdrFileDescriptor::parse(r, out) == Status::Ok);
    CHECK_EQ(out.file_size, static_cast<uint64_t>(0x123456789ABCULL));
    CHECK(out.file_name == std::u16string(u"照片.png"));
}

RTSC_TEST(cliprdr_file_descriptor_write_rejects_long_name) {
    CliprdrFileDescriptor d;
    d.file_name.assign(260, u'A');  // 261 units with the null > 260 limit
    ByteWriter w;
    CHECK_EQ(d.write(w), false);
    CHECK_EQ(w.size(), static_cast<size_t>(0));
}

// The longest legal name is 259 code units plus the terminator (260 units,
// 520 bytes, zero padding); an embedded NUL cannot be encoded.
RTSC_TEST(cliprdr_file_descriptor_name_length_boundary) {
    CliprdrFileDescriptor d;
    d.file_name.assign(259, u'A');
    ByteWriter w;
    CHECK_EQ(d.write(w), true);
    CHECK_EQ(w.size(), static_cast<size_t>(CliprdrFileDescriptor::kSize));
    ByteReader r(w.data().data(), w.size());
    CliprdrFileDescriptor out;
    CHECK(CliprdrFileDescriptor::parse(r, out) == Status::Ok);
    CHECK_EQ(out.file_name.size(), static_cast<size_t>(259));
    CHECK_EQ(r.remaining(), static_cast<size_t>(0));

    CliprdrFileDescriptor with_nul;
    with_nul.file_name = std::u16string(u"a") + char16_t(0) + u"b";
    ByteWriter w2;
    CHECK_EQ(with_nul.write(w2), false);
    CHECK_EQ(w2.size(), static_cast<size_t>(0));
}
RTSC_TEST(cliprdr_file_list_round_trip) {
    CliprdrFileList list;
    CliprdrFileDescriptor a;
    a.dw_flags = kFileDescriptorSize | kFileDescriptorAttributes;
    a.last_write_time = 1;
    a.file_size = 100;
    a.file_name = u"a.txt";
    CliprdrFileDescriptor b;
    b.dw_flags = kFileDescriptorSize | kFileDescriptorAttributes;
    b.last_write_time = 2;
    b.file_size = 0;
    b.file_name = u"b.bin";
    list.files = {a, b};
    const auto payload = list.encode();
    CHECK_EQ(payload.size(), static_cast<size_t>(4 + 2 * CliprdrFileDescriptor::kSize));
    CliprdrFileList out;
    CHECK(CliprdrFileList::parse(payload, out) == Status::Ok);
    CHECK_EQ(out.files.size(), static_cast<size_t>(2));
    CHECK(out.files[0].file_name == std::u16string(u"a.txt"));
    CHECK_EQ(out.files[0].file_size, static_cast<uint64_t>(100));
    CHECK_EQ(out.files[1].file_size, static_cast<uint64_t>(0));
}

// cItems x 592 must not overflow: a huge count over a tiny payload is
// rejected without a multiplication overflow.
RTSC_TEST(cliprdr_file_list_rejects_citems_overflow) {
    ByteWriter w;
    w.u32le(0xFFFFFFFF);
    CliprdrFileList out;
    CHECK(CliprdrFileList::parse(w.take(), out) == Status::InvalidLength);
}

// A parse failure must not leave the partially decoded list behind ("parse =
// validate + commit"): the caller receives an empty list.
// An empty file list is exactly 4 bytes (cItems=0); trailing bytes are a
// framing error, and a successful parse replaces any previous content.
RTSC_TEST(cliprdr_file_list_empty_boundary) {
    CliprdrFileList empty;
    const std::vector<uint8_t> payload = empty.encode();
    CHECK(payload == std::vector<uint8_t>({0, 0, 0, 0}));

    CliprdrFileList out;
    CliprdrFileDescriptor stale;
    stale.file_name = u"stale";
    out.files = {stale};
    CHECK(CliprdrFileList::parse(payload, out) == Status::Ok);
    CHECK(out.files.empty());

    CHECK(CliprdrFileList::parse({0, 0, 0, 0, 0xAA}, out) ==
          Status::InvalidLength);
    CHECK(CliprdrFileList::parse({}, out) == Status::InvalidLength);
}
RTSC_TEST(cliprdr_file_list_failure_leaves_no_partial_entries) {
    CliprdrFileList list;
    CliprdrFileDescriptor good;
    good.file_name = u"ok.txt";
    CliprdrFileDescriptor bad;
    bad.file_name.assign(260, u'A');  // no room for the terminator
    list.files = {good, bad};
    // encode() refuses the bad name, so build the wire bytes by hand.
    ByteWriter w;
    w.u32le(2);
    CliprdrFileDescriptor encoded_good = good;
    CHECK_EQ(encoded_good.write(w), true);
    // A name block of 260 non-NUL units inside a fixed 592-byte descriptor.
    w.u32le(0);
    for (size_t i = 0; i < 32; ++i) w.u8(0);
    w.u32le(0);
    for (size_t i = 0; i < 16; ++i) w.u8(0);
    WriteU64Le(w, 0);
    w.u32le(0);
    w.u32le(0);
    for (size_t i = 0; i < 260; ++i) w.u16le(static_cast<uint16_t>(0x41));

    CliprdrFileList out;
    out.files = {good};  // pre-existing content must not survive either
    CHECK(CliprdrFileList::parse(w.take(), out) == Status::InvalidLength);
    CHECK(out.files.empty());
}
RTSC_TEST(cliprdr_file_list_rejects_ragged_tail) {
    std::vector<uint8_t> body;
    {
        CliprdrFileList list;
        CliprdrFileDescriptor d;
        d.file_name = u"x";
        list.files = {d};
        body = list.encode();
    }
    body.push_back(0);
    CliprdrFileList out;
    CHECK(CliprdrFileList::parse(body, out) == Status::InvalidLength);
}

RTSC_TEST(cliprdr_file_list_empty_is_valid) {
    ByteWriter w;
    w.u32le(0);
    CliprdrFileList out;
    CHECK(CliprdrFileList::parse(w.take(), out) == Status::Ok);
    CHECK(out.files.empty());
}

RTSC_TEST(cliprdr_file_group_descriptor_constants) {
    CHECK(std::u16string(kFileGroupDescriptorName) ==
          std::u16string(u"FileGroupDescriptorW"));
    uint32_t de_facto_id = 0x046C0000u;
    CHECK_EQ(static_cast<uint32_t>(kDeFactoFileListFormatId), de_facto_id);
}

// ---- serve side: answering CB_FILECONTENTS_REQUEST -------------------------

// S-cap: stream file clip is off by default and toggled by EnableFileClip().
RTSC_TEST(cliprdr_client_file_clip_capability_default_off) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    CHECK_EQ(client->client_flags(),
             static_cast<uint32_t>(rtsc::channel::kClipCapsUseLongFormatNames));
    CHECK_EQ(client->file_clip_enabled(), false);
    CHECK_EQ(client->huge_file_support(), false);
}

// S-cap: EnableFileClip() ORs CB_STREAM_FILECLIP_ENABLED (0x04) into the
// advertised general flags; the HugeFile bit stays independent and off.
RTSC_TEST(cliprdr_client_enable_file_clip_sets_capability) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->SetTemporaryDirectory("C:\\temp\\clipdata");
    client->EnableFileClip();
    CHECK_EQ(client->file_clip_enabled(), true);
    CHECK_EQ(client->client_flags(),
             static_cast<uint32_t>(rtsc::channel::kClipCapsUseLongFormatNames |
                                   rtsc::channel::kClipCapsStreamFileClip));
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                                rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    const CliprdrPdu caps = DecodeChunk(sent[0]);
    // General flags field: length(4)+version(4)+flags(4) at offset 8.
    CHECK_EQ(ReadU32Le(std::vector<uint8_t>(caps.data.begin() + 12,
                                            caps.data.begin() + 16)),
             static_cast<uint32_t>(rtsc::channel::kClipCapsUseLongFormatNames |
                                   rtsc::channel::kClipCapsStreamFileClip));
}

RTSC_TEST(cliprdr_client_huge_file_support_is_independent) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    CHECK_EQ(client->huge_file_support(), false);
    client->EnableHugeFileSupport();
    CHECK_EQ(client->huge_file_support(), true);
    CHECK_EQ(client->client_flags(),
             static_cast<uint32_t>(rtsc::channel::kClipCapsUseLongFormatNames |
                                   rtsc::channel::kClipCapsStreamFileClip |
                                   rtsc::channel::kClipCapsHugeFileSupport));
}

// S1: a SIZE probe answers OK with the 64-bit file size regardless of huge
// support ([MS-RDPECLIP] 2.2.4.1, F13/F15).
RTSC_TEST(cliprdr_serve_size_returns_u64) {
    FakeClipboard clip;
    FakeProvider provider;
    rtsc::clipboard::FileInfo fi;
    fi.size = 0x100000123ULL;
    fi.name = u"big.bin";
    provider.files = {fi};
    provider.blocks = {{}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(3, 0, kFileContentsSize, 0, 8));

    CHECK_EQ(client->file_contents_request_received(), static_cast<unsigned>(1));
    CHECK_EQ(client->file_contents_response_sent(), static_cast<unsigned>(1));
    CHECK_EQ(sent.size(), static_cast<size_t>(1));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK(resp.header.msg_type == CliprdrMsgType::kFileContentsResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    CHECK_EQ(resp.data.size(), static_cast<size_t>(12));  // streamID(4) + size(8)
    const std::vector<uint8_t> size_bytes(resp.data.begin() + 4, resp.data.end());
    CHECK_EQ(ReadU64Le(size_bytes), static_cast<uint64_t>(0x100000123ULL));
}

// Serve F15: an empty file answers SIZE OK with an 8-byte zero size.
RTSC_TEST(cliprdr_serve_size_empty_file_is_valid) {
    FakeClipboard clip;
    FakeProvider provider;
    rtsc::clipboard::FileInfo fi;
    fi.size = 0;
    fi.name = u"empty";
    provider.files = {fi};
    provider.blocks = {{}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(4, 0, kFileContentsSize, 0, 8));

    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    const std::vector<uint8_t> size_bytes(resp.data.begin() + 4, resp.data.end());
    CHECK_EQ(ReadU64Le(size_bytes), static_cast<uint64_t>(0));
}

// D-B1 (channel end-to-end): a drop-file selection whose file no longer exists
// makes the provider's file_info fail, so SIZE must answer FAIL — never OK
// with a forged 8-byte zero size ([MS-RDPECLIP] 3.1.5.4.6 MUST FAIL).
RTSC_TEST(cliprdr_serve_size_missing_drop_file_responds_fail) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    rtsc::clipboard::DropFileList provider(
        {u"C:\\rtsc_definitely_missing_9f31\\gone.bin"});
    client->SetFileListProvider(&provider);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(61, 0, kFileContentsSize, 0, 8));

    CHECK_EQ(client->file_contents_response_sent(), static_cast<unsigned>(1));
    CHECK_EQ(client->file_contents_request_rejected(), static_cast<unsigned>(1));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK(resp.header.msg_type == CliprdrMsgType::kFileContentsResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
    CHECK_EQ(resp.data.size(), static_cast<size_t>(4));  // stream id only.
}

// S2: a RANGE probe answers OK with the requested bytes.
RTSC_TEST(cliprdr_serve_range_returns_bytes) {
    FakeClipboard clip;
    FakeProvider provider;
    rtsc::clipboard::FileInfo fi;
    fi.size = 4;
    fi.name = u"x";
    provider.files = {fi};
    provider.blocks = {{0x11, 0x22, 0x33, 0x44}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(5, 0, kFileContentsRange, 0, 4));

    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    CHECK_EQ(resp.data.size(), static_cast<size_t>(8));  // streamID + 4 bytes
    const std::vector<uint8_t> bytes(resp.data.begin() + 4, resp.data.end());
    CHECK(bytes == std::vector<uint8_t>({0x11, 0x22, 0x33, 0x44}));
}

// S3/F1: a malformed request body is dropped (no response) and counted.
RTSC_TEST(cliprdr_serve_drops_malformed_request) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    std::vector<uint8_t> body = FcrBody(6, 0, kFileContentsSize, 0, 8);
    body.resize(23);
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0, body);
    CHECK_EQ(client->file_contents_request_received(), static_cast<unsigned>(1));
    CHECK_EQ(client->file_contents_request_rejected(), static_cast<unsigned>(1));
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
    for (size_t n : {25u, 26u, 27u}) {
        body = FcrBody(6, 0, kFileContentsSize, 0, 8);
        body.resize(n);
        FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0, body);
    }
    CHECK_EQ(client->file_contents_request_rejected(), static_cast<unsigned>(4));
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
}

// S4/F2: an inbound request carrying msgFlags is ignored (loose), never served.
RTSC_TEST(cliprdr_serve_ignores_request_with_flags) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, kClipResponseOk,
            FcrBody(7, 0, kFileContentsRange, 0, 1));
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
    CHECK_EQ(client->file_contents_request_rejected(), static_cast<unsigned>(1));
}

// S5/F5: dwFlags with bits outside SIZE|RANGE is refused.
RTSC_TEST(cliprdr_serve_fails_bad_flags) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(8, 0, 0x80000000u, 0, 8));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK(resp.header.msg_type == CliprdrMsgType::kFileContentsResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
    CHECK_EQ(client->file_contents_request_rejected(), static_cast<unsigned>(1));
    CHECK_EQ(client->file_contents_response_sent(), static_cast<unsigned>(1));
}

// S6/F6: a SIZE probe must ask for exactly 8 bytes at position 0.
RTSC_TEST(cliprdr_serve_fails_size_with_bad_cb_or_position) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 8, u"x", false}};
    provider.blocks = {{0}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(9, 0, kFileContentsSize, 0, 4));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(10, 0, kFileContentsSize, 1, 8));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
}

// S7/F7: an out-of-range lindex is refused.
RTSC_TEST(cliprdr_serve_fails_out_of_range_lindex) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(11, 5, kFileContentsSize, 0, 8));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// S8/F8: a request carrying clipDataId is only served when we advertised
// CB_CAN_LOCK_CLIPDATA and the id matches the locked id. This client never
// advertises CAN_LOCK, so the request is always refused.
RTSC_TEST(cliprdr_serve_fails_clip_data_id_without_can_lock) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    ByteWriter lock_body;
    lock_body.u32le(0x22);
    FeedPdu(*client, CliprdrMsgType::kLockClipData, 0, lock_body.take());
    CHECK_EQ(client->locked_clipdata_id(), static_cast<uint32_t>(0x22));

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBodyLocked(12, 0, kFileContentsRange, 0, 1, 0x22));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// S9/F9: once our Format List was rejected, every file contents request fails.
RTSC_TEST(cliprdr_serve_format_list_rejected_fails_all) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFormatListResponse, kClipResponseFail, {});
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(13, 0, kFileContentsSize, 0, 8));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
    // A later, perfectly valid request still fails.
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(14, 0, kFileContentsSize, 0, 8));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
}

// S9b: once our Format List was rejected, a Format Data Request fails too --
// the same G1 gate the file-contents path already had.
RTSC_TEST(cliprdr_serve_format_data_rejected_list_fails) {
    FakeClipboard clip;
    clip.data_[kCfUnicodeText] = {0x48, 0x00, 0x69, 0x00, 0x00, 0x00};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, nullptr, sent);

    FeedPdu(*client, CliprdrMsgType::kFormatListResponse, kClipResponseFail, {});
    rtsc::proto::CliprdrFormatDataRequest req;
    req.format_id = kCfUnicodeText;
    FeedPdu(*client, CliprdrMsgType::kFormatDataRequest, 0, req.encode());
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK(resp.header.msg_type == CliprdrMsgType::kFormatDataResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));

    // A later OK response re-enables serving.
    FeedPdu(*client, CliprdrMsgType::kFormatListResponse, kClipResponseOk, {});
    FeedPdu(*client, CliprdrMsgType::kFormatDataRequest, 0, req.encode());
    const CliprdrPdu ok = DecodeChunk(sent.back());
    CHECK_EQ(ok.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    CHECK(ok.data == clip.data_[kCfUnicodeText]);
}
// S10/F10: a read failure answers FAIL.
RTSC_TEST(cliprdr_serve_fails_read_error) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 4, u"x", false}};
    provider.blocks = {{0x11, 0x22, 0x33, 0x44}};
    provider.fail_reads_ = true;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(15, 0, kFileContentsRange, 0, 4));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// S11/F11: EOF semantics of a range request.
RTSC_TEST(cliprdr_serve_range_eof_semantics) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 4, u"x", false}};
    provider.blocks = {{0x11, 0x22, 0x33, 0x44}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    // offset == size: OK with an empty range.
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(16, 0, kFileContentsRange, 4, 4));
    {
        const CliprdrPdu resp = DecodeChunk(sent.back());
        CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
        CHECK_EQ(resp.data.size(), static_cast<size_t>(4));  // streamID only
    }
    // offset > size: FAIL.
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(17, 0, kFileContentsRange, 5, 4));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
    // offset + count > size: OK, truncated at EOF.
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(18, 0, kFileContentsRange, 3, 100));
    {
        const CliprdrPdu resp = DecodeChunk(sent.back());
        CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
        CHECK_EQ(resp.data.size(), static_cast<size_t>(5));  // streamID + 1 byte
        CHECK_EQ(resp.data[4], static_cast<uint8_t>(0x44));
    }
}

// S12/F12: a zero-length range is refused.
RTSC_TEST(cliprdr_serve_fails_zero_cb) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 4, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(19, 0, kFileContentsRange, 0, 0));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
}

// S13/F14: a range larger than the serve cap is refused.
RTSC_TEST(cliprdr_serve_fails_oversized_request) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 0x200000, u"big", false}};
    provider.blocks = {{}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(20, 0, kFileContentsRange, 0, 1024 * 1024 + 1));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// S/F13: without huge-file support a range position >= 2^32 is refused,
// while a SIZE probe still returns the full 64-bit size.
RTSC_TEST(cliprdr_serve_rejects_huge_position_without_huge_support) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 0x100000000ULL, u"huge", false}};
    provider.blocks = {{}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(21, 0, kFileContentsRange, 0x100000000ULL, 4));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
    // SIZE is unaffected by the huge gate.
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(22, 0, kFileContentsSize, 0, 8));
    {
        const CliprdrPdu resp = DecodeChunk(sent.back());
        CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
        CHECK_EQ(resp.data.size(), static_cast<size_t>(12));
    }
}

// Direction B store gate: without a provider every request fails.
RTSC_TEST(cliprdr_serve_fails_without_provider) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(23, 0, kFileContentsSize, 0, 8));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(24, 0, kFileContentsRange, 0, 4));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
}

// ---- take side: requesting a remote file -----------------------------------

namespace {

// A server Format List that carries only the file-clip format, so the eager
// sync skips it (PickPreferredFormat must jump file formats).
void FeedFileOnlyFormatList(rtsc::channel::CliprdrClient& client,
                            uint32_t file_format_id) {
    ByteWriter w;
    w.u32le(file_format_id);
    for (char16_t c : std::u16string(u"FileGroupDescriptorW")) {
        w.u16le(static_cast<uint16_t>(c));
    }
    w.u16le(0);
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, w.take());
}

// A server Format List carrying a text format plus the file-clip format.
void FeedTextAndFileFormatList(rtsc::channel::CliprdrClient& client,
                               uint32_t file_format_id) {
    ByteWriter w;
    w.u32le(kCfUnicodeText);
    w.u16le(0);
    w.u32le(file_format_id);
    for (char16_t c : std::u16string(u"FileGroupDescriptorW")) {
        w.u16le(static_cast<uint16_t>(c));
    }
    w.u16le(0);
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, w.take());
}

}  // namespace

// T1: RequestRemoteFileList sends nothing until the server advertises
// CB_STREAM_FILECLIP_ENABLED.
RTSC_TEST(cliprdr_take_request_file_list_requires_server_file_clip) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    CHECK_EQ(client->remote_file_list_format_id(), static_cast<uint32_t>(0x0F00));
    const size_t before = sent.size();
    client->RequestRemoteFileList();
    CHECK_EQ(sent.size(), before);
}

// T2: with 0x04 negotiated and the FGDW format recognised, the request sends a
// Format Data Request for the file-list format id. The eager sync must not
// request the file format on its own.
RTSC_TEST(cliprdr_take_request_file_list_sends_format_data_request) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    // The Format List Response was sent, and because the new list carries the
    // file-list format the client also auto-requests the file list (a second
    // copy of files after a previous download must re-fetch it).
    CHECK_EQ(sent.size(), static_cast<size_t>(5));
    CHECK(DecodeChunk(sent[sent.size() - 2]).header.msg_type ==
          CliprdrMsgType::kFormatListResponse);
    CHECK(DecodeChunk(sent.back()).header.msg_type ==
          CliprdrMsgType::kFormatDataRequest);
    CHECK_EQ(ReadU32Le(DecodeChunk(sent.back()).data),
             static_cast<uint32_t>(0x0F00));

    client->RequestRemoteFileList();
    const CliprdrPdu req = DecodeChunk(sent.back());
    CHECK(req.header.msg_type == CliprdrMsgType::kFormatDataRequest);
    CHECK_EQ(ReadU32Le(req.data), static_cast<uint32_t>(0x0F00));
}

// T3: a Format Data Response for the file-list format parses the FILELIST and
// never touches the local clipboard.
RTSC_TEST(cliprdr_take_file_list_response_parses_without_clipboard_write) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();

    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.dw_flags = 0x6;
    f.file_size = 10;
    f.file_name = u"a.txt";
    CliprdrFileDescriptor d;
    d.dw_flags = 0x6;
    d.file_attributes = 0x10;
    d.file_name = u"dir";
    list.files = {f, d};
    const auto payload = list.encode();

    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            payload);

    CHECK_EQ(client->remote_file_list_received(), static_cast<unsigned>(1));
    CHECK_EQ(client->remote_file_list().size(), static_cast<size_t>(2));
    CHECK(client->remote_file_list()[0].file_name == std::u16string(u"a.txt"));
    CHECK_EQ(client->remote_file_list()[1].is_directory(), true);
    CHECK_EQ(client->have_remote_file_list(), true);
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(0));
    CHECK_EQ(clip.data_.count(0x0F00), static_cast<size_t>(0));
}

// T4: RequestRemoteFile requires the negotiated file clip bit.
RTSC_TEST(cliprdr_take_request_remote_file_requires_negotiation) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames);
    client->Start();
    FeedMonitorReady(*client);
    const size_t before = sent.size();

    bool called = false;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) { called = true; }),
             false);
    CHECK_EQ(called, false);
    CHECK_EQ(sent.size(), before);
}

// T5: only one file transfer is in flight (kMaxInflightFileOps = 1).
RTSC_TEST(cliprdr_take_request_remote_file_single_inflight) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    const auto first_done = [](uint32_t, std::u16string, uint64_t,
                               const std::vector<uint8_t>&, bool) {};
    CHECK_EQ(client->RequestRemoteFile(0, first_done), true);
    CHECK_EQ(client->RequestRemoteFile(0, first_done), false);
}

// T6: a directory descriptor is not downloadable (RequestRemoteFile fails).
RTSC_TEST(cliprdr_take_request_remote_file_directory_fails) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor d;
    d.file_attributes = 0x10;
    d.file_name = u"dir";
    list.files = {d};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) { called = true; }),
             false);
    CHECK_EQ(called, false);
    CHECK_EQ(client->file_contents_request_sent(), static_cast<unsigned>(0));
}

// T7: a download starts with a SIZE probe (cbRequested = 8, position 0).
RTSC_TEST(cliprdr_take_requests_size_first) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    const size_t before = sent.size();
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) {}),
             true);
    CHECK_EQ(sent.size(), before + 1);
    const CliprdrPdu req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest parsed;
    CHECK(CliprdrFileContentsRequest::parse(req.data, parsed) == Status::Ok);
    CHECK_EQ(parsed.dw_flags, static_cast<uint32_t>(kFileContentsSize));
    CHECK_EQ(parsed.cb_requested, static_cast<uint32_t>(8));
    CHECK_EQ(parsed.n_position_low, static_cast<uint32_t>(0));
    CHECK_EQ(parsed.n_position_high, static_cast<uint32_t>(0));
    CHECK_EQ(parsed.lindex, 0);
    CHECK_EQ(parsed.stream_id != 0, true);
}

// T8: after the SIZE answer a RANGE request for the remaining window follows.
RTSC_TEST(cliprdr_take_size_response_starts_range_request) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetTemporaryDirectory("C:\\temp\\clipdata");
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) {}),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);

    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, 10);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());

    const CliprdrPdu range_req = DecodeChunk(sent.back());
    CHECK(range_req.header.msg_type == CliprdrMsgType::kFileContentsRequest);
    CliprdrFileContentsRequest range_parsed;
    CHECK(CliprdrFileContentsRequest::parse(range_req.data, range_parsed) ==
          Status::Ok);
    CHECK_EQ(range_parsed.dw_flags, static_cast<uint32_t>(kFileContentsRange));
    CHECK_EQ(range_parsed.stream_id, size_parsed.stream_id);
    CHECK_EQ(range_parsed.cb_requested, static_cast<uint32_t>(10));
    CHECK_EQ(range_parsed.n_position_low, static_cast<uint32_t>(0));
}

// T9: a full transfer completes and invokes the callback with the data.
RTSC_TEST(cliprdr_take_transfers_file) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 3;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    std::u16string got_name;
    uint64_t got_size = 0;
    std::vector<uint8_t> got_data;
    bool got_ok = false;
    const auto done = [&](uint32_t, std::u16string name, uint64_t size,
                          const std::vector<uint8_t>& data, bool ok) {
        called = true;
        got_name = std::move(name);
        got_size = size;
        got_data = data;
        got_ok = ok;
    };
    CHECK_EQ(client->RequestRemoteFile(0, done), true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    const uint32_t stream_id = size_parsed.stream_id;

    ByteWriter rb;
    rb.u32le(stream_id);
    WriteU64Le(rb, 3);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(called, false);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            FcRespBody(stream_id, {0x41, 0x42, 0x43}));
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, true);
    CHECK_EQ(got_size, static_cast<uint64_t>(3));
    CHECK(got_name == std::u16string(u"a.txt"));
    CHECK(got_data == std::vector<uint8_t>({0x41, 0x42, 0x43}));
    // The slot is freed: a second download can start.
    CHECK_EQ(client->RequestRemoteFile(0, done), true);
}

// T/stale: a new Format List describes new clipboard content. Descriptors held
// from the previous list are stale even when the file format is still offered.
RTSC_TEST(cliprdr_new_format_list_invalidates_stale_file_list) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK(client->have_remote_file_list());

    // The same file-format id in a new list is a new selection: the old
    // descriptors must not survive it.
    FeedFileOnlyFormatList(*client, 0x0F00);
    CHECK(!client->have_remote_file_list());
    CHECK(client->remote_file_list().empty());
    bool called = false;
    CHECK_EQ(client->RequestRemoteFile(
                  0, [&](uint32_t, std::u16string, uint64_t,
                         const std::vector<uint8_t>&, bool) { called = true; }),
              false);
    CHECK(!called);
}

// T/shortfail: a FAIL response shorter than the 4-byte stream id cannot be
// matched; with exactly one transfer in flight it resolves that transfer
// instead of wedging the channel until the timeout.
RTSC_TEST(cliprdr_short_fail_response_resolves_in_flight) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 3;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    bool got_ok = false;
    CHECK_EQ(client->RequestRemoteFile(
                  0, [&](uint32_t, std::u16string, uint64_t,
                         const std::vector<uint8_t>&, bool ok) {
                      called = true;
                      got_ok = ok;
                  }),
              true);
    CHECK_EQ(client->in_flight_file_ops(), static_cast<size_t>(1));

    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseFail,
            {});
    CHECK(called);
    CHECK(!got_ok);
    CHECK_EQ(client->in_flight_file_ops(), static_cast<size_t>(0));
}
// T/oversized: a Size response longer than cbRequested fails the transfer.
RTSC_TEST(cliprdr_take_fails_oversized_size_response) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 3;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, 3);
    rb.u8(0);  // one byte too many
    const size_t before_short = sent.size();
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
    CHECK_EQ(sent.size(), before_short);
}

// T/short: a Size answer shorter than 8 bytes must fail before the 64-bit
// size is decoded (it would read past the body otherwise).
RTSC_TEST(cliprdr_take_fails_short_size_response) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 3;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    rb.u8(0);
    rb.u8(0);
    rb.u8(0);  // 3 bytes of the 8-byte size
    const size_t before_short = sent.size();
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
    CHECK_EQ(sent.size(), before_short);
}
// T/empty: a zero-byte range response before EOF is abnormal.
RTSC_TEST(cliprdr_take_fails_empty_response_mid_file) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, 10);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(called, false);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            FcRespBody(size_parsed.stream_id, {}));
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
}

// T/RESP-FAIL: a FAIL reply ends the transfer with ok=false.
RTSC_TEST(cliprdr_take_fails_on_response_fail) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseFail,
            FcRespBody(size_parsed.stream_id, {}));
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
}

// T/F4: a response carrying both OK and FAIL is treated as a failure.
RTSC_TEST(cliprdr_take_fails_on_ambiguous_response) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse,
            static_cast<uint16_t>(kClipResponseOk | kClipResponseFail),
            FcRespBody(size_parsed.stream_id, {}));
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
}

// T/F3: a response with neither flag is treated as a failure.
RTSC_TEST(cliprdr_take_fails_on_unflagged_response) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, 0,
            FcRespBody(size_parsed.stream_id, {}));
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
}

// T/late: a response whose stream id has no matching in-flight transfer is
// ignored.
RTSC_TEST(cliprdr_take_ignores_unmatched_response) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    bool called = false;
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            FcRespBody(999, {0x41}));
    CHECK_EQ(called, false);
    CHECK_EQ(client->in_flight_file_ops(), static_cast<size_t>(0));
}

// T/timeout: a stalled transfer is ended by Poll and counted.
RTSC_TEST(cliprdr_take_timeout_finishes) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetTransferTimeoutMs(50);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);

    // A deadline far in the future changes nothing.
    client->Poll(std::chrono::steady_clock::now());
    CHECK_EQ(called, false);
    CHECK_EQ(client->transfer_timeout_count(), static_cast<unsigned>(0));
    // Beyond the deadline the transfer is finished as a timeout.
    client->Poll(std::chrono::steady_clock::now() + std::chrono::milliseconds(200));
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
    CHECK_EQ(client->transfer_timeout_count(), static_cast<unsigned>(1));
}

// T/cancel: CancelRemoteFileContents ends the in-flight transfer.
RTSC_TEST(cliprdr_take_cancel_aborts) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    CHECK_EQ(client->in_flight_file_ops(), static_cast<size_t>(1));
    client->CancelRemoteFileContents();
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
    CHECK_EQ(client->in_flight_file_ops(), static_cast<size_t>(0));
}

// T/window: the range loop walks the file in configurable windows.
RTSC_TEST(cliprdr_take_window_loop_accumulates) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetFileTransferWindow(4);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    std::vector<uint8_t> accumulated;
    bool called = false;
    bool got_ok = false;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>& data, bool ok) {
                     called = true;
                     got_ok = ok;
                     accumulated = data;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    const uint32_t stream = size_parsed.stream_id;

    ByteWriter rb;
    rb.u32le(stream);
    WriteU64Le(rb, 10);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    // 4 + 4 + 2 byte windows.
    for (std::vector<uint8_t> chunk : {std::vector<uint8_t>({1, 2, 3, 4}),
                                       std::vector<uint8_t>({5, 6, 7, 8}),
                                       std::vector<uint8_t>({9, 10})}) {
        FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
                FcRespBody(stream, chunk));
    }
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, true);
    CHECK(accumulated ==
          std::vector<uint8_t>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10}));
}

// T/serialize: RequestRemoteFileList waits for the single-slot format-data
// request to complete (a format request is in flight).
RTSC_TEST(cliprdr_take_request_file_list_serializes_with_format_slot) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    // A list with a text format: the eager sync grabs the format-data slot.
    FeedTextAndFileFormatList(*client, 0x0F00);
    const size_t before = sent.size();
    client->RequestRemoteFileList();
    // pending_format_ is owned by the eager text request: nothing is sent yet.
    CHECK_EQ(sent.size(), before);
}

// r5/r6: dwFlags carrying both SIZE and RANGE, or neither, is refused.
RTSC_TEST(cliprdr_serve_fails_ambiguous_or_empty_flags) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(1, 0, kFileContentsSize | kFileContentsRange, 0, 1));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(2, 0, 0, 0, 1));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
}

// s3/F7: a negative lindex is out of range.
RTSC_TEST(cliprdr_serve_fails_negative_lindex) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(3, -1, kFileContentsRange, 0, 1));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// D1 lock gate: a canonical 28-byte request carries clipDataId, and without
// CB_CAN_LOCK_CLIPDATA advertised the serve path must FAIL (the lock gate must
// not be bypassable by a 28-byte body that was previously parsed without an id).
RTSC_TEST(cliprdr_serve_fails_canonical_28b_clipdata_request) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    ByteWriter w;
    w.u32le(30);
    w.u32le(0);
    w.u32le(kFileContentsRange);
    w.u32le(0);
    w.u32le(0);
    w.u32le(1);
    w.u32le(0x77);  // clipDataId
    const auto body = w.take();
    CHECK_EQ(body.size(), static_cast<size_t>(28));
    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0, body);

    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
    CHECK_EQ(resp.data.size(), static_cast<size_t>(4));  // streamID only
    CHECK_EQ(client->file_contents_request_rejected(), static_cast<unsigned>(1));
}

// D2 direction-B serve: a Format Data Request for the file-list format id we
// advertise is answered with a CLIPRDR_FILELIST built from the provider; the
// local clipboard (which would fail the read) is not touched.
RTSC_TEST(cliprdr_serve_file_list_format_data_response) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {
        {0, 100, u"a.txt", false},
        {0, 0, u"docs", true},
    };
    provider.blocks = {{}, {}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    rtsc::proto::CliprdrFormatDataRequest req;
    req.format_id = kDeFactoFileListFormatId;
    FeedPdu(*client, CliprdrMsgType::kFormatDataRequest, 0, req.encode());

    CHECK_EQ(sent.size(), static_cast<size_t>(1));
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK(resp.header.msg_type == CliprdrMsgType::kFormatDataResponse);
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseOk));
    CliprdrFileList list;
    CHECK(CliprdrFileList::parse(resp.data, list) == Status::Ok);
    CHECK_EQ(list.files.size(), static_cast<size_t>(2));
    CHECK(list.files[0].file_name == std::u16string(u"a.txt"));
    CHECK_EQ(list.files[0].file_size, static_cast<uint64_t>(100));
    CHECK_EQ(list.files[0].dw_flags & kFileDescriptorSize, static_cast<uint32_t>(kFileDescriptorSize));
    CHECK_EQ(list.files[1].is_directory(), true);
    CHECK_EQ(list.files[1].dw_flags & kFileDescriptorAttributes,
             static_cast<uint32_t>(kFileDescriptorAttributes));
}

// D2: a build failure (provider cannot enumerate) answers FAIL, distinct from
// an empty list which is still a valid response.
RTSC_TEST(cliprdr_serve_file_list_build_failure_responds_fail) {
    FakeClipboard clip;
    FakeProvider provider;
    provider.files = {{0, 1, u"x", false}};
    provider.blocks = {{0x11}};
    provider.fail_info_ = true;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    rtsc::proto::CliprdrFormatDataRequest req;
    req.format_id = kDeFactoFileListFormatId;
    FeedPdu(*client, CliprdrMsgType::kFormatDataRequest, 0, req.encode());
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// D2: without a provider the file-list request falls back to the clipboard
// read, which cannot serve it (FAIL).
RTSC_TEST(cliprdr_serve_file_list_without_provider_responds_fail) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);

    rtsc::proto::CliprdrFormatDataRequest req;
    req.format_id = kDeFactoFileListFormatId;
    FeedPdu(*client, CliprdrMsgType::kFormatDataRequest, 0, req.encode());
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// D2-R: a provider entry whose name cannot be encoded fails the whole list
// answer with FAIL (distinct from a legal empty list).
RTSC_TEST(cliprdr_serve_file_list_encode_failure_responds_fail) {
    FakeClipboard clip;
    FakeProvider provider;
    rtsc::clipboard::FileInfo fi;
    fi.name.assign(260, u'N');  // 260 units: no room for the null terminator
    provider.files = {fi};
    provider.blocks = {{}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    rtsc::proto::CliprdrFormatDataRequest req;
    req.format_id = kDeFactoFileListFormatId;
    FeedPdu(*client, CliprdrMsgType::kFormatDataRequest, 0, req.encode());
    const CliprdrPdu resp = DecodeChunk(sent.back());
    CHECK_EQ(resp.header.msg_flags, static_cast<uint16_t>(kClipResponseFail));
}

// T8: an empty remote file finishes normally right after the SIZE probe.
RTSC_TEST(cliprdr_take_empty_file_finishes_immediately) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 0;
    f.file_name = u"empty";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    bool got_ok = false;
    std::vector<uint8_t> got_data;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>& data, bool ok) {
                     called = true;
                     got_ok = ok;
                     got_data = data;
                 }),
             true);
    const size_t before = sent.size();
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, 0);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());

    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, true);
    CHECK(got_data.empty());
    // No RANGE request was issued for an already-complete file.
    CHECK_EQ(sent.size(), before);
}

// T9: a RANGE response larger than cbRequested fails the transfer.
RTSC_TEST(cliprdr_take_fails_oversized_range_response) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    const uint32_t stream = size_parsed.stream_id;
    ByteWriter rb;
    rb.u32le(stream);
    WriteU64Le(rb, 10);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(called, false);
    // The range window asked for 10 bytes; 11 is oversized.
    std::vector<uint8_t> eleven(11, 0x41);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            FcRespBody(stream, eleven));
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
}

// T10: a response arriving after the transfer timed out is ignored.
RTSC_TEST(cliprdr_take_late_response_after_timeout_ignored) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->SetTransferTimeoutMs(50);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    unsigned calls = 0;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     ++calls;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    const uint32_t stream = size_parsed.stream_id;

    client->Poll(std::chrono::steady_clock::now() + std::chrono::milliseconds(200));
    CHECK_EQ(calls, static_cast<unsigned>(1));
    CHECK_EQ(got_ok, false);
    // The stale reply (matching the old stream id) is dropped: the callback is
    // still invoked exactly once.
    ByteWriter rb;
    rb.u32le(stream);
    WriteU64Le(rb, 10);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(calls, static_cast<unsigned>(1));
    CHECK_EQ(client->file_contents_response_received(), static_cast<unsigned>(1));
}

// T17: the take path is gated before the initialization / capability exchange.
RTSC_TEST(cliprdr_take_guarded_before_init) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    // No server capabilities, no Start(): server_flags_ is still 0.

    client->RequestRemoteFileList();
    CHECK_EQ(sent.size(), static_cast<size_t>(0));
    bool called = false;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) { called = true; }),
             false);
    CHECK_EQ(called, false);
}

// cancel: the next transfer must not reuse the cancelled stream id.
RTSC_TEST(cliprdr_take_cancel_then_new_stream_id) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    const auto noop = [](uint32_t, std::u16string, uint64_t,
                         const std::vector<uint8_t>&, bool) {};
    CHECK_EQ(client->RequestRemoteFile(0, noop), true);
    const CliprdrPdu first_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest first_parsed;
    CHECK(CliprdrFileContentsRequest::parse(first_req.data, first_parsed) ==
          Status::Ok);
    const uint32_t first_stream = first_parsed.stream_id;
    client->CancelRemoteFileContents();
    CHECK_EQ(client->RequestRemoteFile(0, noop), true);
    const CliprdrPdu second_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest second_parsed;
    CHECK(CliprdrFileContentsRequest::parse(second_req.data, second_parsed) ==
          Status::Ok);
    CHECK_EQ(second_parsed.stream_id == first_stream, false);
}

// D3 take: a file whose reported size is >= 2^32 fails immediately when this
// client does not advertise huge-file support; with 0x20 enabled it proceeds.
RTSC_TEST(cliprdr_take_rejects_huge_file_without_huge_support) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 0x100000000ULL;
    f.file_name = u"huge.bin";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    bool called = false;
    bool got_ok = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     called = true;
                     got_ok = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    const size_t before = sent.size();
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, 0x100000000ULL);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(called, true);
    CHECK_EQ(got_ok, false);
    // No RANGE at/above 2^32 was issued.
    CHECK_EQ(sent.size(), before);
}

RTSC_TEST(cliprdr_take_huge_file_proceeds_with_huge_support) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    client->EnableHugeFileSupport();
    // This test exercises the huge-file (2^32+) path, which is above the
    // default download cap; disable the cap so the huge path is what is tested.
    client->SetMaxDownloadBytes(0);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip |
                               rtsc::channel::kClipCapsHugeFileSupport);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 0x100000100ULL;
    f.file_name = u"huge.bin";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) {}),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, 0x100000100ULL);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    // A RANGE at 0 is issued with the huge position encoded in the high word.
    const CliprdrPdu range_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest range_parsed;
    CHECK(CliprdrFileContentsRequest::parse(range_req.data, range_parsed) ==
          Status::Ok);
    CHECK_EQ(range_parsed.dw_flags, static_cast<uint32_t>(kFileContentsRange));
    CHECK_EQ(range_parsed.cb_requested, static_cast<uint32_t>(64 * 1024));
}

// D4: a stray Format Data Response with no outstanding request must never be
// written to the clipboard.
RTSC_TEST(cliprdr_client_stale_response_does_not_overwrite_clipboard) {
    FakeClipboard clip;
    const std::vector<uint8_t> text1 = {0x48, 0x00, 0x69, 0x00, 0x00, 0x00};
    const std::vector<uint8_t> text2 = {0x41, 0x00, 0x00, 0x00};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->RequestRemoteFormat(kCfUnicodeText);
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, text1);
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(1));
    // The stale reply left the first payload in place: only one write happened,
    // and what is readable through the clipboard is still text1.
    std::vector<uint8_t> after;
    CHECK(clip.read(kCfUnicodeText, after));
    CHECK(after == text1);
}

// A server-declared size above the configured download cap is failed before
// any RANGE request, and the rejection is counted. Without this, a hostile or
// broken server could declare an arbitrarily large file and exhaust memory.
RTSC_TEST(cliprdr_download_cap_rejects_oversized_file) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 2ull * 1024 * 1024;  // 2 MiB
    f.file_name = u"big.bin";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    const auto done = [&](uint32_t, std::u16string, uint64_t,
                          const std::vector<uint8_t>& data, bool ok) {
        called = true;
        CHECK(!ok);
        CHECK(data.empty());
    };
    client->SetMaxDownloadBytes(1024);  // 1 KiB: the 2 MiB file is over it
    CHECK_EQ(client->max_download_rejected_count(), static_cast<unsigned>(0));
    CHECK_EQ(client->RequestRemoteFile(0, done), true);

    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, f.file_size);
    const size_t before_range = sent.size();
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            rb.take());
    CHECK_EQ(called, true);
    CHECK_EQ(client->max_download_rejected_count(), static_cast<unsigned>(1));
    // No RANGE request was issued for the rejected transfer.
    CHECK_EQ(sent.size(), before_range);
}

// D4: when a newer format list drops the file format, the in-flight file-list
// request is cancelled; its late reply must not populate the remote list nor
// reach the clipboard.
RTSC_TEST(cliprdr_take_stale_file_list_response_dropped) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CHECK_EQ(client->remote_file_list_format_id(), static_cast<uint32_t>(0x0F00));

    // A newer empty format list drops the file format entirely.
    FeedPdu(*client, CliprdrMsgType::kFormatList, 0, {});
    CHECK_EQ(client->remote_file_list_format_id(), static_cast<uint32_t>(0));
    // The request stays registered until its answer arrives, so the reply can
    // be recognized and dropped (a new request meanwhile would be mispaired).
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(0x0F00));

    // The stale FILELIST reply arrives: it must be dropped.
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(0));
    CHECK_EQ(client->remote_file_list_received(), static_cast<unsigned>(0));
    CHECK_EQ(client->have_remote_file_list(), false);
    CHECK_EQ(client->remote_file_list().size(), static_cast<size_t>(0));
}

// After a reconnect the server re-runs the clipboard protocol from Monitor
// Ready. Reset() must drop the old session's negotiated state so Start() can
// answer the new Monitor Ready with a fresh initialization sequence, while the
// configuration (temporary directory override) survives.
RTSC_TEST(cliprdr_client_reset_allows_a_second_initialization_sequence) {
    FakeClipboard clip;
    clip.formats_ = {kCfUnicodeText};
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.SetTemporaryDirectory("C:\\temp\\clipdata");

    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    FeedMonitorReady(client);
    CHECK_EQ(client.clip_caps_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(1));

    client.Reset();
    CHECK_EQ(client.clip_caps_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(0));
    sent.clear();  // only the new session's PDUs are inspected below

    // The new session repeats the handshake: capabilities, Monitor Ready.
    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    FeedMonitorReady(client);
    CHECK_EQ(client.clip_caps_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(1));
    const std::vector<CliprdrMsgType> want = {CliprdrMsgType::kClipCaps,
                                              CliprdrMsgType::kTempDirectory,
                                              CliprdrMsgType::kFormatList};
    CHECK(SentTypes(sent) == want);
}

// Reset() completes an in-flight file download as a failure instead of
// silently dropping the caller's callback.
RTSC_TEST(cliprdr_client_reset_cancels_in_flight_transfers) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    client.EnableFileClip();
    FeedServerCaps(client, rtsc::channel::kClipCapsStreamFileClip |
                               rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    FeedMonitorReady(client);
    FeedFileOnlyFormatList(client, 0x0F00);
    client.RequestRemoteFileList();

    // A remote FILELIST with one file makes RequestRemoteFile() possible.
    CliprdrFileList list;
    CliprdrFileDescriptor file;
    file.file_attributes = 0x80;  // FILE_ATTRIBUTE_NORMAL
    file.file_size = 16;
    file.file_name = u"a.txt";
    list.files.push_back(file);
    FeedPdu(client, CliprdrMsgType::kFormatDataResponse,
            kClipResponseOk, list.encode());
    CHECK(client.have_remote_file_list());

    bool done_called = false;
    bool done_ok = true;
    CHECK(client.RequestRemoteFile(
        0, [&](uint32_t, std::u16string, uint64_t,
               const std::vector<uint8_t>&, bool ok) {
            done_called = true;
            done_ok = ok;
        }));
    CHECK_EQ(client.in_flight_file_ops(), static_cast<size_t>(1));

    client.Reset();
    CHECK(done_called);
    CHECK(!done_ok);
    CHECK_EQ(client.in_flight_file_ops(), static_cast<size_t>(0));
}

// Values the peer supplied in the old session must not survive a reconnect:
// the temporary directory and the locked-clipboard id are per-session state,
// not configuration (cf. cliprdr_client_reset_allows_a_second_initialization_
// sequence, which keeps the local override).
RTSC_TEST(cliprdr_client_reset_clears_remote_session_values) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });

    ByteWriter temp;
    for (char16_t c : std::u16string(u"D:\\old-session\\clip")) {
        temp.u16le(static_cast<uint16_t>(c));
    }
    temp.u16le(0);
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0, temp.take());
    ByteWriter lock;
    lock.u32le(0x1234);
    FeedPdu(client, CliprdrMsgType::kLockClipData, 0, lock.take());

    CHECK(client.temp_directory() == std::string("D:\\old-session\\clip"));
    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0x1234));

    client.Reset();

    CHECK(client.temp_directory().empty());
    CHECK_EQ(client.locked_clipdata_id(), static_cast<uint32_t>(0));
}

// T8b: exactly one response per request. A duplicate SIZE answer arriving while
// a RANGE is outstanding must not be appended as file data; the transfer fails
// instead of silently corrupting the output (D1/D3 pairing).
RTSC_TEST(cliprdr_take_duplicate_response_fails_transfer) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    std::vector<uint8_t> got;
    bool ok_result = true;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>& data, bool ok) {
                     called = true;
                     got = data;
                     ok_result = ok;
                 }),
             true);
    const CliprdrPdu size_req = DecodeChunk(sent.back());
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(size_req.data, size_parsed) ==
          Status::Ok);
    ByteWriter rb;
    rb.u32le(size_parsed.stream_id);
    WriteU64Le(rb, 10);
    const std::vector<uint8_t> size_body = rb.take();
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            size_body);
    const size_t after_range = sent.size();
    CHECK(DecodeChunk(sent.back()).header.msg_type ==
          CliprdrMsgType::kFileContentsRequest);

    // The duplicate SIZE answer must be rejected, not treated as range data.
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            size_body);
    CHECK_EQ(called, true);
    CHECK_EQ(ok_result, false);
    CHECK(got.empty());
    CHECK_EQ(sent.size(), after_range);
}
// T8c: the RANGE answer length must equal the outstanding window clamped to
// the file end. The final (tail) chunk is therefore exactly the remainder, and
// a stale answer sized like the previous window is rejected.
// The download window is configurable through SetFileTransferWindow, but the
// server side of this same class rejects any RANGE request whose cbRequested
// exceeds kMaxServeRange (1 MiB, cliprdr_client.cpp:911). A window above that
// bound makes every RANGE this client emits larger than what it would itself
// accept: a self-inconsistent request that a conforming peer answers with FAIL,
// aborting the transfer at the first chunk. The outbound window must be
// clamped to the same limit the inbound side enforces.
RTSC_TEST(cliprdr_download_window_is_clamped_to_the_serve_limit) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    // Four times the RANGE ceiling this class accepts from a peer.
    client->SetFileTransferWindow(rtsc::channel::kMaxServeRange * 4);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = static_cast<uint64_t>(rtsc::channel::kMaxServeRange) * 8;
    f.file_name = u"huge.bin";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) {
                     called = true;
                 }),
             true);
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(
              DecodeChunk(sent.back()).data, size_parsed) == Status::Ok);
    ByteWriter sb;
    sb.u32le(size_parsed.stream_id);
    WriteU64Le(sb, static_cast<uint64_t>(rtsc::channel::kMaxServeRange) * 8);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            sb.take());

    CliprdrFileContentsRequest range_parsed;
    CHECK(CliprdrFileContentsRequest::parse(
              DecodeChunk(sent.back()).data, range_parsed) == Status::Ok);
    if (range_parsed.cb_requested > rtsc::channel::kMaxServeRange) {
        std::printf("  requested %u bytes, own RANGE limit is %u\n",
                    static_cast<unsigned>(range_parsed.cb_requested),
                    static_cast<unsigned>(rtsc::channel::kMaxServeRange));
    }
    CHECK(range_parsed.cb_requested <= rtsc::channel::kMaxServeRange);
}
RTSC_TEST(cliprdr_take_tail_chunk_length_is_exact) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = rtsc::channel::kDefaultFileTransferWindow + 3;
    f.file_name = u"big.bin";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    size_t got_size = 0;
    bool ok_result = false;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>& data, bool ok) {
                     called = true;
                     got_size = data.size();
                     ok_result = ok;
                 }),
             true);
    CliprdrFileContentsRequest size_parsed;
    CHECK(CliprdrFileContentsRequest::parse(
              DecodeChunk(sent.back()).data, size_parsed) == Status::Ok);
    ByteWriter sb;
    sb.u32le(size_parsed.stream_id);
    WriteU64Le(sb, rtsc::channel::kDefaultFileTransferWindow + 3);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            sb.take());

    CliprdrFileContentsRequest range_parsed;
    CHECK(CliprdrFileContentsRequest::parse(
              DecodeChunk(sent.back()).data, range_parsed) == Status::Ok);
    CHECK_EQ(range_parsed.cb_requested,
             static_cast<uint32_t>(rtsc::channel::kDefaultFileTransferWindow));
    ByteWriter r1;
    r1.u32le(range_parsed.stream_id);
    for (uint32_t i = 0; i < rtsc::channel::kDefaultFileTransferWindow; ++i) {
        r1.u8(static_cast<uint8_t>(i));
    }
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            r1.take());
    CHECK_EQ(called, false);

    CHECK(CliprdrFileContentsRequest::parse(
              DecodeChunk(sent.back()).data, range_parsed) == Status::Ok);
    CHECK_EQ(range_parsed.cb_requested, static_cast<uint32_t>(3));
    ByteWriter r2;
    r2.u32le(range_parsed.stream_id);
    r2.u8(0xAA);
    r2.u8(0xBB);
    r2.u8(0xCC);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            r2.take());
    CHECK_EQ(called, true);
    CHECK_EQ(ok_result, true);
    CHECK_EQ(got_size, static_cast<size_t>(rtsc::channel::kDefaultFileTransferWindow + 3));
}
// T9b: the completion callback may re-enter the client (e.g. cancel again).
// Cancel must detach the pending map before invoking callbacks so the nested
// call cannot clear a map that is still being iterated (D20).
RTSC_TEST(cliprdr_take_cancel_is_reentrant) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    int done_count = 0;
    bool nested = false;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool ok) {
                     ++done_count;
                     CHECK_EQ(ok, false);
                     if (!nested) {
                         nested = true;
                         client->CancelRemoteFileContents();
                     }
                 }),
             true);
    client->CancelRemoteFileContents();
    CHECK_EQ(done_count, 1);
    // The slot is free again: a fresh transfer can start.
    CHECK_EQ(client->RequestRemoteFile(0, {}), true);
}
// T10b: timeout=0 disables the per-transfer deadline; a later start after a
// timed-out transfer gets a fresh stream id and is not disturbed by the stale
// answer for the old id.
RTSC_TEST(cliprdr_take_timeout_zero_disables_and_stale_id_isolated) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 2;
    f.file_name = u"a.bin";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    client->SetTransferTimeoutMs(0);
    unsigned calls = 0;
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) { ++calls; }),
             true);
    CliprdrFileContentsRequest first_parsed;
    CHECK(CliprdrFileContentsRequest::parse(
              DecodeChunk(sent.back()).data, first_parsed) == Status::Ok);

    // Far beyond any 30 s default: disabled means the transfer stays alive.
    client->Poll(std::chrono::steady_clock::now() + std::chrono::hours(1));
    CHECK_EQ(calls, static_cast<unsigned>(0));
    CHECK_EQ(client->transfer_timeout_count(), static_cast<unsigned>(0));

    client->CancelRemoteFileContents();
    CHECK_EQ(calls, static_cast<unsigned>(1));

    // A new transfer uses a new stream id; the old one must not match it.
    CHECK_EQ(client->RequestRemoteFile(
                 0, [&](uint32_t, std::u16string, uint64_t,
                        const std::vector<uint8_t>&, bool) { ++calls; }),
             true);
    CliprdrFileContentsRequest second_parsed;
    CHECK(CliprdrFileContentsRequest::parse(
              DecodeChunk(sent.back()).data, second_parsed) == Status::Ok);
    CHECK(second_parsed.stream_id != first_parsed.stream_id);

    ByteWriter stale;
    stale.u32le(first_parsed.stream_id);
    WriteU64Le(stale, 2);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            stale.take());
    CHECK_EQ(calls, static_cast<unsigned>(1));

    ByteWriter size_body;
    size_body.u32le(second_parsed.stream_id);
    WriteU64Le(size_body, 2);
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            size_body.take());
    FeedPdu(*client, CliprdrMsgType::kFileContentsResponse, kClipResponseOk,
            FcRespBody(second_parsed.stream_id, {0x41, 0x42}));
    CHECK_EQ(calls, static_cast<unsigned>(2));
}
// A second format request must not overwrite the outstanding one: the single
// pending_format_ cannot tell the two replies apart, and the first reply would
// be written to the clipboard under the second format (D5/C9: the server side
// already refuses to start a second request).
RTSC_TEST(cliprdr_client_second_format_request_is_dropped) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);

    client->RequestRemoteFileList();
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(0x0F00));
    const size_t after_file_request = sent.size();

    // A newer list advertises text again; eager sync must not hijack the
    // in-flight file-list request.
    FeedTextAndFileFormatList(*client, 0x0F00);
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(0x0F00));
    CHECK_EQ(sent.size(), after_file_request + 1);  // only the list response

    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 4;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    // The new list describes new content: the old answer is stale even though
    // the same file-list id is still offered ([MS-RDPECLIP] 1.3.2.2.1).
    CHECK_EQ(client->remote_file_list_received(), static_cast<unsigned>(0));
    CHECK(!client->have_remote_file_list());

    // A fresh request against the new list is answered normally.
    client->RequestRemoteFileList();
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK_EQ(client->remote_file_list_received(), static_cast<unsigned>(1));
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(0));
}
// A Format List update that no longer offers the requested format makes the
// outstanding Format Data Request obsolete: its late reply must not be applied
// to the clipboard under a format the peer no longer advertises.
RTSC_TEST(cliprdr_client_stale_format_response_dropped_after_list_change) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);

    FeedTextAndFileFormatList(*client, 0x0F00);
    CHECK_EQ(client->pending_format_for_test(),
             static_cast<uint32_t>(kCfUnicodeText));

    // The new list drops the text format but offers CF_DIB: the in-flight text
    // answer is stale, so no new request may be issued that it could satisfy.
    const size_t before_new_list = sent.size();
    ByteWriter w;
    w.u32le(kCfDib);
    w.u16le(0);
    w.u32le(0x0F00);
    for (char16_t c : std::u16string(u"FileGroupDescriptorW")) {
        w.u16le(static_cast<uint16_t>(c));
    }
    w.u16le(0);
    FeedPdu(*client, CliprdrMsgType::kFormatList, 0, w.take());
    // The stale request stays registered so its answer can be recognized and
    // dropped; no new request may be issued meanwhile.
    CHECK_EQ(client->pending_format_for_test(),
             static_cast<uint32_t>(kCfUnicodeText));
    CHECK_EQ(sent.size(), before_new_list + 1);  // only the list response
    client->RequestRemoteFormat(kCfDib);         // must be ignored while stale
    CHECK_EQ(sent.size(), before_new_list + 1);

    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            std::vector<uint8_t>{0x41, 0x00, 0x42, 0x00});
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(0));
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(0));

    // Recovery: the next request is a fresh one and is applied normally.
    client->RequestRemoteFormat(kCfDib);
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(kCfDib));
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            std::vector<uint8_t>{0x10, 0x20});
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(1));
}
// A channel message must consist of whole cliprdr PDUs. Trailing bytes that
// cannot form a header are a framing error and are counted (server parity).
RTSC_TEST(cliprdr_client_trailing_partial_pdu_is_malformed) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames);

    std::vector<uint8_t> message = BuildCliprdrPdu(
        CliprdrMsgType::kFormatDataRequest, 0, {0x0D, 0x00, 0x00, 0x00});
    message.push_back(0xAA);
    message.push_back(0xBB);
    message.push_back(0xCC);
    for (const auto& chunk : FragmentChannelMessage(message)) {
        client->OnChannelData(chunk.data(), chunk.size());
    }
    CHECK_EQ(client->malformed_pdu_count(), static_cast<unsigned>(1));

    // A truncated body is malformed too.
    const auto truncated = BuildCliprdrPdu(
        CliprdrMsgType::kFormatDataRequest, 0, {0x0D, 0x00, 0x00, 0x00});
    std::vector<uint8_t> cut(truncated.begin(), truncated.end() - 2);
    for (const auto& chunk : FragmentChannelMessage(cut)) {
        client->OnChannelData(chunk.data(), chunk.size());
    }
    CHECK_EQ(client->malformed_pdu_count(), static_cast<unsigned>(2));
}
// Channel framing errors (short chunk, orphan continuation) are counted like
// the server does, so the diagnostic surfaces a broken peer (C9).
RTSC_TEST(cliprdr_client_channel_framing_errors_counted) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);

    const uint8_t short_chunk[4] = {0x00, 0x00, 0x00, 0x00};
    client->OnChannelData(short_chunk, sizeof(short_chunk));
    CHECK_EQ(client->malformed_pdu_count(), static_cast<unsigned>(1));

    // flags=0 (middle/last without FIRST) with no open sequence.
    ByteWriter w;
    w.u32le(0);
    w.u32le(0);
    const std::vector<uint8_t> orphan = w.take();
    client->OnChannelData(orphan.data(), orphan.size());
    CHECK_EQ(client->malformed_pdu_count(), static_cast<unsigned>(2));
}
// One channel message may hold several cliprdr PDUs; each is processed in
// order and none is lost.
RTSC_TEST(cliprdr_client_merged_pdus_all_processed) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->Start();

    std::vector<uint8_t> message =
        BuildCliprdrPdu(CliprdrMsgType::kClipCaps, 0,
                        ServerCapsBody(rtsc::channel::kClipCapsUseLongFormatNames));
    const std::vector<uint8_t> ready =
        BuildCliprdrPdu(CliprdrMsgType::kMonitorReady, 0, {});
    message.insert(message.end(), ready.begin(), ready.end());
    for (const auto& chunk : FragmentChannelMessage(message)) {
        client->OnChannelData(chunk.data(), chunk.size());
    }
    CHECK_EQ(client->server_caps_count(), static_cast<unsigned>(1));
    CHECK_EQ(client->monitor_ready_received_count(), static_cast<unsigned>(1));
    CHECK_EQ(client->malformed_pdu_count(), static_cast<unsigned>(0));
}
// A directory descriptor has no file contents: both the SIZE probe and a RANGE
// request must fail instead of answering OK with a meaningless size/bytes.
RTSC_TEST(cliprdr_serve_directory_contents_fail) {
    FakeClipboard clip;
    FakeProvider provider;
    rtsc::clipboard::FileInfo dir;
    dir.name = u"docs";
    dir.is_directory = true;
    dir.size = 0;
    provider.files = {dir};
    provider.blocks = {{}};
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeServeClient(&clip, &provider, sent);

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(3, 0, kFileContentsSize, 0, 8));
    CHECK_EQ(client->file_contents_response_sent(), static_cast<unsigned>(1));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));

    FeedPdu(*client, CliprdrMsgType::kFileContentsRequest, 0,
            FcrBody(4, 0, kFileContentsRange, 0, 4));
    CHECK_EQ(client->file_contents_response_sent(), static_cast<unsigned>(2));
    CHECK_EQ(DecodeChunk(sent.back()).header.msg_flags,
             static_cast<uint16_t>(kClipResponseFail));
    CHECK_EQ(client->file_contents_request_rejected(), static_cast<unsigned>(2));
}
// [MS-RDPECLIP] 1.3.1.2: the File List format is identified by its registered
// name, so a custom id with the FileGroupDescriptorW name must be recognized.
RTSC_TEST(cliprdr_client_custom_file_list_format_recognized_by_name) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedTextAndFileFormatList(*client, 0xC001);
    CHECK_EQ(client->remote_file_list_format_id(), static_cast<uint32_t>(0xC001));
    // The eager text request occupies the single slot; wait for its answer
    // before requesting the file list.
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, {});

    client->RequestRemoteFileList();
    const CliprdrPdu req = DecodeChunk(sent.back());
    CHECK(req.header.msg_type == CliprdrMsgType::kFormatDataRequest);
    CHECK_EQ(ReadU32Le(req.data), static_cast<uint32_t>(0xC001));

    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 4;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK(client->have_remote_file_list());
    CHECK_EQ(client->remote_file_list().size(), static_cast<size_t>(1));
    CHECK_EQ(client->remote_file_list_received(), static_cast<unsigned>(1));
}

// A new Format List describes new content: an in-flight file-list answer for
// the previous content is stale even when the same custom id is still offered
// ([MS-RDPECLIP] 1.3.2.2.1).
RTSC_TEST(cliprdr_client_new_list_invalidates_custom_file_list_answer) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedTextAndFileFormatList(*client, 0xC001);
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk, {});
    client->RequestRemoteFileList();

    FeedTextAndFileFormatList(*client, 0xC001);
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 4;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK(!client->have_remote_file_list());
    CHECK_EQ(client->remote_file_list_received(), static_cast<unsigned>(0));

    // A fresh request against the new list is answered normally.
    client->RequestRemoteFileList();
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());
    CHECK(client->have_remote_file_list());
    CHECK_EQ(client->remote_file_list_received(), static_cast<unsigned>(1));
}
// A new Format List describes new clipboard content: an in-flight file
// transfer belongs to the previous file list and is cancelled, its callback
// failing with the name snapshot taken at request time ([MS-RDPECLIP]
// 1.3.2.2.1).
RTSC_TEST(cliprdr_new_format_list_cancels_in_flight_file_transfer) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->EnableFileClip();
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames |
                               rtsc::channel::kClipCapsStreamFileClip);
    client->Start();
    FeedMonitorReady(*client);
    FeedFileOnlyFormatList(*client, 0x0F00);
    client->RequestRemoteFileList();
    CliprdrFileList list;
    CliprdrFileDescriptor f;
    f.file_size = 10;
    f.file_name = u"a.txt";
    list.files = {f};
    FeedPdu(*client, CliprdrMsgType::kFormatDataResponse, kClipResponseOk,
            list.encode());

    bool called = false;
    bool got_ok = true;
    std::u16string got_name;
    CHECK(client->RequestRemoteFile(
              0, [&](uint32_t, std::u16string name, uint64_t,
                     const std::vector<uint8_t>&, bool ok) {
                  called = true;
                  got_ok = ok;
                  got_name = std::move(name);
              }));
    CHECK_EQ(client->in_flight_file_ops(), static_cast<size_t>(1));

    FeedFileOnlyFormatList(*client, 0x0F00);
    CHECK(called);
    CHECK(!got_ok);
    CHECK(got_name == std::u16string(u"a.txt"));
    CHECK_EQ(client->in_flight_file_ops(), static_cast<size_t>(0));
}
// An unknown msgType is ignored ([MS-RDPECLIP] SHOULD ignore): it must not be
// counted as malformed, must not touch the clipboard or the format state, and
// must not stop a later well-formed PDU from being processed.
RTSC_TEST(cliprdr_client_ignores_an_unknown_msg_type) {
    FakeClipboard clip;
    rtsc::channel::CliprdrClient client(
        &clip, [](const std::vector<uint8_t>) {});
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
    const unsigned formats_before = client.remote_format_list_count();

    // 0x77 is outside CliprdrMsgType; BuildCliprdrPdu takes the raw value.
    const auto pdu = BuildCliprdrPdu(static_cast<CliprdrMsgType>(0x77), 0,
                                     {0x01, 0x02});
    for (const auto& chunk : FragmentChannelMessage(pdu)) {
        client.OnChannelData(chunk.data(), chunk.size());
    }

    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.remote_format_list_count(), formats_before);
    CHECK_EQ(clip.write_count_, static_cast<unsigned>(0));

    // The channel still works afterwards.
    FeedPdu(client, CliprdrMsgType::kMonitorReady, 0, {});
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(1));
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
}

// batch738: the malformed counter counts PDUs this client could not parse, and
// Reset() starts a new session (main.cpp reconnects by calling cliprdr.Reset()),
// so a defect seen before a reconnect must not be carried into the next
// session's diagnostics -- otherwise "clipboard rejects: malformed" would keep
// growing across reconnects with no new cause.
RTSC_TEST(cliprdr_client_reset_clears_the_malformed_counter) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    rtsc::channel::CliprdrClient client(
        &clip, [&](const std::vector<uint8_t>& m) { sent.push_back(m); });
    FeedServerCaps(client, rtsc::channel::kClipCapsUseLongFormatNames);
    client.Start();
    FeedMonitorReady(client);
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(1));

    // One malformed PDU of each of the four shapes batch738 made countable.
    FeedPdu(client, CliprdrMsgType::kFormatDataRequest, 0, {0x0D, 0x00});
    FeedPdu(client, CliprdrMsgType::kTempDirectory, 0, {0x41, 0x00});
    FeedPdu(client, CliprdrMsgType::kFormatListResponse, kClipResponseOk,
            {0x41});
    ByteWriter ragged;
    ragged.u32le(kCfUnicodeText);
    ragged.u16le(0x0041);  // no NUL terminator: malformed in long-name mode
    FeedPdu(client, CliprdrMsgType::kFormatList, 0, ragged.take());
    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(4));
    CHECK_EQ(client.format_data_request_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.temp_directory_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.format_list_response_received_count(),
             static_cast<unsigned>(0));
    CHECK_EQ(client.remote_format_list_count(), static_cast<unsigned>(0));

    client.Reset();

    CHECK_EQ(client.malformed_pdu_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.monitor_ready_received_count(), static_cast<unsigned>(0));
    CHECK_EQ(client.clip_caps_count(), static_cast<unsigned>(0));
}

// batch744: an outstanding Format Data Request is a wait, and a wait must be
// releasable (第17条一). A peer that never answers would otherwise hold the
// single request slot forever, so every later RequestRemoteFormat() is silently
// refused and the local clipboard stops following the remote one.
RTSC_TEST(cliprdr_client_format_request_times_out) {
    FakeClipboard clip;
    std::vector<std::vector<uint8_t>> sent;
    auto client = MakeClient(&clip, sent);
    client->SetTransferTimeoutMs(50);
    FeedServerCaps(*client, rtsc::channel::kClipCapsUseLongFormatNames);
    client->Start();
    FeedMonitorReady(*client);

    client->RequestRemoteFormat(kCfUnicodeText);
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(kCfUnicodeText));
    // Before the deadline the slot stays taken.
    client->Poll(std::chrono::steady_clock::now());
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(kCfUnicodeText));
    CHECK_EQ(client->format_request_timeout_count(), static_cast<unsigned>(0));

    // Past it the slot is released and the timeout is visible.
    client->Poll(std::chrono::steady_clock::now() + std::chrono::milliseconds(200));
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(0));
    CHECK_EQ(client->format_request_timeout_count(), static_cast<unsigned>(1));

    // The released slot accepts a new request.
    client->RequestRemoteFormat(kCfDib);
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(kCfDib));

    // A timeout of zero disables the release, as for file transfers.
    client->SetTransferTimeoutMs(0);
    client->Poll(std::chrono::steady_clock::now() + std::chrono::hours(1));
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(kCfDib));
    CHECK_EQ(client->format_request_timeout_count(), static_cast<unsigned>(1));

    // The timeout counter is per-session, like every other diagnostic here.
    client->SetTransferTimeoutMs(50);
    client->RequestRemoteFormat(kCfUnicodeText);
    client->Poll(std::chrono::steady_clock::now() + std::chrono::milliseconds(200));
    CHECK_EQ(client->format_request_timeout_count(), static_cast<unsigned>(2));
    client->Reset();
    CHECK_EQ(client->format_request_timeout_count(), static_cast<unsigned>(0));
    CHECK_EQ(client->pending_format_for_test(), static_cast<uint32_t>(0));
}

int main() { return ::rtsc::test::run_all("rtsc_cliprdr_tests"); }

// batch984: a clipboard payload the peer never receives must stop at the first
// failed write instead of being pushed chunk by chunk.
//
// Measured on a real session (14 MB bitmap on this machine's clipboard, port
// 3402): the client fragmented the response into ~8800 channel chunks and kept
// calling the send function for every one after the socket had already died.
// Each failure printed a line, so the run produced 8713 identical
// "channel write failed: id=1005" lines, and the render loop fell from 694 fps
// to 1.1 fps -- the UI froze while nothing on screen had changed. Clearing the
// clipboard restored 694 fps with zero failed writes.
//
// The client's SendFn returns void, so the chunk loop could not learn that a
// write failed and had no reason to stop. The failure-aware sender closes that
// hole, matching the ReliableSendFn seam rdpdr and rdpsnd already use.

#include "rtsc/channel/cliprdr_client.h"
#include "rtsc/clipboard/clipboard.h"
#include "rtsc/proto/cliprdr.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

namespace {

class BulkClipboard final : public rtsc::clipboard::Clipboard {
 public:
    std::vector<uint32_t> formats() override { return {rtsc::proto::kCfDib}; }
    bool read(uint32_t format, std::vector<uint8_t>& out) override {
        if (format != rtsc::proto::kCfDib) return false;
        out = payload_;
        return true;
    }
    bool write(uint32_t, const std::vector<uint8_t>&) override { return true; }

    // 14 MB: the size that produced the ~8800 chunks on the real clipboard.
    std::vector<uint8_t> payload_ =
        std::vector<uint8_t>(14u * 1024u * 1024u, 0x5A);
};

}  // namespace

RTSC_TEST(cliprdr_large_payload_stops_at_the_first_failed_write) {
    BulkClipboard clip;
    unsigned attempts = 0;
    rtsc::channel::CliprdrClient client(
        &clip, [](const std::vector<uint8_t>&) {});
    // The GUI installs this; the client learns from it that the transport is
    // gone.
    client.SetReliableSendFn([&attempts](const std::vector<uint8_t>&) {
        ++attempts;
        return false;  // the socket is dead, every write fails
    });
    client.Start();

    // A server CB_FORMAT_DATA_REQUEST asking for the local DIB. A 14 MB payload
    // is one channel message of ~8800 chunks in the unfixed code.
    rtsc::proto::ByteWriter w;
    w.u32le(rtsc::proto::kCfDib);
    const auto pdu = rtsc::proto::BuildCliprdrPdu(
        rtsc::proto::CliprdrMsgType::kFormatDataRequest, 0, w.take());
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(pdu)) {
        client.OnChannelData(chunk.data(), chunk.size());
    }

    // The whole point: the first failed write ends the message. Without the
    // stop the count is the chunk total (~8800), which is what stalled the UI.
    CHECK(attempts >= 1);
    CHECK(attempts <= 2);
}
