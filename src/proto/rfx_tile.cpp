// RemoteFX tile parsing + LL3 differential decode ([MS-RDPRFX] 2.2.2.3.4.1).

#include "rtsc/proto/rfx.h"

#include <array>
#include <cstdint>

namespace rtsc::proto {

namespace {

// Packed LL3 (DC) sub-band offset.
constexpr size_t kOffLL3 = 4032;

bool ReadU16(const uint8_t* data, size_t size, size_t pos, uint16_t& out) {
    if (pos + 2 > size) return false;
    out = static_cast<uint16_t>(data[pos] |
                                (static_cast<uint16_t>(data[pos + 1]) << 8));
    return true;
}

// Decodes one component: RLGR -> differential LL3 -> dequantize -> IDWT.
// `data` is the 4096-coefficient packed buffer (updated in place).
Status DecodeComponent(const uint8_t* src, size_t size, bool rlgr3,
                       const RfxQuant& quant, std::vector<int16_t>& data) {
    const Status st =
        rlgr3 ? RfxRlgr3Decode(src, size, kRfxTilePixels, data)
              : RfxRlgr1Decode(src, size, kRfxTilePixels, data);
    if (st != Status::Ok) return st;
    RfxDifferentialDecode(data.data() + kOffLL3, kRfxL3Size);
    RfxDequantize(data.data(), quant);
    RfxDwtDecode(data.data());
    return Status::Ok;
}

}  // namespace

void RfxDifferentialDecode(int16_t* data, size_t count) {
    if (data == nullptr) return;
    for (size_t i = 1; i < count; ++i) {
        data[i] = static_cast<int16_t>(data[i] + data[i - 1]);
    }
}

RfxQuant RfxParseQuantAt(const uint8_t* data, size_t size, size_t index) {
    if (data == nullptr) return RfxQuant{};
    const size_t off = index * 5;
    if (off + 5 > size) return RfxQuant{};
    return RfxParseQuant(data + off, 5);
}

RfxQuant RfxParseQuant(const uint8_t* data, size_t size) {
    RfxQuant out;
    if (data == nullptr || size < 5) return out;
    // Nibble order: LL3, LH3, HL3, HH3, LH2, HL2, HH2, LH1, HL1, HH1.
    out.values[0] = static_cast<uint8_t>(data[0] & 0x0F);   // LL3
    out.values[1] = static_cast<uint8_t>(data[0] >> 4);     // LH3
    out.values[2] = static_cast<uint8_t>(data[1] & 0x0F);   // HL3
    out.values[3] = static_cast<uint8_t>(data[1] >> 4);     // HH3
    out.values[4] = static_cast<uint8_t>(data[2] & 0x0F);   // LH2
    out.values[5] = static_cast<uint8_t>(data[2] >> 4);     // HL2
    out.values[6] = static_cast<uint8_t>(data[3] & 0x0F);   // HH2
    out.values[7] = static_cast<uint8_t>(data[3] >> 4);     // LH1
    out.values[8] = static_cast<uint8_t>(data[4] & 0x0F);   // HL1
    out.values[9] = static_cast<uint8_t>(data[4] >> 4);     // HH1
    return out;
}

Status RfxDecodeTile(const RfxTile& tile, const RfxQuant& quant_y,
                     const RfxQuant& quant_cb, const RfxQuant& quant_cr,
                     uint8_t* out) {
    if (out == nullptr) return Status::InvalidField;
    std::vector<int16_t> y;
    std::vector<int16_t> cb;
    std::vector<int16_t> cr;
    Status st = DecodeComponent(tile.y_data.data(), tile.y_data.size(), false,
                                quant_y, y);
    if (st != Status::Ok) return st;
    st = DecodeComponent(tile.cb_data.data(), tile.cb_data.size(), true,
                         quant_cb, cb);
    if (st != Status::Ok) return st;
    st = DecodeComponent(tile.cr_data.data(), tile.cr_data.size(), true,
                         quant_cr, cr);
    if (st != Status::Ok) return st;
    RfxYcbcrToRgba(y.data(), cb.data(), cr.data(), out);
    return Status::Ok;
}

Status RfxParseTile(const uint8_t* data, size_t size, RfxTile& out) {
    out = RfxTile{};
    if (data == nullptr || size < 19) return Status::NeedMoreData;

    uint16_t block_type = 0;
    if (!ReadU16(data, size, 0, block_type)) return Status::NeedMoreData;
    if (block_type != 0xCAC3) return Status::InvalidField;

    uint32_t block_len = static_cast<uint32_t>(data[2]) |
                         (static_cast<uint32_t>(data[3]) << 8) |
                         (static_cast<uint32_t>(data[4]) << 16) |
                         (static_cast<uint32_t>(data[5]) << 24);
    if (block_len < 19) return Status::InvalidField;
    if (block_len > size) return Status::NeedMoreData;

    const size_t end = block_len;
    size_t at = 6;
    out.quant_idx_y = data[at++];
    out.quant_idx_cb = data[at++];
    out.quant_idx_cr = data[at++];
    if (at + 2 > end) return Status::InvalidField;
    out.x_idx = static_cast<uint16_t>(data[at] |
                                      (static_cast<uint16_t>(data[at + 1]) << 8));
    at += 2;
    if (at + 2 > end) return Status::InvalidField;
    out.y_idx = static_cast<uint16_t>(data[at] |
                                      (static_cast<uint16_t>(data[at + 1]) << 8));
    at += 2;
    uint16_t y_len = 0;
    uint16_t cb_len = 0;
    uint16_t cr_len = 0;
    if (at + 2 > end) return Status::InvalidField;
    y_len = static_cast<uint16_t>(data[at] |
                                  (static_cast<uint16_t>(data[at + 1]) << 8));
    at += 2;
    if (at + 2 > end) return Status::InvalidField;
    cb_len = static_cast<uint16_t>(data[at] |
                                   (static_cast<uint16_t>(data[at + 1]) << 8));
    at += 2;
    if (at + 2 > end) return Status::InvalidField;
    cr_len = static_cast<uint16_t>(data[at] |
                                   (static_cast<uint16_t>(data[at + 1]) << 8));
    at += 2;
    const size_t total = static_cast<size_t>(y_len) + cb_len + cr_len;
    if (total > end - at) return Status::InvalidField;

    out.y_data.assign(data + at, data + at + y_len);
    at += y_len;
    out.cb_data.assign(data + at, data + at + cb_len);
    at += cb_len;
    out.cr_data.assign(data + at, data + at + cr_len);
    return Status::Ok;
}

}  // namespace rtsc::proto
