// RemoteFX Progressive stream parser ([MS-RDPEGFX] 2.2.4.2).
//
// The progressive codec is carried by RDPGFX_WIRE_TO_SURFACE_PDU_2 (codecId
// 0x0009). Its bitmapData is a sequence of 6-byte-header blocks. The block
// types overlap the classic RemoteFX ones, but the progressive stream uses a
// different blockLen convention and a different REGION layout, so it is
// parsed by a dedicated entry point.

#include "rtsc/proto/rfx_progressive.h"

namespace rtsc::proto {

namespace {

// Reads a 16-bit little-endian value from `data` at `pos` when `size` allows.
bool ReadU16(const uint8_t* data, size_t size, size_t pos, uint16_t& out) {
    if (pos + 2 > size) return false;
    out = static_cast<uint16_t>(data[pos] |
                                (static_cast<uint16_t>(data[pos + 1]) << 8));
    return true;
}

// Reads a 32-bit little-endian value from `data` at `pos` when `size` allows.
bool ReadU32(const uint8_t* data, size_t size, size_t pos, uint32_t& out) {
    if (pos + 4 > size) return false;
    out = static_cast<uint32_t>(data[pos]) |
          (static_cast<uint32_t>(data[pos + 1]) << 8) |
          (static_cast<uint32_t>(data[pos + 2]) << 16) |
          (static_cast<uint32_t>(data[pos + 3]) << 24);
    return true;
}

bool IsKnownBlockType(uint16_t raw_type) {
    switch (raw_type) {
        case 0xCCC0:
        case 0xCCC1:
        case 0xCCC2:
        case 0xCCC3:
        case 0xCCC4:
        case 0xCCC5:
        case 0xCCC6:
        case 0xCCC7:
            return true;
        default:
            return false;
    }
}

bool TypeOf(uint16_t raw_type, ProgressiveBlockType& out) {
    switch (raw_type) {
        case 0xCCC0: out = ProgressiveBlockType::kSync; return true;
        case 0xCCC1: out = ProgressiveBlockType::kFrameBegin; return true;
        case 0xCCC2: out = ProgressiveBlockType::kFrameEnd; return true;
        case 0xCCC3: out = ProgressiveBlockType::kContext; return true;
        case 0xCCC4: out = ProgressiveBlockType::kRegion; return true;
        case 0xCCC5: out = ProgressiveBlockType::kTileSimple; return true;
        case 0xCCC6: out = ProgressiveBlockType::kTileFirst; return true;
        case 0xCCC7: out = ProgressiveBlockType::kTileUpgrade; return true;
        default: return false;
    }
}

// Reads a little-endian u16 from a tile stream. `at` is advanced on success.
bool ReadTileU16(const uint8_t* data, size_t size, size_t& at, uint16_t& out) {
    if (at + 2 > size) return false;
    out = static_cast<uint16_t>(data[at] |
                                (static_cast<uint16_t>(data[at + 1]) << 8));
    at += 2;
    return true;
}

// Appends `len` bytes from `data` at `at` to `out`; returns false when short.
bool TakeBytes(const uint8_t* data, size_t size, size_t& at, size_t len,
               std::vector<uint8_t>& out) {
    if (at + len > size) return false;
    out.insert(out.end(), data + at, data + at + len);
    at += len;
    return true;
}

// Parses the tile blocks inside a RFX_PROGRESSIVE_REGION's tiles field.
// Returns false when a block header is truncated, a blockLen is below the
// 6-byte header or a block's payload overruns the tiles field.
bool DecodeTiles(const uint8_t* data, size_t size,
                 std::vector<ProgressiveTile>& out) {
    out.clear();
    size_t at = 0;
    while (at < size) {
        if (at + 6 > size) return false;
        const uint16_t raw_type = static_cast<uint16_t>(
            data[at] | (static_cast<uint16_t>(data[at + 1]) << 8));
        ProgressiveBlockType type = ProgressiveBlockType::kTileSimple;
        if (!TypeOf(raw_type, type)) return false;
        if (type != ProgressiveBlockType::kTileSimple &&
            type != ProgressiveBlockType::kTileFirst &&
            type != ProgressiveBlockType::kTileUpgrade) {
            return false;
        }
        const uint32_t length = static_cast<uint32_t>(data[at + 2]) |
                                (static_cast<uint32_t>(data[at + 3]) << 8) |
                                (static_cast<uint32_t>(data[at + 4]) << 16) |
                                (static_cast<uint32_t>(data[at + 5]) << 24);
        if (length < 6) return false;
        if (length > size - at) return false;
        const size_t end = at + length;
        size_t p = at + 6;

        ProgressiveTile tile;
        tile.type = type;
        tile.length = length;
        // quantIdxY/Cb/Cr (3) + xIdx(2) + yIdx(2).
        if (p + 7 > end) return false;
        tile.quant_idx_y = data[p];
        tile.quant_idx_cb = data[p + 1];
        tile.quant_idx_cr = data[p + 2];
        p += 3;
        if (!ReadTileU16(data, end, p, tile.x_idx) ||
            !ReadTileU16(data, end, p, tile.y_idx)) {
            return false;
        }
        if (type == ProgressiveBlockType::kTileSimple) {
            // flags(1) + YLen/CbLen/CrLen/tailLen (4 x u16).
            if (p + 9 > end) return false;
            tile.flags = data[p++];
            uint16_t y_len = 0;
            uint16_t cb_len = 0;
            uint16_t cr_len = 0;
            uint16_t tail_len = 0;
            if (!ReadTileU16(data, end, p, y_len) ||
                !ReadTileU16(data, end, p, cb_len) ||
                !ReadTileU16(data, end, p, cr_len) ||
                !ReadTileU16(data, end, p, tail_len)) {
                return false;
            }
            if (static_cast<size_t>(y_len) + cb_len + cr_len + tail_len >
                end - p) {
                return false;
            }
            if (!TakeBytes(data, end, p, y_len, tile.y_data) ||
                !TakeBytes(data, end, p, cb_len, tile.cb_data) ||
                !TakeBytes(data, end, p, cr_len, tile.cr_data) ||
                !TakeBytes(data, end, p, tail_len, tile.tail_data)) {
                return false;
            }
        } else if (type == ProgressiveBlockType::kTileFirst) {
            // TILE_FIRST: flags(1) + quality(1) + 4 x u16 lengths.
            if (p + 10 > end) return false;
            tile.flags = data[p++];
            tile.quality = data[p++];
            uint16_t y_len = 0;
            uint16_t cb_len = 0;
            uint16_t cr_len = 0;
            uint16_t tail_len = 0;
            if (!ReadTileU16(data, end, p, y_len) ||
                !ReadTileU16(data, end, p, cb_len) ||
                !ReadTileU16(data, end, p, cr_len) ||
                !ReadTileU16(data, end, p, tail_len)) {
                return false;
            }
            if (static_cast<size_t>(y_len) + cb_len + cr_len + tail_len >
                end - p) {
                return false;
            }
            if (!TakeBytes(data, end, p, y_len, tile.y_data) ||
                !TakeBytes(data, end, p, cb_len, tile.cb_data) ||
                !TakeBytes(data, end, p, cr_len, tile.cr_data) ||
                !TakeBytes(data, end, p, tail_len, tile.tail_data)) {
                return false;
            }
        } else {
            // TILE_UPGRADE: quality(1) + 6 x u16 lengths (SRL/raw per
            // component).
            if (p + 13 > end) return false;
            tile.quality = data[p++];
            uint16_t lens[6] = {0, 0, 0, 0, 0, 0};
            size_t total = 0;
            for (int i = 0; i < 6; ++i) {
                if (!ReadTileU16(data, end, p, lens[i])) return false;
                total += lens[i];
            }
            if (total > end - p) return false;
            if (!TakeBytes(data, end, p, lens[0], tile.y_srl_data) ||
                !TakeBytes(data, end, p, lens[1], tile.y_raw_data) ||
                !TakeBytes(data, end, p, lens[2], tile.cb_srl_data) ||
                !TakeBytes(data, end, p, lens[3], tile.cb_raw_data) ||
                !TakeBytes(data, end, p, lens[4], tile.cr_srl_data) ||
                !TakeBytes(data, end, p, lens[5], tile.cr_raw_data)) {
                return false;
            }
        }
        out.push_back(std::move(tile));
        at = end;
    }
    return true;
}

}  // namespace

Status DecodeRfxProgressive(const uint8_t* data, size_t size,
                            std::vector<ProgressiveBlock>& out) {
    out.clear();
    if (data == nullptr) return Status::NeedMoreData;

    size_t pos = 0;
    while (pos < size) {
        if (pos + 6 > size) return Status::NeedMoreData;
        const uint16_t raw_type = static_cast<uint16_t>(
            data[pos] | (static_cast<uint16_t>(data[pos + 1]) << 8));
        if (!IsKnownBlockType(raw_type)) return Status::InvalidField;
        ProgressiveBlockType type = ProgressiveBlockType::kSync;
        if (!TypeOf(raw_type, type)) return Status::InvalidField;
        const uint32_t length = static_cast<uint32_t>(data[pos + 2]) |
                                (static_cast<uint32_t>(data[pos + 3]) << 8) |
                                (static_cast<uint32_t>(data[pos + 4]) << 16) |
                                (static_cast<uint32_t>(data[pos + 5]) << 24);
        // blockLen includes the 6-byte header.
        if (length < 6) return Status::InvalidField;
        if (length > size - pos) return Status::NeedMoreData;

        ProgressiveBlock block;
        block.type = type;
        block.length = length;
        const size_t payload = pos + 6;
        const size_t payload_end = pos + length;

        switch (type) {
            case ProgressiveBlockType::kSync: {
                // magic(4) + version(2).
                if (payload + 6 > payload_end) return Status::InvalidField;
                uint32_t magic = 0;
                if (!ReadU32(data, size, payload, magic)) {
                    return Status::InvalidField;
                }
                if (magic != kRfxProgressiveMagic) {
                    return Status::InvalidField;
                }
                uint16_t version = 0;
                if (!ReadU16(data, size, payload + 4, version)) {
                    return Status::InvalidField;
                }
                if (version != kRfxProgressiveVersion10) {
                    return Status::InvalidField;
                }
                break;
            }
            case ProgressiveBlockType::kFrameBegin: {
                // frameIndex(4) + regionCount(2).
                if (payload + 6 > payload_end) return Status::InvalidField;
                if (!ReadU32(data, size, payload, block.frame_index)) {
                    return Status::InvalidField;
                }
                if (!ReadU16(data, size, payload + 4, block.num_regions)) {
                    return Status::InvalidField;
                }
                break;
            }
            case ProgressiveBlockType::kFrameEnd:
                break;
            case ProgressiveBlockType::kContext: {
                // ctxId(1) + tileSize(2) + flags(1).
                if (payload + 4 > payload_end) return Status::InvalidField;
                block.context_id = data[payload];
                if (!ReadU16(data, size, payload + 1, block.tile_size)) {
                    return Status::InvalidField;
                }
                if (block.tile_size != kRfxProgressiveTileSize) {
                    return Status::InvalidField;
                }
                block.flags = data[payload + 3];
                break;
            }
            case ProgressiveBlockType::kRegion: {
                // tileSize(1) + numRects(2) + numQuant(1) + numProgQuant(1) +
                // flags(1) + numTiles(2) + tileDataSize(4).
                if (payload + 12 > payload_end) return Status::InvalidField;
                const uint8_t tile_size = data[payload];
                if (tile_size != kRfxProgressiveTileSize) {
                    return Status::InvalidField;
                }
                block.tile_size = tile_size;
                if (!ReadU16(data, size, payload + 1, block.num_rects)) {
                    return Status::InvalidField;
                }
                if (block.num_rects == 0) return Status::InvalidField;
                block.num_quant = data[payload + 3];
                if (block.num_quant > 7) return Status::InvalidField;
                block.num_prog_quant = data[payload + 4];
                block.flags = data[payload + 5];
                if (!ReadU16(data, size, payload + 6, block.num_tiles)) {
                    return Status::InvalidField;
                }
                if (!ReadU32(data, size, payload + 8, block.tile_data_size)) {
                    return Status::InvalidField;
                }
                size_t at = payload + 12;
                // rects: numRects * 8 bytes.
                if (block.num_rects > (payload_end - at) / 8) {
                    return Status::InvalidField;
                }
                block.rects.resize(block.num_rects);
                for (uint16_t i = 0; i < block.num_rects; ++i) {
                    RfxProgressiveRect& r = block.rects[i];
                    if (!ReadU16(data, size, at, r.x) ||
                        !ReadU16(data, size, at + 2, r.y) ||
                        !ReadU16(data, size, at + 4, r.width) ||
                        !ReadU16(data, size, at + 6, r.height)) {
                        return Status::InvalidField;
                    }
                    at += 8;
                }
                // quantVals: numQuant * 5 bytes.
                if (static_cast<size_t>(block.num_quant) * 5 >
                    payload_end - at) {
                    return Status::InvalidField;
                }
                block.quant_data.assign(data + at,
                                        data + at +
                                            static_cast<size_t>(block.num_quant) *
                                                5);
                at += static_cast<size_t>(block.num_quant) * 5;
                // quantProgVals: numProgQuant * 16 bytes.
                if (static_cast<size_t>(block.num_prog_quant) * 16 >
                    payload_end - at) {
                    return Status::InvalidField;
                }
                block.prog_quant_data.assign(
                    data + at,
                    data + at + static_cast<size_t>(block.num_prog_quant) * 16);
                at += static_cast<size_t>(block.num_prog_quant) * 16;
                // tiles: tileDataSize bytes.
                if (block.tile_data_size > payload_end - at) {
                    return Status::InvalidField;
                }
                block.tile_data.assign(data + at,
                                       data + at + block.tile_data_size);
                // Parse the tile blocks carried by the tiles field.
                if (!DecodeTiles(block.tile_data.data(),
                                 block.tile_data.size(), block.tiles)) {
                    return Status::InvalidField;
                }
                break;
            }
            case ProgressiveBlockType::kTileSimple:
            case ProgressiveBlockType::kTileFirst:
            case ProgressiveBlockType::kTileUpgrade:
                // The tile payload is decoded by a later layer.
                break;
        }
        out.push_back(std::move(block));
        pos += length;
    }
    return Status::Ok;
}

RfxQuant RfxParseProgressiveQuant(const uint8_t* data, size_t size) {
    RfxQuant out;
    if (data == nullptr || size < 5) return out;
    // [MS-RDPEGFX] 2.2.4.2.1.5.2: progressive band order is
    // LL3, HL3, LH3, HH3, HL2, LH2, HH2, HL1, LH1, HH1.
    out.values[0] = static_cast<uint8_t>(data[0] & 0x0F);   // LL3
    out.values[2] = static_cast<uint8_t>(data[0] >> 4);     // HL3
    out.values[1] = static_cast<uint8_t>(data[1] & 0x0F);   // LH3
    out.values[3] = static_cast<uint8_t>(data[1] >> 4);     // HH3
    out.values[5] = static_cast<uint8_t>(data[2] & 0x0F);   // HL2
    out.values[4] = static_cast<uint8_t>(data[2] >> 4);     // LH2
    out.values[6] = static_cast<uint8_t>(data[3] & 0x0F);   // HH2
    out.values[8] = static_cast<uint8_t>(data[3] >> 4);     // HL1
    out.values[7] = static_cast<uint8_t>(data[4] & 0x0F);   // LH1
    out.values[9] = static_cast<uint8_t>(data[4] >> 4);     // HH1
    return out;
}

Status RfxDecodeProgressiveTileSimple(const ProgressiveTile& tile,
                                      const RfxQuant& quant_y,
                                      const RfxQuant& quant_cb,
                                      const RfxQuant& quant_cr,
                                      uint8_t* out) {
    if (out == nullptr) return Status::InvalidField;
    std::vector<int16_t> y;
    std::vector<int16_t> cb;
    std::vector<int16_t> cr;
    Status st = RfxRlgr1Decode(tile.y_data.data(), tile.y_data.size(),
                               kRfxTilePixels, y);
    if (st != Status::Ok) return st;
    st = RfxRlgr1Decode(tile.cb_data.data(), tile.cb_data.size(),
                        kRfxTilePixels, cb);
    if (st != Status::Ok) return st;
    st = RfxRlgr1Decode(tile.cr_data.data(), tile.cr_data.size(),
                        kRfxTilePixels, cr);
    if (st != Status::Ok) return st;
    // LL3 differential decode + dequantize + IDWT, per component.
    RfxDifferentialDecode(y.data() + 4032, kRfxL3Size);
    RfxDifferentialDecode(cb.data() + 4032, kRfxL3Size);
    RfxDifferentialDecode(cr.data() + 4032, kRfxL3Size);
    RfxDequantize(y.data(), quant_y);
    RfxDequantize(cb.data(), quant_cb);
    RfxDequantize(cr.data(), quant_cr);
    RfxDwtDecode(y.data());
    RfxDwtDecode(cb.data());
    RfxDwtDecode(cr.data());
    RfxYcbcrToRgba(y.data(), cb.data(), cr.data(), out);
    return Status::Ok;
}

// SRL ([MS-RDPEGFX] 3.2.8.1.5.2) entropy codec.
//
// SRL shares the RLGR zero run-length engine but initialises KP to 8 (K = 1)
// and unary-codes nonzero magnitudes instead of Golomb-Rice coding them. A
// '1' bit starts a run of fewer than 2^K zeros followed by a nonzero value; a
// '0' bit is a run of exactly 2^K zeros. A nonzero value is a sign bit then a
// unary magnitude: magnitude - 1 zero bits terminated by a 1 bit, with the
// terminator omitted for the maximum magnitude of the band's bit width.
namespace {

constexpr uint32_t kSrlInitialKp = 8;
constexpr uint32_t kSrlMaxKp = 80;

// MSB-first bit reader. Bits past the end read as zeros (FreeRDP tolerance):
// Windows ends a stream at its last code word without the trailing zero byte.
class SrlBitReader {
public:
    SrlBitReader(const uint8_t* data, size_t size)
        : data_(data), size_(size), pos_(0) {}

