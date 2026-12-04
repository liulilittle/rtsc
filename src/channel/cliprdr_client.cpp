// Clipboard virtual channel (cliprdr) client handler ([MS-RDPECLIP]).

#include "rtsc/channel/cliprdr_client.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <utility>

#include "rtsc/proto/utf16.h"

namespace rtsc::channel {

namespace {

constexpr uint16_t kCbCapstypeGeneral = 0x0001;
constexpr uint16_t kGeneralCapsLength = 0x000C;
constexpr uint32_t kCbCapsVersion2 = 0x00000002;
constexpr size_t kShortFormatNameSize = 36;   // formatId(4) + formatName(32)
constexpr size_t kShortFormatNameField = 32;

// Writes `in` (UTF-8) as a null-terminated UTF-16LE string into `out`, which
// must already be zero-filled. The encoding plus its terminator must fit the
// whole buffer, since the field has a fixed size ([MS-RDPECLIP] 2.2.2.3).
// Returns false, leaving `out` untouched, when the string is not valid UTF-8
// or does not fit.
bool EncodeUtf16Le(const std::string& in, std::vector<uint8_t>& out) {
    std::u16string units;
    if (!rtsc::proto::Utf8ToUtf16(in, units)) return false;
    if (units.size() * 2 + 2 > out.size()) return false;
    for (size_t i = 0; i < units.size(); ++i) {
        const uint16_t unit = static_cast<uint16_t>(units[i]);
        out[i * 2] = static_cast<uint8_t>(unit & 0xFF);
        out[i * 2 + 1] = static_cast<uint8_t>((unit >> 8) & 0xFF);
    }
    return true;
}

// Reads an environment variable. The MSVC CRT marks getenv as unsafe and the
// project builds with /WX, so the duplicate-and-free helper is used there;
// everywhere else std::getenv is the portable form.
std::string ReadEnvironment(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return std::string();
    }
    std::string out(value);
    std::free(value);
    return out;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
#endif
}

uint16_t ReadU16Le(const uint8_t* p) {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                                 (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t ReadU32Le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

CliprdrClient::CliprdrClient(clipboard::Clipboard* clipboard, SendFn send)
    : clipboard_(clipboard), send_(std::move(send)) {}

CliprdrClient::~CliprdrClient() = default;

void CliprdrClient::SetTemporaryDirectory(std::string path) {
    local_temp_directory_ = std::move(path);
}

void CliprdrClient::OnChannelData(const uint8_t* data, size_t size) {
    if (data == nullptr || size < rtsc::proto::ChannelPduHeader::kSize) {
        ++malformed_pdu_count_;
        return;
    }

    rtsc::proto::ChannelPduHeader header;
    if (rtsc::proto::ChannelPduHeader::parse(data, size, header) !=
        rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        return;
    }
    bool complete = false;
    std::vector<uint8_t> message;
    const rtsc::proto::Status st = reassembler_.Feed(
        header, data + rtsc::proto::ChannelPduHeader::kSize,
        size - rtsc::proto::ChannelPduHeader::kSize, complete, message);
    if (st != rtsc::proto::Status::Ok) {
        ++malformed_pdu_count_;
        reassembler_.Reset();
        return;
    }
    if (!complete) return;
    OnMessage(message);
}

void CliprdrClient::OnMessage(const std::vector<uint8_t>& message) {
    size_t offset = 0;
    while (offset + rtsc::proto::CliprdrHeader::kSize <= message.size()) {
        rtsc::proto::CliprdrPdu pdu;
        if (rtsc::proto::CliprdrPdu::parse(message.data() + offset,
                                           message.size() - offset, pdu) !=
            rtsc::proto::Status::Ok) {
            ++malformed_pdu_count_;
            return;
        }
        OnPdu(pdu);
        offset += rtsc::proto::CliprdrHeader::kSize +
                  static_cast<size_t>(pdu.header.data_len);
    }
    // Bytes that cannot form a header are a framing error, not data.
    if (offset != message.size()) ++malformed_pdu_count_;
}

void CliprdrClient::OnPdu(const rtsc::proto::CliprdrPdu& pdu) {
    switch (pdu.header.msg_type) {
        case rtsc::proto::CliprdrMsgType::kMonitorReady:
            // The Monitor Ready PDU has no data payload ([MS-RDPECLIP]
            // 2.2.2.2); a body makes the PDU malformed, and the rejection is
            // counted like every other PDU whose payload cannot be parsed here.
            if (pdu.data.empty()) {
                OnMonitorReady();
            } else {
                ++malformed_pdu_count_;
            }
            break;
        case rtsc::proto::CliprdrMsgType::kClipCaps:
            OnServerClipCaps(pdu.data);
            break;
        case rtsc::proto::CliprdrMsgType::kFormatList:
            OnFormatList(pdu);
            break;
        case rtsc::proto::CliprdrMsgType::kFormatListResponse:
            OnFormatListResponse(pdu);
            break;
        case rtsc::proto::CliprdrMsgType::kFormatDataRequest:
            OnFormatDataRequest(pdu.data);
            break;
        case rtsc::proto::CliprdrMsgType::kFormatDataResponse:
            OnFormatDataResponse(pdu);
            break;
        case rtsc::proto::CliprdrMsgType::kTempDirectory:
            OnTempDirectory(pdu.data);
            break;
        case rtsc::proto::CliprdrMsgType::kLockClipData:
            OnLockClipData(pdu.data, true);
            break;
        case rtsc::proto::CliprdrMsgType::kUnlockClipData:
            OnLockClipData(pdu.data, false);
            break;
        case rtsc::proto::CliprdrMsgType::kFileContentsRequest:
            OnFileContentsRequest(pdu);
            break;
        case rtsc::proto::CliprdrMsgType::kFileContentsResponse:
            OnFileContentsResponse(pdu);
            break;
        default:
            // Unknown msgType: SHOULD ignore ([MS-RDPECLIP]); this client has
            // no state for it. Same policy as the server side.
            break;
    }
}

void CliprdrClient::OnServerClipCaps(const std::vector<uint8_t>& body) {
    if (body.size() < 4) {
        ++malformed_pdu_count_;
        return;
    }
    rtsc::proto::ByteReader r(body.data(), body.size());
    uint16_t count = 0;
    uint16_t pad = 0;
    if (!r.u16le(count) || !r.u16le(pad)) {
        ++malformed_pdu_count_;
        return;
    }
    uint32_t parsed_flags = 0;
    bool general_seen = false;
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t type = 0;
        uint16_t length = 0;
        if (!r.u16le(type) || !r.u16le(length)) {
            ++malformed_pdu_count_;
            return;
        }
        if (length < 4 || r.remaining() < static_cast<size_t>(length) - 4) {
            ++malformed_pdu_count_;
            return;
        }
        if (type == kCbCapstypeGeneral && length >= kGeneralCapsLength) {
            r.skip(4);  // version (informational only)
            uint32_t flags = 0;
            if (!r.u32le(flags)) {
                ++malformed_pdu_count_;
                return;
            }
            parsed_flags = flags;
            general_seen = true;
            r.skip(static_cast<size_t>(length) - kGeneralCapsLength);
        } else {
            r.skip(static_cast<size_t>(length) - 4);
        }
    }
    // cCapabilitiesSets is authoritative: bytes after the last declared set are
    // a framing error, so nothing is committed ([MS-RDPECLIP] 2.2.2.1).
    if (!r.empty()) {
        ++malformed_pdu_count_;
        return;
    }
    if (general_seen) server_flags_ = parsed_flags;
    // [MS-RDPECLIP] 2.2.2.1.1.1: the long format name variant is used only when
    // both endpoints advertise CB_USE_LONG_FORMAT_NAMES. This client always
    // advertises it, so the server flag decides the negotiated variant.
    long_format_names_ =
        (client_general_flags_ & kClipCapsUseLongFormatNames) != 0 &&
        (server_flags_ & kClipCapsUseLongFormatNames) != 0;
    server_caps_received_ = true;
    ++server_caps_count_;
}

void CliprdrClient::OnMonitorReady() {
    ++monitor_ready_received_count_;
    monitor_ready_received_ = true;
    // Without Start() the channel has not been joined yet; the sequence is then
    // sent when Start() runs.
    if (!started_) return;
    RunInitializationSequence();
}

void CliprdrClient::RunInitializationSequence() {
    if (init_sequence_done_) return;
    init_sequence_done_ = true;
    // [MS-RDPECLIP] 1.3.2.1 steps 3-5, in this order: Clipboard Capabilities,
    // Temporary Directory, Format List.
    SendClipCaps();
    SendTemporaryDirectory();
    SendFormatList();
}

void CliprdrClient::OnFormatList(const rtsc::proto::CliprdrPdu& pdu) {
    // Parse into locals first: a malformed list (missing terminator or a
    // ragged tail) is rejected whole, with no partial commit and no response,
    // mirroring the server-side parser.
    const std::vector<uint8_t>& data = pdu.data;
    std::vector<uint32_t> formats;
    uint32_t file_list_format_id = 0;
    bool well_formed = true;
    if (long_format_names_) {
        size_t offset = 0;
        while (offset < data.size()) {
            if (offset + 4 > data.size()) {
                well_formed = false;
                break;
            }
            const uint32_t format = ReadU32Le(data.data() + offset);
            offset += 4;
            std::u16string name;
            bool terminated = false;
            while (offset + 2 <= data.size()) {
                const uint16_t ch = ReadU16Le(data.data() + offset);
                offset += 2;
                if (ch == 0) {
                    terminated = true;
                    break;
                }
                name.push_back(static_cast<char16_t>(ch));
            }
            if (!terminated) {
                well_formed = false;  // malformed: no null terminator
                break;
            }
            formats.push_back(format);
            // [MS-RDPECLIP] 1.3.2.1: the file list is exchanged through a
            // registered format whose name identifies it.
            if (name == rtsc::proto::kFileGroupDescriptorName) {
                file_list_format_id = format;
            } else if (file_list_format_id == 0 &&
                       format == rtsc::proto::kDeFactoFileListFormatId) {
                file_list_format_id = format;
            }
        }
    } else {
        size_t offset = 0;
        while (offset < data.size()) {
            if (offset + kShortFormatNameSize > data.size()) {
                well_formed = false;  // ragged tail
                break;
            }
            const uint32_t format = ReadU32Le(data.data() + offset);
            // Short format names carry no names; the de facto fallback id is
            // the only recognisable marker.
            if (format == rtsc::proto::kDeFactoFileListFormatId) {
                file_list_format_id = format;
            }
            formats.push_back(format);
            offset += kShortFormatNameSize;
        }
    }
    if (!well_formed) {
        // Rejected whole, and counted like the server side (OnFormatList):
        // the last good list stays authoritative but the defect is visible.
        ++malformed_pdu_count_;
        return;
    }

    // A new Format List describes new clipboard content: any in-flight file
    // transfer belongs to the previous file list and is cancelled, its
    // callback failing with the name snapshot taken at request time
    // ([MS-RDPECLIP] 1.3.2.2.1).
    CancelRemoteFileContents();

    // A new Format List describes new clipboard content. If the pending
    // request is the file-list request for the previous content, its late
    // answer is stale even when the file format is still offered under the
    // same id ([MS-RDPECLIP] 1.3.2.2.1). The member still holds the previous
    // list's file-list id here.
    if (pending_format_ != 0 &&
        pending_format_ == remote_file_list_format_id_) {
        pending_format_stale_ = true;
    }
    // The previous format list may not carry the file format any more; the
    // descriptors held from a stale list are dropped with it.
    remote_formats_ = std::move(formats);
    remote_file_list_format_id_ = file_list_format_id;
    // The new list invalidates any outstanding data request for a format the
    // peer no longer offers: applying its late answer would resurrect stale
    // clipboard data under a format that is not advertised any more (D4).
    // The stale answer is still on the wire and Format Data Response carries no
    // format id, so no new request may be issued now -- it would be matched by
    // the stale answer instead of its own.
    if (pending_format_ != 0 &&
        std::find(remote_formats_.begin(), remote_formats_.end(),
                  pending_format_) == remote_formats_.end()) {
        pending_format_stale_ = true;
    }
    // A new Format List describes new clipboard content: descriptors held from
    // the previous list are stale even when the file format is still offered,
    // and so is a file-list answer still on the wire.
    remote_file_list_.clear();
    have_remote_file_list_ = false;
    if (pending_format_ == rtsc::proto::kDeFactoFileListFormatId) {
        pending_format_stale_ = true;
    }
    ++remote_format_list_count_;
    SendFormatListResponse(true);
    // Eager sync: request the data for the preferred format so a local paste
    // sees the remote clipboard immediately. File formats are skipped.
    const uint32_t preferred = PickPreferredFormat();
    if (preferred != 0) RequestRemoteFormat(preferred);
    // File formats are skipped by PickPreferredFormat (see below), so a list
    // that carries only files would request nothing after the first format
    // list. Auto-request the file list on every fresh list: a second copy of
    // files after a previous download would otherwise arrive at a closed gate
    // and the download would never re-fetch ([MS-RDPECLIP] 1.3.2.1).
    // RequestRemoteFileList serialises itself via pending_format_, so a list
    // answer still on the wire just skips.
    if (remote_file_list_format_id_ != 0) {
        RequestRemoteFileList();
    }
}

void CliprdrClient::OnFormatListResponse(const rtsc::proto::CliprdrPdu& pdu) {
    // [MS-RDPECLIP] 2.2.3.2: the response carries the peer's verdict in
    // msgFlags as CB_RESPONSE_OK (0x0001) or CB_RESPONSE_FAIL (0x0002); it has
    // no data payload, so a body makes the PDU malformed.
    if (!pdu.data.empty()) {
        // No payload is legal, so a body makes the PDU malformed; counted like
        // the server side (OnFormatListResponse).
        ++malformed_pdu_count_;
        return;
    }
    ++format_list_response_received_count_;
    // OK and FAIL are mutually exclusive; both set is ambiguous -> failure
    // (fail-close, matching the file-contents path).
    last_format_list_response_ok_ =
        (pdu.header.msg_flags & rtsc::proto::kClipResponseOk) != 0 &&
        (pdu.header.msg_flags & rtsc::proto::kClipResponseFail) == 0;
}

void CliprdrClient::OnFormatDataRequest(const std::vector<uint8_t>& body) {
    rtsc::proto::CliprdrFormatDataRequest request;
    if (rtsc::proto::CliprdrFormatDataRequest::parse(body, request) !=
        rtsc::proto::Status::Ok) {
        // The request is one 4-byte format id; anything else is malformed and
        // counted like the server side (OnFormatDataRequest).
        ++malformed_pdu_count_;
        return;
    }
    ++format_data_request_count_;
    // G1: our Format List was rejected by the server, so nothing can be
    // served with it ([MS-RDPECLIP] 3.1.5.2.4).
    if (format_list_response_received_count_ > 0 &&
        !last_format_list_response_ok_) {
        SendFormatDataResponse({}, false);
        return;
    }
    // Direction-B serve: when the peer asks for the file-list format we
    // advertise, answer with a CLIPRDR_FILELIST built from the provider
    // instead of the (failing) local clipboard read. A build failure answers
    // FAIL -- an empty file list is still a valid 4-byte cItems=0 payload,
    // so the two cases stay distinct.
    if (request.format_id == rtsc::proto::kDeFactoFileListFormatId &&
        provider_ != nullptr) {
        rtsc::proto::CliprdrFileList list;
        const uint32_t count = provider_->file_count();
        list.files.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            rtsc::clipboard::FileInfo info;
            if (!provider_->file_info(i, info)) {
                SendFormatDataResponse({}, false);
                return;
            }
            rtsc::proto::CliprdrFileDescriptor descriptor;
            descriptor.dw_flags = rtsc::proto::kFileDescriptorSize |
                                  rtsc::proto::kFileDescriptorAttributes;
            descriptor.file_attributes = info.attributes;
            if (info.is_directory) {
                descriptor.file_attributes |= rtsc::proto::kFileAttributeDirectory;
            }
            descriptor.file_size = info.size;
            descriptor.file_name = std::move(info.name);
            list.files.push_back(std::move(descriptor));
        }
        // A failed encode (e.g. an over-long file name) is distinct from a
        // legal empty list (4-byte cItems=0) and must answer FAIL.
        const std::vector<uint8_t> payload = list.encode();
        if (payload.empty()) {
            SendFormatDataResponse({}, false);
            return;
        }
        SendFormatDataResponse(payload, true);
        return;
    }
    std::vector<uint8_t> data;
    const bool ok =
        clipboard_ != nullptr && clipboard_->read(request.format_id, data);
    SendFormatDataResponse(ok ? data : std::vector<uint8_t>{}, ok);
}

void CliprdrClient::OnFormatDataResponse(
    const rtsc::proto::CliprdrPdu& pdu) {
    ++format_data_response_count_;
    const bool ok =
        (pdu.header.msg_flags & rtsc::proto::kClipResponseOk) != 0 &&
        (pdu.header.msg_flags & rtsc::proto::kClipResponseFail) == 0;
    if (!ok || clipboard_ == nullptr) {
        pending_format_ = 0;
        pending_format_stale_ = false;
        return;
    }
    // D4: a response with no outstanding request must not be written to the
    // clipboard (it is either a stray duplicate or a stale file-list reply
    // whose format id was invalidated by a newer format list).
    if (pending_format_ == 0) return;
    if (pending_format_stale_) {
        pending_format_ = 0;
        pending_format_stale_ = false;
        return;
    }
    // Fix ①: a response for the file-list format is a FILELIST, never a
    // clipboard write. It is parsed and buffered; RequestRemoteFile() then
    // serves it through the file-contents path.
    if (pending_format_ == remote_file_list_format_id_) {
        rtsc::proto::CliprdrFileList list;
        if (rtsc::proto::CliprdrFileList::parse(pdu.data, list) ==
            rtsc::proto::Status::Ok) {
            remote_file_list_ = std::move(list.files);
            have_remote_file_list_ = true;
            ++remote_file_list_received_;
        }
        pending_format_ = 0;
        return;
    }
    // The response carries the data for the format that was requested. A
    // successful write fires WM_CLIPBOARDUPDATE, which OnLocalClipboardChanged
    // swallows; a failed write fires nothing, so arming the guard anyway would
    // swallow the next genuine local change instead.
    if (clipboard_->write(pending_format_, pdu.data)) {
        remote_sync_pending_ = true;
        last_applied_format_ = pending_format_;
        last_applied_data_ = pdu.data;
        last_applied_formats_ = clipboard_->formats();
        has_last_applied_ = true;
    } else {
        // Another process held the clipboard open, or the allocation/
        // SetClipboardData failed. The local clipboard therefore still holds
        // the PREVIOUS content, so a paste returns stale data with no sign
        // that the copy from the remote session did not land. Count it: this
        // is the only operator-visible trace of that divergence.
        ++local_apply_fail_count_;
    }
    pending_format_ = 0;
}

void CliprdrClient::OnTempDirectory(const std::vector<uint8_t>& body) {
    std::u16string wide;
    if (!rtsc::proto::ParseTempDirectoryBody(body.data(), body.size(), wide)) {
        // A field that is not one NUL-terminated UTF-16 string in a fixed 520
        // bytes cannot be the peer's temp directory; counted like the server
        // side so a malformed PDU stays visible in diagnostics.
        ++malformed_pdu_count_;
        return;
    }
    temp_directory_ = rtsc::proto::Utf16ToUtf8(wide);
    ++temp_directory_count_;
}

void CliprdrClient::OnLockClipData(const std::vector<uint8_t>& body,
                                   bool lock) {
    // Exactly one 4-byte clipDataId ([MS-RDPECLIP] 2.2.5.5/2.2.5.6). A body of
    // any other length cannot name a lock, so it is counted as malformed like
    // the server side does and like an undersized CLIPRDR_CAPS payload here.
    if (body.size() != 4) {
        ++malformed_pdu_count_;
        return;
    }
    const uint32_t id = ReadU32Le(body.data());
    if (lock) {
        locked_clipdata_id_ = id;
        ++lock_clipdata_count_;
    } else {
        // [MS-RDPECLIP] 2.2.5.9: the unlock names the locked clip data. Only
        // the matching id is released; an unlocked peer has no locked data, so
        // the gate must stop accepting the old id.
        if (id == locked_clipdata_id_) locked_clipdata_id_ = 0;
        ++unlock_clipdata_count_;
    }
}

void CliprdrClient::SendPdu(rtsc::proto::CliprdrMsgType type, uint16_t flags,
                            const std::vector<uint8_t>& body) {
    if (!send_) return;
    const std::vector<uint8_t> pdu =
        rtsc::proto::BuildCliprdrPdu(type, flags, body);
    const std::vector<std::vector<uint8_t>> chunks = rtsc::proto::
        FragmentChannelMessage(pdu, rtsc::proto::kDefaultChannelChunkSize);
    for (const auto& chunk : chunks) {
        if (reliable_send_) {
            // The session can die mid-payload: a 14 MB clipboard was still
            // being written chunk by chunk after the socket was gone, and
            // every failed write printed a line (8713 of them), which
            // stalled the render loop. Stop at the first write that does
            // not land.
            if (!reliable_send_(chunk)) break;
            continue;
        }
        send_(chunk);
    }
}

void CliprdrClient::SendClipCaps() {
    rtsc::proto::ByteWriter w;
    w.u16le(1);   // cCapabilitiesSets
    w.u16le(0);   // pad1
    w.u16le(kCbCapstypeGeneral);
    w.u16le(kGeneralCapsLength);
    w.u32le(kCbCapsVersion2);
    w.u32le(client_general_flags_);
    SendPdu(rtsc::proto::CliprdrMsgType::kClipCaps, 0, w.take());
    caps_sent_ = true;
    ++clip_caps_count_;
}

std::string CliprdrClient::ResolveLocalTempDirectory() const {
    if (!local_temp_directory_.empty()) return local_temp_directory_;
    // The application injects the platform directory with
    // SetTemporaryDirectory(); the fallback reads the environment, which is
    // where every supported platform publishes its temp directory. The handler
    // stays platform neutral, so no <windows.h> is pulled into this file.
    for (const char* name : {"TEMP", "TMP", "TMPDIR"}) {
        std::string value = ReadEnvironment(name);
        if (!value.empty()) return value;
    }
#if !defined(_WIN32)
    return std::string("/tmp");  // always present and absolute on POSIX
#else
    // Nothing absolute to advertise: the PDU is optional ([MS-RDPECLIP]
    // 2.2.2.3) and only useful when the server can reach the directory.
    return std::string();
#endif
}

void CliprdrClient::SendTemporaryDirectory() {
    // [MS-RDPECLIP] 2.2.2.3: a client-to-server PDU announcing where the server
    // may deposit files copied to the client. It is sent after the Monitor
    // Ready PDU, and its wszTempDir field is a fixed 520-byte block holding a
    // null-terminated absolute path padded with null characters.
    const std::string dir = ResolveLocalTempDirectory();
    if (dir.empty()) return;  // optional PDU: nothing useful to announce
    std::vector<uint8_t> body(kTempDirectoryFieldSize, 0);
    if (!EncodeUtf16Le(dir, body)) return;  // does not fit the fixed field
    local_temp_directory_ = dir;
    SendPdu(rtsc::proto::CliprdrMsgType::kTempDirectory, 0, body);
    ++temp_directory_sent_count_;
}

void CliprdrClient::SendFormatList() {
    const std::vector<uint32_t> formats =
        clipboard_ != nullptr ? clipboard_->formats()
                              : std::vector<uint32_t>{};
    // Only advertise formats whose bytes this client can actually produce:
    // CF_BITMAP becomes CF_DIB, GDI-handle-only formats are dropped, and a
    // format that maps onto one already listed is not repeated.
    std::vector<uint32_t> advertised;
    for (const uint32_t format : formats) {
        const uint32_t mapped = rtsc::clipboard::MapAdvertisedFormat(format);
        if (mapped == 0) continue;
        if (mapped == rtsc::proto::kDeFactoFileListFormatId) continue;
        if (std::find(advertised.begin(), advertised.end(), mapped) !=
            advertised.end()) {
            continue;
        }
        advertised.push_back(mapped);
    }
    rtsc::proto::ByteWriter w;
    // Fix — without a provider the file-list format must not be advertised;
    // the provider itself is the only source the peer can read from, and the
    // format id is never emitted when it merely sits in the local clipboard.
    for (const uint32_t format : advertised) {
        w.u32le(format);
        if (long_format_names_) {
            // A nameless format is a single null UTF-16 code unit.
            w.u16le(0);
        } else {
            for (size_t i = 0; i < kShortFormatNameField; ++i) w.u8(0);
        }
    }
    if (provider_ != nullptr) {
        w.u32le(rtsc::proto::kDeFactoFileListFormatId);
        if (long_format_names_) {
            for (const char16_t c : rtsc::proto::kFileGroupDescriptorName) {
                w.u16le(static_cast<uint16_t>(c));
            }
            w.u16le(0);
        } else {
            for (size_t i = 0; i < kShortFormatNameField; ++i) w.u8(0);
        }
    }
    SendPdu(rtsc::proto::CliprdrMsgType::kFormatList, 0, w.take());
    ++local_format_list_count_;
}

void CliprdrClient::SendFormatListResponse(bool ok) {
    SendPdu(rtsc::proto::CliprdrMsgType::kFormatListResponse,
            ok ? rtsc::proto::kClipResponseOk : rtsc::proto::kClipResponseFail,
            {});
    ++format_list_response_count_;
}

void CliprdrClient::SendFormatDataResponse(const std::vector<uint8_t>& data,
                                           bool ok) {
    SendPdu(rtsc::proto::CliprdrMsgType::kFormatDataResponse,
            ok ? rtsc::proto::kClipResponseOk : rtsc::proto::kClipResponseFail,
            data);
    ++format_data_response_sent_count_;
}

uint32_t CliprdrClient::PickPreferredFormat() const {
    // Fix ③: the file-list format is never eager-synced as text data; a
    // clipboard holding only files triggers no automatic format request.
    const auto is_file_format = [&](uint32_t f) {
        return f == remote_file_list_format_id_ ||
               f == rtsc::proto::kDeFactoFileListFormatId;
    };
    for (const uint32_t f : remote_formats_) {
        if (f == rtsc::clipboard::kCfUnicodetext && !is_file_format(f)) return f;
    }
    for (const uint32_t f : remote_formats_) {
        if (f == rtsc::clipboard::kCfDib && !is_file_format(f)) return f;
    }
    for (const uint32_t f : remote_formats_) {
        if (f == rtsc::clipboard::kCfDibV5 && !is_file_format(f)) return f;
    }
    for (const uint32_t f : remote_formats_) {
        if (f == rtsc::clipboard::kCfText && !is_file_format(f)) return f;
    }
    for (const uint32_t f : remote_formats_) {
        if (!is_file_format(f)) return f;
    }
    return 0;
}

void CliprdrClient::Reset() {
    // Complete any in-flight download as a failure first: the callbacks are
    // owned by the caller and must not be dropped silently.
    CancelRemoteFileContents();
    reassembler_.Reset();
    started_ = false;
    caps_sent_ = false;
    monitor_ready_received_ = false;
    init_sequence_done_ = false;
    long_format_names_ = false;
    server_caps_received_ = false;
    server_flags_ = 0;
    remote_sync_pending_ = false;
    pending_format_ = 0;
    pending_format_stale_ = false;
    has_last_applied_ = false;
    last_applied_format_ = 0;
    last_applied_data_.clear();
    last_applied_formats_.clear();
    remote_formats_.clear();
    // The temporary directory and the locked-clipboard id were supplied by the
    // old peer; a reconnect must not inherit them (D8: reset every per-session
    // mark/counter, keep only local configuration).
    temp_directory_.clear();
    locked_clipdata_id_ = 0;
    remote_file_list_format_id_ = 0;
    have_remote_file_list_ = false;
    remote_file_list_.clear();
    next_stream_id_ = 0;
    // The counters are diagnostics for one session; a reconnect starts a new
    // one, so they restart with it.
    monitor_ready_count_ = 0;
    monitor_ready_received_count_ = 0;
    clip_caps_count_ = 0;
    server_caps_count_ = 0;
    remote_format_list_count_ = 0;
    local_format_list_count_ = 0;
    format_list_response_count_ = 0;
    format_list_response_received_count_ = 0;
    last_format_list_response_ok_ = false;
    format_data_request_count_ = 0;
    format_data_response_count_ = 0;
    format_data_response_sent_count_ = 0;
    temp_directory_count_ = 0;
    temp_directory_sent_count_ = 0;
    lock_clipdata_count_ = 0;
    unlock_clipdata_count_ = 0;
    file_contents_request_sent_ = 0;
    file_contents_request_received_ = 0;
    file_contents_request_rejected_ = 0;
    malformed_pdu_count_ = 0;
    file_contents_response_sent_ = 0;
    file_contents_response_received_ = 0;
    remote_file_list_received_ = 0;
    transfer_timeout_count_ = 0;
    format_request_timeout_count_ = 0;
    format_deadline_ = std::chrono::steady_clock::time_point{};
    max_download_rejected_count_ = 0;
}

void CliprdrClient::Start() {
    if (started_) return;
    started_ = true;
    // [MS-RDPECLIP] 2.2.2.2: the Monitor Ready PDU is a server-to-client PDU,
    // so the client never sends one. The client's own PDUs are the answer to
    // the server's Monitor Ready PDU ([MS-RDPECLIP] 1.3.2.1 steps 3-5).
    if (monitor_ready_received_) RunInitializationSequence();
}

void CliprdrClient::OnLocalClipboardChanged() {
    if (remote_sync_pending_) {
        remote_sync_pending_ = false;
        return;
    }
    // A single SetClipboardData can fire more than one WM_CLIPBOARDUPDATE. If
    // the local clipboard still holds the fingerprint of the write we applied,
    // the event was caused by our own write and must not be echoed to the
    // server. The guard stays armed until a genuinely different clipboard is
    // observed; a failed read keeps it armed rather than risking an echo.
    if (has_last_applied_ && clipboard_ != nullptr) {
        std::vector<uint8_t> current;
        if (!clipboard_->read(last_applied_format_, current)) {
            return;
        }
        const bool same_data = current == last_applied_data_;
        const bool same_formats =
            clipboard_->formats() == last_applied_formats_;
        if (same_data && same_formats) {
            return;
        }
        has_last_applied_ = false;
    }
    // A Format List may only be sent once the capability exchange completed
    // ([MS-RDPECLIP] 1.3.2.1: the server's Monitor Ready PDU starts it).
    if (!init_sequence_done_) return;
    // WM_CLIPBOARDUPDATE is system-wide, so an event alone does not mean what we
    // advertise changed. Compare the format set, each advertised format's bytes
    // and the file-list provider gate, and stay silent when nothing moved
    // (batch747). A failed read keeps the old snapshot rather than pretending
    // the clipboard emptied.
    if (clipboard_ != nullptr) {
        std::vector<uint32_t> formats = clipboard_->formats();
        std::map<uint32_t, std::vector<uint8_t>> data;
        for (uint32_t format : formats) {
            std::vector<uint8_t> bytes;
            if (clipboard_->read(format, bytes)) data[format] = std::move(bytes);
        }
        const bool unchanged =
            formats == observed_formats_ && data == observed_data_ &&
            (provider_ != nullptr) == observed_file_provider_;
        observed_formats_ = std::move(formats);
        observed_data_ = std::move(data);
        observed_file_provider_ = provider_ != nullptr;
        if (unchanged) return;
    }
    SendFormatList();
}

void CliprdrClient::RequestRemoteFormat(uint32_t format) {
    // One outstanding format request at a time (C9: the server side already
    // returns false when one is pending). A second request would overwrite the
    // correlation id, so the first reply would be applied under the wrong
    // format (e.g. a FILELIST written as text).
    if (pending_format_ != 0) return;
    pending_format_ = format;
    // The request is a wait and a wait must be releasable: a peer that never
    // answers would otherwise hold the slot forever (batch744). Zero disables
    // the release, matching SetTransferTimeoutMs().
    if (transfer_timeout_ms_ != 0) {
        format_deadline_ = std::chrono::steady_clock::now() +
                           std::chrono::milliseconds(transfer_timeout_ms_);
    }
    rtsc::proto::ByteWriter w;
    w.u32le(format);
    SendPdu(rtsc::proto::CliprdrMsgType::kFormatDataRequest, 0, w.take());
}

void CliprdrClient::EnableFileClip() {
    file_clip_enabled_ = true;
    client_general_flags_ |= kClipCapsStreamFileClip;
}

void CliprdrClient::EnableHugeFileSupport() {
    huge_enabled_ = true;
    client_general_flags_ |= kClipCapsHugeFileSupport;
}

void CliprdrClient::SetFileListProvider(
    rtsc::clipboard::FileListProvider* provider) {
    provider_ = provider;
}

void CliprdrClient::SetTransferTimeoutMs(uint32_t ms) {
    transfer_timeout_ms_ = ms;
}

void CliprdrClient::SetFileTransferWindow(uint32_t bytes) {
    // The RANGE this class emits must stay inside the same ceiling it enforces
    // on inbound requests (kMaxServeRange, see OnFileContentsRequest). A larger
    // window would make this client ask for more than it would itself serve,
    // and a conforming peer answers such a request with FAIL.
    const uint32_t capped = bytes == 0
                                ? kDefaultFileTransferWindow
                                : std::min<uint32_t>(bytes, kMaxServeRange);
    transfer_window_ = capped;
}

void CliprdrClient::SetMaxDownloadBytes(uint64_t bytes) {
    max_download_bytes_ = bytes;
}

void CliprdrClient::RequestRemoteFileList() {
    // [MS-RDPECLIP] 1.3.2.1 / 3.1.5.4.1: the FILELIST rides a Format Data
    // Request for the peer's file-list format. Only send it when the peer
    // negotiated stream file clip, the format is known and the single
    // format-data slot is free (serialisation).
    if ((server_flags_ & kClipCapsStreamFileClip) == 0) return;
    if (remote_file_list_format_id_ == 0) return;
    if (pending_format_ != 0) return;
    pending_format_ = remote_file_list_format_id_;
    rtsc::proto::ByteWriter w;
    w.u32le(remote_file_list_format_id_);
    SendPdu(rtsc::proto::CliprdrMsgType::kFormatDataRequest, 0, w.take());
}

bool CliprdrClient::RequestRemoteFile(uint32_t lindex,
                                      FileContentsDone done) {
    if ((server_flags_ & kClipCapsStreamFileClip) == 0) return false;
    if (pending_.size() >= kMaxInflightFileOps) return false;
    if (lindex >= remote_file_list_.size()) return false;
    if (remote_file_list_[lindex].is_directory()) return false;
    const uint32_t stream_id = AllocateStreamId();
    PendingFileContents entry;
    entry.lindex = lindex;
    entry.name = FilenameFor(lindex);
    entry.done = std::move(done);
    if (transfer_timeout_ms_ != 0) {
        entry.deadline = std::chrono::steady_clock::now() +
                         std::chrono::milliseconds(transfer_timeout_ms_);
    }
    pending_[stream_id] = std::move(entry);
    // Start with a SIZE probe ([MS-RDPECLIP] 3.1.5.4.2).
    SendFileContentsRequest(stream_id, lindex, rtsc::proto::kFileContentsSize, 0,
                            8, false, 0);
    return true;
}

void CliprdrClient::Poll(std::chrono::steady_clock::time_point now) {
    // The outstanding format request has the same releasability rule as a file
    // transfer: past its deadline the slot is dropped and counted (batch744).
    if (transfer_timeout_ms_ != 0 && pending_format_ != 0 &&
        now >= format_deadline_) {
        ++format_request_timeout_count_;
        pending_format_ = 0;
        pending_format_stale_ = false;
    }
    if (transfer_timeout_ms_ == 0 || pending_.empty()) return;
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (now < it->second.deadline) {
            ++it;
            continue;
        }
        ++transfer_timeout_count_;
        FileContentsDone done = std::move(it->second.done);
        const uint32_t lindex = it->second.lindex;
        const std::u16string name = it->second.name;
        const uint64_t file_size = it->second.file_size;
        pending_.erase(it++);
        if (done) done(lindex, name, file_size, {}, false);
    }
}

