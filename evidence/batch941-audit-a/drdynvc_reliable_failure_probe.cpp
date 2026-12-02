// Batch 941 audit validation artifact. Product sources are read-only here.
// Demonstrates that DrdynvcClient::SendChannelData reports success when its
// ReliableSendFn rejects the only wire chunk.
#include <cstdint>
#include <cstdio>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/proto/channel.h"
#include "rtsc/proto/drdynvc.h"

namespace {

void Feed(rtsc::channel::DrdynvcClient& client,
          const std::vector<uint8_t>& pdu) {
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(pdu)) {
        client.OnChannelData(chunk.data(), chunk.size());
    }
}

}  // namespace

int main() {
    std::vector<std::vector<uint8_t>> wire;
    bool reject = false;
    rtsc::channel::DrdynvcClient client(
        nullptr, [&](const std::vector<uint8_t>& chunk) { wire.push_back(chunk); });
    const uint32_t id = client.CreateChannel("probe");
    Feed(client, rtsc::proto::BuildDynvcPdu(
                    rtsc::proto::DynvcCmd::kCreate, 0, id, {0, 0, 0, 0}));
    client.SetReliableSendFn([&](const std::vector<uint8_t>&) {
        return !reject;
    });
    reject = true;
    const size_t before = wire.size();
    const bool reported = client.SendChannelData(id, {0x41, 0x42});
    const size_t after = wire.size();
    std::printf("reported_success=%d wire_delta=%zu pending=%zu\n",
                reported ? 1 : 0, after - before, client.pending_channels());
    // Current behavior is the red result: true despite zero accepted chunks.
    return (reported && after == before) ? 1 : 0;
}
