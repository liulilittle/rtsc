// RemoteFX RLGR1 entropy codec ([MS-RDPRFX] 3.1.8.1.7).
//
// RLGR switches between a Run-Length mode (k != 0) and a Golomb-Rice mode
// (k == 0). The bitstream is read most-significant bit first. The encoder is
// provided to build test vectors; the decoder follows the spec pseudocode.

#include "rtsc/proto/rfx.h"

namespace rtsc::proto {

namespace {

// [MS-RDPRFX] 3.1.8.1.7.3 constants.
constexpr uint32_t kKpMax = 80;
constexpr uint32_t kLsgR = 3;
constexpr uint32_t kUpGr = 4;  // raise kp after a zero run in RL mode
constexpr uint32_t kDnGr = 6;  // lower kp after a nonzero symbol in RL mode
constexpr uint32_t kUqGr = 3;  // raise kp after a zero symbol in GR mode
constexpr uint32_t kDqGr = 3;  // lower kp after a nonzero symbol in GR mode

uint32_t UpdateParam(uint32_t param, int32_t delta) {
    int32_t v = static_cast<int32_t>(param) + delta;
    if (v > static_cast<int32_t>(kKpMax)) v = static_cast<int32_t>(kKpMax);
    if (v < 0) v = 0;
    return static_cast<uint32_t>(v);
}

// MSB-first bit reader over a byte span.
class BitReader {
public:
    BitReader(const uint8_t* data, size_t size)
        : data_(data), size_(size), pos_(0) {}

    bool empty() const { return pos_ >= size_ * 8; }
    size_t bits_left() const { return size_ * 8 - pos_; }

    bool GetBits(uint32_t n, uint32_t& out) {
        if (n == 0) {
            out = 0;
            return true;
        }
        if (n > 32 || n > bits_left()) return false;
        uint32_t v = 0;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t bit = pos_ + i;
            const uint32_t b = (data_[bit / 8] >> (7 - (bit % 8))) & 1u;
            v = (v << 1) | b;
        }
        pos_ += n;
        out = v;
        return true;
    }

private:
    const uint8_t* data_;
    size_t size_;
    size_t pos_;
};

// MSB-first bit writer.
class BitWriter {
public:
    void PutBits(uint32_t n, uint32_t v) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t b = (v >> (n - 1 - i)) & 1u;
            if (bit_pos_ % 8 == 0) buf_.push_back(0);
            if (b != 0) {
                buf_.back() |= static_cast<uint8_t>(1u << (7 - (bit_pos_ % 8)));
            }
            ++bit_pos_;
        }
    }

    void PutBit(uint32_t b) { PutBits(1, b); }

    const std::vector<uint8_t>& data() const { return buf_; }

private:
    std::vector<uint8_t> buf_;
    size_t bit_pos_ = 0;
};

uint32_t GetMinBits(uint32_t val) {
    uint32_t n = 0;
    while (val != 0) {
        val >>= 1;
        ++n;
    }
    return n;
}

// Converts (2 * magnitude - sign) back to the signed coefficient.
int16_t GetIntFrom2MagSign(uint32_t two_ms) {
    if ((two_ms & 1u) != 0) {
        return -static_cast<int16_t>((two_ms + 1) >> 1);
    }
    return static_cast<int16_t>(two_ms >> 1);
}

uint32_t Get2MagSign(int16_t v) {
    if (v >= 0) return static_cast<uint32_t>(v) * 2;
    return static_cast<uint32_t>(-static_cast<int32_t>(v)) * 2 - 1;
}

}  // namespace

