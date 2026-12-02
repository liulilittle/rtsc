// Dynamic virtual channel (drdynvc) client transport ([MS-RDPEDYC] 2.2).

#include "rtsc/channel/drdynvc_client.h"

#include <algorithm>
#include <utility>

namespace rtsc::channel {

namespace {

// Version announced in DYNVC_CAPS_REQ (the client-initiated request format).
constexpr uint16_t kDrdynvcVersion = 0x0001;
// Highest version this implementation supports. Version 3 adds compressed DVC
// data ([MS-RDPEDYC] 2.2.1, 3.2.3.1), which BulkDecompressor now provides.
constexpr uint16_t kDrdynvcVersionMax = 0x0003;

uint16_t ReadU16Le(const uint8_t* p) {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                                 (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t ReadU32Le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

// Parses one DVC PDU out of a bundled static channel message and advances
// `offset` past it. A server that opens several dynamic channels quickly can
// coalesce the control PDUs into a single MCS Send Data ([MS-RDPEDYC] 2.2); a
// data-carrying PDU (DataFirst / Data / compressed variants) has no length
// field and therefore always terminates the bundle. Returns false when the
// remainder is not a complete, well-formed PDU.
bool ConsumeBundlePdu(const std::vector<uint8_t>& message, size_t& offset,
                      const std::map<uint32_t, std::string>& pending_ids,
                      const std::set<uint32_t>& abandoned_ids,
                      bool& create_request, rtsc::proto::DynvcPdu& out) {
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
    out.channel_id = 0;
    out.length = 0;

    if (h.cmd == rtsc::proto::DynvcCmd::kCapability) {
        // DYNVC_CAPS ([MS-RDPEDYC] 2.2.1): header + Pad + Version; VERSION1 is
        // exactly 4 bytes. VERSION2/3 append PriorityCharge0..3 (2 bytes each),
        // so those PDUs are 12 bytes.
        //
        // The client answers with its OWN supported version ([MS-RDPEDYC]
        // 2.2.1: "the highest version level supported by the client"), which is
        // VERSION1 here. Sizing this PDU from the PEER's announced version made a
        // server that requested VERSION3 get a 4-byte answer: the remaining 8
        // priority-charge bytes stayed in the bundle as a phantom PDU and every
        // later message on the channel was desynchronised. The response's size
        // follows the negotiated version both sides settled on.
        if (remaining < 4) return false;
        // The REQUEST's own version decides its size: a server asking for
        // VERSION3 sends the four priority charges, and consuming only 4 bytes
        // left them in the bundle as a phantom PDU that desynchronised every
        // later message on the channel.
        const uint16_t version = ReadU16Le(data + offset + 2);
        const size_t cap_size = version >= 2 ? 12u : 4u;
        if (remaining < cap_size) return false;
        out.data.assign(data + offset, data + offset + cap_size);
        offset += cap_size;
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
        // DYNVC_DATA_FIRST ([MS-RDPEDYC] 2.2.3.1): a 4-byte Length precedes the
        // first data fragment.
        if (remaining - (pdu_off - offset) < 4) return false;
        out.length = ReadU32Le(data + pdu_off);
        pdu_off += 4;
    } else if (h.cmd == rtsc::proto::DynvcCmd::kDataFirstCompressed) {
        // DYNVC_DATA_FIRST_COMPRESSED ([MS-RDPEDYC] 2.2.3.3): header Len bits
        // select a 1-, 2- or 4-byte Length (Len=3 is invalid).
        if (h.len_bits == 3) return false;
        const size_t len_size = h.length_size();
        if (remaining - (pdu_off - offset) < len_size) return false;
        uint32_t v = 0;
        for (size_t i = 0; i < len_size; ++i) {
            v |= static_cast<uint32_t>(data[pdu_off + i]) << (8 * i);
        }
        out.length = v;
        pdu_off += len_size;
    }
    out.data.assign(data + pdu_off, data + size);

    if (h.cmd == rtsc::proto::DynvcCmd::kCreate) {
        // A CREATE for an id we have an outstanding request for -- or for one
        // we already closed while its request was in flight -- is the
        // response. Parsing an abandoned id as a request would read the
        // status dword as a channel name and answer a PDU the server never
        // sent.
        if (pending_ids.count(out.channel_id) != 0 ||
            abandoned_ids.count(out.channel_id) != 0) {
            // DYNVC_CREATE_RSP ([MS-RDPEDYC] 2.2.2.2): Command + ChannelId +
            // CreationStatus(4). The response carries no channel name, so the
            // PDU boundary inside a bundle is fixed - a NUL-scan over a
            // status-only response would swallow the next PDU (the second byte
            // of a failed status is 0x00).
            if (remaining - (pdu_off - offset) < 4) return false;
            out.data.assign(data + pdu_off, data + pdu_off + 4);
            offset = pdu_off + 4;
            return true;
        }
        // DYNVC_CREATE_REQ ([MS-RDPEDYC] 2.2.2.1): the server opens a channel
        // and names the client listener. The name is a null-terminated ANSI
        // string, so the PDU ends at the NUL.
        size_t name_end = pdu_off;
        while (name_end < size && data[name_end] != 0) ++name_end;
        if (name_end >= size) return false;
        out.data.assign(data + pdu_off, data + name_end);
        offset = name_end + 1;
        create_request = true;
        return true;
    }

    // Data and every other command consumes the rest of the message.
    offset = size;
    return true;
}

}  // namespace

DrdynvcClient::DrdynvcClient(IDrdynvcListener* listener, SendFn send)
    : send_(std::move(send)) {
    AddListener(listener);
}

DrdynvcClient::~DrdynvcClient() = default;

void DrdynvcClient::Reset() {
    reassembler_.Reset();
    dvc_reassembler_.ResetAll();
    caps_done_ = false;
    version_ = 0;
    next_channel_id_ = 1;
    pending_.clear();
    open_channels_.clear();
    closing_.clear();
    abandoned_creates_.clear();
    decompressors_.clear();
    // The counters are diagnostics for one session; a reconnect starts a new
    // one, so they restart with it.
    caps_request_count_ = 0;
    caps_response_count_ = 0;
    negotiated_version_ = 0;
    create_request_count_ = 0;
    create_response_count_ = 0;
    server_create_count_ = 0;
    close_count_ = 0;
    compressed_data_count_ = 0;
    compressed_failure_count_ = 0;
    refused_data_count_ = 0;
    refused_close_count_ = 0;
    reassembly_fail_count_ = 0;
}

void DrdynvcClient::Start() {
    // [MS-RDPEDYC] 2.2.1: the DYNVC_CAPS_VERSION1/2/3 request is sent by the
    // DVC server manager; the DVC client manager MUST reply with a DYNVC_CAPS_RSP
    // carrying the highest version it supports. The client never originates the
    // request: sending one here would make the server answer a request it did
    // not receive. Start() only arms the transport; OnChannelData() performs the
    // actual answer. caps_request_count_ therefore counts server requests.
    caps_request_count_ = 0;
}

void DrdynvcClient::OnChannelData(const uint8_t* data, size_t size) {
    if (data == nullptr || size < rtsc::proto::ChannelPduHeader::kSize) return;

    rtsc::proto::ChannelPduHeader header;
    if (rtsc::proto::ChannelPduHeader::parse(data, size, header) !=
        rtsc::proto::Status::Ok) {
        return;
    }
    bool complete = false;
    std::vector<uint8_t> message;
    bool overflowed = false;
    const rtsc::proto::Status st = reassembler_.Feed(
        header, data + rtsc::proto::ChannelPduHeader::kSize,
        size - rtsc::proto::ChannelPduHeader::kSize, complete, message,
        &overflowed);
        if (st != rtsc::proto::Status::Ok) {
        ++reassembly_fail_count_;  // batch461: framing error must be observable
        reassembler_.Reset();
        return;
    }
    if (!complete) {
        // batch505/694: a buffer-cap hit drops the half-assembled message. The
        // cap check runs before the payload is buffered, so a feed that stops
        // short on it leaves no open sequence behind (unlike DynvcReassembler,
        // where a DATA_FIRST can hold a partial message). It is still a protocol
        // error the caller must see: without the count the peer's next complete
        // message would simply arrive after the dropped one and be delivered as
        // if nothing had happened.
        if (overflowed) ++reassembly_fail_count_;
        return;
    }

    // A single static channel message may bundle several DVC PDUs
    // ([MS-RDPEDYC] 2.2); consume them all before returning.
    size_t offset = 0;
    while (offset < message.size()) {
    rtsc::proto::DynvcPdu pdu;
    bool create_request = false;
    if (!ConsumeBundlePdu(message, offset, pending_, abandoned_creates_, create_request, pdu)) {
        ++reassembly_fail_count_;  // batch461: malformed bundle PDU must be observable
        break;
    }
        if (pdu.header.cmd == rtsc::proto::DynvcCmd::kCapability) {
            if (pdu.data.size() < 4) break;
            version_ = ReadU16Le(pdu.data.data() + 2);
            // [MS-RDPEDYC] 2.2.1 / 3.2.3.1.4: the client MUST answer with a
            // DYNVC_CAPS_RSP carrying the highest version it supports, capped
            // by what the server announced.
            negotiated_version_ =
                version_ < kDrdynvcVersionMax ? version_ : kDrdynvcVersionMax;
            rtsc::proto::ByteWriter caps;
            caps.u8(static_cast<uint8_t>(
                (static_cast<uint8_t>(rtsc::proto::DynvcCmd::kCapability) << 4) |
                0));
            caps.u8(0);  // Pad, MUST be 0x00
            caps.u16le(negotiated_version_);
            // The response carries the priority charges exactly when BOTH sides
            // settled on VERSION2/3 ([MS-RDPEDYC] 2.2.1.1.2): a client that
            // supports only VERSION1 answers with the 4-byte form, and writing
            // the charges anyway made the server read 8 bytes of the next PDU.
            if (negotiated_version_ >= 2) {
                for (int i = 0; i < 4; ++i) caps.u16le(0);
            }
            if (!SendPdu(caps.take())) return;
            ++caps_response_count_;
            caps_done_ = true;
            for (IDrdynvcListener* listener : listeners_) {
                listener->OnCapsResponse(version_);
            }
            continue;
        }
        switch (pdu.header.cmd) {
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
            case rtsc::proto::DynvcCmd::kDataFirstCompressed:
            case rtsc::proto::DynvcCmd::kDataCompressed:
                OnCompressedData(pdu);
                break;
            case rtsc::proto::DynvcCmd::kClose:
                OnClose(pdu);
                break;
            default:
                // Unknown command: stop consuming the bundle.
                break;
        }
    }
}

void DrdynvcClient::OnCaps(const rtsc::proto::DynvcPdu& pdu) {
    (void)pdu;
}

void DrdynvcClient::OnCreateResponse(const rtsc::proto::DynvcPdu& pdu) {
    ++create_response_count_;
    const uint32_t id = pdu.channel_id;
    // The channel was closed while this request was in flight: the answer
    // belongs to a cancelled create and must not bring the id back.
    if (abandoned_creates_.erase(id) != 0) return;
    if (pdu.data.size() < 4) return;
    const uint32_t status = ReadU32Le(pdu.data.data());
    if (status != 0) {
        // The server rejected the channel: it will never open, so the request
        // must not stay pending forever.
        pending_.erase(id);
        return;
    }
    pending_.erase(id);
    open_channels_.insert(id);
    for (IDrdynvcListener* listener : listeners_) {
        listener->OnChannelCreated(id);
    }
}

void DrdynvcClient::OnCreateRequest(const rtsc::proto::DynvcPdu& pdu) {
    ++server_create_count_;
    const std::string name(pdu.data.begin(), pdu.data.end());
    bool accepted = false;
    for (IDrdynvcListener* listener : listeners_) {
        if (listener->OnChannelCreateRequest(name)) {
            accepted = true;
            break;
        }
    }
    rtsc::proto::ByteWriter w;
    w.u32le(accepted ? rtsc::proto::kDynvcCreationStatusOk
                     : rtsc::proto::kDynvcCreationStatusNoListener);
    if (!SendPdu(rtsc::proto::BuildDynvcPdu(
            rtsc::proto::DynvcCmd::kCreate, 0, pdu.channel_id, w.take()))) {
        return;
    }
    // A rejected id must never enter the active set: the server may reuse it
    // for another channel without a DYNVC_CLOSE ([MS-RDPEDYC] 2.2.2.2).
    if (accepted) {
        open_channels_.insert(pdu.channel_id);
        // Tell the listener the server-chosen channel id is now open: the same
        // signal OnChannelCreated delivers for a client-initiated channel,
        // keyed on the id that entered the active set.
        for (IDrdynvcListener* listener : listeners_) {
            listener->OnChannelCreateAccepted(pdu.channel_id, name);
        }
    }
}

void DrdynvcClient::OnData(const rtsc::proto::DynvcPdu& pdu) {
    if (listeners_.empty()) return;
    // Data for a channel that was never requested is dropped before it can
    // allocate reassembly state (unknown-channel guard).
    if (open_channels_.count(pdu.channel_id) == 0 &&
        pending_.count(pdu.channel_id) == 0) {
        return;
    }
    std::vector<uint8_t> message;
    bool overflowed = false;
    const bool delivered = dvc_reassembler_.Feed(pdu, message, &overflowed);
    if (!delivered) {
        // Feed returns false both for "waiting for more fragments" and for a
        // protocol violation; only the latter is a failure. A half-assembled
        // sequence leaves state behind (pending_channels != 0) or a DATA_FIRST
        // started one that this fragment will complete.
        const bool in_progress = overflowed ||
                                 dvc_reassembler_.pending_channels() != 0;
        if (!in_progress) {
            ++reassembly_fail_count_;
        }
        return;
    }
    for (IDrdynvcListener* listener : listeners_) {
        listener->OnChannelData(pdu.channel_id, message);
    }
}

void DrdynvcClient::OnCompressedData(const rtsc::proto::DynvcPdu& pdu) {
    // Data for a channel that was never requested is dropped before it can
    // allocate decompression state (unknown-channel guard, same as OnData).
    if (open_channels_.count(pdu.channel_id) == 0 &&
        pending_.count(pdu.channel_id) == 0) {
        return;
    }
    if (listeners_.empty()) return;

    // Compressed DVC data exists only in version 3 ([MS-RDPEDYC] 2.2.1 /
    // 2.2.3.3): on a version 1 or 2 transport such a PDU is a protocol
    // violation, so it is rejected instead of decoded.
    if (negotiated_version_ < 3) {
        ++compressed_failure_count_;
        return;
    }

    // [MS-RDPEDYC] 2.2.3.3/2.2.3.4: the compressed payload is RDP 8.0 Lite
    // only (type 0x06, single segment). The full RDP 8.0 profile (type 0x04)
    // and MULTIPART belong to the graphics pipeline, not to this transport, so
    // they are rejected rather than decoded with the wrong limits.
    if (!rtsc::proto::BulkDecompressor::IsLiteSingleSegment(pdu.data)) {
        decompressors_.erase(pdu.channel_id);
        dvc_reassembler_.Reset(pdu.channel_id);
        ++compressed_failure_count_;
        return;
    }

    // Each channel has its own RDP 8.0 Lite decompression context: compressed
    // blocks may reference bytes produced by earlier blocks on this channel.
    std::vector<uint8_t> decompressed;
    rtsc::proto::BulkDecompressor& decompressor = decompressors_[pdu.channel_id];
    if (decompressor.Decompress(pdu.data, &decompressed) == 0) {
        // A rejected block leaves the context in an unknown state: drop the
        // context and any half-assembled message for this channel so a later
        // valid sequence cannot be decoded against corrupt history.
        decompressors_.erase(pdu.channel_id);
        dvc_reassembler_.Reset(pdu.channel_id);
        ++compressed_failure_count_;
        return;
    }
    ++compressed_data_count_;

    // Feed the decompressed block through the normal reassembly path: a
    // DYNVC_DATA_FIRST_COMPRESSED block starts a message whose total
    // uncompressed length is in the Length field; DYNVC_DATA_COMPRESSED is
    // either the whole message or a continuation block.
    rtsc::proto::DynvcPdu inflated;
    inflated.header.cmd =
        pdu.header.cmd == rtsc::proto::DynvcCmd::kDataFirstCompressed
            ? rtsc::proto::DynvcCmd::kDataFirst
            : rtsc::proto::DynvcCmd::kData;
    inflated.channel_id = pdu.channel_id;
    inflated.length = pdu.length;
    inflated.data = std::move(decompressed);

std::vector<uint8_t> message;
    bool overflowed = false;
    if (!dvc_reassembler_.Feed(inflated, message, &overflowed)) {
        ++reassembly_fail_count_;  // batch461: compressed reassembly failure must be observable
        if (overflowed) dvc_reassembler_.ResetAll();
        return;
    }
    for (IDrdynvcListener* listener : listeners_) {
        listener->OnChannelData(pdu.channel_id, message);
    }
}
void DrdynvcClient::OnClose(const rtsc::proto::DynvcPdu& pdu) {
    ++close_count_;
    const uint32_t id = pdu.channel_id;
    const bool was_pending = pending_.erase(id) != 0;
    const bool was_open = open_channels_.erase(id) != 0;
    // [MS-RDPEDYC] 2.2.4: one CLOSE PDU serves as both the close request and
    // the close response. A CLOSE that answers our own CloseChannel is that
    // response, so the listeners were already told when we sent it.
    const bool local_close = closing_.erase(id) != 0;
    dvc_reassembler_.Reset(id);
    decompressors_.erase(id);
    if (!local_close && !was_open && !was_pending) {
        return;  // unknown channel: no-op
    }
    for (IDrdynvcListener* listener : listeners_) {
        listener->OnChannelClosed(id);
    }
}

uint32_t DrdynvcClient::CreateChannel(const ChannelDef& def) {
    const uint32_t id = next_channel_id_++;
    pending_[id] = def.name;
    rtsc::proto::ByteWriter w;
    for (const char c : def.name) w.u8(static_cast<uint8_t>(c));
    w.u8(0);
    const std::vector<uint8_t> pdu =
        rtsc::proto::BuildDynvcPdu(rtsc::proto::DynvcCmd::kCreate, 0, id,
                                   w.take());
    if (!SendPdu(pdu)) {
        pending_.erase(id);
        return 0;
    }
    ++create_request_count_;
    return id;
}

bool DrdynvcClient::SendChannelData(uint32_t channel_id,
                                    const std::vector<uint8_t>& data) {
    // DYNVC_DATA is only meaningful on a channel the server has opened (a
    // CREATE_RSP is still pending) or is about to open. Writing to an unknown
    // or closed id is a protocol error: the data would be dropped, and the id
    // may already have been handed to another channel.
    if (open_channels_.count(channel_id) == 0 &&
        pending_.count(channel_id) == 0) {
        ++refused_data_count_;
        return false;
    }
    // <= 1590 bytes travels as one DYNVC_DATA PDU; a larger message is
    // fragmented into DYNVC_DATA_FIRST (Length = whole message) + DYNVC_DATA
    // ([MS-RDPEDYC] 3.1.5.2).
    const std::vector<std::vector<uint8_t>> pdus =
        rtsc::proto::BuildDynvcDataPdus(channel_id, data);
    // BuildDynvcDataPdus emits nothing for a message past the peer's
    // reassembly limit (DynvcReassembler::kMaxMessageLength). Reporting
    // success there told the caller the payload went out while the wire
    // stayed silent, so count it and refuse instead.
    if (pdus.empty()) {
        ++refused_data_count_;
        return false;
    }
    for (const auto& pdu : pdus) {
        if (!SendPdu(pdu)) return false;
    }
    return true;
}

bool DrdynvcClient::CloseChannel(uint32_t channel_id) {
    // Sending DYNVC_CLOSE for an id that is neither open nor pending would be a
    // protocol violation: the server never created it, so it has nothing to
    // close. Mirror the SendChannelData guard (unknown or closed ids are
    // refused) and count the refusal, but keep the local-close bookkeeping
    // (`closing_`) untouched: no CLOSE was sent, so no response is awaited.
    if (open_channels_.count(channel_id) == 0 &&
        pending_.count(channel_id) == 0) {
        ++refused_close_count_;
        return false;
    }
    if (!SendPdu(rtsc::proto::BuildDynvcPdu(
            rtsc::proto::DynvcCmd::kClose, 0, channel_id, {}))) {
        return false;
    }
    // Sending DYNVC_CLOSE closes the channel locally: no further inbound data
    // is delivered. The listeners are notified when the server answers with its
    // own CLOSE (OnClose), so a caller may close the channel from inside one of
    // its own callbacks without re-entering them.
    if (open_channels_.erase(channel_id) != 0) {
        dvc_reassembler_.Reset(channel_id);
        closing_.insert(channel_id);
    } else {
        // Still pending: the CREATE_RSP has not arrived. Dropping the request
        // is what makes the close stick -- without it the late response would
        // re-insert the id into the active set and hand a channel the caller
        // already closed back to the listeners. No closing_ marker is added:
        // the listeners were never told this channel opened, so they must not
        // receive OnChannelClosed for it either. The id goes to a separate set
        // so a late CREATE_RSP is parsed as a response and then dropped.
        pending_.erase(channel_id);
        abandoned_creates_.insert(channel_id);
    }
    return true;
}

bool DrdynvcClient::SendPdu(const std::vector<uint8_t>& dvc_pdu) {
    if (!send_ && !reliable_send_) return false;
    const std::vector<std::vector<uint8_t>> chunks =
        rtsc::proto::FragmentChannelMessage(
            dvc_pdu, rtsc::proto::kDefaultChannelChunkSize);
    for (const auto& chunk : chunks) {
        if (reliable_send_ && !reliable_send_(chunk)) return false;
        if (!reliable_send_) send_(chunk);
    }
    return true;
}

}  // namespace rtsc::channel