void CliprdrClient::CancelRemoteFileContents() {
    // D20: detach the map before invoking callbacks. A callback may re-enter
    // (cancel again, start a new transfer); iterating the live map and then
    // clearing it would double-complete or invalidate the iterator.
    std::map<uint32_t, PendingFileContents> cancelled;
    cancelled.swap(pending_);
    for (auto& kv : cancelled) {
        if (kv.second.done) {
            kv.second.done(kv.second.lindex, kv.second.name,
                           kv.second.file_size, std::vector<uint8_t>{}, false);
        }
    }
}

void CliprdrClient::OnFileContentsRequest(const rtsc::proto::CliprdrPdu& pdu) {
    ++file_contents_request_received_;
    // F2: an incoming request carries no msgFlags; one that does is ignored
    // (loose handling, never served).
    if (pdu.header.msg_flags != 0) {
        ++file_contents_request_rejected_;
        return;
    }
    rtsc::proto::CliprdrFileContentsRequest req;
    // F1: a malformed body is dropped and counted.
    if (rtsc::proto::CliprdrFileContentsRequest::parse(pdu.data, req) !=
        rtsc::proto::Status::Ok) {
        ++file_contents_request_rejected_;
        return;
    }
    const auto respond_fail = [&]() {
        ++file_contents_request_rejected_;
        SendFileContentsResponse(req.stream_id, false, {});
    };
    // G1: our Format List was rejected by the peer, so nothing can be served
    // with it ([MS-RDPECLIP] 3.1.5.2.4 / 3.1.5.4.7).
    if (format_list_response_received_count_ > 0 &&
        !last_format_list_response_ok_) {
        respond_fail();
        return;
    }
    // F5: dwFlags must contain exactly one of SIZE / RANGE.
    const uint32_t valid =
        rtsc::proto::kFileContentsSize | rtsc::proto::kFileContentsRange;
    if ((req.dw_flags & ~valid) != 0 || (req.dw_flags & valid) == 0 ||
        (req.dw_flags & valid) == valid) {
        respond_fail();
        return;
    }
    const uint64_t position =
        (static_cast<uint64_t>(req.n_position_high)) << 32 | req.n_position_low;
    // F12: a zero-length request is never meaningful.
    if (req.cb_requested == 0) {
        respond_fail();
        return;
    }
    const bool is_size =
        (req.dw_flags & rtsc::proto::kFileContentsSize) != 0;
    if (is_size) {
        // F6: a SIZE probe asks for exactly 8 bytes at position 0.
        if (req.cb_requested != 8 || position != 0) {
            respond_fail();
            return;
        }
        // G2 / F8: locked clip data needs CB_CAN_LOCK_CLIPDATA negotiated and
        // the current lock id. This client never advertises the capability.
        if (req.has_clip_data_id &&
            ((client_general_flags_ & kClipCapsCanLockClipData) == 0 ||
             req.clip_data_id != locked_clipdata_id_)) {
            respond_fail();
            return;
        }
        ServeFileSizeRequest(req);
        return;
    }
    // RANGE.
    // F13: without huge-file support the peer cannot address beyond 2^32 via a
    // range position.
    if (!huge_enabled_ && position >= (1ULL << 32)) {
        respond_fail();
        return;
    }
    // G2 / F8: same lock gate as SIZE.
    if (req.has_clip_data_id &&
        ((client_general_flags_ & kClipCapsCanLockClipData) == 0 ||
         req.clip_data_id != locked_clipdata_id_)) {
        respond_fail();
        return;
    }
    // F14: a single range is capped.
    if (req.cb_requested > kMaxServeRange) {
        respond_fail();
        return;
    }
    ServeFileRangeRequest(req);
}

