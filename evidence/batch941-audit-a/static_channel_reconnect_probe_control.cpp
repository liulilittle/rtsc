// Control for the static-channel reconnect red probe. It explicitly performs
// the missing re-registration against the changed id; the same delivery check
// must then be green.
#include <cstdio>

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
    driver.SeedStaticChannelsForTest({2004, 2005, 2006});
    driver.SetChannelHandler(2004, [&](const uint8_t*, size_t) { ++delivered; });
    driver.DeliverChannelPduForTest(2004, {0x01});
    std::printf("new_id=%u delivered=%u\n", 2004u, delivered);
    return delivered == 1 ? 0 : 1;
}
