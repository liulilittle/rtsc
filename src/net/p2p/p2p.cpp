#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>

#include "rtsc/net/p2p/session.h"
#include "rtsc/net/p2p/stun.h"
#include "rtsc/net/p2p/stun_client.h"
#include "rtsc/net/p2p/udp_wrapper.h"

namespace rtsc::p2p {
namespace {

uint16_t ReadU16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

void WriteU16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v);
}

uint32_t ReadU32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void WriteU32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

void XorAddressBytes(uint8_t* out, const uint8_t* in, size_t n,
                     const std::array<uint8_t, 12>& txid) {
    const uint8_t key[16] = {
        static_cast<uint8_t>(kStunMagicCookie >> 24),
        static_cast<uint8_t>(kStunMagicCookie >> 16),
        static_cast<uint8_t>(kStunMagicCookie >> 8),
        static_cast<uint8_t>(kStunMagicCookie),
        txid[0], txid[1], txid[2], txid[3], txid[4], txid[5],
        txid[6], txid[7], txid[8], txid[9], txid[10], txid[11],
    };
    for (size_t i = 0; i < n; ++i) out[i] = in[i] ^ key[i];
}

bool ParseAddress(const uint8_t* p, size_t avail, bool is_xor,
                  const std::array<uint8_t, 12>& txid, StunEndpoint& out) {
    if (avail < 4) return false;
    const uint8_t family = p[1];
    const size_t addr_len = (family == 0x01) ? 4 : (family == 0x02) ? 16 : 0;
    if (addr_len == 0 || avail < 4 + addr_len) return false;
    uint16_t port = ReadU16(p + 2);
    uint8_t addr[16]{};
    if (is_xor) {
        port ^= static_cast<uint16_t>(kStunMagicCookie >> 16);
        XorAddressBytes(addr, p + 4, addr_len, txid);
    } else {
        std::memcpy(addr, p + 4, addr_len);
    }
    out.port = port;
    out.is_ipv6 = (family == 0x02);
    out.address_size = addr_len;
    std::memcpy(out.address_bytes.data(), addr, addr_len);
    return true;
}

std::vector<uint8_t> EncodeAddress(const StunEndpoint& ep, bool is_xor,
                                   const std::array<uint8_t, 12>& txid) {
    const size_t addr_len = ep.is_ipv6 ? 16 : 4;
    std::vector<uint8_t> v(4 + addr_len, 0);
    v[0] = 0;
    v[1] = ep.is_ipv6 ? 0x02 : 0x01;
    uint16_t port = ep.port;
    if (is_xor) port ^= static_cast<uint16_t>(kStunMagicCookie >> 16);
    WriteU16(v.data() + 2, port);
    if (is_xor) {
        XorAddressBytes(v.data() + 4, ep.address_bytes.data(), addr_len, txid);
    } else {
        std::memcpy(v.data() + 4, ep.address_bytes.data(), addr_len);
    }
    return v;
}

}  // namespace

std::string StunEndpoint::address_string() const {
    if (is_ipv6) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x",
                      address_bytes[0], address_bytes[1], address_bytes[2],
                      address_bytes[3], address_bytes[4], address_bytes[5],
                      address_bytes[6], address_bytes[7], address_bytes[8],
                      address_bytes[9], address_bytes[10], address_bytes[11],
                      address_bytes[12], address_bytes[13], address_bytes[14],
                      address_bytes[15]);
        return buf;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", address_bytes[0],
                  address_bytes[1], address_bytes[2], address_bytes[3]);
    return buf;
}

bool EndpointsEqual(const StunEndpoint& a, const StunEndpoint& b) {
    if (a.port != b.port || a.is_ipv6 != b.is_ipv6 ||
        a.address_size != b.address_size)
        return false;
    return std::memcmp(a.address_bytes.data(), b.address_bytes.data(),
                       a.address_size) == 0;
}

StunMessage StunMessage::MakeBindingRequest(
    const std::array<uint8_t, 12>& txid) {
    StunMessage m;
    m.type_ = StunMessageType::kBindingRequest;
    m.txid_ = txid;
    return m;
}