void CliprdrClient::ServeFileSizeRequest(
    const rtsc::proto::CliprdrFileContentsRequest& req) {
    const auto respond_fail = [&]() {
        ++file_contents_request_rejected_;
        SendFileContentsResponse(req.stream_id, false, {});
    };
    // G3 / direction-B store gate.
    if (provider_ == nullptr) {
        respond_fail();
        return;
    }
    // F7: lindex bounds.
    if (req.lindex < 0 ||
        static_cast<uint32_t>(req.lindex) >= provider_->file_count()) {
        respond_fail();
        return;
    }
    rtsc::clipboard::FileInfo info;
    if (!provider_->file_info(static_cast<uint32_t>(req.lindex), info)) {
        respond_fail();
        return;
    }
    // A directory carries no file contents: never answer a SIZE/RANGE probe
    // with a meaningless size or bytes.
    if (info.is_directory) {
        respond_fail();
        return;
    }
    // F13: the size answer is always the full 64-bit size (F15: 0 is legal
    // for an empty file).
    std::vector<uint8_t> size_bytes(8, 0);
    const uint64_t size = info.size;
    for (size_t i = 0; i < 8; ++i) {
        size_bytes[i] = static_cast<uint8_t>((size >> (8 * i)) & 0xFF);
    }
    SendFileContentsResponse(req.stream_id, true, size_bytes);
}

