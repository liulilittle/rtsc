// Dynamic virtual channel (drdynvc) server transport ([MS-RDPEDYC] 2.2).
//
// The server-role mirror of drdynvc_client.h: it runs the DVC *server* manager
// half, which is the opposite direction of the exchange:
//
//   * DYNVC_CAPS_REQ is sent by the server ([MS-RDPEDYC] 2.2.1). The client
//     answers with DYNVC_CAPS_RSP and only then accepts a CREATE_REQ; a server
//     that never sends the request leaves the peer's DVC manager uninitialised
//     and every dynamic channel silently fails to open.
//   * DYNVC_CREATE_REQ names a channel the server wants; the client replies with
//     DYNVC_CREATE_RSP carrying a CreationStatus HRESULT. Zero means the channel
//     is open and its data flows both ways.
//   * The client may also open a channel itself (the same command, distinguished
//     by whether this server has an outstanding request for that id); the name
//     is offered to CreateHandler and the channel opens when one accepts it.
//   * DYNVC_DATA_FIRST / DYNVC_DATA carry one logical message per dynamic
//     channel id, reassembled independently.
//
// One DrdynvcServer is created per session. The session's ActiveLoop hands it
// the raw MCS Send Data user_data of the drdynvc static virtual channel and it
// writes through the injected send function. The transport is used only from
// the session thread.
//
// Reference: [MS-RDPEDYC] 2.2, 3.1.5 (server rules).

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "rtsc/proto/channel.h"
#include "rtsc/proto/drdynvc.h"

namespace rtsc::channel {

class DrdynvcServer {
 public:
    // Receives one complete drdynvc PDU (the bytes after the CHANNEL_PDU_HEADER).
    // The caller wraps each in an MCS Send Data Indication and writes it.
    using SendFn = std::function<void(const std::vector<uint8_t>&)>;

    // Decides whether a client-initiated DYNVC_CREATE_REQ naming `name` may be
    // answered with success. Returning false answers STATUS_UNSUCCESSFUL
    // ([MS-RDPEDYC] 2.2.2.1), which keeps the peer on the codecs it can handle.
    using CreateHandler = std::function<bool(const std::string& name)>;

    explicit DrdynvcServer(SendFn send);
    ~DrdynvcServer();

    DrdynvcServer(const DrdynvcServer&) = delete;
    DrdynvcServer& operator=(const DrdynvcServer&) = delete;

    // Arms the transport and sends DYNVC_CAPS_REQ exactly once. Idempotent: a
    // second call returns true without touching the wire.
    bool Start();

    // Feeds one inbound static-channel chunk (CHANNEL_PDU_HEADER + drdynvc PDU).
    // A message may be split across calls, and may legitimately arrive before
    // Start().
    void OnChannelData(const uint8_t* data, size_t size);

    // Installs the handler consulted for a client-initiated CREATE_REQ. Must be
    // set before the peer's request arrives (i.e. before the DVC caps exchange
    // completes on the peer side).
    void set_create_handler(CreateHandler handler) {
        create_handler_ = std::move(handler);
    }

    // Opens a dynamic channel named `name`: sends DYNVC_CREATE_REQ and waits for
    // the CREATE_RSP. Returns false when the id space is exhausted or the PDU
    // could not be built. `*channel_id` is valid only on success.
    bool OpenChannel(const std::string& name, uint32_t* channel_id);

    // Sends one logical channel message on an open dynamic channel. A message
    // larger than kMaxSingleDataPduPayload is fragmented into DATA_FIRST + DATA;
    // a message past the peer's reassembly limit is refused (false) rather than
    // emitted as fragments the peer discards.
    bool SendChannelData(uint32_t channel_id, const std::vector<uint8_t>& data);

    // Closes a dynamic channel ([MS-RDPEDYC] 2.2.2.5). Refused for an id that is
    // not open.
    bool CloseChannel(uint32_t channel_id);

