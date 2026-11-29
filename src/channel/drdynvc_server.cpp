// Dynamic virtual channel (drdynvc) server transport ([MS-RDPEDYC] 2.2).

#include "rtsc/channel/drdynvc_server.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace rtsc::channel {

namespace {

// Highest DVC version this server supports. Version 3 adds compressed DVC data
// ([MS-RDPEDYC] 2.2.1); the client's CAPS_RSP announces what it accepts and the
// negotiated value is the lower of the two.
constexpr uint16_t kDrdynvcVersionMax = 0x0003;

uint32_t ReadU32Le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

DrdynvcServer::DrdynvcServer(SendFn send) : send_(std::move(send)) {}

DrdynvcServer::~DrdynvcServer() = default;

void DrdynvcServer::AddListener(Listener* listener) {
    if (listener == nullptr) return;
    for (Listener* existing : listeners_) {
        if (existing == listener) return;
    }
    listeners_.push_back(listener);
}

void DrdynvcServer::RemoveListener(Listener* listener) {
    for (size_t i = 0; i < listeners_.size(); ++i) {
        if (listeners_[i] == listener) {
            listeners_.erase(listeners_.begin() +
                              static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

bool DrdynvcServer::Start() {
    if (started_) return true;
    // [MS-RDPEDYC] 2.2.1: the request carries the highest version this manager
    // supports. The peer answers with its own version; both then use the lower
    // of the two, so announcing VERSION3 lets a v1-only peer still work.
    const std::vector<uint8_t> pdu =
        rtsc::proto::BuildDynvcCapsRequest(kDrdynvcVersionMax);
    if (pdu.empty()) return false;
    Send(pdu);
    started_ = true;
    ++caps_request_count_;
    return true;
}

// Wraps the whole encoded DYNVC message in ONE static virtual channel message.
//
// The sequence is a DYNVC_DATA_FIRST (+ DATA) run whose Length field is the
// logical message size. It must travel as exactly one CHANNEL_PDU_HEADER
// sequence: chunking each DYNVC PDU separately, or letting the generic
// FragmentChannelMessage split the run, would repeat that logical Length on
// every static-channel chunk and the peer would accumulate copies of the first
// fragment (observed as reasm_fail climbing once per frame).
void DrdynvcServer::Send(const std::vector<std::vector<uint8_t>>& pdus) {
    if (!send_ || pdus.empty()) return;
    size_t total = 0;
    for (const auto& pdu : pdus) total += pdu.size();
    std::vector<uint8_t> message;
    message.reserve(total);
    for (const auto& pdu : pdus) {
        message.insert(message.end(), pdu.begin(), pdu.end());
    }
    // One header for the whole run; the payload stays under the peer's
    // kMaxChannelMessageBytes cap because BuildDynvcDataPdus refuses a message
    // past kMaxMessageLength (16 MiB, equal to that cap).
    std::vector<uint8_t> chunk(message.size() + 8);
    const uint32_t len = static_cast<uint32_t>(message.size());
    chunk[0] = static_cast<uint8_t>(len);
    chunk[1] = static_cast<uint8_t>(len >> 8);
    chunk[2] = static_cast<uint8_t>(len >> 16);
    chunk[3] = static_cast<uint8_t>(len >> 24);
    // CHANNEL_FLAG_FIRST | LAST | SHOW_PROTOCOL ([MS-RDPBCGR] 2.2.6.1).
    chunk[4] = 0x13;
    chunk[5] = 0;
    chunk[6] = 0;
    chunk[7] = 0;
    std::memcpy(chunk.data() + 8, message.data(), message.size());
    send_(chunk);
}

// Single-PDU form used by the control commands (caps / create / close), which
// carry no DYNVC length field.
void DrdynvcServer::Send(const std::vector<uint8_t>& dvc_pdu) {
    if (!send_) return;
    std::vector<uint8_t> chunk(dvc_pdu.size() + 8);
    const uint32_t len = static_cast<uint32_t>(dvc_pdu.size());
    chunk[0] = static_cast<uint8_t>(len);
    chunk[1] = static_cast<uint8_t>(len >> 8);
    chunk[2] = static_cast<uint8_t>(len >> 16);
    chunk[3] = static_cast<uint8_t>(len >> 24);
    // CHANNEL_FLAG_FIRST | LAST | SHOW_PROTOCOL ([MS-RDPBCGR] 2.2.6.1).
    chunk[4] = 0x13;
    chunk[5] = 0;
    chunk[6] = 0;
    chunk[7] = 0;
    std::memcpy(chunk.data() + 8, dvc_pdu.data(), dvc_pdu.size());
    send_(chunk);
}

void DrdynvcServer::OnChannelData(const uint8_t* data, size_t size) {
    if (data == nullptr || size < rtsc::proto::ChannelPduHeader::kSize) return;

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
        // A framing error desynchronises the static-channel stream: drop the
        // half-assembled message rather than feeding its fragments as whole
        // messages.
        ++malformed_pdu_count_;
        reassembler_.Reset();
        return;
    }
    if (!complete) return;

    // One static channel message may bundle several DVC PDUs ([MS-RDPEDYC]
    // 2.2). Consume them all before returning.
    size_t offset = 0;
    while (offset < message.size()) {
        rtsc::proto::DynvcPdu pdu;
        bool create_request = false;
        if (!ConsumeBundlePdu(message, offset, create_request, pdu)) {
            ++malformed_pdu_count_;

            break;
        }
        switch (pdu.header.cmd) {
            case rtsc::proto::DynvcCmd::kCapability:
                OnCapsResponse(pdu);
                break;
            case rtsc::proto::DynvcCmd::kCreate:
                if (create_request) {
                    OnCreateRequest(pdu);
                } else {
                    OnCreateResponse(pdu);
                }
                break;
            case rtsc::proto::DynvcCmd::kDataFirst:
            case rtsc::proto::DynvcCmd::kData:
                OnData(pdu);
                break;
            case rtsc::proto::DynvcCmd::kClose:
                OnClose(pdu);
                break;
            default:
                // Compressed DVC data (v3 only) and SoftSync are not served by
                // this transport; counting them keeps the drop observable.
                ++malformed_pdu_count_;
                break;
        }
    }
}

bool DrdynvcServer::ConsumeBundlePdu(const std::vector<uint8_t>& message,
                                     size_t& offset, bool& create_request,
                                     rtsc::proto::DynvcPdu& out) {
    create_request = false;
    const uint8_t* data = message.data();
    const size_t size = message.size();
    const size_t remaining = size - offset;
    if (remaining < rtsc::proto::DynvcHeader::kSize) return false;
    rtsc::proto::DynvcHeader h;
    if (rtsc::proto::DynvcHeader::parse(data + offset, remaining, h) !=
        rtsc::proto::Status::Ok) {
        return false;
    }
    if (!h.valid()) return false;
    out.header = h;

    // DYNVC_CAPS has no ChannelId ([MS-RDPEDYC] 2.2.1): the bytes after the
    // command are Pad + Version (+ charges for VERSION2/3). Framing it as a
    // generic PDU would read Pad/Version as a phantom id.
    if (h.cmd == rtsc::proto::DynvcCmd::kCapability) {
        if (remaining < 4) return false;
        out.channel_id = 0;
        out.length = 0;
        const uint16_t version = static_cast<uint16_t>(
            static_cast<uint16_t>(data[offset + 2]) |
            (static_cast<uint16_t>(data[offset + 3]) << 8));
        const size_t caps_size = version >= 2 ? 12u : 4u;
        if (remaining < caps_size) return false;
        out.data.assign(data + offset, data + offset + caps_size);
        offset += caps_size;
        return true;
    }

    const size_t id_size = h.channel_id_size();
    if (remaining < rtsc::proto::DynvcHeader::kSize + id_size) return false;
    if (rtsc::proto::ParseDynvcChannelId(
            h, data + offset + rtsc::proto::DynvcHeader::kSize, id_size,
            out.channel_id) != rtsc::proto::Status::Ok) {
        return false;
    }
    size_t pdu_off = offset + rtsc::proto::DynvcHeader::kSize + id_size;

    if (h.cmd == rtsc::proto::DynvcCmd::kDataFirst) {
        if (remaining - (pdu_off - offset) < 4) return false;
        out.length = ReadU32Le(data + pdu_off);
        pdu_off += 4;
    }
    out.data.assign(data + pdu_off, data + size);

    if (h.cmd == rtsc::proto::DynvcCmd::kCreate) {
        // channel (a NUL-terminated string), while a RESPONSE to one of this
        // server's requests carries only a CreationStatus HRESULT. Only an id
        // with a request in flight can be a response; treating every known id as
        // one made an inbound DATA_FIRST for a peer-opened channel be read as a
        // status dword and the whole message was dropped.
        const bool is_response = pending_creates_.count(out.channel_id) != 0;
        if (is_response) {
            if (remaining - (pdu_off - offset) < 4) return false;
            out.data.assign(data + pdu_off, data + pdu_off + 4);
            offset = pdu_off + 4;
            return true;
        }
        // A request names the channel; the name ends at the NUL that terminates
        // the bundle element.
        size_t name_end = pdu_off;
        while (name_end < size && data[name_end] != 0) ++name_end;
        if (name_end >= size) return false;
        out.data.assign(data + pdu_off, data + name_end);
        offset = name_end + 1;
        create_request = true;
        return true;
    }

    offset = size;
    return true;
}

void DrdynvcServer::OnCapsResponse(const rtsc::proto::DynvcPdu& pdu) {
    ++caps_response_count_;
    // DYNVC_CAPS_RSP ([MS-RDPEDYC] 2.2.1): Pad + Version. The announced version
    // is the peer's; this server uses the lower of the two. A malformed body
    // leaves the exchange incomplete, which is what caps_ready_ reports.
    if (pdu.data.size() < 4) return;
    const uint16_t version = static_cast<uint16_t>(
        static_cast<uint16_t>(pdu.data[2]) |
        (static_cast<uint16_t>(pdu.data[3]) << 8));
    version_ = version;
    negotiated_version_ = version < kDrdynvcVersionMax ? version
                                                       : kDrdynvcVersionMax;
    caps_ready_ = true;
}

bool DrdynvcServer::OpenChannel(const std::string& name, uint32_t* channel_id) {
    if (channel_id == nullptr) return false;
    // The id space is 1..0xFFFF for the 1-byte ChannelId field; a larger value
    // would be emitted with a wider field than the peer's cbId convention and
    // the CREATE_RSP could no longer be matched to the request.
    if (next_channel_id_ > 0xFFFF) return false;
    const uint32_t id = next_channel_id_++;
    rtsc::proto::ByteWriter w;
    for (const char c : name) w.u8(static_cast<uint8_t>(c));
    w.u8(0);
    const std::vector<uint8_t> pdu = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kCreate, 0, id, w.take());
    if (pdu.empty()) return false;
    // Record the request BEFORE sending it: the peer's CREATE_RSP is matched by
    // id, and a failure to write must not leave a live channel behind.
    open_channels_[id] = name;
    pending_creates_.insert(id);
    ++create_request_count_;
    Send(pdu);
    *channel_id = id;
    return true;
}

void DrdynvcServer::OnCreateResponse(const rtsc::proto::DynvcPdu& pdu) {
    ++create_response_count_;
    // A response for an id with no request in flight belongs to the peer's own
    // id space; answering it would resurrect a closed channel.
    if (pending_creates_.erase(pdu.channel_id) == 0) return;
    if (pdu.data.size() < 4) {
        open_channels_.erase(pdu.channel_id);
        return;
    }
    const uint32_t status = ReadU32Le(pdu.data.data());
    if (status != rtsc::proto::kDynvcCreationStatusOk) {
        open_channels_.erase(pdu.channel_id);
    }
}

bool DrdynvcServer::AnswerCreateRequest(const std::string& name,
                                        uint32_t channel_id) {
    // No handler means no channel: the peer keeps whatever codecs it can use
    // without us rather than opening one whose data nobody consumes.
    const bool accepted = create_handler_ ? create_handler_(name) : false;
    rtsc::proto::ByteWriter w;
    w.u32le(accepted ? rtsc::proto::kDynvcCreationStatusOk
                     : rtsc::proto::kDynvcCreationStatusNoListener);
    const std::vector<uint8_t> pdu = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kCreate, 0, channel_id, w.take());
    if (pdu.empty()) return false;
    Send(pdu);
    if (accepted) client_channels_[channel_id] = name;
    return true;
}

void DrdynvcServer::OnCreateRequest(const rtsc::proto::DynvcPdu& pdu) {
    ++create_request_count_;
    const std::string name(pdu.data.begin(), pdu.data.end());
    AnswerCreateRequest(name, pdu.channel_id);
}

void DrdynvcServer::OnData(const rtsc::proto::DynvcPdu& pdu) {
    // Data for a channel this server did not open is refused before it can
    // allocate reassembly state (unknown-channel guard).
    if (open_channels_.count(pdu.channel_id) == 0 &&
        client_channels_.count(pdu.channel_id) == 0) {
        ++refused_data_count_;
        return;
    }
    std::vector<uint8_t> message;
    bool overflowed = false;
    if (!dvc_reassembler_.Feed(pdu, message, &overflowed)) {
        ++malformed_pdu_count_;
        if (overflowed) dvc_reassembler_.ResetAll();
        return;
    }
    if (message.empty()) return;
    for (Listener* listener : listeners_) {
        listener->OnDvcData(pdu.channel_id, message);
    }
}

void DrdynvcServer::OnClose(const rtsc::proto::DynvcPdu& pdu) {
    ++close_count_;
    const bool was_open = open_channels_.erase(pdu.channel_id) != 0;
    const bool was_client = client_channels_.erase(pdu.channel_id) != 0;
    if (!was_open && !was_client) {
        // A CLOSE for an unknown id is not an error the caller needs to see; it
        // is counted above so a peer that floods closes stays observable.
        return;
    }
    for (Listener* listener : listeners_) {
        listener->OnDvcClosed(pdu.channel_id);
    }
}

bool DrdynvcServer::SendChannelData(uint32_t channel_id,
                                    const std::vector<uint8_t>& data) {
    // Writing to an unknown or closed id is a protocol error: the peer dropped
    // it, and the id may already have been reused for another channel.
    if (open_channels_.count(channel_id) == 0 &&
        client_channels_.count(channel_id) == 0) {
        ++refused_data_count_;
        return false;
    }
    const std::vector<std::vector<uint8_t>> pdus =
        rtsc::proto::BuildDynvcDataPdus(channel_id, data);
    // BuildDynvcDataPdus emits nothing for a message past the peer's
    // reassembly limit. Reporting success there told the caller the payload
    // went out while the wire stayed silent, so count it and refuse instead.
    if (pdus.empty()) {
        ++refused_data_count_;
        return false;
    }
    for (const auto& pdu : pdus) {
        Send(pdu);
    }
    return true;
}

bool DrdynvcServer::CloseChannel(uint32_t channel_id) {
    if (open_channels_.count(channel_id) == 0 &&
        client_channels_.count(channel_id) == 0) {
        ++refused_data_count_;
        return false;
    }
    const std::vector<uint8_t> pdu = rtsc::proto::BuildDynvcPdu(
        rtsc::proto::DynvcCmd::kClose, 0, channel_id, {});
    if (pdu.empty()) return false;
    open_channels_.erase(channel_id);
    client_channels_.erase(channel_id);
    ++close_count_;
    Send(pdu);
    return true;
}

}  // namespace rtsc::channel