void CliprdrClient::ServeFileRangeRequest(
    const rtsc::proto::CliprdrFileContentsRequest& req) {
    const auto respond_fail = [&]() {
        ++file_contents_request_rejected_;
        SendFileContentsResponse(req.stream_id, false, {});
    };
    if (provider_ == nullptr) {
        respond_fail();
        return;
    }
    if (req.lindex < 0 ||
        static_cast<uint32_t>(req.lindex) >= provider_->file_count()) {
        respond_fail();
        return;
    }
    rtsc::clipboard::FileInfo info;
    if (!provider_->file_info(static_cast<uint32_t>(req.lindex), info)) {
        respond_fail();
        return;
    }
    // A directory carries no file contents: never answer a SIZE/RANGE probe
    // with a meaningless size or bytes.
    if (info.is_directory) {
        respond_fail();
        return;
    }
    const uint64_t position =
        (static_cast<uint64_t>(req.n_position_high)) << 32 | req.n_position_low;
    // F11: EOF semantics.
    if (position > info.size) {
        respond_fail();
        return;
    }
    const uint64_t count = std::min<uint64_t>(
        req.cb_requested, info.size - position);
    if (count == 0) {
        // offset == size: OK with an empty range ([MS-RDPECLIP] 3.1.5.4.2).
        SendFileContentsResponse(req.stream_id, true, {});
        return;
    }
    std::vector<uint8_t> ranged;
    if (!provider_->read_range(static_cast<uint32_t>(req.lindex), position,
                               static_cast<uint32_t>(count), ranged)) {
        respond_fail();
        return;
    }
    if (ranged.size() > count) ranged.resize(static_cast<size_t>(count));
    SendFileContentsResponse(req.stream_id, true, ranged);
}

