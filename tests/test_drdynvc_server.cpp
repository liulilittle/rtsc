// Tests for the server-role drdynvc transport ([MS-RDPEDYC] 2.2 / 3.1.5),
// driven with an in-memory send sink.

#include <cstdint>
#include <string>
#include <vector>
#include "rtsc/channel/drdynvc_server.h"
#include "rtsc/proto/drdynvc.h"
#include "test_framework.h"
#include "test_main.h"

namespace {

using rtsc::channel::DrdynvcServer;
using rtsc::proto::ChannelPduHeader;
using rtsc::proto::DynvcCmd;
using rtsc::proto::DynvcPdu;
using rtsc::proto::FragmentChannelMessage;
using rtsc::proto::Status;

struct Sent {
    // One entry per drdynvc PDU handed to SendFn, with the static-channel
    // CHANNEL_PDU_HEADER stripped so the test can read the DYNVC bytes directly.
    std::vector<std::vector<uint8_t>> pdus;
    void Add(const std::vector<uint8_t>& chunk) {
        if (chunk.size() < rtsc::proto::ChannelPduHeader::kSize) return;
        pdus.emplace_back(
            chunk.begin() +
                static_cast<std::ptrdiff_t>(rtsc::proto::ChannelPduHeader::kSize),
            chunk.end());
    }
};

// Wraps one drdynvc PDU as a complete static-channel chunk.
std::vector<uint8_t> Chunk(const std::vector<uint8_t>& dvc_pdu) {
    std::vector<std::vector<uint8_t>> chunks =
        FragmentChannelMessage(dvc_pdu, 1600);
    CHECK(!chunks.empty());
    return chunks.front();
}

// The drdynvc payload of a sent chunk.
std::vector<uint8_t> DvcBytes(const std::vector<uint8_t>& chunk) {
    return std::vector<uint8_t>(
        chunk.begin() + static_cast<std::ptrdiff_t>(ChannelPduHeader::kSize),
        chunk.end());
}

uint32_t U32At(const std::vector<uint8_t>& b, size_t at) {
    return static_cast<uint32_t>(b[at]) |
           (static_cast<uint32_t>(b[at + 1]) << 8) |
           (static_cast<uint32_t>(b[at + 2]) << 16) |
           (static_cast<uint32_t>(b[at + 3]) << 24);
}

}  // namespace

// The server must originate DYNVC_CAPS_REQ: without it the client's DVC manager
// never answers and no dynamic channel opens ([MS-RDPEDYC] 2.2.1). A server that
// skipped this left the peer uninitialised, which is exactly what
// "caps_req=0" on the real-machine trace meant.
RTSC_TEST(drdynvc_server_start_sends_caps_request_once) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    CHECK(server.Start());
    CHECK_EQ(sent.pdus.size(), static_cast<size_t>(1));
    const DynvcPdu pdu = [&] {
        DynvcPdu p;
        CHECK(DynvcPdu::parse(sent.pdus[0].data(), sent.pdus[0].size(), p) ==
              Status::Ok);
        return p;
    }();
    CHECK(pdu.header.cmd == DynvcCmd::kCapability);
    // Idempotent: a second Start() must not put a second request on the wire.
    CHECK(server.Start());
    CHECK_EQ(sent.pdus.size(), static_cast<size_t>(1));
    CHECK_EQ(server.caps_request_count(), static_cast<unsigned>(1));
}

// CAPS_RSP completes the exchange and fixes the negotiated version at the lower
// of the two announced values ([MS-RDPEDYC] 2.2.1).
RTSC_TEST(drdynvc_server_caps_response_marks_ready) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });

    // The peer's answer: Cmd=Capability + Pad + Version(1).
    const std::vector<uint8_t> rsp = {0x50, 0x00, 0x01, 0x00};
    const std::vector<uint8_t> rsp_chunk = Chunk(rsp);
    server.OnChannelData(rsp_chunk.data(), rsp_chunk.size());
    CHECK(server.caps_ready());
    CHECK_EQ(server.negotiated_version(), static_cast<uint16_t>(1));
    CHECK_EQ(server.caps_response_count(), static_cast<unsigned>(1));

    // A malformed CAPS_RSP leaves the exchange incomplete rather than ready:
    // opening a channel before it would be ignored by the peer.
    DrdynvcServer other([&](const std::vector<uint8_t>&) {});
    const std::vector<uint8_t> short_rsp = {0x50, 0x00};
    const std::vector<uint8_t> short_chunk = Chunk(short_rsp);
    other.OnChannelData(short_chunk.data(), short_chunk.size());
    CHECK(!other.caps_ready());
}

