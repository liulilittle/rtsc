// Device redirection virtual channel (rdpdr) structure layer ([MS-RDPEFS] 2.2).

#include "rtsc/proto/rdpdr.h"

#include <cstdint>
#include <string>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

namespace {

std::vector<uint8_t> FromHex(const char* h) {
    std::vector<uint8_t> out;
    int hi = -1;
    for (const char* p = h; *p; ++p) {
        int v = -1;
        if (*p >= '0' && *p <= '9') v = *p - '0';
        else if (*p >= 'a' && *p <= 'f') v = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') v = *p - 'A' + 10;
        else continue;
        if (hi < 0) hi = v;
        else { out.push_back(static_cast<uint8_t>((hi << 4) | v)); hi = -1; }
    }
    return out;
}

uint32_t U32At(const std::vector<uint8_t>& data, size_t offset) {
    return static_cast<uint32_t>(data[offset]) |
           (static_cast<uint32_t>(data[offset + 1]) << 8) |
           (static_cast<uint32_t>(data[offset + 2]) << 16) |
           (static_cast<uint32_t>(data[offset + 3]) << 24);
}

}  // namespace
RTSC_TEST(rdpdr_header_parses) {
    const auto b = FromHex("72 44 6e 49");
    RdpdrHeader h;
    CHECK(RdpdrHeader::parse(b.data(), b.size(), h) == Status::Ok);
    CHECK_EQ(h.component, static_cast<uint16_t>(kRdpdrCtypCore));
    CHECK_EQ(h.packet_id, static_cast<uint16_t>(kPakidCoreServerAnnounce));
    CHECK(RdpdrHeader::parse(b.data(), 3, h) == Status::NeedMoreData);
}

RTSC_TEST(rdpdr_server_announce_matches_official_dump) {
    // [MS-RDPEFS] 2.2.2.2: 12 bytes, server to client.
    const auto b = FromHex("72 44 6e 49 01 00 0c 00 01 00 00 00");
    CHECK_EQ(b.size(), static_cast<size_t>(12));

    RdpdrServerAnnounce a;
    CHECK(RdpdrServerAnnounce::parse(b.data(), b.size(), a) == Status::Ok);
    CHECK_EQ(a.version_major, static_cast<uint16_t>(0x0001));
    CHECK_EQ(a.version_minor, static_cast<uint16_t>(0x000C));
    CHECK_EQ(a.client_id, static_cast<uint32_t>(0x00000001));
}

RTSC_TEST(rdpdr_server_announce_rejects_wrong_packet_id) {
    auto b = FromHex("72 44 6e 49 01 00 0c 00 01 00 00 00");
    b[2] = 0x00;  // break PAKID_CORE_SERVER_ANNOUNCE
    RdpdrServerAnnounce a;
    CHECK(RdpdrServerAnnounce::parse(b.data(), b.size(), a) == Status::InvalidType);
    CHECK(RdpdrServerAnnounce::parse(b.data(), 11, a) == Status::NeedMoreData);
}

