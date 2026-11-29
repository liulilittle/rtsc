// [MS-RDPEAI] audio input redirection structure layer tests.
//
// Covers the wire contract of every SNDIN_* PDU, the version whitelist, the
// client-side cbSizeFormatsPacket rule, and the "client formats are a subset of
// the server's" requirement. Each round-trip is checked byte-exactly so a
// field-order regression cannot pass as a value error.

#include "rtsc/proto/rdpei.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

namespace {

using rtsc::proto::SndinAudioFormat;
using rtsc::proto::SndinDataIncomingPdu;
using rtsc::proto::SndinDataPdu;
using rtsc::proto::SndinFormatChangePdu;
using rtsc::proto::SndinFormatsPdu;
using rtsc::proto::SndinMsg;
using rtsc::proto::SndinOpenPdu;
using rtsc::proto::SndinOpenReplyPdu;
using rtsc::proto::SndinVersionPdu;
using rtsc::proto::Status;

SndinAudioFormat Pcm(uint16_t channels, uint32_t rate) {
    SndinAudioFormat f;
    f.format_tag = SndinAudioFormat::kFormatPcm;
    f.channels = channels;
    f.samples_per_sec = rate;
    f.avg_bytes_per_sec = rate * channels * 2;
    f.block_align = static_cast<uint16_t>(channels * 2);
    f.bits_per_sample = 16;
    f.cb_size = 0;
    return f;
}

}  // namespace

