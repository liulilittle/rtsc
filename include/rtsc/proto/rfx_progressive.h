// RemoteFX Progressive stream parser ([MS-RDPEGFX] 2.2.4.2).
//
// The progressive codec is carried by RDPGFX_WIRE_TO_SURFACE_PDU_2 (codecId
// 0x0009). Its bitmapData is a sequence of 6-byte-header blocks:
// RFX_PROGRESSIVE_SYNC, FRAME_BEGIN, FRAME_END, CONTEXT, REGION and the tile
// blocks. This parser validates the block headers and the fixed payloads; the
// tile payloads (DWT/RLGR/quant) are decoded by a later layer.
//
// The block types overlap the classic RemoteFX ones, but the progressive
// stream uses a different blockLen convention and a different REGION layout,
// so it is parsed by a dedicated entry point.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/rfx.h"

namespace rtsc::proto {

// RFX_PROGRESSIVE_DATABLOCK.blockType ([MS-RDPEGFX] 2.2.4.2.1).
enum class ProgressiveBlockType : uint16_t {
    kSync = 0xCCC0,          // RFX_PROGRESSIVE_SYNC
    kFrameBegin = 0xCCC1,    // RFX_PROGRESSIVE_FRAME_BEGIN
    kFrameEnd = 0xCCC2,      // RFX_PROGRESSIVE_FRAME_END
    kContext = 0xCCC3,       // RFX_PROGRESSIVE_CONTEXT
    kRegion = 0xCCC4,        // RFX_PROGRESSIVE_REGION
    kTileSimple = 0xCCC5,    // RFX_PROGRESSIVE_TILE_SIMPLE
    kTileFirst = 0xCCC6,     // RFX_PROGRESSIVE_TILE_FIRST
    kTileUpgrade = 0xCCC7,   // RFX_PROGRESSIVE_TILE_UPGRADE
};

// WF_MAGIC / WF_VERSION_1_0 ([MS-RDPEGFX] 2.2.4.2.1.1).
inline constexpr uint32_t kRfxProgressiveMagic = 0xCACCACCAu;
inline constexpr uint16_t kRfxProgressiveVersion10 = 0x0100;

// CT_TILE_64x64 ([MS-RDPEGFX] 2.2.4.2.1.5): the only tile size.
inline constexpr uint16_t kRfxProgressiveTileSize = 0x0040;

// One TS_RFX_RECT ([MS-RDPRFX] 2.2.2.1.6).
struct RfxProgressiveRect {
    uint16_t x = 0;
    uint16_t y = 0;
    uint16_t width = 0;
    uint16_t height = 0;
};

// One parsed progressive tile block ([MS-RDPEGFX] 2.2.4.2.1.5.3 / .4 / .5).
struct ProgressiveTile {
    ProgressiveBlockType type = ProgressiveBlockType::kTileSimple;
    uint32_t length = 0;  // blockLen, includes the 6-byte header
    uint8_t quant_idx_y = 0;
    uint8_t quant_idx_cb = 0;
    uint8_t quant_idx_cr = 0;
    uint16_t x_idx = 0;
    uint16_t y_idx = 0;
    uint8_t flags = 0;
    // TILE_FIRST / TILE_UPGRADE carry a quality byte.
    uint8_t quality = 0;
    // TILE_SIMPLE / TILE_FIRST component streams.
    std::vector<uint8_t> y_data;
    std::vector<uint8_t> cb_data;
    std::vector<uint8_t> cr_data;
    std::vector<uint8_t> tail_data;
    // TILE_UPGRADE SRL/raw streams.
    std::vector<uint8_t> y_srl_data;
    std::vector<uint8_t> y_raw_data;
    std::vector<uint8_t> cb_srl_data;
    std::vector<uint8_t> cb_raw_data;
    std::vector<uint8_t> cr_srl_data;
    std::vector<uint8_t> cr_raw_data;
};

// One parsed RFX_PROGRESSIVE_DATABLOCK. Only the fields relevant to
// framing/validation are exposed; the tile payload is kept opaque.
struct ProgressiveBlock {
    ProgressiveBlockType type = ProgressiveBlockType::kSync;
    uint32_t length = 0;  // blockLen, includes the 6-byte header
    // RFX_PROGRESSIVE_CONTEXT.
    uint8_t context_id = 0;
    uint16_t tile_size = 0;
    uint8_t flags = 0;
    // RFX_PROGRESSIVE_FRAME_BEGIN.
    uint32_t frame_index = 0;
    uint16_t num_regions = 0;
    // RFX_PROGRESSIVE_REGION.
    uint16_t num_rects = 0;
    uint8_t num_quant = 0;
    uint8_t num_prog_quant = 0;
    uint16_t num_tiles = 0;
    uint32_t tile_data_size = 0;
    std::vector<RfxProgressiveRect> rects;
    // The region's quantVals: numQuant * 5 bytes, each a progressive-band-
    // order RFX_COMPONENT_CODEC_QUANT ([MS-RDPEGFX] 2.2.4.2.1.5.2).
    std::vector<uint8_t> quant_data;
    // The region's quantProgVals: numProgQuant * 16 bytes, each a
    // RFX_PROGRESSIVE_CODEC_QUANT (quality byte + 3 x 5-byte
    // RFX_COMPONENT_CODEC_QUANT) ([MS-RDPEGFX] 2.2.4.2.1.5.1).
    std::vector<uint8_t> prog_quant_data;
    // The raw bytes of the tiles field.
    std::vector<uint8_t> tile_data;
    // The parsed tile blocks carried by the tiles field (TILE_SIMPLE /
    // TILE_FIRST / TILE_UPGRADE). A region with no tiles has none.
    std::vector<ProgressiveTile> tiles;
};

// Parses a RemoteFX Progressive bitmap stream. Returns NeedMoreData for a
// short buffer, InvalidField for an unknown block type, a blockLen below the
// header, a bad magic/version, a bad tile size or a malformed fixed payload.
Status DecodeRfxProgressive(const uint8_t* data, size_t size,
                            std::vector<ProgressiveBlock>& out);

// Parses one RFX_COMPONENT_CODEC_QUANT ([MS-RDPEGFX] 2.2.4.2.1.5.2) from the
// start of `data`. The progressive codec orders the bands differently from
// classic RemoteFX: LL3, HL3, LH3, HH3, HL2, LH2, HH2, HL1, LH1, HH1. Returns a
// zeroed RfxQuant (classic band order) when the buffer is shorter than 5
// bytes.
RfxQuant RfxParseProgressiveQuant(const uint8_t* data, size_t size);

// Decodes one progressive TILE_SIMPLE into 4096 * 4 RGBA bytes
// ([MS-RDPEGFX] 3.3.8.3). All three component streams use RLGR1
// (3.2.8.1.5.1), unlike classic RemoteFX which uses RLGR1 for Y and RLGR3 for
// Cb/Cr. Returns Ok when the tile decoded, NeedMoreData when an RLGR stream is
// short and InvalidField when a coefficient is out of range.
Status RfxDecodeProgressiveTileSimple(const ProgressiveTile& tile,
                                      const RfxQuant& quant_y,
                                      const RfxQuant& quant_cb,
                                      const RfxQuant& quant_cr,
                                      uint8_t* out);

// Decodes `count` SRL-encoded signed 16-bit values into `out`
// ([MS-RDPEGFX] 3.2.8.1.5.2). SRL uses the RLGR zero run-length engine with
// KP initialised to 8 (K = 1): a '1' bit starts a run of fewer than 2^K
// zeros followed by a nonzero value, a '0' bit is a run of exactly 2^K zeros.
// A nonzero value is a sign bit then a unary magnitude whose terminator is
// omitted for the maximum magnitude of the band's `num_bits` width (1..15).
// Returns InvalidField when `num_bits` is outside 1..15.
Status RfxSrlDecode(const uint8_t* data, size_t size, size_t count,
                    uint32_t num_bits, std::vector<int16_t>& out);

// Encodes `in` into an SRL stream (`out`), the inverse of RfxSrlDecode.
// Used to build test vectors. `num_bits` is the band's magnitude width.
void RfxSrlEncode(const std::vector<int16_t>& in, uint32_t num_bits,
                  std::vector<uint8_t>& out);

// One coefficient buffer of a progressive tile: 4096 packed sub-band
// coefficients plus the tri-state sign (DAS) of each coefficient.
struct RfxProgressiveComponent {
    std::vector<int16_t> coefficients;
    std::vector<int8_t> sign;  // -1, 0, +1
};

// The retained state of one progressive tile across passes
// ([MS-RDPEGFX] 3.3.8.2): the three components' DecDwtQ coefficients and DAS
// signs, plus the progressive BitPos values of the last applied pass.
struct RfxProgressiveTileState {
    RfxProgressiveComponent y;
    RfxProgressiveComponent cb;
    RfxProgressiveComponent cr;
    uint8_t prog_bit_pos[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
};

// Decodes a TILE_FIRST into its DecDwtQ coefficients and DAS signs
// ([MS-RDPEGFX] 3.3.8.2.1.1). All three components use RLGR1 (3.2.8.1.5.1);
// the LL3 sub-band is differential-decoded, then each coefficient is shifted
// by its band's progressive BitPos (the progressive dequantization). The
// result is retained in `state` so a later TILE_UPGRADE can accumulate
// refinement bits. `prog_bit_pos` is the ten BitPos values of this quality
// level in progressive band order (LL3, HL3, LH3, HH3, HL2, LH2, HH2, HL1,
// LH1, HH1). Returns Ok when the tile decoded.
Status RfxDecodeProgressiveTileFirst(const ProgressiveTile& tile,
                                     const uint8_t* prog_bit_pos,
                                     RfxProgressiveTileState& state);

// Reconstructs a retained tile state to RGBA pixels ([MS-RDPEGFX] 3.3.8.3):
// base dequantize, inverse DWT, then YCbCr -> RGBA. `quant_y`/`quant_cb`/
// `quant_cr` are the base quantization tables of the tile's quantIdx entries.
void RfxProgressiveReconstruct(const RfxProgressiveTileState& state,
                               const RfxQuant& quant_y,
                               const RfxQuant& quant_cb,
                               const RfxQuant& quant_cr,
                               uint8_t* out);

// Applies one progressive upgrade pass to a component ([MS-RDPEGFX]
// 3.3.8.2.1.2). For each band whose BitPos decreased, a zero-DAS coefficient
// is refined from the SRL stream and a nonzero-DAS coefficient from the raw
// stream; the LL3 band is always raw. `prev_bit_pos`/`curr_bit_pos` are the
// ten BitPos values of the previous and current progressive quality levels
// (progressive band order: LL3, HL3, LH3, HH3, HL2, LH2, HH2, HL1, LH1, HH1).
// Returns Ok when the pass applied and InvalidField when a band's bit width
// is outside 1..15.
Status RfxProgressiveUpgradeComponent(
    const uint8_t* srl_data, size_t srl_size, const uint8_t* raw_data,
    size_t raw_size, const uint8_t* prev_bit_pos, const uint8_t* curr_bit_pos,
    RfxProgressiveComponent& comp);

}  // namespace rtsc::proto