    // ---- state -------------------------------------------------------------
    bool started() const { return started_; }
    // True once the peer answered CAPS_RSP: no channel may be opened before it,
    // because a DVC manager that has not finished the exchange ignores CREATE_REQ.
    bool caps_ready() const { return caps_ready_; }
    uint16_t negotiated_version() const { return negotiated_version_; }
    unsigned caps_request_count() const { return caps_request_count_; }
    unsigned caps_response_count() const { return caps_response_count_; }
    unsigned create_request_count() const { return create_request_count_; }
    unsigned create_response_count() const { return create_response_count_; }
    unsigned close_count() const { return close_count_; }
    unsigned malformed_pdu_count() const { return malformed_pdu_count_; }
    // Inbound channel messages refused because they named a channel this server
    // did not open (a hostile peer can send data on any id).
    unsigned refused_data_count() const { return refused_data_count_; }
    // Client-initiated channels accepted by the create handler.
    unsigned client_channel_count() const {
        return static_cast<unsigned>(client_channels_.size());
    }

    // The handler notified about inbound channel activity. A channel opened by
    // this server delivers its data here, as does one the peer opened.
    class Listener {
     public:
        virtual ~Listener() = default;
        virtual void OnDvcData(uint32_t /*channel_id*/,
                               const std::vector<uint8_t>& /*message*/) {}
        virtual void OnDvcClosed(uint32_t /*channel_id*/) {}
    };

    void AddListener(Listener* listener);
    void RemoveListener(Listener* listener);

 private:
    // Consumes one bundled PDU. `create_request` distinguishes the two meanings
    // of Cmd=Create: a request from the peer names a channel, while a response
    // carries only a CreationStatus and therefore has a fixed length.
    bool ConsumeBundlePdu(const std::vector<uint8_t>& message, size_t& offset,
                          bool& create_request, rtsc::proto::DynvcPdu& out);

    void OnCapsResponse(const rtsc::proto::DynvcPdu& pdu);
    void OnCreateResponse(const rtsc::proto::DynvcPdu& pdu);
    void OnCreateRequest(const rtsc::proto::DynvcPdu& pdu);
    void OnClose(const rtsc::proto::DynvcPdu& pdu);
    void OnData(const rtsc::proto::DynvcPdu& pdu);

    // Answers a client CREATE_REQ: accepted only when the handler claimed the
    // name, otherwise STATUS_UNSUCCESSFUL.
    bool AnswerCreateRequest(const std::string& name, uint32_t channel_id);

    // Wraps one drdynvc PDU in the static virtual channel framing and hands it
    // to the send function. Every outbound PDU goes through here so the
    // CHANNEL_PDU_HEADER is never forgotten.
    void Send(const std::vector<uint8_t>& dvc_pdu);

    // The data form: the whole DYNVC_DATA_FIRST + DATA run travels as ONE static
    // virtual channel message, because its Length field is the logical size.
    void Send(const std::vector<std::vector<uint8_t>>& pdus);

    SendFn send_;
    CreateHandler create_handler_;
    bool started_ = false;
    bool caps_ready_ = false;
    uint16_t version_ = 0;
    uint16_t negotiated_version_ = 0;
    // Next id handed to OpenChannel. Starts at 1: id 0 is reserved, so a server
    // that opened nothing cannot report channel 0 as live.
    uint32_t next_channel_id_ = 1;
    // Channels this server opened, keyed by id: inbound data and CLOSE are
    // routed by id and an unknown id is refused.
    std::map<uint32_t, std::string> open_channels_;
    // The ids with a CREATE_REQ in flight. Cmd=Create is ambiguous on the wire,
    // so the response is recognised by membership here -- not by "the id is
    // known", which would misread an inbound DATA_FIRST for a peer-opened
    // channel as a status dword and drop the whole message.
    std::set<uint32_t> pending_creates_;
    // Client-initiated channels accepted by the create handler.
    std::map<uint32_t, std::string> client_channels_;
    std::vector<Listener*> listeners_;

    rtsc::proto::ChannelReassembler reassembler_;
    rtsc::proto::DynvcReassembler dvc_reassembler_;

    unsigned caps_request_count_ = 0;
    unsigned caps_response_count_ = 0;
    unsigned create_request_count_ = 0;
    unsigned create_response_count_ = 0;
    unsigned close_count_ = 0;
    unsigned malformed_pdu_count_ = 0;
    unsigned refused_data_count_ = 0;
};

}  // namespace rtsc::channel