RTSC_TEST(rdpei_version_round_trips_and_whitelists_versions) {
    for (uint32_t v : {rtsc::proto::kSndinVersion1, rtsc::proto::kSndinVersion2}) {
        SndinVersionPdu p;
        p.version = v;
        const std::vector<uint8_t> wire = p.encode();
        CHECK_EQ(wire.size(), static_cast<size_t>(4));
        SndinVersionPdu back;
        CHECK(SndinVersionPdu::parse(wire, back) == Status::Ok);
        CHECK_EQ(back.version, v);
    }
    // A version outside {1,2} cannot be interpreted (v1 has no Format Change),
    // so it must be refused rather than passed through.
    SndinVersionPdu bad;
    bad.version = 3;
    SndinVersionPdu out;
    CHECK(SndinVersionPdu::parse(bad.encode(), out) == Status::InvalidVersion);

    SndinVersionPdu truncated;
    CHECK(SndinVersionPdu::parse({0x01, 0x00}, truncated) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpei_formats_round_trip_byte_exactly) {
    SndinFormatsPdu p;
    p.num_formats = 2;
    p.formats.push_back(Pcm(2, 44100));
    p.formats.push_back(Pcm(1, 48000));
    const std::vector<uint8_t> wire = p.encode();

    // Fixed part: NumFormats(4) + cbSizeFormatsPacket(4), then two 18-byte
    // AUDIO_FORMAT entries.
    CHECK_EQ(wire.size(), static_cast<size_t>(8 + 18 * 2));
    const uint32_t expected_cb = 8 + 18 * 2;
    const uint32_t on_wire =
        static_cast<uint32_t>(wire[4]) | (static_cast<uint32_t>(wire[5]) << 8) |
        (static_cast<uint32_t>(wire[6]) << 16) |
        (static_cast<uint32_t>(wire[7]) << 24);
    CHECK_EQ(on_wire, expected_cb);

    SndinFormatsPdu back;
    CHECK(SndinFormatsPdu::parse(wire, back, true) == Status::Ok);
    CHECK_EQ(back.num_formats, static_cast<uint32_t>(2));
    CHECK_EQ(back.formats.size(), static_cast<size_t>(2));
    CHECK(back.formats[0] == p.formats[0]);
    CHECK(back.formats[1] == p.formats[1]);
}

RTSC_TEST(rdpei_formats_rejects_a_count_that_disagrees_with_the_length) {
    // Three declared formats but only one encoded: the parser must refuse
    // instead of reading past the body.
    SndinFormatsPdu p;
    p.num_formats = 1;
    p.formats.push_back(Pcm(2, 44100));
    std::vector<uint8_t> wire = p.encode();
    // Patch NumFormats to 3 without adding bytes.
    wire[0] = 3;
    SndinFormatsPdu back;
    CHECK(SndinFormatsPdu::parse(wire, back, false) == Status::InvalidLength);

    // Trailing junk after the declared formats is malformed too.
    std::vector<uint8_t> trailing = p.encode();
    trailing.push_back(0xEE);
    CHECK(SndinFormatsPdu::parse(trailing, back, false) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpei_formats_cb_size_is_validated_only_on_the_client_side) {
    SndinFormatsPdu p;
    p.num_formats = 1;
    p.formats.push_back(Pcm(2, 44100));
    std::vector<uint8_t> wire = p.encode();

    // Server->client: an arbitrary value MUST be accepted and ignored.
    wire[4] = 0x7F;
    wire[5] = 0x00;
    wire[6] = 0x00;
    wire[7] = 0x00;
    SndinFormatsPdu server_form;
    CHECK(SndinFormatsPdu::parse(wire, server_form, false) == Status::Ok);

    // Client->server: a wrong value MUST be refused.
    SndinFormatsPdu client_form;
    CHECK(SndinFormatsPdu::parse(wire, client_form, true) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpei_formats_extension_length_must_fit_the_body) {
    // A format whose declared cb_size disagrees with its extension cannot be
    // encoded faithfully. The encoder skips such an entry instead of writing a
    // self-contradicting PDU, so the emitted list must come out empty rather
    // than lying about the extension length.
    SndinAudioFormat f = Pcm(2, 44100);
    f.cb_size = 4;
    f.extra.clear();
    SndinFormatsPdu p;
    p.num_formats = 1;
    p.formats.push_back(f);
    const std::vector<uint8_t> wire = p.encode();
    CHECK_EQ(wire.size(), SndinFormatsPdu::kFixedSize);

    // And on parse, a declared extension longer than the remaining body is a
    // malformed packet: it must be refused, not truncated silently.
    SndinAudioFormat honest = Pcm(2, 44100);
    SndinFormatsPdu one;
    one.num_formats = 1;
    one.formats.push_back(honest);
    std::vector<uint8_t> good = one.encode();
    // Corrupt the last AUDIO_FORMAT's cbSize (offset 8 + 16) to 40.
    good[8 + 16] = 40;
    good[8 + 17] = 0;
    SndinFormatsPdu back;
    CHECK(SndinFormatsPdu::parse(good, back, false) == Status::InvalidLength);
}

RTSC_TEST(rdpei_formats_subset_rule_enforces_the_server_list) {
    SndinFormatsPdu server;
    server.num_formats = 2;
    server.formats.push_back(Pcm(2, 44100));
    server.formats.push_back(Pcm(1, 48000));

    SndinFormatsPdu client_ok;
    client_ok.num_formats = 1;
    client_ok.formats.push_back(Pcm(2, 44100));
    CHECK(client_ok.IsSubsetOf(server));

    SndinFormatsPdu client_bad;
    client_bad.num_formats = 1;
    client_bad.formats.push_back(Pcm(2, 96000));  // not offered by the server
    CHECK(!client_bad.IsSubsetOf(server));
}

RTSC_TEST(rdpei_open_round_trips_every_field) {
    SndinOpenPdu p;
    p.frames_per_packet = 882;
    p.initial_format = 1;
    p.capture_format = Pcm(2, 48000);
    const std::vector<uint8_t> wire = p.encode();
    CHECK_EQ(wire.size(), static_cast<size_t>(8 + 18));
    SndinOpenPdu back;
    CHECK(SndinOpenPdu::parse(wire, back) == Status::Ok);
    CHECK_EQ(back.frames_per_packet, static_cast<uint32_t>(882));
    CHECK_EQ(back.initial_format, static_cast<uint32_t>(1));
    CHECK(back.capture_format == p.capture_format);
}

RTSC_TEST(rdpei_open_rejects_a_truncated_capture_format) {
    std::vector<uint8_t> wire = {0x02, 0x00, 0x00, 0x00,  // frames
                                 0x01, 0x00, 0x00, 0x00};  // initialFormat
    // No AUDIO_FORMAT at all.
    SndinOpenPdu out;
    CHECK(SndinOpenPdu::parse(wire, out) == Status::InvalidLength);

    // Trailing byte after a complete format.
    SndinOpenPdu good;
    good.frames_per_packet = 1;
    good.initial_format = 0;
    good.capture_format = Pcm(1, 8000);
    std::vector<uint8_t> ok_wire = good.encode();
    ok_wire.push_back(0);
    CHECK(SndinOpenPdu::parse(ok_wire, out) == Status::InvalidLength);
}

RTSC_TEST(rdpei_open_reply_round_trips_the_hresult) {
    SndinOpenReplyPdu p;
    p.result_hresult = 0xC0000001;  // failure bit set
    const std::vector<uint8_t> wire = p.encode();
    CHECK_EQ(wire.size(), static_cast<size_t>(4));
    SndinOpenReplyPdu back;
    CHECK(SndinOpenReplyPdu::parse(wire, back) == Status::Ok);
    CHECK_EQ(back.result_hresult, static_cast<uint32_t>(0xC0000001));

    CHECK(SndinOpenReplyPdu::parse({}, back) == Status::InvalidLength);
}

RTSC_TEST(rdpei_data_pdus_round_trip) {
    SndinDataIncomingPdu inc;
    const std::vector<uint8_t> empty = inc.encode();
    CHECK(empty.empty());
    SndinDataIncomingPdu inc_back;
    CHECK(SndinDataIncomingPdu::parse({}, inc_back) == Status::Ok);
    // A Data Incoming with a non-empty body contradicts its fixed shape.
    CHECK(SndinDataIncomingPdu::parse({0x00}, inc_back) ==
          Status::InvalidLength);

    SndinDataPdu data;
    data.pcm = {0x01, 0x02, 0x03, 0x04};
    const std::vector<uint8_t> wire = data.encode();
    SndinDataPdu back;
    CHECK(SndinDataPdu::parse(wire, back) == Status::Ok);
    CHECK(back.pcm == data.pcm);
}

RTSC_TEST(rdpei_format_change_round_trips_and_rejects_junk) {
    SndinFormatChangePdu p;
    p.new_format = 2;
    const std::vector<uint8_t> wire = p.encode();
    CHECK_EQ(wire.size(), static_cast<size_t>(4));
    SndinFormatChangePdu back;
    CHECK(SndinFormatChangePdu::parse(wire, back) == Status::Ok);
    CHECK_EQ(back.new_format, static_cast<uint32_t>(2));
    CHECK(SndinFormatChangePdu::parse({0x01, 0x00}, back) ==
          Status::InvalidLength);
    CHECK(SndinFormatChangePdu::parse({0x02, 0x00, 0x00, 0x00, 0xFF}, back) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpei_frame_bytes_matches_pcm_geometry) {
    CHECK_EQ(Pcm(2, 44100).frame_bytes(), static_cast<size_t>(4));
    CHECK_EQ(Pcm(1, 48000).frame_bytes(), static_cast<size_t>(2));
    SndinAudioFormat weird = Pcm(2, 44100);
    weird.bits_per_sample = 12;  // not a whole number of bytes
    CHECK_EQ(weird.frame_bytes(), static_cast<size_t>(0));
}

int main() { return rtsc::test::run_all("rtsc_rdpei_tests"); }
