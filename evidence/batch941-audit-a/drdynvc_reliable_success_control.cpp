// Control for drdynvc_reliable_failure_probe.cpp. A reliable sender that
// accepts the chunk yields a successful call and one accepted callback.
#include <cstdio>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/proto/channel.h"
#include "rtsc/proto/drdynvc.h"

namespace {
void Feed(rtsc::channel::DrdynvcClient& client,
          const std::vector<uint8_t>& pdu) {
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(pdu))
        client.OnChannelData(chunk.data(), chunk.size());
}
}

int main() {
    unsigned accepted = 0;
    rtsc::channel::DrdynvcClient client(nullptr, [](const std::vector<uint8_t>&) {});
    const uint32_t id = client.CreateChannel("probe");
    Feed(client, rtsc::proto::BuildDynvcPdu(
                    rtsc::proto::DynvcCmd::kCreate, 0, id, {0, 0, 0, 0}));
    client.SetReliableSendFn([&](const std::vector<uint8_t>&) {
        ++accepted;
        return true;
    });
    const bool reported = client.SendChannelData(id, {0x41, 0x42});
    std::printf("reported_success=%d accepted=%u\n", reported ? 1 : 0, accepted);
    return (reported && accepted == 1) ? 0 : 1;
}