RTSC_TEST(rdpdr_server_clientid_confirm_is_12_bytes) {
    // [MS-RDPEFS] 2.2.2.6 DR_CORE_SERVER_CLIENTID_CONFIRM is Header(4) +
    // VersionMajor(2) + VersionMinor(2) + ClientId(4). Real clients enforce
    // this length and parse both version fields, so the historical 8-byte
    // (client id only) form is refused.
    const auto b = FromHex("72 44 43 43 01 00 0c 00 01 00 00 00");
    CHECK_EQ(b.size(), static_cast<size_t>(12));

    RdpdrServerClientIdConfirm c;
    CHECK(RdpdrServerClientIdConfirm::parse(b.data(), b.size(), c) == Status::Ok);
    CHECK_EQ(c.version_major, static_cast<uint16_t>(0x0001));
    CHECK_EQ(c.version_minor, static_cast<uint16_t>(0x000C));
    CHECK_EQ(c.client_id, static_cast<uint32_t>(0x00000001));

    // The encoder reproduces the same wire form byte for byte.
    RdpdrServerClientIdConfirm out;
    out.version_major = 1;
    out.version_minor = 0x000C;
    out.client_id = 1;
    CHECK(out.encode() == b);

    // The old 8-byte confirm (version fields omitted) is rejected, as is an
    // 11-byte truncated packet.
    RdpdrServerClientIdConfirm old_form;
    const auto eight = FromHex("72 44 43 43 01 00 00 00");
    CHECK(RdpdrServerClientIdConfirm::parse(eight.data(), eight.size(), old_form) ==
          Status::NeedMoreData);
    CHECK(RdpdrServerClientIdConfirm::parse(b.data(), 11, old_form) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpdr_pdu_exposes_trailing_bytes) {
    // Client Name Request: header + PacketLength + Unicode computer name + code page.
    const auto b = FromHex("72 44 4e 43 20 00 00 00 00 00 00 00");
    RdpdrPdu p;
    CHECK(RdpdrPdu::parse(b.data(), b.size(), p) == Status::Ok);
    CHECK_EQ(p.header.component, static_cast<uint16_t>(kRdpdrCtypCore));
    CHECK_EQ(p.header.packet_id, static_cast<uint16_t>(kPakidCoreClientName));
    CHECK_EQ(p.data.size(), static_cast<size_t>(8));
    CHECK_EQ(p.data[0], static_cast<uint8_t>(0x20));
}

RTSC_TEST(rdpdr_print_component_is_recognised) {
    const auto b = FromHex("52 50 43 50");
    RdpdrHeader h;
    CHECK(RdpdrHeader::parse(b.data(), b.size(), h) == Status::Ok);
    CHECK_EQ(h.component, static_cast<uint16_t>(kRdpdrCtypPrn));
    CHECK_EQ(h.packet_id, static_cast<uint16_t>(0x5043));  // PAKID_PRN_CACHE_DATA
}

RTSC_TEST(rdpdr_devicelist_remove_round_trip) {
    RdpdrDeviceListRemove remove;
    remove.device_count = 2;
    remove.device_ids = {7, 9};
    const std::vector<uint8_t> encoded = remove.encode();
    CHECK_EQ(encoded.size(), static_cast<size_t>(16));
    CHECK_EQ(encoded[0], static_cast<uint8_t>('r'));
    CHECK_EQ(encoded[1], static_cast<uint8_t>('D'));
    CHECK_EQ(encoded[2], static_cast<uint8_t>(0x4D));
    CHECK_EQ(encoded[3], static_cast<uint8_t>(0x44));
    RdpdrDeviceListRemove parsed;
    CHECK(RdpdrDeviceListRemove::parse(encoded, parsed) == Status::Ok);
    CHECK_EQ(parsed.device_count, static_cast<uint32_t>(2));
    CHECK_EQ(parsed.device_ids.size(), static_cast<size_t>(2));
    CHECK_EQ(parsed.device_ids[0], static_cast<uint32_t>(7));
    CHECK_EQ(parsed.device_ids[1], static_cast<uint32_t>(9));
}

RTSC_TEST(rdpdr_devicelist_remove_rejects_truncated_ids) {
    RdpdrDeviceListRemove remove;
    remove.device_count = 2;
    remove.device_ids = {7, 9};
    std::vector<uint8_t> encoded = remove.encode();
    encoded.resize(encoded.size() - 2);  // second id cut short
    RdpdrDeviceListRemove parsed;
    CHECK(RdpdrDeviceListRemove::parse(encoded, parsed) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpdr_devicelist_remove_rejects_trailing_bytes) {
    RdpdrDeviceListRemove remove;
    remove.device_count = 1;
    remove.device_ids = {7};
    std::vector<uint8_t> encoded = remove.encode();
    encoded.push_back(0);  // trailing byte
    RdpdrDeviceListRemove parsed;
    CHECK(RdpdrDeviceListRemove::parse(encoded, parsed) ==
          Status::InvalidLength);
}

RTSC_TEST(rdpdr_devicelist_announce_rejects_trailing_bytes) {
    RdpdrDeviceListAnnounce list;
    RdpdrDeviceAnnounce device;
    device.device_type = 2;  // RDPDR_DTYP_FILESYSTEM
    device.device_id = 7;
    device.device_data_length = 0;
    list.devices.push_back(device);
    list.device_count = 1;
    std::vector<uint8_t> encoded = list.encode();
    encoded.push_back(0);  // trailing byte
    RdpdrDeviceListAnnounce parsed;
    CHECK(RdpdrDeviceListAnnounce::parse(encoded, parsed) ==
          Status::InvalidLength);

    // The unmodified encoding still parses.
    encoded.pop_back();
    parsed = RdpdrDeviceListAnnounce{};
    CHECK(RdpdrDeviceListAnnounce::parse(encoded, parsed) == Status::Ok);
    CHECK_EQ(parsed.devices.size(), static_cast<size_t>(1));
}
RTSC_TEST(rdpdr_query_volume_req_parses) {
    RdpdrDeviceIoRequest req;
    req.device_id = 7;
    req.file_id = 3;
    req.completion_id = 9;
    req.major_function = kIrpMjQueryVolumeInformation;
    const std::vector<uint8_t> head = req.encode();
    ByteWriter w;
    w.bytes(head.data(), head.size());
    w.u32le(0x03);  // FileFsSizeInformation
    w.u32le(0);     // Length
    for (int i = 0; i < 24; ++i) w.u8(0);  // Padding
    const std::vector<uint8_t> body = w.take();
    CHECK_EQ(body.size(), RdpdrQueryVolumeReq::kFixedSize);

    RdpdrQueryVolumeReq parsed;
    CHECK(RdpdrQueryVolumeReq::parse(body, parsed) == Status::Ok);
    CHECK_EQ(parsed.request.device_id, static_cast<uint32_t>(7));
    CHECK_EQ(parsed.request.file_id, static_cast<uint32_t>(3));
    CHECK_EQ(parsed.fs_information_class, static_cast<uint32_t>(0x03));
    CHECK_EQ(parsed.length, static_cast<uint32_t>(0));

    std::vector<uint8_t> truncated = body;
    truncated.pop_back();
    CHECK(RdpdrQueryVolumeReq::parse(truncated, parsed) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpdr_set_information_req_parses) {
    RdpdrDeviceIoRequest req;
    req.device_id = 7;
    req.file_id = 3;
    req.completion_id = 9;
    req.major_function = kIrpMjSetInformation;
    const std::vector<uint8_t> head = req.encode();
    ByteWriter w;
    w.bytes(head.data(), head.size());
    w.u32le(0x0D);  // FileDispositionInformation
    w.u32le(1);     // Length
    for (int i = 0; i < 24; ++i) w.u8(0);  // Padding
    w.u8(1);                               // DeleteFile
    const std::vector<uint8_t> body = w.take();
    CHECK_EQ(body.size(), RdpdrSetInformationReq::kFixedSize + 1);

    RdpdrSetInformationReq parsed;
    CHECK(RdpdrSetInformationReq::parse(body, parsed) == Status::Ok);
    CHECK_EQ(parsed.request.major_function,
             static_cast<uint32_t>(kIrpMjSetInformation));
    CHECK_EQ(parsed.fs_information_class, static_cast<uint32_t>(0x0D));
    CHECK_EQ(parsed.length, static_cast<uint32_t>(1));
    CHECK_EQ(parsed.buffer.size(), static_cast<size_t>(1));
    CHECK_EQ(parsed.buffer[0], static_cast<uint8_t>(1));

    std::vector<uint8_t> truncated = body;
    truncated.pop_back();
    CHECK(RdpdrSetInformationReq::parse(truncated, parsed) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpdr_notify_change_directory_req_parses) {
    RdpdrDeviceIoRequest req;
    req.device_id = 7;
    req.file_id = 3;
    req.completion_id = 9;
    req.major_function = kIrpMjDirectoryControl;
    req.minor_function = kIrpMnNotifyChangeDirectory;
    const std::vector<uint8_t> head = req.encode();
    ByteWriter w;
    w.bytes(head.data(), head.size());
    w.u8(1);        // WatchTree
    w.u32le(0x00000001);  // CompletionFilter
    for (int i = 0; i < 27; ++i) w.u8(0);  // Padding
    const std::vector<uint8_t> body = w.take();
    CHECK_EQ(body.size(), RdpdrNotifyChangeDirectoryReq::kFixedSize);

    RdpdrNotifyChangeDirectoryReq parsed;
    CHECK(RdpdrNotifyChangeDirectoryReq::parse(body, parsed) == Status::Ok);
    CHECK_EQ(parsed.request.minor_function,
             static_cast<uint32_t>(kIrpMnNotifyChangeDirectory));
    CHECK_EQ(parsed.watch_tree, static_cast<uint8_t>(1));
    CHECK_EQ(parsed.completion_filter, static_cast<uint32_t>(0x00000001));

    std::vector<uint8_t> truncated = body;
    truncated.pop_back();
    CHECK(RdpdrNotifyChangeDirectoryReq::parse(truncated, parsed) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpdr_query_information_req_parses) {
    RdpdrDeviceIoRequest req;
    req.device_id = 7;
    req.file_id = 3;
    req.completion_id = 9;
    req.major_function = kIrpMjQueryInformation;
    const std::vector<uint8_t> head = req.encode();
    ByteWriter w;
    w.bytes(head.data(), head.size());
    w.u32le(0x04);  // FileBasicInformation
    w.u32le(0);     // Length
    for (int i = 0; i < 24; ++i) w.u8(0);  // Padding
    const std::vector<uint8_t> body = w.take();
    CHECK_EQ(body.size(), RdpdrQueryInformationReq::kFixedSize);

    RdpdrQueryInformationReq parsed;
    CHECK(RdpdrQueryInformationReq::parse(body, parsed) == Status::Ok);
    CHECK_EQ(parsed.request.major_function,
             static_cast<uint32_t>(kIrpMjQueryInformation));
    CHECK_EQ(parsed.fs_information_class, static_cast<uint32_t>(0x04));
    CHECK_EQ(parsed.length, static_cast<uint32_t>(0));

    std::vector<uint8_t> truncated = body;
    truncated.pop_back();
    CHECK(RdpdrQueryInformationReq::parse(truncated, parsed) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpdr_lock_req_parses) {
    RdpdrDeviceIoRequest req;
    req.device_id = 7;
    req.file_id = 3;
    req.completion_id = 9;
    req.major_function = kIrpMjLockControl;
    const std::vector<uint8_t> head = req.encode();
    ByteWriter w;
    w.bytes(head.data(), head.size());
    w.u32le(kRdpLowioOpExclusiveLock);
    w.u32le(0);  // Flags
    w.u32le(2);  // NumLocks
    for (int i = 0; i < 20; ++i) w.u8(0);  // Padding2
    w.u32le(10);
    w.u32le(0);  // Length
    w.u32le(100);
    w.u32le(0);  // Offset
    w.u32le(20);
    w.u32le(0);
    w.u32le(200);
    w.u32le(0);
    const std::vector<uint8_t> body = w.take();
    CHECK_EQ(body.size(), RdpdrLockReq::kFixedSize + 32);

    RdpdrLockReq parsed;
    CHECK(RdpdrLockReq::parse(body, parsed) == Status::Ok);
    CHECK_EQ(parsed.operation,
             static_cast<uint32_t>(kRdpLowioOpExclusiveLock));
    CHECK_EQ(parsed.num_locks, static_cast<uint32_t>(2));
    CHECK_EQ(parsed.locks.size(), static_cast<size_t>(2));
    CHECK_EQ(parsed.locks[0].length, static_cast<uint64_t>(10));
    CHECK_EQ(parsed.locks[0].offset, static_cast<uint64_t>(100));
    CHECK_EQ(parsed.locks[1].length, static_cast<uint64_t>(20));
    CHECK_EQ(parsed.locks[1].offset, static_cast<uint64_t>(200));

    std::vector<uint8_t> truncated = body;
    truncated.pop_back();
    CHECK(RdpdrLockReq::parse(truncated, parsed) == Status::NeedMoreData);
}

RTSC_TEST(rdpdr_set_volume_req_parses) {
    RdpdrDeviceIoRequest req;
    req.device_id = 7;
    req.file_id = 3;
    req.completion_id = 9;
    req.major_function = kIrpMjSetVolumeInformation;
    const std::vector<uint8_t> head = req.encode();
    ByteWriter w;
    w.bytes(head.data(), head.size());
    w.u32le(0x02);  // FileFsLabelInformation
    w.u32le(6);     // Length
    for (int i = 0; i < 24; ++i) w.u8(0);  // Padding
    w.u32le(2);  // VolumeLabelLength
    w.u8('A');
    w.u8(0);
    const std::vector<uint8_t> body = w.take();
    CHECK_EQ(body.size(), RdpdrSetVolumeReq::kFixedSize + 6);

    RdpdrSetVolumeReq parsed;
    CHECK(RdpdrSetVolumeReq::parse(body, parsed) == Status::Ok);
    CHECK_EQ(parsed.request.major_function,
             static_cast<uint32_t>(kIrpMjSetVolumeInformation));
    CHECK_EQ(parsed.fs_information_class, static_cast<uint32_t>(0x02));
    CHECK_EQ(parsed.length, static_cast<uint32_t>(6));
    CHECK_EQ(parsed.buffer.size(), static_cast<size_t>(6));

    std::vector<uint8_t> truncated = body;
    truncated.pop_back();
    CHECK(RdpdrSetVolumeReq::parse(truncated, parsed) ==
          Status::NeedMoreData);
}

RTSC_TEST(rdpdr_printer_announce_encodes) {
    const std::u16string driver = u"MS Publisher Imagesetter";
    const std::u16string printer_name = u"Office Printer";
    const std::vector<uint8_t> data = EncodePrinterAnnounce(
        0x10, driver, printer_name);
    const size_t expected = 24 + (driver.size() + 1) * 2 +
                            (printer_name.size() + 1) * 2;
    CHECK_EQ(data.size(), expected);
    if (data.size() < 24) return;
    CHECK_EQ(U32At(data, 0), static_cast<uint32_t>(0x10));
    CHECK_EQ(U32At(data, 4), static_cast<uint32_t>(0));
    CHECK_EQ(U32At(data, 8), static_cast<uint32_t>(0));
    CHECK_EQ(U32At(data, 12),
             static_cast<uint32_t>((driver.size() + 1) * 2));
    CHECK_EQ(U32At(data, 16),
             static_cast<uint32_t>((printer_name.size() + 1) * 2));
    CHECK_EQ(U32At(data, 20), static_cast<uint32_t>(0));
    CHECK_EQ(data[24], static_cast<uint8_t>('M'));
    CHECK_EQ(data[25], static_cast<uint8_t>(0));

    // A PnP name adds its own length and bytes before the driver name.
    const std::u16string pnp = u"PNP";
    const std::vector<uint8_t> with_pnp =
        EncodePrinterAnnounce(0, driver, printer_name, pnp);
    CHECK_EQ(with_pnp.size(),
             expected + (pnp.size() + 1) * 2);
    CHECK_EQ(U32At(with_pnp, 8),
             static_cast<uint32_t>((pnp.size() + 1) * 2));
}

// UTF-16LE surrogate pairs decode to one 4-byte UTF-8 sequence (valid UTF-8),
// not to two 3-byte CESU-8 halves.
RTSC_TEST(rdpdr_decode_utf16_decodes_surrogate_pair) {
    const uint8_t data[] = {0x3D, 0xD8, 0x00, 0xDE, 0x00, 0x00};
    CHECK(RdpdrDecodeUtf16(data, sizeof data) ==
          std::string("\xF0\x9F\x98\x80"));
}

// RdpdrEncodeUtf16 emits UTF-16LE code units, not one unit per UTF-8 byte:
// "é" (C3 A9) is the single unit U+00E9 followed by the NUL terminator.
RTSC_TEST(rdpdr_encode_utf16_encodes_non_ascii) {
    const std::vector<uint8_t> out = RdpdrEncodeUtf16("\xC3\xA9");
    const std::vector<uint8_t> want = {0xE9, 0x00, 0x00, 0x00};
    CHECK(out == want);
}

// A non-BMP code point becomes a surrogate pair in UTF-16LE.
RTSC_TEST(rdpdr_encode_utf16_encodes_surrogate_pair) {
    const std::vector<uint8_t> out = RdpdrEncodeUtf16("\xF0\x9F\x98\x80");
    const std::vector<uint8_t> want = {0x3D, 0xD8, 0x00, 0xDE, 0x00, 0x00};
    CHECK(out == want);
}

// Malformed UTF-8 cannot be represented; it becomes U+FFFD so the field is
// still a well-formed UTF-16 string.
RTSC_TEST(rdpdr_encode_utf16_replaces_malformed_utf8) {
    const std::vector<uint8_t> out = RdpdrEncodeUtf16("\xFF");
    const std::vector<uint8_t> want = {0xFD, 0xFF, 0x00, 0x00};
    CHECK(out == want);
}

namespace {

std::vector<uint8_t> CreateReqBody(uint32_t path_length,
                                   const std::vector<uint8_t>& path) {
    RdpdrDeviceIoRequest req;
    req.device_id = 1;
    req.file_id = 2;
    req.completion_id = 3;
    ByteWriter w;
    const std::vector<uint8_t> head = req.encode();
    w.bytes(head.data(), head.size());
    w.u32le(0);  // desired access
    const uint8_t zeros[8] = {};
    w.bytes(zeros, sizeof zeros);  // allocation size
    w.u32le(0);  // attributes
    w.u32le(0);  // shared access
    w.u32le(0);  // disposition
    w.u32le(0);  // options
    w.u32le(path_length);
    if (!path.empty()) w.bytes(path.data(), path.size());
    return w.take();
}

std::vector<uint8_t> QueryDirReqBody(uint32_t path_length,
                                     const std::vector<uint8_t>& path) {
    RdpdrDeviceIoRequest req;
    req.device_id = 1;
    req.file_id = 2;
    req.completion_id = 3;
    ByteWriter w;
    const std::vector<uint8_t> head = req.encode();
    w.bytes(head.data(), head.size());
    w.u32le(0);  // FsInformationClass
    w.u8(0);     // InitialQuery
    w.u32le(path_length);
    const uint8_t pad[23] = {};
    w.bytes(pad, sizeof pad);
    if (!path.empty()) w.bytes(path.data(), path.size());
    return w.take();
}

}  // namespace

// [MS-RDPEFS] 2.2.1.4.1: PATH is NUL-terminated UTF-16LE and PathLength counts
// the terminator, so an odd/zero length or a missing terminator is malformed.
RTSC_TEST(rdpdr_create_req_rejects_malformed_path) {
    RdpdrCreateReq out;
    const auto odd = CreateReqBody(3, {'A', 0, 0});
    CHECK(RdpdrCreateReq::parse(odd, out) == Status::InvalidLength);
    const auto unterminated = CreateReqBody(4, {'A', 0, 'B', 0});
    CHECK(RdpdrCreateReq::parse(unterminated, out) == Status::InvalidField);
    const auto valid = CreateReqBody(4, {'A', 0, 0, 0});
    CHECK(RdpdrCreateReq::parse(valid, out) == Status::Ok);
}

// A NUL unit before the end is an embedded terminator: the remaining units
// would be silently dropped by the decoder, so the name could differ from the
// one the server asked for. Trailing NUL padding stays legal.
RTSC_TEST(rdpdr_create_req_rejects_embedded_nul) {
    RdpdrCreateReq out;
    const auto embedded = CreateReqBody(8, {'A', 0, 0, 0, 'B', 0, 0, 0});
    CHECK(RdpdrCreateReq::parse(embedded, out) == Status::InvalidField);
    const auto padded = CreateReqBody(6, {'A', 0, 0, 0, 0, 0});
    CHECK(RdpdrCreateReq::parse(padded, out) == Status::Ok);
}
RTSC_TEST(rdpdr_query_dir_req_rejects_malformed_path) {
    RdpdrQueryDirectoryReq out;
    const auto odd = QueryDirReqBody(3, {'A', 0, 0});
    CHECK(RdpdrQueryDirectoryReq::parse(odd, out) == Status::InvalidLength);
    const auto unterminated = QueryDirReqBody(4, {'A', 0, 'B', 0});
    CHECK(RdpdrQueryDirectoryReq::parse(unterminated, out) ==
          Status::InvalidField);
    const auto valid = QueryDirReqBody(4, {'A', 0, 0, 0});
    CHECK(RdpdrQueryDirectoryReq::parse(valid, out) == Status::Ok);
}

// [MS-RDPEFS] 2.2.2.4: ComputerName is a NUL-terminated string and
// ComputerNameLen counts the terminator; Unicode mode is UTF-16LE.
RTSC_TEST(rdpdr_client_name_rejects_malformed_name) {
    RdpdrClientNameRequest req;
    req.unicode_flag = 1;
    req.code_page = 0;
    RdpdrClientNameRequest out;

    req.computer_name = {'A', 0, 0};  // odd length
    req.computer_name_len = 3;
    auto pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::InvalidLength);

    req.computer_name = {'A', 0, 'B', 0};  // no terminator
    req.computer_name_len = 4;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::InvalidField);

    req.computer_name = {'A', 0, 0, 0};  // "A" + NUL
    req.computer_name_len = 4;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::Ok);

    req.unicode_flag = 0;                 // ANSI: single-byte terminator
    req.computer_name = {'A', 0};
    req.computer_name_len = 2;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::Ok);

    req.computer_name = {'A'};  // ANSI without terminator
    req.computer_name_len = 1;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::InvalidField);

    // CodePage MUST be 0 ([MS-RDPEFS] 2.2.2.4).
    req.unicode_flag = 1;
    req.code_page = 1252;
    req.computer_name = {'A', 0, 0, 0};
    req.computer_name_len = 4;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::InvalidField);

    // Only the least significant bit of UnicodeFlag is valid; the upper bits
    // are ignored, so 0x2 is ASCII and 0x3 is Unicode.
    req.code_page = 0;
    req.unicode_flag = 0x2;
    req.computer_name = {'A', 0};
    req.computer_name_len = 2;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::Ok);

    // Odd length is fine for ASCII (the upper bits do not make it UTF-16).
    req.computer_name = {'A', 0, 0};
    req.computer_name_len = 3;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::Ok);

    req.unicode_flag = 0x3;
    req.computer_name = {'A', 0, 0};
    req.computer_name_len = 3;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::InvalidLength);

    req.computer_name = {'A', 0, 0, 0};
    req.computer_name_len = 4;
    pdu = req.encode();
    CHECK(RdpdrClientNameRequest::parse(pdu, out) == Status::Ok);
}

