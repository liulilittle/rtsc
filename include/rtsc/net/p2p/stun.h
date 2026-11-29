#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rtsc::p2p {

inline constexpr uint32_t kStunMagicCookie = 0x2112A442u;
inline constexpr size_t kStunHeaderSize = 20;
inline constexpr uint16_t kStunAttrMappedAddress = 0x0001;
inline constexpr uint16_t kStunAttrXorMappedAddress = 0x0020;

enum class StunMessageType : uint16_t {
    kBindingRequest = 0x0001,
    kBindingSuccessResponse = 0x0101,
    kBindingErrorResponse = 0x0111,
};

struct StunEndpoint {
    uint16_t port = 0;
    bool is_ipv6 = false;
    std::array<uint8_t, 16> address_bytes{};
    size_t address_size = 4;

    std::string address_string() const;
};

bool EndpointsEqual(const StunEndpoint& a, const StunEndpoint& b);

struct StunAttribute {
    uint16_t type = 0;
    std::vector<uint8_t> value;
};

class StunMessage {
  public:
    StunMessage() = default;

    static StunMessage MakeBindingRequest(const std::array<uint8_t, 12>& txid);

    bool Serialize(std::vector<uint8_t>& out) const;
    bool Parse(const uint8_t* data, size_t size);

    StunMessageType type() const { return type_; }
    const std::array<uint8_t, 12>& transaction_id() const { return txid_; }
    const std::vector<StunAttribute>& attributes() const { return attributes_; }

    void set_type(StunMessageType t) { type_ = t; }
    void set_transaction_id(const std::array<uint8_t, 12>& id) { txid_ = id; }
    void AddXorMappedAddress(const StunEndpoint& ep);
    void AddMappedAddress(const StunEndpoint& ep);

    bool GetXorMappedAddress(StunEndpoint& out) const;
    bool GetMappedAddress(StunEndpoint& out) const;

  private:
    StunMessageType type_ = StunMessageType::kBindingRequest;
    std::array<uint8_t, 12> txid_{};
    std::vector<StunAttribute> attributes_;
};

std::array<uint8_t, 12> GenerateTransactionId();

enum class NatType {
    kUnknown,
    kBlocked,
    kOpen,
    kEndpointIndependent,
    kAddressDependent,
    kAddressAndPortDependent,
    kSymmetric,
};

const char* NatTypeName(NatType t);

struct StunProbeResult {
    bool responded = false;
    StunEndpoint local;
    StunEndpoint server;
    StunEndpoint mapped;
};

struct NatProbes {
    StunProbeResult primary;
    StunProbeResult same_ip_diff_port;
    StunProbeResult diff_ip_same_port;
    StunProbeResult repeat;
};

NatType ClassifyNat(const NatProbes& probes);

}  // namespace rtsc::p2p