    bool GetBit() {
        const size_t bit = pos_;
        ++pos_;
        if (bit >= size_ * 8) return false;
        return ((data_[bit / 8] >> (7 - (bit % 8))) & 1u) != 0;
    }

    uint32_t GetBits(uint32_t n) {
        uint32_t v = 0;
        for (uint32_t i = 0; i < n; ++i) {
            v = (v << 1) | (GetBit() ? 1u : 0u);
        }
        return v;
    }

    size_t bits_read() const { return pos_; }

private:
    const uint8_t* data_;
    size_t size_;
    size_t pos_;
};

class SrlBitWriter {
public:
    void PutBit(bool b) {
        if (bit_pos_ % 8 == 0) buf_.push_back(0);
        if (b) {
            buf_.back() |= static_cast<uint8_t>(1u << (7 - (bit_pos_ % 8)));
        }
        ++bit_pos_;
    }

    void PutBits(uint32_t n, uint32_t v) {
        for (uint32_t i = 0; i < n; ++i) {
            PutBit(((v >> (n - 1 - i)) & 1u) != 0);
        }
    }

    // The bits are already in their final MSB-first positions; nothing to pad.
    std::vector<uint8_t> Finish() { return std::move(buf_); }

private:
    std::vector<uint8_t> buf_;
    size_t bit_pos_ = 0;
};

uint32_t SrlMaxMagnitude(uint32_t num_bits) {
    return (1u << num_bits) - 1u;
}

// The largest magnitude the unary coder can represent without a terminator.
constexpr uint32_t kSrlMaxUnaryMagnitude = 15;

// 2^kp/8 as a size_t, the zero-run quantum of the SRL engine.
size_t SrlZeroQuantum(uint32_t kp) {
    const uint64_t q = 1ull << (kp / 8);
    return static_cast<size_t>(q);
}

}  // namespace

Status RfxSrlDecode(const uint8_t* data, size_t size, size_t count,
                    uint32_t num_bits, std::vector<int16_t>& out) {
    out.clear();
    out.reserve(count);
    if (num_bits < 1 || num_bits > 15) return Status::InvalidField;
    if (data == nullptr && count != 0) return Status::NeedMoreData;

    const uint32_t max_magnitude = SrlMaxMagnitude(num_bits);
    SrlBitReader bits(data, size);
    uint32_t kp = kSrlInitialKp;
    size_t zero_run = 0;
    bool nonzero_pending = false;

    while (out.size() < count) {
        if (zero_run != 0) {
            --zero_run;
            out.push_back(0);
            continue;
        }
        if (nonzero_pending) {
            nonzero_pending = false;
            // Nonzero value: sign then unary magnitude. The terminator is
            // omitted for the maximum magnitude of the band's bit width.
            const bool sign = bits.GetBit();
            uint32_t magnitude = 1;
            while (magnitude < max_magnitude) {
                if (bits.GetBit()) break;
                ++magnitude;
            }
            out.push_back(sign ? static_cast<int16_t>(-static_cast<int32_t>(magnitude))
                               : static_cast<int16_t>(magnitude));
            continue;
        }
        const uint32_t k = kp / 8;
        if (bits.GetBit()) {
            zero_run = bits.GetBits(k);
            kp = kp > 6 ? kp - 6 : 0;
            nonzero_pending = true;
        } else {
            zero_run = SrlZeroQuantum(kp);
            kp = kp + 4 > kSrlMaxKp ? kSrlMaxKp : kp + 4;
        }
    }
    return Status::Ok;
}

void RfxSrlEncode(const std::vector<int16_t>& in, uint32_t num_bits,
                  std::vector<uint8_t>& out) {
    const uint32_t max_magnitude = SrlMaxMagnitude(num_bits);
    SrlBitWriter bits;
    uint32_t kp = kSrlInitialKp;
    size_t pending_zeros = 0;

    auto encode_zero_run = [&](size_t zeros) {
        while (zeros >= SrlZeroQuantum(kp)) {
            bits.PutBit(false);
            zeros -= SrlZeroQuantum(kp);
            kp = kp + 4 > kSrlMaxKp ? kSrlMaxKp : kp + 4;
        }
        const uint32_t k = kp / 8;
        bits.PutBit(true);
        bits.PutBits(k, static_cast<uint32_t>(zeros));
        kp = kp > 6 ? kp - 6 : 0;
    };

    for (int16_t value : in) {
        if (value == 0) {
            ++pending_zeros;
            continue;
        }
        encode_zero_run(pending_zeros);
        pending_zeros = 0;
        const uint32_t magnitude = static_cast<uint32_t>(
            value < 0 ? -static_cast<int32_t>(value) : value);
        if (magnitude == 0 || magnitude > max_magnitude) continue;
        bits.PutBit(value < 0);
        for (uint32_t i = 1; i < magnitude; ++i) {
            bits.PutBit(false);
        }
        // The terminator is omitted for the maximum magnitude.
        if (magnitude < max_magnitude) {
            bits.PutBit(true);
        }
    }
    if (pending_zeros != 0) {
        encode_zero_run(pending_zeros);
    }
    out = bits.Finish();
    out.push_back(0);  // trailing zero byte
}



// Packed sub-band offsets in the 4096-coefficient tile, progressive band
// order: LL3, HL3, LH3, HH3, HL2, LH2, HH2, HL1, LH1, HH1.
constexpr size_t kBandOffsets[10] = {4032, 3840, 3904, 3968, 3328,
                                    3072, 3584, 0,    1024, 2048};
constexpr size_t kBandSizes[10] = {64, 64, 64, 64, 256, 256, 256,
                                   1024, 1024, 1024};

namespace {

// Progressive dequantization ([MS-RDPEGFX] 3.3.8.2.1.1): each coefficient is
// shifted by its band's BitPos. LL3 shifts toward negative infinity (a plain
// left shift); the other bands shift the absolute value and keep the sign.
// Coerces a widened coefficient back to int16 by saturation. A conformant
// BitPos(0%) = 15 ("Extra Quantization") times 64 is 2097152, which a plain
// static_cast turned into 0: a silent corruption of a legal stream.
inline int16_t SatCoeff(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<int16_t>(v);
}

void ProgressiveDequantizeComponent(int16_t* data,
                                    const uint8_t* prog_bit_pos) {
    for (int b = 0; b < 10; ++b) {
        const uint32_t bit_pos = prog_bit_pos[b];
        if (bit_pos == 0) continue;
        const int shift = static_cast<int>(bit_pos);
        const size_t start = kBandOffsets[b];
        const bool is_ll3 = (b == 0);
        for (size_t i = 0; i < kBandSizes[b]; ++i) {
            const int32_t v = data[start + i];
            if (is_ll3) {
                data[start + i] = SatCoeff(v << shift);
            } else if (v >= 0) {
                data[start + i] = SatCoeff(v << shift);
            } else {
                data[start + i] = SatCoeff(-((-v) << shift));
            }
        }
    }
}

// Captures the tri-state sign of each coefficient into the DAS array.
void CaptureSign(const std::vector<int16_t>& coefficients,
                 std::vector<int8_t>& sign) {
    sign.resize(coefficients.size());
    for (size_t i = 0; i < coefficients.size(); ++i) {
        sign[i] = coefficients[i] > 0 ? 1 : (coefficients[i] < 0 ? -1 : 0);
    }
}

// Decodes one TILE_FIRST component: RLGR1 -> LL3 differential decode ->
// progressive dequantization -> sign capture.
Status DecodeFirstComponent(const std::vector<uint8_t>& data,
                            const uint8_t* prog_bit_pos,
                            RfxProgressiveComponent& comp) {
    std::vector<int16_t> coefficients;
    const Status st = RfxRlgr1Decode(data.data(), data.size(),
                                     kRfxTilePixels, coefficients);
    if (st != Status::Ok) return st;
    RfxDifferentialDecode(coefficients.data() + kBandOffsets[0],
                          kBandSizes[0]);
    ProgressiveDequantizeComponent(coefficients.data(), prog_bit_pos);
    comp.coefficients = std::move(coefficients);
    CaptureSign(comp.coefficients, comp.sign);
    return Status::Ok;
}

}  // namespace

// BitPos is a 4-bit wire field: RFX_COMPONENT_CODEC_QUANT carries ten values
// as nibbles ([MS-RDPEGFX] 2.2.4.2.1.5.2) and the PDU parser unpacks them
// with `& 0x0F` / `>> 4` (graphics.cpp:1531). This entry takes a uint8_t*
// though, and each value becomes a shift amount, so anything above 15 (or
// above the int16 coefficient width) would shift out of range.
bool BitPosInRange(const uint8_t* bit_pos) {
    if (bit_pos == nullptr) return false;
    for (int b = 0; b < 10; ++b) {
        if (bit_pos[b] > 15) return false;
    }
    return true;
}

Status RfxDecodeProgressiveTileFirst(const ProgressiveTile& tile,
                                     const uint8_t* prog_bit_pos,
                                     RfxProgressiveTileState& state) {
    if (!BitPosInRange(prog_bit_pos)) return Status::InvalidField;
    state = RfxProgressiveTileState{};
    Status st = DecodeFirstComponent(tile.y_data, prog_bit_pos, state.y);
    if (st != Status::Ok) return st;
    st = DecodeFirstComponent(tile.cb_data, prog_bit_pos, state.cb);
    if (st != Status::Ok) return st;
    st = DecodeFirstComponent(tile.cr_data, prog_bit_pos, state.cr);
    if (st != Status::Ok) return st;
    for (int b = 0; b < 10; ++b) {
        state.prog_bit_pos[b] = prog_bit_pos[b];
    }
    return Status::Ok;
}

void RfxProgressiveReconstruct(const RfxProgressiveTileState& state,
                               const RfxQuant& quant_y,
                               const RfxQuant& quant_cb,
                               const RfxQuant& quant_cr,
                               uint8_t* out) {
    if (out == nullptr) return;
    std::vector<int16_t> y = state.y.coefficients;
    std::vector<int16_t> cb = state.cb.coefficients;
    std::vector<int16_t> cr = state.cr.coefficients;
    RfxDequantize(y.data(), quant_y);
    RfxDequantize(cb.data(), quant_cb);
    RfxDequantize(cr.data(), quant_cr);
    RfxDwtDecode(y.data());
    RfxDwtDecode(cb.data());
    RfxDwtDecode(cr.data());
    RfxYcbcrToRgba(y.data(), cb.data(), cr.data(), out);
}

Status RfxProgressiveUpgradeComponent(
    const uint8_t* srl_data, size_t srl_size, const uint8_t* raw_data,
    size_t raw_size, const uint8_t* prev_bit_pos, const uint8_t* curr_bit_pos,
    RfxProgressiveComponent& comp) {
    if (comp.coefficients.size() < kRfxTilePixels ||
        comp.sign.size() < kRfxTilePixels) {
        return Status::InvalidField;
    }
    // BitPos itself is shifted by (see the raw/SRL refinement below), so it
    // must lie in the 4-bit wire range even when the *difference* is legal:
    // prev=200 / curr=190 gives num_bits=10 but an out-of-range shift.
    if (!BitPosInRange(prev_bit_pos) || !BitPosInRange(curr_bit_pos))
        return Status::InvalidField;
    // A band whose BitPos did not decrease carries no refinement bits.
    uint32_t num_bits[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    for (int b = 0; b < 10; ++b) {
        const uint32_t prev = prev_bit_pos[b];
        const uint32_t curr = curr_bit_pos[b];
        if (prev < curr) return Status::InvalidField;  // not monotonic
        num_bits[b] = prev - curr;
        if (num_bits[b] > 15) return Status::InvalidField;
    }

    // Count the zero-DAS positions per band (SRL entries).
    size_t zero_counts[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    bool has_srl = false;
    for (int b = 0; b < 10; ++b) {
        if (b == 0 || num_bits[b] == 0) continue;  // LL3 is always raw
        for (size_t i = 0; i < kBandSizes[b]; ++i) {
            if (comp.sign[kBandOffsets[b] + i] == 0) {
                ++zero_counts[b];
            }
        }
        if (zero_counts[b] != 0) has_srl = true;
    }

    // Decode the SRL stream band by band, retaining the decoder state.
    std::vector<std::vector<int16_t>> srl_values(10);
    if (has_srl) {
        SrlBitReader bits(srl_data, srl_size);
        uint32_t kp = kSrlInitialKp;
        size_t zero_run = 0;
        bool nonzero_pending = false;
        for (int b = 0; b < 10; ++b) {
            if (b == 0 || num_bits[b] == 0 || zero_counts[b] == 0) continue;
            std::vector<int16_t> values;
            values.reserve(zero_counts[b]);
            while (values.size() < zero_counts[b]) {
                if (zero_run != 0) {
                    --zero_run;
                    values.push_back(0);
                    continue;
                }
                if (nonzero_pending) {
                    nonzero_pending = false;
                    const bool sign = bits.GetBit();
                    uint32_t magnitude = 1;
                    while (magnitude < SrlMaxMagnitude(num_bits[b])) {
                        if (bits.GetBit()) break;
                        ++magnitude;
                    }
                    values.push_back(
                        sign ? static_cast<int16_t>(-static_cast<int32_t>(magnitude))
                             : static_cast<int16_t>(magnitude));
                    continue;
                }
                const uint32_t k = kp / 8;
                if (bits.GetBit()) {
                    zero_run = bits.GetBits(k);
                    kp = kp > 6 ? kp - 6 : 0;
                    nonzero_pending = true;
                } else {
                    zero_run = SrlZeroQuantum(kp);
                    kp = kp + 4 > kSrlMaxKp ? kSrlMaxKp : kp + 4;
                }
            }
            srl_values[b] = std::move(values);
        }
    }

    // Apply the refinements: SRL for zero-DAS, raw for nonzero-DAS.
    SrlBitReader raw_bits(raw_data, raw_size);
    for (int b = 0; b < 10; ++b) {
        if (num_bits[b] == 0) continue;
        const bool is_ll3 = (b == 0);
        size_t srl_idx = 0;
        for (size_t i = 0; i < kBandSizes[b]; ++i) {
            const size_t idx = kBandOffsets[b] + i;
            const int32_t shifted = static_cast<int32_t>(raw_bits.GetBits(num_bits[b]))
                                    << curr_bit_pos[b];
            if (!is_ll3 && comp.sign[idx] == 0) {
                const int16_t value = srl_values[b][srl_idx++];
                if (value != 0) {
                    const int32_t delta =
                        static_cast<int32_t>(value) << curr_bit_pos[b];
                    comp.coefficients[idx] = SatCoeff(
                        static_cast<int32_t>(comp.coefficients[idx]) + delta);
                    comp.sign[idx] = value > 0 ? 1 : -1;
                }
            } else {
                if (shifted != 0) {
                    if (is_ll3 || comp.sign[idx] > 0) {
                        comp.coefficients[idx] = SatCoeff(
                            static_cast<int32_t>(comp.coefficients[idx]) + shifted);
                    } else {
                        comp.coefficients[idx] = SatCoeff(
                            static_cast<int32_t>(comp.coefficients[idx]) - shifted);
                    }
                }
            }
        }
    }
    return Status::Ok;
}

}  // namespace rtsc::proto