bool StunMessage::Serialize(std::vector<uint8_t>& out) const {
    size_t total = kStunHeaderSize;
    for (const auto& a : attributes_) {
        const size_t padded = (a.value.size() + 3) & ~static_cast<size_t>(3);
        if (padded > 0xFFFF) return false;
        total += 4 + padded;
    }
    out.clear();
    out.resize(total, 0);
    WriteU16(out.data(), static_cast<uint16_t>(type_));
    WriteU16(out.data() + 2,
             static_cast<uint16_t>(total - kStunHeaderSize));
    WriteU32(out.data() + 4, kStunMagicCookie);
    std::memcpy(out.data() + 8, txid_.data(), 12);
    size_t off = kStunHeaderSize;
    for (const auto& a : attributes_) {
        WriteU16(out.data() + off, a.type);
        WriteU16(out.data() + off + 2,
                 static_cast<uint16_t>(a.value.size()));
        std::memcpy(out.data() + off + 4, a.value.data(), a.value.size());
        off += 4 + ((a.value.size() + 3) & ~static_cast<size_t>(3));
    }
    return true;
}

bool StunMessage::Parse(const uint8_t* data, size_t size) {
    if (data == nullptr || size < kStunHeaderSize) return false;
    const uint16_t msg_type = ReadU16(data);
    const uint16_t msg_len = ReadU16(data + 2);
    if ((msg_len & 3) != 0) return false;
    if (static_cast<size_t>(msg_len) > size - kStunHeaderSize) return false;
    if (ReadU32(data + 4) != kStunMagicCookie) return false;
    type_ = static_cast<StunMessageType>(msg_type);
    std::memcpy(txid_.data(), data + 8, 12);
    attributes_.clear();
    size_t off = kStunHeaderSize;
    const size_t end = kStunHeaderSize + msg_len;
    while (off < end) {
        if (end - off < 4) return false;
        const uint16_t attr_type = ReadU16(data + off);
        const uint16_t attr_len = ReadU16(data + off + 2);
        if (static_cast<size_t>(attr_len) > end - off - 4) return false;
        const size_t padded = (static_cast<size_t>(attr_len) + 3) & ~static_cast<size_t>(3);
        if (padded > end - off - 4) return false;
        StunAttribute attr;
        attr.type = attr_type;
        attr.value.assign(data + off + 4, data + off + 4 + attr_len);
        attributes_.push_back(std::move(attr));
        off += 4 + padded;
    }
    return true;
}

void StunMessage::AddXorMappedAddress(const StunEndpoint& ep) {
    StunAttribute a;
    a.type = kStunAttrXorMappedAddress;
    a.value = EncodeAddress(ep, true, txid_);
    attributes_.push_back(std::move(a));
}

void StunMessage::AddMappedAddress(const StunEndpoint& ep) {
    StunAttribute a;
    a.type = kStunAttrMappedAddress;
    a.value = EncodeAddress(ep, false, txid_);
    attributes_.push_back(std::move(a));
}

bool StunMessage::GetXorMappedAddress(StunEndpoint& out) const {
    for (const auto& a : attributes_) {
        if (a.type != kStunAttrXorMappedAddress) continue;
        return ParseAddress(a.value.data(), a.value.size(), true, txid_, out);
    }
    return false;
}

bool StunMessage::GetMappedAddress(StunEndpoint& out) const {
    for (const auto& a : attributes_) {
        if (a.type != kStunAttrMappedAddress) continue;
        return ParseAddress(a.value.data(), a.value.size(), false, txid_, out);
    }
    return false;
}

std::array<uint8_t, 12> GenerateTransactionId() {
    static std::atomic<uint64_t> counter{0};
    std::array<uint8_t, 12> id{};
    const uint64_t c = counter.fetch_add(1, std::memory_order_relaxed);
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    for (size_t i = 0; i < 8; ++i) id[i] = static_cast<uint8_t>((now + c) >> (8 * i));
    std::mt19937_64 rng(now ^ (c * 0x9E3779B97F4A7C15ull));
    for (size_t i = 8; i < 12; ++i) id[i] = static_cast<uint8_t>(rng() & 0xFF);
    return id;
}