Status RfxRlgr1Decode(const uint8_t* data, size_t size, size_t count,
                      std::vector<int16_t>& out) {
    out.clear();
    out.reserve(count);
    if (data == nullptr) return Status::NeedMoreData;

    BitReader bits(data, size);
    uint32_t k = 1;
    uint32_t kp = k << kLsgR;
    uint32_t kr = 1;
    uint32_t krp = kr << kLsgR;

    while (out.size() < count) {
        if (k != 0) {
            // Run-Length mode.
            while (true) {
                uint32_t b = 0;
                if (!bits.GetBits(1, b)) return Status::NeedMoreData;
                if (b != 0) break;
                const uint32_t run = 1u << k;
                for (uint32_t i = 0; i < run && out.size() < count; ++i) {
                    out.push_back(0);
                }
                kp = UpdateParam(kp, static_cast<int32_t>(kUpGr));
                k = kp >> kLsgR;
            }
            uint32_t run = 0;
            if (!bits.GetBits(k, run)) return Status::NeedMoreData;
            for (uint32_t i = 0; i < run && out.size() < count; ++i) {
                out.push_back(0);
            }
            if (out.size() >= count) break;
            uint32_t sign = 0;
            if (!bits.GetBits(1, sign)) return Status::NeedMoreData;
            // GR code for magnitude - 1.
            uint32_t vk = 0;
            while (true) {
                uint32_t b = 0;
                if (!bits.GetBits(1, b)) return Status::NeedMoreData;
                if (b == 0) break;
                ++vk;
            }
            uint32_t mag = 0;
            if (!bits.GetBits(kr, mag)) return Status::NeedMoreData;
            mag |= vk << kr;
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            kp = UpdateParam(kp, -static_cast<int32_t>(kDnGr));
            k = kp >> kLsgR;
            const int32_t value = static_cast<int32_t>(mag) + 1;
            if (value > 32767) return Status::InvalidField;
            out.push_back(sign != 0 ? static_cast<int16_t>(-value)
                                    : static_cast<int16_t>(value));
        } else {
            // Golomb-Rice mode (RLGR1).
            uint32_t vk = 0;
            while (true) {
                uint32_t b = 0;
                if (!bits.GetBits(1, b)) return Status::NeedMoreData;
                if (b == 0) break;
                ++vk;
            }
            uint32_t mag = 0;
            if (!bits.GetBits(kr, mag)) return Status::NeedMoreData;
            mag |= vk << kr;
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            if (mag == 0) {
                kp = UpdateParam(kp, static_cast<int32_t>(kUqGr));
                k = kp >> kLsgR;
                out.push_back(0);
            } else {
                kp = UpdateParam(kp, -static_cast<int32_t>(kDqGr));
                k = kp >> kLsgR;
                // GetIntFrom2MagSign maps an even mag to +mag/2 and an odd one
                // to -(mag+1)/2, so 65535 (-> -32768) is the largest code that
                // still fits int16_t. The Golomb-Rice code itself is unbounded
                // (vk counts continuation ones), and unlike the RL branch above
                // nothing else bounds it: a peer could inject a coefficient that
                // was never encoded.
                if (mag > 65535) return Status::InvalidField;
                out.push_back(GetIntFrom2MagSign(mag));
            }
        }
    }
    return Status::Ok;
}