// OpenChannel issues CREATE_REQ naming the channel; the client's CREATE_RSP with
// CreationStatus S_OK brings the id into the live set.
RTSC_TEST(drdynvc_server_open_channel_round_trip) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    uint32_t id = 0;
    CHECK(server.OpenChannel("Microsoft::Windows::RDS::Graphics", &id));
    CHECK(id != 0);
    CHECK_EQ(server.create_request_count(), static_cast<unsigned>(1));

    // The request carries the name, NUL-terminated. Layout: header(1) +
    // channelId(1) + name + NUL.
    const std::vector<uint8_t> req = sent.pdus.back();
    CHECK(req.size() > 2);
    const size_t nul = req.size() - 1;
    CHECK_EQ(req[nul], static_cast<uint8_t>(0));
    CHECK(std::string(req.begin() + 2,
                      req.begin() + static_cast<std::ptrdiff_t>(nul)) ==
          std::string("Microsoft::Windows::RDS::Graphics"));

    // The response is matched by id: the body is a CreationStatus HRESULT.
    std::vector<uint8_t> rsp = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, id, {0x00, 0x00, 0x00, 0x00});
    server.OnChannelData(Chunk(rsp).data(), Chunk(rsp).size());
    CHECK_EQ(server.create_response_count(), static_cast<unsigned>(1));
    // A refused channel must not stay live: the peer answered NoListener.
    uint32_t id2 = 0;
    CHECK(server.OpenChannel("other", &id2));
    std::vector<uint8_t> refused = rtsc::proto::BuildDynvcPdu(
        DynvcCmd::kCreate, 0, id2, {0x01, 0x00, 0x00, 0xC0});
    server.OnChannelData(Chunk(refused).data(), Chunk(refused).size());
    CHECK(!server.SendChannelData(id2, {0x01}));
    CHECK(server.refused_data_count() >= 1);
}

// Data on an unknown channel id is refused before any reassembly state is
// allocated: a hostile peer can send data on any id.
RTSC_TEST(drdynvc_server_refuses_data_on_an_unknown_channel) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    uint32_t id = 0;
    CHECK(server.OpenChannel("Microsoft::Windows::RDS::Graphics", &id));

    const std::vector<uint8_t> foreign =
        rtsc::proto::BuildDynvcPdu(DynvcCmd::kData, 0, 0xEE, {0x01, 0x02});
    server.OnChannelData(Chunk(foreign).data(), Chunk(foreign).size());
    CHECK_EQ(server.refused_data_count(), static_cast<unsigned>(1));

    // A known channel accepts it, and the reassembled message reaches the
    // listener intact.
    struct L : public DrdynvcServer::Listener {
        std::vector<uint32_t> ids;
        std::vector<std::vector<uint8_t>> messages;
        void OnDvcData(uint32_t channel_id,
                       const std::vector<uint8_t>& message) override {
            ids.push_back(channel_id);
            messages.push_back(message);
        }
    } listener;
    server.AddListener(&listener);
    const std::vector<uint8_t> known =
        rtsc::proto::BuildDynvcPdu(DynvcCmd::kData, 0, id, {0xAA, 0xBB});
    server.OnChannelData(Chunk(known).data(), Chunk(known).size());
    CHECK_EQ(listener.messages.size(), static_cast<size_t>(1));
    CHECK(listener.messages[0] == (std::vector<uint8_t>{0xAA, 0xBB}));

    // Unknown id again after the known one: the guard still holds.
    server.OnChannelData(Chunk(foreign).data(), Chunk(foreign).size());
    CHECK_EQ(server.refused_data_count(), static_cast<unsigned>(2));
}

// A fragmented message (DATA_FIRST + DATA) is reassembled before delivery.
RTSC_TEST(drdynvc_server_reassembles_fragmented_message) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    uint32_t id = 0;
    CHECK(server.OpenChannel("Microsoft::Windows::RDS::Graphics", &id));

    struct L : public DrdynvcServer::Listener {
        std::vector<std::vector<uint8_t>> messages;
        void OnDvcData(uint32_t, const std::vector<uint8_t>& m) override {
            messages.push_back(m);
        }
    } listener;
    server.AddListener(&listener);

    const std::vector<uint8_t> whole(6000, 0x5A);
    const auto fragments = rtsc::proto::BuildDynvcDataPdus(id, whole, 1000);
    CHECK(fragments.size() > 1);
    for (const auto& f : fragments) {
        server.OnChannelData(Chunk(f).data(), Chunk(f).size());
    }
    CHECK_EQ(listener.messages.size(), static_cast<size_t>(1));
    CHECK(listener.messages[0] == whole);
}