// RdpdrDeviceAnnounce.encode writes device_data_length into a u32 and then
// emits device_data.size() bytes. RdpdrDeviceListAnnounce.parse advances by
// device_data_length, so a mismatch shifts every following device record.
// The two must agree and the field must not wrap.
RTSC_TEST(rdpdr_device_announce_encode_derives_length_from_payload) {
    RdpdrDeviceAnnounce d;
    d.device_type = 1;
    d.device_id = 2;
    d.device_data = {0xAA, 0xBB, 0xCC};
    d.device_data_length = 99;  // contradicts device_data
    const auto bytes = d.encode();
    // 8 (type+id) + 8 (dos name) + 4 (length) + 3 (data)
    CHECK_EQ(bytes.size(), static_cast<size_t>(23));
    CHECK_EQ(U32At(bytes, 16), static_cast<uint32_t>(3));
}

int main() { return ::rtsc::test::run_all("rtsc_rdpdr_tests"); }

// ---- 批614: RdpdrCoreCapability must not wrap its capability count --------
//
// The core capability carries NumCapabilities in a u16 but each set has its own
// length field, so a wrapped count leaves sets on the wire that the peer never
// walks. Its parser also stops at NumCapabilities with no bound on the declared
// length, so the count and the payload must agree.
RTSC_TEST(rdpdr_core_capability_rejects_a_count_that_does_not_fit_u16) {
    RdpdrCoreCapability caps;
    caps.capabilities.resize(0x10000);
    CHECK(caps.encode().empty());
}

