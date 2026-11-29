#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "rtsc/net/p2p/stun.h"

namespace rtsc::p2p {

enum class StunClientResult {
    kOk,
    kSendFailed,
    kTimeout,
    kMalformedResponse,
    kWrongTransactionId,
    kWrongMessageType,
};

const char* StunClientResultName(StunClientResult r);

struct StunClientConfig {
    int timeout_ms = 1000;
    size_t max_recv_attempts = 8;
};

using StunSendFn = std::function<bool(const uint8_t*, size_t)>;
using StunRecvFn = std::function<int(uint8_t*, size_t)>;

class StunClient {
  public:
    StunClient(StunSendFn send, StunRecvFn recv,
               const StunClientConfig& config = {});

    StunClientResult BindingRequest(StunEndpoint& mapped);

    const std::array<uint8_t, 12>& last_transaction_id() const {
        return last_txid_;
    }
    const std::vector<uint8_t>& last_request() const { return last_request_; }
    size_t recv_attempts() const { return recv_attempts_; }

  private:
    StunSendFn send_;
    StunRecvFn recv_;
    StunClientConfig config_;
    std::array<uint8_t, 12> last_txid_{};
    std::vector<uint8_t> last_request_;
    size_t recv_attempts_ = 0;
};

}  // namespace rtsc::p2p