void RfxRlgr1Encode(const std::vector<int16_t>& in, std::vector<uint8_t>& out) {
    BitWriter bits;
    uint32_t k = 1;
    uint32_t kp = k << kLsgR;
    uint32_t kr = 1;
    uint32_t krp = kr << kLsgR;

    size_t i = 0;
    while (i < in.size()) {
        if (k != 0) {
            // Run-Length mode: accumulate the zero run first.
            uint32_t num_zeroes = 0;
            while (i < in.size() && in[i] == 0) {
                ++num_zeroes;
                ++i;
            }
            uint32_t runmax = 1u << k;
            while (num_zeroes >= runmax) {
                bits.PutBit(0);
                num_zeroes -= runmax;
                kp = UpdateParam(kp, static_cast<int32_t>(kUpGr));
                k = kp >> kLsgR;
                runmax = 1u << k;
            }
            bits.PutBit(1);
            bits.PutBits(k, num_zeroes);
            if (i >= in.size()) break;
            const int16_t input = in[i];
            ++i;
            bits.PutBit(input < 0 ? 1u : 0u);
            // The magnitude minus one is GR-coded.
            const uint32_t mag = static_cast<uint32_t>(
                input < 0 ? -static_cast<int32_t>(input)
                          : static_cast<int32_t>(input));
            uint32_t val = mag - 1;
            const uint32_t vk = val >> kr;
            for (uint32_t j = 0; j < vk; ++j) bits.PutBit(1);
            bits.PutBit(0);
            if (kr != 0) bits.PutBits(kr, val & ((1u << kr) - 1));
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            kp = UpdateParam(kp, -static_cast<int32_t>(kDnGr));
            k = kp >> kLsgR;
        } else {
            // Golomb-Rice mode (RLGR1).
            const int16_t input = in[i];
            ++i;
            uint32_t val = Get2MagSign(input);
            const uint32_t vk = val >> kr;
            for (uint32_t j = 0; j < vk; ++j) bits.PutBit(1);
            bits.PutBit(0);
            if (kr != 0) bits.PutBits(kr, val & ((1u << kr) - 1));
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            if (val == 0) {
                kp = UpdateParam(kp, static_cast<int32_t>(kUqGr));
            } else {
                kp = UpdateParam(kp, -static_cast<int32_t>(kDqGr));
            }
            k = kp >> kLsgR;
        }
    }
    out = bits.data();
}

Status RfxRlgr3Decode(const uint8_t* data, size_t size, size_t count,
                      std::vector<int16_t>& out) {
    out.clear();
    out.reserve(count);
    if (data == nullptr) return Status::NeedMoreData;

    BitReader bits(data, size);
    uint32_t k = 1;
    uint32_t kp = k << kLsgR;
    uint32_t kr = 1;
    uint32_t krp = kr << kLsgR;

    while (out.size() < count) {
        if (k != 0) {
            // Run-Length mode (identical to RLGR1).
            while (true) {
                uint32_t b = 0;
                if (!bits.GetBits(1, b)) return Status::NeedMoreData;
                if (b != 0) break;
                const uint32_t run = 1u << k;
                for (uint32_t i = 0; i < run && out.size() < count; ++i) {
                    out.push_back(0);
                }
                kp = UpdateParam(kp, static_cast<int32_t>(kUpGr));
                k = kp >> kLsgR;
            }
            uint32_t run = 0;
            if (!bits.GetBits(k, run)) return Status::NeedMoreData;
            for (uint32_t i = 0; i < run && out.size() < count; ++i) {
                out.push_back(0);
            }
            if (out.size() >= count) break;
            uint32_t sign = 0;
            if (!bits.GetBits(1, sign)) return Status::NeedMoreData;
            uint32_t vk = 0;
            while (true) {
                uint32_t b = 0;
                if (!bits.GetBits(1, b)) return Status::NeedMoreData;
                if (b == 0) break;
                ++vk;
            }
            uint32_t mag = 0;
            if (!bits.GetBits(kr, mag)) return Status::NeedMoreData;
            mag |= vk << kr;
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            kp = UpdateParam(kp, -static_cast<int32_t>(kDnGr));
            k = kp >> kLsgR;
            const int32_t value = static_cast<int32_t>(mag) + 1;
            if (value > 32767) return Status::InvalidField;
            out.push_back(sign != 0 ? static_cast<int16_t>(-value)
                                    : static_cast<int16_t>(value));
        } else {
            // Golomb-Rice mode (RLGR3): decode the sum of two 2*mag-sign
            // values, then split it with the binary part.
            uint32_t vk = 0;
            while (true) {
                uint32_t b = 0;
                if (!bits.GetBits(1, b)) return Status::NeedMoreData;
                if (b == 0) break;
                ++vk;
            }
            uint32_t sum = 0;
            if (!bits.GetBits(kr, sum)) return Status::NeedMoreData;
            sum |= vk << kr;
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            const uint32_t n_idx = GetMinBits(sum);
            uint32_t val1 = 0;
            if (!bits.GetBits(n_idx, val1)) return Status::NeedMoreData;
            const uint32_t val2 = sum - val1;
            if (val1 != 0 && val2 != 0) {
                kp = UpdateParam(kp, -static_cast<int32_t>(2 * kDqGr));
            } else if (val1 == 0 && val2 == 0) {
                kp = UpdateParam(kp, static_cast<int32_t>(2 * kUqGr));
            }
            k = kp >> kLsgR;
            // Both halves go through GetIntFrom2MagSign, so they carry the same
            // int16_t limit as the RLGR1 Golomb-Rice branch.
            if (val1 > 65535 || val2 > 65535) return Status::InvalidField;
            if (out.size() < count) out.push_back(GetIntFrom2MagSign(val1));
            if (out.size() < count) out.push_back(GetIntFrom2MagSign(val2));
        }
    }
    return Status::Ok;
}