RTSC_TEST(rdpdr_core_capability_accepts_the_u16_limit) {
    RdpdrCoreCapability caps;
    caps.capabilities.resize(0xFFFF);
    const std::vector<uint8_t> bytes = caps.encode();
    CHECK(!bytes.empty());
    // header(4) + numCapabilities(2) + padding(2), then one 8-byte
    // RDPDR_CAPABILITY_HEADER per default-constructed set.
    CHECK_EQ(bytes.size(), static_cast<size_t>(8 + 8 * 0xFFFF));
    CHECK_EQ(static_cast<uint16_t>(bytes[4] | (bytes[5] << 8)),
             static_cast<uint16_t>(0xFFFF));
}
// DR_READ_RSP carries Length(4) followed by Length bytes of Data. The encoder
// wrote Length from the caller-supplied `length` field and then appended
// data.size() bytes, so the two could disagree: a receiver that trusts Length
// (rdpdr_server.cpp OnDeviceIoCompletion) would slice the payload short and
// leave the tail on the wire as the next message.
RTSC_TEST(rdpdr_read_rsp_length_is_derived_from_the_payload) {
    RdpdrReadRsp rsp;
    rsp.completion.device_id = 1;
    rsp.completion.completion_id = 2;
    rsp.completion.io_status = kStatusSuccess;
    rsp.data = {0xAA, 0xBB, 0xCC};
    rsp.length = 0;  // deliberately inconsistent with the payload
    const std::vector<uint8_t> wire = rsp.encode();
    // RDPDR_HEADER(4) + DeviceIoCompletion(12) + Length(4) then 3 payload bytes.
    CHECK_EQ(wire.size(), static_cast<size_t>(4 + 12 + 4 + 3));
    const size_t len_off = 4 + 12;
    const uint32_t on_wire = static_cast<uint32_t>(wire[len_off]) |
                             (static_cast<uint32_t>(wire[len_off + 1]) << 8) |
                             (static_cast<uint32_t>(wire[len_off + 2]) << 16) |
                             (static_cast<uint32_t>(wire[len_off + 3]) << 24);
    CHECK_EQ(on_wire, static_cast<uint32_t>(3));
}