void CliprdrClient::OnFileContentsResponse(const rtsc::proto::CliprdrPdu& pdu) {
    ++file_contents_response_received_;
    // F4: both OK and FAIL is ambiguous -> failure. F3: neither flag is treated
    // as a failure too (fail-close).
    const bool ok_flag =
        (pdu.header.msg_flags & rtsc::proto::kClipResponseOk) != 0;
    const bool fail_flag =
        (pdu.header.msg_flags & rtsc::proto::kClipResponseFail) != 0;
    const bool ok = ok_flag && !fail_flag;

    const auto finish = [&](std::map<uint32_t, PendingFileContents>::iterator e,
                            bool transfer_ok, std::vector<uint8_t> data) {
        FileContentsDone done = std::move(e->second.done);
        const uint32_t lindex = e->second.lindex;
        const std::u16string name = e->second.name;
        const uint64_t file_size = e->second.file_size;
        pending_.erase(e);
        if (done) done(lindex, name, file_size, data, transfer_ok);
    };
    rtsc::proto::CliprdrFileContentsResponse resp;
    if (rtsc::proto::CliprdrFileContentsResponse::parse(pdu.data, ok, resp) !=
        rtsc::proto::Status::Ok) {
        // A body shorter than the 4-byte stream id cannot be matched. Exactly
        // one transfer may be in flight, so it can only be answering that one;
        // resolve it instead of wedging the channel until the timeout.
        ++malformed_pdu_count_;
        if (pending_.size() == 1) finish(pending_.begin(), false, {});
        return;
    }
    auto it = pending_.find(resp.stream_id);
    if (it == pending_.end()) return;  // late / unmatched response: ignore.
    if (!ok) {
        finish(it, false, {});
        return;
    }
    if (it->second.size_pending) {
        // The SIZE answer is exactly the 8 bytes we asked for (F6/Take: a
        // response larger than cbRequested is an error).
        if (resp.data.size() != 8) {
            finish(it, false, {});
            return;
        }
        it->second.file_size =
            ReadU32Le(resp.data.data()) |
            (static_cast<uint64_t>(ReadU32Le(resp.data.data() + 4)) << 32);
        // D3: without huge-file support (0x20) a file whose size we cannot
        // address is failed now, before any RANGE request reaches >= 2^32.
        if (!huge_enabled_ && it->second.file_size >= (1ULL << 32)) {
            finish(it, false, {});
            return;
        }
        // A server-declared size above the configured cap would be buffered
        // whole in memory; fail before any RANGE request instead. The count
        // makes the rejection observable rather than a silent drop.
        if (max_download_bytes_ != 0 &&
            it->second.file_size > max_download_bytes_) {
            ++max_download_rejected_count_;
            finish(it, false, {});
            return;
        }
        it->second.size_pending = false;
        it->second.offset = 0;
        it->second.data.clear();
        SendFileRangeRequest(resp.stream_id);
        return;
    }
    // RANGE answer. A compliant peer returns exactly the outstanding window,
    // clamped to the file end. Any other length is a duplicate/stale answer
    // (e.g. a repeated SIZE payload) and must not be appended (D1/D3).
    const uint64_t expected = std::min<uint64_t>(
        it->second.cb_requested, it->second.file_size - it->second.offset);
    if (resp.data.size() != expected) {
        finish(it, false, {});
        return;
    }
    it->second.offset += resp.data.size();
    it->second.data.insert(it->second.data.end(), resp.data.begin(),
                           resp.data.end());
    if (it->second.offset == it->second.file_size) {
        finish(it, true, std::move(it->second.data));
        return;
    }
    if (resp.data.empty()) {
        // 0 bytes before EOF: the peer stalled the stream.
        finish(it, false, {});
        return;
    }
    SendFileRangeRequest(resp.stream_id);
}