const char* NatTypeName(NatType t) {
    switch (t) {
        case NatType::kUnknown: return "unknown";
        case NatType::kBlocked: return "blocked";
        case NatType::kOpen: return "open";
        case NatType::kEndpointIndependent: return "endpoint-independent";
        case NatType::kAddressDependent: return "address-dependent";
        case NatType::kAddressAndPortDependent: return "address-and-port-dependent";
        case NatType::kSymmetric: return "symmetric";
    }
    return "unknown";
}

NatType ClassifyNat(const NatProbes& probes) {
    if (!probes.primary.responded) return NatType::kBlocked;
    if (!probes.repeat.responded) return NatType::kUnknown;

    const bool same_map =
        EndpointsEqual(probes.primary.mapped, probes.repeat.mapped);
    if (!probes.same_ip_diff_port.responded &&
        !probes.diff_ip_same_port.responded) {
        return same_map ? NatType::kEndpointIndependent : NatType::kSymmetric;
    }
    if (!probes.same_ip_diff_port.responded ||
        !probes.diff_ip_same_port.responded)
        return NatType::kUnknown;

    const bool port_change_stable = EndpointsEqual(
        probes.primary.mapped, probes.same_ip_diff_port.mapped);
    const bool ip_change_stable = EndpointsEqual(
        probes.primary.mapped, probes.diff_ip_same_port.mapped);

    if (port_change_stable && ip_change_stable)
        return NatType::kEndpointIndependent;
    if (port_change_stable && !ip_change_stable)
        return NatType::kAddressDependent;
    if (!port_change_stable && ip_change_stable)
        return NatType::kAddressAndPortDependent;
    return NatType::kSymmetric;
}

const char* SessionStateName(SessionState s) {
    switch (s) {
        case SessionState::kIdle: return "Idle";
        case SessionState::kGathering: return "Gathering";
        case SessionState::kSignaling: return "Signaling";
        case SessionState::kPunching: return "Punching";
        case SessionState::kConnected: return "Connected";
        case SessionState::kFailed: return "Failed";
    }
    return "unknown";
}

const char* SessionEventName(SessionEvent e) {
    switch (e) {
        case SessionEvent::kStart: return "Start";
        case SessionEvent::kGatheringComplete: return "GatheringComplete";
        case SessionEvent::kSignalingComplete: return "SignalingComplete";
        case SessionEvent::kPunchSucceeded: return "PunchSucceeded";
        case SessionEvent::kPunchFailed: return "PunchFailed";
        case SessionEvent::kTimeout: return "Timeout";
        case SessionEvent::kCancelled: return "Cancelled";
        case SessionEvent::kError: return "Error";
        case SessionEvent::kReset: return "Reset";
    }
    return "unknown";
}

void P2PSession::Record(SessionState next, SessionEvent event,
                        const char* reason) {
    previous_state_ = state_;
    state_ = next;
    last_event_ = event;
    reason_ = reason != nullptr ? reason : "";
    ++transition_count_;
    history_.push_back(next);
}

bool P2PSession::CanTransition(SessionEvent event) const {
    switch (state_) {
        case SessionState::kIdle:
            return event == SessionEvent::kStart ||
                   event == SessionEvent::kError ||
                   event == SessionEvent::kReset;
        case SessionState::kGathering:
            return event == SessionEvent::kGatheringComplete ||
                   event == SessionEvent::kTimeout ||
                   event == SessionEvent::kCancelled ||
                   event == SessionEvent::kError ||
                   event == SessionEvent::kReset;
        case SessionState::kSignaling:
            return event == SessionEvent::kSignalingComplete ||
                   event == SessionEvent::kTimeout ||
                   event == SessionEvent::kCancelled ||
                   event == SessionEvent::kError ||
                   event == SessionEvent::kReset;
        case SessionState::kPunching:
            return event == SessionEvent::kPunchSucceeded ||
                   event == SessionEvent::kPunchFailed ||
                   event == SessionEvent::kTimeout ||
                   event == SessionEvent::kCancelled ||
                   event == SessionEvent::kError ||
                   event == SessionEvent::kReset;
        case SessionState::kConnected:
        case SessionState::kFailed:
            return event == SessionEvent::kReset;
    }
    return false;
}