// ComputerNameLen is authoritative: RdpdrClientNameRequest::parse reads exactly
// that many bytes and requires the name to be NUL-terminated. The encoder wrote
// the caller-supplied computer_name_len and then the whole computer_name, so a
// stale field would make the peer read a short name and leave the tail on the
// wire as the next message.
RTSC_TEST(rdpdr_client_name_len_is_derived_from_the_name) {
    RdpdrClientNameRequest req;
    req.unicode_flag = 1;
    req.code_page = 0;
    req.computer_name = {0x52, 0x00, 0x00, 0x00};  // "R" plus terminator
    req.computer_name_len = 0;  // deliberately inconsistent with the payload
    const std::vector<uint8_t> wire = req.encode();
    // RDPDR_HEADER(4) + UnicodeFlag(4) + CodePage(4) + ComputerNameLen(4) + 4.
    CHECK_EQ(wire.size(), static_cast<size_t>(4 + 4 + 4 + 4 + 4));
    const size_t len_off = 4 + 4 + 4;
    const uint32_t on_wire = static_cast<uint32_t>(wire[len_off]) |
                             (static_cast<uint32_t>(wire[len_off + 1]) << 8) |
                             (static_cast<uint32_t>(wire[len_off + 2]) << 16) |
                             (static_cast<uint32_t>(wire[len_off + 3]) << 24);
    CHECK_EQ(on_wire, static_cast<uint32_t>(4));
}
