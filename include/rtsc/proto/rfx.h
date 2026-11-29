// RemoteFX message-block parser ([MS-RDPRFX] 2.2.2.1).
//
// The RemoteFX encode-message stream is carried by a Stream Surface Bits
// Surface Command ([MS-RDPBCGR] 2.2.9.2.2) inside a TS_RFX block sequence.
// Each message starts with a TS_RFX_BLOCKT (blockType + blockLen); the
// channel-scoped messages additionally carry a codecId/channelId pair.
//
// This parser validates the message headers, the subtype-specific fixed
// payloads and the channel/codec ids, and rejects a truncated or malformed
// stream rather than guessing a length. The tile payloads (DWT/RLGR/quant)
// are decoded by a later layer.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/proto/byte_order.h"

namespace rtsc::proto {

// TS_RFX_BLOCKT.blockType ([MS-RDPRFX] 2.2.2.1.1) and the WBT_* subtypes of
// TS_RFX_CODEC_CHANNELT (2.2.2.1.2).
enum class RfxBlockType : uint16_t {
    kSync = 0xCCC0,             // WBT_SYNC
    kCodecVersions = 0xCCC1,    // WBT_CODEC_VERSIONS
    kChannels = 0xCCC2,         // WBT_CHANNELS
    kContext = 0xCCC3,          // WBT_CONTEXT
    kFrameBegin = 0xCCC4,       // WBT_FRAME_BEGIN
    kFrameEnd = 0xCCC5,         // WBT_FRAME_END
    kRegion = 0xCCC6,           // WBT_REGION
    kTileset = 0xCCC7,          // WBT_EXTENSION (TS_RFX_TILESET)
    kTile = 0xCAC3,             // CBT_TILE
};

// WF_MAGIC / WF_VERSION_1_0 ([MS-RDPRFX] 2.2.2.2.1).
inline constexpr uint32_t kRfxMagic = 0xCACCACCAu;
inline constexpr uint16_t kRfxVersion10 = 0x0100;

// CT_TILE_64x64 ([MS-RDPRFX] 2.2.2.2.4): the only tile size the codec uses.
inline constexpr uint16_t kRfxTileSize = 0x0040;

// CBT_REGION ([MS-RDPRFX] 2.2.2.3.3): the regionType value.
inline constexpr uint16_t kRfxRegionType = 0xCAC1;

// CBT_TILESET ([MS-RDPRFX] 2.2.2.3.4): the subtype value.
inline constexpr uint16_t kRfxSubtypeTileset = 0xCAC2;

// One parsed RemoteFX message. Only the fields relevant to framing/validation
// are exposed; the tile payload is kept opaque for the decoder layer.
struct RfxBlock {
    RfxBlockType type = RfxBlockType::kSync;
    uint32_t length = 0;        // blockLen, includes the 6-byte header
    // TS_RFX_CODEC_CHANNELT fields, present for the WBT_* subtypes.
    uint8_t codec_id = 0;
    uint8_t channel_id = 0;
    // WBT_CONTEXT: tileSize and the properties word.
    uint16_t tile_size = 0;
    uint16_t properties = 0;
    // WBT_FRAME_BEGIN.
    uint32_t frame_index = 0;
    uint16_t num_regions = 0;
    // WBT_CHANNELS: the first channel's frame dimensions.
    uint16_t channel_width = 0;
    uint16_t channel_height = 0;
    // WBT_REGION.
    uint16_t num_rects = 0;
    uint16_t num_tilesets = 0;
    // WBT_EXTENSION (TS_RFX_TILESET).
    uint16_t num_tiles = 0;
    uint32_t tiles_data_size = 0;
    // The raw bytes of the tiles field (TILESET payload after quantVals).
    std::vector<uint8_t> tiles_data;
    // The TILESET's quantization table: num_quant * 5 bytes, each 5-byte
    // TS_RFX_CODEC_QUANT holding ten 4-bit sub-band factors.
    uint8_t num_quant = 0;
    std::vector<uint8_t> quant_data;
};

// Parses a RemoteFX encode-message stream. Returns NeedMoreData for a short
// buffer, InvalidField for an unknown block type, a blockLen below the header,
// a bad magic/version, a bad codec/channel id or a malformed fixed payload.
Status DecodeRfxMessages(const uint8_t* data, size_t size,
                         std::vector<RfxBlock>& out);

// RLGR entropy mode ([MS-RDPRFX] 3.1.8.1.7).
enum class RfxRlgrMode : uint8_t {
    kRlgr1 = 0x01,
    kRlgr3 = 0x04,
};

// RLGR1 decode ([MS-RDPRFX] 3.1.8.1.7.1 / 3.1.8.1.7.3). Expands the RLGR1
// bitstream in `data` into exactly `count` signed 16-bit coefficients.
// Returns NeedMoreData when the stream ends before `count` coefficients, and
// InvalidField when a coefficient does not fit in int16.
Status RfxRlgr1Decode(const uint8_t* data, size_t size, size_t count,
                      std::vector<int16_t>& out);

// RLGR1 encode, the inverse of RfxRlgr1Decode. Used to build test vectors.
// Appends the bitstream to `out`.
void RfxRlgr1Encode(const std::vector<int16_t>& in, std::vector<uint8_t>& out);

// RLGR3 decode ([MS-RDPRFX] 3.1.8.1.7.2). The Run-Length mode is identical to
// RLGR1; the Golomb-Rice mode encodes the sum of two (2*magnitude - sign)
// values. Expands the stream into exactly `count` coefficients.
Status RfxRlgr3Decode(const uint8_t* data, size_t size, size_t count,
                      std::vector<int16_t>& out);

// RLGR3 encode, the inverse of RfxRlgr3Decode.
void RfxRlgr3Encode(const std::vector<int16_t>& in, std::vector<uint8_t>& out);

// RemoteFX tile is 64 x 64 pixels = 4096 int16 coefficients.
inline constexpr size_t kRfxTilePixels = 64 * 64;

// Three-level 5/3 inverse DWT ([MS-RDPRFX] 3.1.8.2.4). `buffer` holds 4096
// int16 coefficients in packed subband order (HL1, LH1, HH1, HL2, LH2, HH2,
// HL3, LH3, HH3, LL3, each sub-band square and row-major). The transform is
// in place: on return `buffer` holds the 64 x 64 spatial-domain tile.
void RfxDwtDecode(int16_t* buffer);

// Three-level 5/3 forward DWT, the inverse of RfxDwtDecode. Used to build
// test vectors.
void RfxDwtEncode(int16_t* buffer);

// Scalar quantization values for the ten sub-bands ([MS-RDPRFX] 2.2.2.1.5).
// Index order: LL3, LH3, HL3, HH3, LH2, HL2, HH2, LH1, HL1, HH1.
struct RfxQuant {
    uint8_t values[10] = {6, 6, 6, 6, 6, 6, 6, 6, 6, 6};
};

// Sub-band sizes in the packed 64 x 64 coefficient buffer.
inline constexpr size_t kRfxL1Size = 32 * 32;  // HL1/LH1/HH1
inline constexpr size_t kRfxL2Size = 16 * 16;  // HL2/LH2/HH2
inline constexpr size_t kRfxL3Size = 8 * 8;    // HL3/LH3/HH3/LL3

// Inverse scalar quantization ([MS-RDPRFX] 3.1.8.2.3): each coefficient is
// left-shifted by (quant - 1) within its sub-band. `buffer` is the packed
// 4096-coefficient tile; `quant` indexes the ten sub-bands in the order above.
void RfxDequantize(int16_t* buffer, const RfxQuant& quant);

// YCbCr -> RGBA conversion ([MS-RDPRFX] 3.1.8.2.5), 11.5 fixed-point ICT.
// `y`, `cb`, `cr` are 4096 int16 samples in 11.5 format; `out` receives
// 4096 * 4 bytes (R, G, B, A with alpha 0xFF).
void RfxYcbcrToRgba(const int16_t* y, const int16_t* cb, const int16_t* cr,
                    uint8_t* out);

// LL3 differential decode ([MS-RDPRFX] 3.1.8.2.2): the DC sub-band is stored
// as running differences; this converts it back to absolute coefficients.
// `data` holds `count` coefficients (64 for a full LL3 sub-band).
void RfxDifferentialDecode(int16_t* data, size_t count);

// One parsed TS_RFX_TILE ([MS-RDPRFX] 2.2.2.3.4.1).
struct RfxTile {
    uint8_t quant_idx_y = 0;
    uint8_t quant_idx_cb = 0;
    uint8_t quant_idx_cr = 0;
    uint16_t x_idx = 0;
    uint16_t y_idx = 0;
    // Encoded component payloads (RLGR streams).
    std::vector<uint8_t> y_data;
    std::vector<uint8_t> cb_data;
    std::vector<uint8_t> cr_data;
};

// Parses a TS_RFX_TILE from the wire. `data` starts at the TS_RFX_BLOCKT
// header (blockType CBT_TILE). Returns NeedMoreData for a short buffer and
// InvalidField for a wrong block type or a length that exceeds the buffer.
Status RfxParseTile(const uint8_t* data, size_t size, RfxTile& out);

// Parses one TS_RFX_CODEC_QUANT ([MS-RDPRFX] 2.2.2.1.5): ten 4-bit nibbles in
// 5 bytes, order LL3, LH3, HL3, HH3, LH2, HL2, HH2, LH1, HL1, HH1. Returns a
// zeroed RfxQuant when the buffer is shorter than 5 bytes or the index is out
// of range.
RfxQuant RfxParseQuantAt(const uint8_t* data, size_t size, size_t index);

// Parses one TS_RFX_CODEC_QUANT from the start of the buffer.
RfxQuant RfxParseQuant(const uint8_t* data, size_t size);

// Full tile decode pipeline ([MS-RDPRFX] 3.1.8.2): RLGR-decode the three
// component streams (Y = RLGR1, Cb/Cr = RLGR3), differential-decode the LL3
// DC sub-band, dequantize, inverse-DWT, then YCbCr -> RGBA. `out` receives
// 4096 * 4 bytes. Returns Ok when the tile decoded, NeedMoreData when an RLGR
// stream is short and InvalidField when a coefficient is out of range.
Status RfxDecodeTile(const RfxTile& tile, const RfxQuant& quant_y,
                     const RfxQuant& quant_cb, const RfxQuant& quant_cr,
                     uint8_t* out);

}  // namespace rtsc::proto