bool P2PSession::Transition(SessionEvent event, const char* reason) {
    if (!CanTransition(event)) return false;
    switch (state_) {
        case SessionState::kIdle:
            if (event == SessionEvent::kStart)
                Record(SessionState::kGathering, event, reason);
            else if (event == SessionEvent::kError)
                Record(SessionState::kFailed, event, reason);
            else
                Reset();
            return true;
        case SessionState::kGathering:
            if (event == SessionEvent::kGatheringComplete)
                Record(SessionState::kSignaling, event, reason);
            else if (event == SessionEvent::kError ||
                     event == SessionEvent::kTimeout ||
                     event == SessionEvent::kCancelled)
                Record(SessionState::kFailed, event, reason);
            else
                Reset();
            return true;
        case SessionState::kSignaling:
            if (event == SessionEvent::kSignalingComplete)
                Record(SessionState::kPunching, event, reason);
            else if (event == SessionEvent::kError ||
                     event == SessionEvent::kTimeout ||
                     event == SessionEvent::kCancelled)
                Record(SessionState::kFailed, event, reason);
            else
                Reset();
            return true;
        case SessionState::kPunching:
            if (event == SessionEvent::kPunchSucceeded)
                Record(SessionState::kConnected, event, reason);
            else if (event == SessionEvent::kPunchFailed ||
                     event == SessionEvent::kError ||
                     event == SessionEvent::kTimeout ||
                     event == SessionEvent::kCancelled)
                Record(SessionState::kFailed, event, reason);
            else
                Reset();
            return true;
        case SessionState::kConnected:
        case SessionState::kFailed:
            Reset();
            return true;
    }
    return false;
}

void P2PSession::Reset() {
    previous_state_ = state_;
    state_ = SessionState::kIdle;
    last_event_ = SessionEvent::kReset;
    reason_.clear();
    ++transition_count_;
    history_.push_back(SessionState::kIdle);
}

const char* StunClientResultName(StunClientResult r) {
    switch (r) {
        case StunClientResult::kOk: return "ok";
        case StunClientResult::kSendFailed: return "send-failed";
        case StunClientResult::kTimeout: return "timeout";
        case StunClientResult::kMalformedResponse: return "malformed-response";
        case StunClientResult::kWrongTransactionId: return "wrong-transaction-id";
        case StunClientResult::kWrongMessageType: return "wrong-message-type";
    }
    return "unknown";
}

StunClient::StunClient(StunSendFn send, StunRecvFn recv,
                       const StunClientConfig& config)
    : send_(std::move(send)), recv_(std::move(recv)), config_(config) {}

StunClientResult StunClient::BindingRequest(StunEndpoint& mapped) {
    last_txid_ = GenerateTransactionId();
    StunMessage req = StunMessage::MakeBindingRequest(last_txid_);
    if (!req.Serialize(last_request_)) return StunClientResult::kSendFailed;
    if (!send_ || !send_(last_request_.data(), last_request_.size()))
        return StunClientResult::kSendFailed;

    recv_attempts_ = 0;
    for (size_t i = 0; i < config_.max_recv_attempts; ++i) {
        uint8_t buf[1500];
        int n = recv_ ? recv_(buf, sizeof(buf)) : 0;
        if (n <= 0) continue;
        ++recv_attempts_;
        StunMessage resp;
        if (!resp.Parse(buf, static_cast<size_t>(n)))
            return StunClientResult::kMalformedResponse;
        if (resp.transaction_id() != last_txid_)
            return StunClientResult::kWrongTransactionId;
        if (resp.type() != StunMessageType::kBindingSuccessResponse)
            return StunClientResult::kWrongMessageType;
        if (!resp.GetXorMappedAddress(mapped) &&
            !resp.GetMappedAddress(mapped))
            return StunClientResult::kMalformedResponse;
        return StunClientResult::kOk;
    }
    return StunClientResult::kTimeout;
}

std::string UdpEndpoint::str() const {
    return host + ":" + std::to_string(port);
}

bool UdpEndpointEqual(const UdpEndpoint& a, const UdpEndpoint& b) {
    return a.port == b.port && a.host == b.host;
}

}  // namespace rtsc::p2p