// A client-initiated CREATE_REQ is answered through the create handler: accepted
// names become routable channels, everything else gets STATUS_UNSUCCESSFUL.
RTSC_TEST(drdynvc_server_accepts_only_handler_approved_names) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    server.set_create_handler([](const std::string& name) {
        return name == "Microsoft::Windows::RDS::Graphics";
    });

    // Build a CREATE_REQ for a name the handler rejects.
    const std::string rejected = "Some::Other::Channel";
    std::vector<uint8_t> body(rejected.begin(), rejected.end());
    body.push_back(0);
    const std::vector<uint8_t> req =
        rtsc::proto::BuildDynvcPdu(DynvcCmd::kCreate, 0, 9, body);
    server.OnChannelData(Chunk(req).data(), Chunk(req).size());
    CHECK_EQ(server.client_channel_count(), static_cast<unsigned>(0));
    const std::vector<uint8_t> ans = sent.pdus.back();
    CHECK_EQ(U32At(ans, ans.size() - 4), 0xC0000001u);

    const std::string accepted = "Microsoft::Windows::RDS::Graphics";
    std::vector<uint8_t> ok_body(accepted.begin(), accepted.end());
    ok_body.push_back(0);
    const std::vector<uint8_t> ok =
        rtsc::proto::BuildDynvcPdu(DynvcCmd::kCreate, 0, 10, ok_body);
    server.OnChannelData(Chunk(ok).data(), Chunk(ok).size());
    CHECK_EQ(server.client_channel_count(), static_cast<unsigned>(1));
    const std::vector<uint8_t> ok_ans = sent.pdus.back();
    CHECK_EQ(U32At(ok_ans, ok_ans.size() - 4), 0u);
}

// SendChannelData fragments a large message and refuses one past the peer's
// reassembly limit instead of emitting fragments the peer discards.
RTSC_TEST(drdynvc_server_send_channel_data_framing) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    uint32_t id = 0;
    CHECK(server.OpenChannel("Microsoft::Windows::RDS::Graphics", &id));
    const size_t before = sent.pdus.size();

    const std::vector<uint8_t> small(100, 0x11);
    CHECK(server.SendChannelData(id, small));
    // A 100-byte message fits one DYNVC_DATA PDU.
    CHECK_EQ(sent.pdus.size(), before + 1);
    const DynvcPdu single = [&] {
        DynvcPdu p;
        CHECK(DynvcPdu::parse(sent.pdus.back().data(), sent.pdus.back().size(),
                              p) == Status::Ok);
        return p;
    }();
    CHECK(single.header.cmd == DynvcCmd::kData);

    const size_t mid = sent.pdus.size();
    const std::vector<uint8_t> big(5000, 0x22);
    CHECK(server.SendChannelData(id, big));
    CHECK(sent.pdus.size() > mid + 1);
    const DynvcPdu first = [&] {
        DynvcPdu p;
        CHECK(DynvcPdu::parse(sent.pdus[mid].data(), sent.pdus[mid].size(), p) ==
              Status::Ok);
        return p;
    }();
    CHECK(first.header.cmd == DynvcCmd::kDataFirst);
    CHECK_EQ(first.length, static_cast<uint32_t>(5000));

    // Writing to a closed/unknown id is refused, not silently dropped.
    CHECK(!server.SendChannelData(0x77, small));
    CHECK(server.refused_data_count() >= 1);
}

// CLOSE drops the channel; data arriving afterwards is refused.
RTSC_TEST(drdynvc_server_close_removes_the_channel) {
    Sent sent;
    DrdynvcServer server([&](const std::vector<uint8_t>& p) { sent.Add(p); });
    uint32_t id = 0;
    CHECK(server.OpenChannel("Microsoft::Windows::RDS::Graphics", &id));

    struct L : public DrdynvcServer::Listener {
        std::vector<uint32_t> closed;
        void OnDvcClosed(uint32_t channel_id) override {
            closed.push_back(channel_id);
        }
    } listener;
    server.AddListener(&listener);

    const std::vector<uint8_t> close_pdu =
        rtsc::proto::BuildDynvcPdu(DynvcCmd::kClose, 0, id, {});
    server.OnChannelData(Chunk(close_pdu).data(), Chunk(close_pdu).size());
    CHECK_EQ(listener.closed.size(), static_cast<size_t>(1));
    CHECK(!server.SendChannelData(id, {0x01}));
    CHECK(server.close_count() >= 1);
}

int main() { return ::rtsc::test::run_all("rtsc_drdynvc_server_tests"); }