void CliprdrClient::SendFileContentsRequest(uint32_t stream_id,
                                            uint32_t lindex,
                                            uint32_t dw_flags,
                                            uint64_t position,
                                            uint32_t cb_requested,
                                            bool has_clip_data_id,
                                            uint32_t clip_data_id) {
    rtsc::proto::CliprdrFileContentsRequest req;
    req.stream_id = stream_id;
    req.lindex = static_cast<int32_t>(lindex);
    req.dw_flags = dw_flags;
    req.n_position_low = static_cast<uint32_t>(position & 0xFFFFFFFFu);
    req.n_position_high = static_cast<uint32_t>(position >> 32);
    req.cb_requested = cb_requested;
    req.has_clip_data_id = has_clip_data_id;
    req.clip_data_id = clip_data_id;
    SendPdu(rtsc::proto::CliprdrMsgType::kFileContentsRequest, 0, req.encode());
    ++file_contents_request_sent_;
}

void CliprdrClient::SendFileContentsResponse(uint32_t stream_id, bool ok,
                                             const std::vector<uint8_t>& data) {
    rtsc::proto::CliprdrFileContentsResponse resp;
    resp.stream_id = stream_id;
    resp.data = data;
    SendPdu(rtsc::proto::CliprdrMsgType::kFileContentsResponse,
            ok ? rtsc::proto::kClipResponseOk : rtsc::proto::kClipResponseFail,
            resp.encode(ok));
    ++file_contents_response_sent_;
}

