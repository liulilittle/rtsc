// Batch 941 audit validation artifact. Product sources are read-only here.
// Reproduces the stale static-channel handler map after ConnectionDriver's
// reconnect reset when a peer assigns a different channel-id array.
#include <cstdio>
#include <vector>

#include "rtsc/proto/rdp_neg.h"
#include "rtsc/security/connection_driver.h"

int main() {
    rtsc::proto::ConnectMachine::Config config;
    config.channel_names = {"rdpdr", "cliprdr", "rdpsnd"};
    config.requested_protocols = rtsc::proto::kProtocolRdp;
    rtsc::proto::ConnectMachine::Credentials credentials;
    rtsc::security::Config security;
    rtsc::security::ConnectionDriver driver(config, credentials, security);

    unsigned delivered = 0;
    driver.SeedStaticChannelsForTest({1004, 1005, 1006});
    driver.SetChannelHandler(1004, [&](const uint8_t*, size_t) { ++delivered; });
    driver.ResetForReconnect();
    // This models a second Server Network Data with a changed assignment.
    driver.SeedStaticChannelsForTest({2004, 2005, 2006});
    driver.DeliverChannelPduForTest(2004, {0x01});

    std::printf("new_id=%u delivered=%u\n", 2004u, delivered);
    // The current implementation fails closed at the new id but leaves the
    // handler bound to 1004. Exit 1 is the executable red result.
    return delivered == 0 ? 1 : 0;
}