void RfxRlgr3Encode(const std::vector<int16_t>& in, std::vector<uint8_t>& out) {
    BitWriter bits;
    uint32_t k = 1;
    uint32_t kp = k << kLsgR;
    uint32_t kr = 1;
    uint32_t krp = kr << kLsgR;

    size_t i = 0;
    while (i < in.size()) {
        if (k != 0) {
            // Run-Length mode (identical to RLGR1).
            uint32_t num_zeroes = 0;
            while (i < in.size() && in[i] == 0) {
                ++num_zeroes;
                ++i;
            }
            uint32_t runmax = 1u << k;
            while (num_zeroes >= runmax) {
                bits.PutBit(0);
                num_zeroes -= runmax;
                kp = UpdateParam(kp, static_cast<int32_t>(kUpGr));
                k = kp >> kLsgR;
                runmax = 1u << k;
            }
            bits.PutBit(1);
            bits.PutBits(k, num_zeroes);
            if (i >= in.size()) break;
            const int16_t input = in[i];
            ++i;
            bits.PutBit(input < 0 ? 1u : 0u);
            const uint32_t mag = static_cast<uint32_t>(
                input < 0 ? -static_cast<int32_t>(input)
                          : static_cast<int32_t>(input));
            uint32_t val = mag - 1;
            const uint32_t vk = val >> kr;
            for (uint32_t j = 0; j < vk; ++j) bits.PutBit(1);
            bits.PutBit(0);
            if (kr != 0) bits.PutBits(kr, val & ((1u << kr) - 1));
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            kp = UpdateParam(kp, -static_cast<int32_t>(kDnGr));
            k = kp >> kLsgR;
        } else {
            // Golomb-Rice mode (RLGR3): encode the sum of two 2*mag-sign
            // values, then emit the first value in GetMinBits(sum) bits.
            const int16_t first = in[i];
            ++i;
            const int16_t second = (i < in.size()) ? in[i] : static_cast<int16_t>(0);
            if (i < in.size()) ++i;
            const uint32_t two_ms1 = Get2MagSign(first);
            const uint32_t two_ms2 = Get2MagSign(second);
            const uint32_t sum = two_ms1 + two_ms2;
            const uint32_t vk = sum >> kr;
            for (uint32_t j = 0; j < vk; ++j) bits.PutBit(1);
            bits.PutBit(0);
            if (kr != 0) bits.PutBits(kr, sum & ((1u << kr) - 1));
            if (vk == 0) {
                krp = UpdateParam(krp, -2);
                kr = krp >> kLsgR;
            } else if (vk != 1) {
                krp = UpdateParam(krp, static_cast<int32_t>(vk));
                kr = krp >> kLsgR;
            }
            const uint32_t n_idx = GetMinBits(sum);
            if (n_idx != 0) bits.PutBits(n_idx, two_ms1);
            if (two_ms1 != 0 && two_ms2 != 0) {
                kp = UpdateParam(kp, -static_cast<int32_t>(2 * kDqGr));
            } else if (two_ms1 == 0 && two_ms2 == 0) {
                kp = UpdateParam(kp, static_cast<int32_t>(2 * kUqGr));
            }
            k = kp >> kLsgR;
        }
    }
    out = bits.data();
}

}  // namespace rtsc::proto