void CliprdrClient::SendFileRangeRequest(uint32_t stream_id) {
    auto it = pending_.find(stream_id);
    if (it == pending_.end()) return;
    PendingFileContents& entry = it->second;
    // D3 defensive: without huge support never issue a RANGE at/above 2^32.
    if (!huge_enabled_ && entry.offset >= (1ULL << 32)) {
        FileContentsDone done = std::move(entry.done);
        const uint32_t lindex = entry.lindex;
        const std::u16string name = FilenameFor(lindex);
        const uint64_t file_size = entry.file_size;
        pending_.erase(it);
        if (done) done(lindex, name, file_size, {}, false);
        return;
    }
    const uint64_t remaining = entry.file_size - entry.offset;
    // Belt-and-braces with SetFileTransferWindow: the outbound request must
    // never exceed the inbound limit even if the window was set some other way.
    const uint64_t window = std::min<uint64_t>(transfer_window_,
                                               kMaxServeRange);
    const uint64_t count = std::min<uint64_t>(remaining, window);
    if (count == 0) {
        // offset == size: the tail of the transfer (also the empty-file case).
        const auto finish_tail = [&]() {
            FileContentsDone done = std::move(entry.done);
            const uint32_t lindex = entry.lindex;
            const std::u16string name = FilenameFor(lindex);
            const uint64_t file_size = entry.file_size;
            const std::vector<uint8_t> data = std::move(entry.data);
            pending_.erase(it);
            if (done) done(lindex, name, file_size, data, true);
        };
        finish_tail();
        return;
    }
    entry.cb_requested = static_cast<uint32_t>(count);
    SendFileContentsRequest(stream_id, entry.lindex,
                            rtsc::proto::kFileContentsRange, entry.offset,
                            entry.cb_requested, false, 0);
}

uint32_t CliprdrClient::AllocateStreamId() {
    for (;;) {
        ++next_stream_id_;
        if (next_stream_id_ == 0) continue;  // 0 is reserved
        if (pending_.find(next_stream_id_) == pending_.end()) {
            return next_stream_id_;
        }
    }
}

std::u16string CliprdrClient::FilenameFor(uint32_t lindex) const {
    if (lindex < remote_file_list_.size()) {
        return remote_file_list_[lindex].file_name;
    }
    return std::u16string();
}

}  // namespace rtsc::channel
