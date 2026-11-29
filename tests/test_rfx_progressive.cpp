// RemoteFX Progressive stream parser ([MS-RDPEGFX] 2.2.4.2).
//
// The progressive codec is carried by RDPGFX_WIRE_TO_SURFACE_PDU_2 (codecId
// 0x0009). Its bitmapData is a sequence of 6-byte-header blocks:
// RFX_PROGRESSIVE_SYNC, FRAME_BEGIN, FRAME_END, CONTEXT, REGION, and the
// tile blocks (TILE_SIMPLE / TILE_FIRST / TILE_UPGRADE). This parser
// validates the block headers and the fixed region payloads and rejects a
// truncated or malformed stream rather than guessing a length. The tile
// payloads (DWT/RLGR/quant) are decoded by a later layer.

#include "rtsc/proto/rfx_progressive.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::DecodeRfxProgressive;
using rtsc::proto::ProgressiveBlock;
using rtsc::proto::ProgressiveBlockType;
using rtsc::proto::RfxParseProgressiveQuant;
using rtsc::proto::RfxQuant;
using rtsc::proto::Status;

namespace {

std::vector<uint8_t> Block(uint16_t type, uint32_t len,
                           const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> b;
    b.push_back(static_cast<uint8_t>(type));
    b.push_back(static_cast<uint8_t>(type >> 8));
    b.push_back(static_cast<uint8_t>(len));
    b.push_back(static_cast<uint8_t>(len >> 8));
    b.push_back(static_cast<uint8_t>(len >> 16));
    b.push_back(static_cast<uint8_t>(len >> 24));
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}

std::vector<uint8_t> Sync() {
    // RFX_PROGRESSIVE_SYNC (0xCCC0): magic 0xCACCACCA + version 0x0100.
    return Block(0xCCC0, 12, {0xCA, 0xAC, 0xCC, 0xCA, 0x00, 0x01});
}

std::vector<uint8_t> Context() {
    // RFX_PROGRESSIVE_CONTEXT (0xCCC3): ctxId=0 + tileSize=0x0040 + flags=0.
    return Block(0xCCC3, 10, {0x00, 0x40, 0x00, 0x00});
}

std::vector<uint8_t> FrameBegin(uint32_t frame_idx, uint16_t region_count) {
    // RFX_PROGRESSIVE_FRAME_BEGIN (0xCCC1): frameIndex + regionCount.
    return Block(0xCCC1, 12,
                 {static_cast<uint8_t>(frame_idx),
                  static_cast<uint8_t>(frame_idx >> 8),
                  static_cast<uint8_t>(frame_idx >> 16),
                  static_cast<uint8_t>(frame_idx >> 24),
                  static_cast<uint8_t>(region_count),
                  static_cast<uint8_t>(region_count >> 8)});
}

std::vector<uint8_t> FrameEnd() {
    // RFX_PROGRESSIVE_FRAME_END (0xCCC2): no payload.
    return Block(0xCCC2, 6, {});
}

std::vector<uint8_t> Region() {
    // RFX_PROGRESSIVE_REGION (0xCCC4): tileSize=0x40 + numRects=1 +
    // numQuant=1 + numProgQuant=1 + flags=0 + numTiles=1 + tileDataSize=24 +
    // rect(0,0,64,64) + quantVals(5 bytes) + quantProgVals(16 bytes) +
    // tile block.
    std::vector<uint8_t> payload;
    payload.push_back(0x40);  // tileSize
    payload.push_back(0x01);
    payload.push_back(0x00);  // numRects = 1
    payload.push_back(0x01);  // numQuant = 1
    payload.push_back(0x01);  // numProgQuant = 1
    payload.push_back(0x00);  // flags
    payload.push_back(0x01);
    payload.push_back(0x00);  // numTiles = 1
    const uint8_t tile_data_size[4] = {0x18, 0x00, 0x00, 0x00};
    payload.insert(payload.end(), tile_data_size, tile_data_size + 4);
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    // quantVals: one RFX_COMPONENT_CODEC_QUANT (5 bytes, ten 4-bit factors).
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    payload.insert(payload.end(), quant, quant + 5);
    // quantProgVals: quality(1) + 3 x RFX_COMPONENT_CODEC_QUANT (5 bytes).
    payload.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        payload.insert(payload.end(), quant, quant + 5);
    }
    // One TILE_SIMPLE block: blockLen = 24 (6-byte header + 18-byte body).
    const std::vector<uint8_t> tile =
        Block(0xCCC5, 24, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00});
    payload.insert(payload.end(), tile.begin(), tile.end());
    return Block(0xCCC4, 6 + static_cast<uint32_t>(payload.size()), payload);
}

}  // namespace

RTSC_TEST(progressive_parse_header_only) {
    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    add(Sync());
    add(Context());
    add(FrameBegin(7, 1));
    add(FrameEnd());

    std::vector<ProgressiveBlock> blocks;
    const Status st =
        DecodeRfxProgressive(stream.data(), stream.size(), blocks);
    CHECK_EQ(static_cast<int>(st), static_cast<int>(Status::Ok));
    CHECK_EQ(blocks.size(), static_cast<size_t>(4));
    CHECK_EQ(static_cast<uint16_t>(blocks[0].type),
             static_cast<uint16_t>(ProgressiveBlockType::kSync));
    CHECK_EQ(blocks[0].length, static_cast<uint32_t>(12));
    CHECK_EQ(static_cast<uint16_t>(blocks[1].type),
             static_cast<uint16_t>(ProgressiveBlockType::kContext));
    CHECK_EQ(blocks[1].tile_size, static_cast<uint16_t>(64));
    CHECK_EQ(static_cast<uint16_t>(blocks[2].type),
             static_cast<uint16_t>(ProgressiveBlockType::kFrameBegin));
    CHECK_EQ(blocks[2].frame_index, static_cast<uint32_t>(7));
    CHECK_EQ(blocks[2].num_regions, static_cast<uint16_t>(1));
    CHECK_EQ(static_cast<uint16_t>(blocks[3].type),
             static_cast<uint16_t>(ProgressiveBlockType::kFrameEnd));
}

RTSC_TEST(progressive_parse_region_with_tile) {
    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    add(Sync());
    add(Context());
    add(FrameBegin(1, 1));
    add(Region());
    add(FrameEnd());

    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::Ok);
    CHECK(blocks.size() == static_cast<size_t>(5));
    CHECK_EQ(static_cast<uint16_t>(blocks[3].type),
               static_cast<uint16_t>(ProgressiveBlockType::kRegion));
    CHECK_EQ(blocks[3].tile_size, static_cast<uint16_t>(64));
    CHECK_EQ(blocks[3].num_rects, static_cast<uint16_t>(1));
    CHECK_EQ(blocks[3].num_quant, static_cast<uint8_t>(1));
    CHECK_EQ(blocks[3].num_prog_quant, static_cast<uint8_t>(1));
    CHECK_EQ(blocks[3].num_tiles, static_cast<uint16_t>(1));
    CHECK_EQ(blocks[3].tile_data_size, static_cast<uint32_t>(24));
    CHECK(blocks[3].rects.size() == static_cast<size_t>(1));
    CHECK_EQ(blocks[3].rects[0].x, static_cast<uint16_t>(0));
    CHECK_EQ(blocks[3].rects[0].y, static_cast<uint16_t>(0));
    CHECK_EQ(blocks[3].rects[0].width, static_cast<uint16_t>(64));
    CHECK_EQ(blocks[3].rects[0].height, static_cast<uint16_t>(64));
    CHECK(blocks[3].tiles.size() == static_cast<size_t>(1));
    CHECK_EQ(static_cast<uint16_t>(blocks[3].tiles[0].type),
             static_cast<uint16_t>(ProgressiveBlockType::kTileSimple));
    CHECK_EQ(blocks[3].tiles[0].quant_idx_y, static_cast<uint8_t>(0));
    CHECK_EQ(blocks[3].tiles[0].x_idx, static_cast<uint16_t>(0));
    CHECK_EQ(blocks[3].tiles[0].y_idx, static_cast<uint16_t>(0));
}

RTSC_TEST(progressive_truncated_header_need_more_data) {
    const std::vector<uint8_t> stream = {0xC0, 0xCC, 0x0C, 0x00};
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::NeedMoreData);
}

RTSC_TEST(progressive_truncated_payload_need_more_data) {
    const std::vector<uint8_t> stream = {0xC0, 0xCC, 0x0C, 0x00,
                                         0x00, 0x00};
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::NeedMoreData);
}

RTSC_TEST(progressive_unknown_block_type_invalid_field) {
    const std::vector<uint8_t> stream = {0x00, 0x00, 0x06, 0x00,
                                         0x00, 0x00};
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_sync_bad_magic_invalid_field) {
    const std::vector<uint8_t> stream =
        Block(0xCCC0, 12, {0x00, 0x00, 0x00, 0x00, 0x00, 0x01});
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_sync_bad_version_invalid_field) {
    const std::vector<uint8_t> stream =
        Block(0xCCC0, 12, {0xCA, 0xAC, 0xCC, 0xCA, 0x00, 0x02});
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_context_bad_tile_size_invalid_field) {
    const std::vector<uint8_t> stream =
        Block(0xCCC3, 9, {0x00, 0x20, 0x00, 0x00});
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_region_bad_tile_size_invalid_field) {
    std::vector<uint8_t> payload;
    payload.push_back(0x20);  // tileSize must be 0x40
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x00);
    const uint8_t tile_data_size[4] = {0x18, 0x00, 0x00, 0x00};
    payload.insert(payload.end(), tile_data_size, tile_data_size + 4);
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    payload.insert(payload.end(), quant, quant + 5);
    payload.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        payload.insert(payload.end(), quant, quant + 5);
    }
    const std::vector<uint8_t> tile =
        Block(0xCCC5, 22, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    payload.insert(payload.end(), tile.begin(), tile.end());
    const std::vector<uint8_t> stream =
        Block(0xCCC4, 6 + static_cast<uint32_t>(payload.size()), payload);
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_region_zero_rects_invalid_field) {
    std::vector<uint8_t> payload;
    payload.push_back(0x40);
    payload.push_back(0x00);
    payload.push_back(0x00);  // numRects must be > 0
    payload.push_back(0x01);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x00);
    const uint8_t tile_data_size[4] = {0x18, 0x00, 0x00, 0x00};
    payload.insert(payload.end(), tile_data_size, tile_data_size + 4);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    payload.insert(payload.end(), quant, quant + 5);
    payload.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        payload.insert(payload.end(), quant, quant + 5);
    }
    const std::vector<uint8_t> tile =
        Block(0xCCC5, 22, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    payload.insert(payload.end(), tile.begin(), tile.end());
    const std::vector<uint8_t> stream =
        Block(0xCCC4, 6 + static_cast<uint32_t>(payload.size()), payload);
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_region_too_many_quants_invalid_field) {
    std::vector<uint8_t> payload;
    payload.push_back(0x40);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x08);  // numQuant must be 0..7
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x00);
    const uint8_t tile_data_size[4] = {0x18, 0x00, 0x00, 0x00};
    payload.insert(payload.end(), tile_data_size, tile_data_size + 4);
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    payload.insert(payload.end(), quant, quant + 5);
    payload.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        payload.insert(payload.end(), quant, quant + 5);
    }
    const std::vector<uint8_t> tile =
        Block(0xCCC5, 22, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    payload.insert(payload.end(), tile.begin(), tile.end());
    const std::vector<uint8_t> stream =
        Block(0xCCC4, 6 + static_cast<uint32_t>(payload.size()), payload);
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_block_len_below_header_invalid_field) {
    const std::vector<uint8_t> stream = {0xC0, 0xCC, 0x05, 0x00,
                                         0x00, 0x00};
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(progressive_region_truncated_tile_data_invalid_field) {
    std::vector<uint8_t> payload;
    payload.push_back(0x40);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x00);
    // tileDataSize declares 22 but no tile block follows.
    const uint8_t tile_data_size[4] = {0x18, 0x00, 0x00, 0x00};
    payload.insert(payload.end(), tile_data_size, tile_data_size + 4);
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    payload.insert(payload.end(), quant, quant + 5);
    payload.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        payload.insert(payload.end(), quant, quant + 5);
    }
    const std::vector<uint8_t> stream =
        Block(0xCCC4, 6 + static_cast<uint32_t>(payload.size()), payload);
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

// A TILE_SIMPLE block carries its component streams inline; the parser must
// expose them and reject a block whose declared lengths overrun the tiles
// field.
RTSC_TEST(progressive_tile_simple_streams) {
    // Build a region whose single tile declares YLen=1 CbLen=1 CrLen=1
    // tailLen=0 and carries the three bytes.
    std::vector<uint8_t> payload;
    payload.push_back(0x40);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x00);
    // tileDataSize = 6 (header) + 16 (fixed) + 3 (data) = 25.
    const uint8_t tile_data_size[4] = {0x19, 0x00, 0x00, 0x00};
    payload.insert(payload.end(), tile_data_size, tile_data_size + 4);
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    payload.insert(payload.end(), quant, quant + 5);
    payload.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        payload.insert(payload.end(), quant, quant + 5);
    }
    // TILE_SIMPLE: blockLen = 6 (header) + 16 (fixed) + 3 (data) = 25.
    const std::vector<uint8_t> tile =
        Block(0xCCC5, 25, {0x01, 0x02, 0x03, 0x04, 0x00, 0x08, 0x00,
                           0x00, 0x01, 0x00, 0x01, 0x00, 0x01, 0x00,
                           0x00, 0x00, 0xAA, 0xBB, 0xCC});
    payload.insert(payload.end(), tile.begin(), tile.end());
    const std::vector<uint8_t> stream =
        Block(0xCCC4, 6 + static_cast<uint32_t>(payload.size()), payload);
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::Ok);
    CHECK(blocks.size() == static_cast<size_t>(1));
    CHECK(blocks[0].tiles.size() == static_cast<size_t>(1));
    const auto& t = blocks[0].tiles[0];
    CHECK_EQ(t.quant_idx_y, static_cast<uint8_t>(1));
    CHECK_EQ(t.quant_idx_cb, static_cast<uint8_t>(2));
    CHECK_EQ(t.quant_idx_cr, static_cast<uint8_t>(3));
    CHECK_EQ(t.x_idx, static_cast<uint16_t>(4));
    CHECK_EQ(t.y_idx, static_cast<uint16_t>(8));
    CHECK_EQ(t.flags, static_cast<uint8_t>(0));
    CHECK(t.y_data == std::vector<uint8_t>{0xAA});
    CHECK(t.cb_data == std::vector<uint8_t>{0xBB});
    CHECK(t.cr_data == std::vector<uint8_t>{0xCC});
}

// A TILE_SIMPLE block whose declared component lengths overrun the tiles
// field must be rejected, not silently truncated.
RTSC_TEST(progressive_tile_length_overrun_invalid_field) {
    std::vector<uint8_t> payload;
    payload.push_back(0x40);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x01);
    payload.push_back(0x00);
    payload.push_back(0x01);
    payload.push_back(0x00);
    // tileDataSize = 25 but the tile declares YLen=99.
    const uint8_t tile_data_size[4] = {0x19, 0x00, 0x00, 0x00};
    payload.insert(payload.end(), tile_data_size, tile_data_size + 4);
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    const uint8_t quant[5] = {0x66, 0x66, 0x66, 0x66, 0x66};
    payload.insert(payload.end(), quant, quant + 5);
    payload.push_back(0xFF);
    for (int i = 0; i < 3; ++i) {
        payload.insert(payload.end(), quant, quant + 5);
    }
    const std::vector<uint8_t> tile =
        Block(0xCCC5, 25, {0x01, 0x02, 0x03, 0x04, 0x00, 0x08, 0x00,
                           0x01, 0x63, 0x00, 0x01, 0x00, 0x00, 0x00,
                           0xAA, 0xBB, 0xCC});
    payload.insert(payload.end(), tile.begin(), tile.end());
    const std::vector<uint8_t> stream =
        Block(0xCCC4, 6 + static_cast<uint32_t>(payload.size()), payload);
    std::vector<ProgressiveBlock> blocks;
    CHECK(DecodeRfxProgressive(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

// RFX_COMPONENT_CODEC_QUANT in progressive band order ([MS-RDPEGFX]
// 2.2.4.2.1.5.2): LL3, HL3, LH3, HH3, HL2, LH2, HH2, HL1, LH1, HH1. The
// parser must map those nibbles back into the classic RemoteFX band order
// (LL3, LH3, HL3, HH3, LH2, HL2, HH2, LH1, HL1, HH1) so the shared
// dequantizer can consume it.
RTSC_TEST(progressive_quant_band_order) {
    // Byte 0: LL3=0x01, HL3=0x02 -> nibbles 0x1, 0x2
    // Byte 1: LH3=0x03, HH3=0x04
    // Byte 2: HL2=0x05, LH2=0x06
    // Byte 3: HH2=0x07, HL1=0x08
    // Byte 4: LH1=0x09, HH1=0x0A
    const uint8_t raw[5] = {0x21, 0x43, 0x65, 0x87, 0xA9};
    const RfxQuant q = RfxParseProgressiveQuant(raw, sizeof(raw));
    // Classic order: LL3, LH3, HL3, HH3, LH2, HL2, HH2, LH1, HL1, HH1.
    CHECK_EQ(q.values[0], static_cast<uint8_t>(0x1));  // LL3
    CHECK_EQ(q.values[1], static_cast<uint8_t>(0x3));  // LH3
    CHECK_EQ(q.values[2], static_cast<uint8_t>(0x2));  // HL3
    CHECK_EQ(q.values[3], static_cast<uint8_t>(0x4));  // HH3
    CHECK_EQ(q.values[4], static_cast<uint8_t>(0x6));  // LH2
    CHECK_EQ(q.values[5], static_cast<uint8_t>(0x5));  // HL2
    CHECK_EQ(q.values[6], static_cast<uint8_t>(0x7));  // HH2
    CHECK_EQ(q.values[7], static_cast<uint8_t>(0x9));  // LH1
    CHECK_EQ(q.values[8], static_cast<uint8_t>(0x8));  // HL1
    CHECK_EQ(q.values[9], static_cast<uint8_t>(0xA));  // HH1
}

// A short buffer yields the default (all-6) quant rather than reading past it.
RTSC_TEST(progressive_quant_short_buffer_defaults) {
    const uint8_t raw[4] = {0x21, 0x43, 0x65, 0x87};
    const RfxQuant q = RfxParseProgressiveQuant(raw, sizeof(raw));
    for (int i = 0; i < 10; ++i) {
        CHECK_EQ(q.values[i], static_cast<uint8_t>(6));
    }
    CHECK_EQ(RfxParseProgressiveQuant(nullptr, 5).values[0],
             static_cast<uint8_t>(6));
}

// The progressive first pass entropy-encodes all three components with RLGR1
// ([MS-RDPEGFX] 3.2.8.1.5.1), not the classic RemoteFX Y=RLGR1 / Cb/Cr=RLGR3
// split. A tile whose Cb/Cr were RLGR1-encoded must decode to the same colour
// as its RLGR1-encoded Y.
RTSC_TEST(progressive_tile_simple_all_components_rlgr1) {
    std::vector<int16_t> coeff(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                               0);
    coeff[4032] = 64;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::RfxRlgr1Encode(coeff, cb);
    rtsc::proto::RfxRlgr1Encode(coeff, cr);
    rtsc::proto::ProgressiveTile tile;
    tile.y_data = y;
    tile.cb_data = cb;
    tile.cr_data = cr;
    const rtsc::proto::RfxQuant quant;  // all 6
    std::vector<uint8_t> out(static_cast<size_t>(rtsc::proto::kRfxTilePixels) *
                                 4,
                             0);
    CHECK(rtsc::proto::RfxDecodeProgressiveTileSimple(tile, quant, quant, quant,
                                                     out.data()) ==
          rtsc::proto::Status::Ok);
    // A first pass at 100% quality with the same quant table must reproduce
    // the classic RemoteFX tile decode of the same coefficients.
    rtsc::proto::RfxTile classic;
    classic.y_data = y;
    classic.cb_data = cb;
    classic.cr_data = cr;
    std::vector<uint8_t> ref(static_cast<size_t>(rtsc::proto::kRfxTilePixels) * 4,
                             0);
    CHECK(rtsc::proto::RfxDecodeTile(classic, quant, quant, quant, ref.data()) ==
          rtsc::proto::Status::Ok);
    CHECK(out == ref);
}

// A tile whose Cb/Cr streams are short must be rejected, not decoded with
// whatever coefficients the RLGR reader happened to produce.
RTSC_TEST(progressive_tile_simple_short_stream_need_more_data) {
    std::vector<int16_t> coeff(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                               0);
    coeff[4032] = 64;
    std::vector<uint8_t> y;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::ProgressiveTile tile;
    tile.y_data = y;
    tile.cb_data = {0x00};  // far too short for 4096 coefficients
    tile.cr_data = y;
    const rtsc::proto::RfxQuant quant;
    std::vector<uint8_t> out(static_cast<size_t>(rtsc::proto::kRfxTilePixels) *
                                 4,
                             0);
    CHECK(rtsc::proto::RfxDecodeProgressiveTileSimple(tile, quant, quant, quant,
                                                     out.data()) ==
          rtsc::proto::Status::NeedMoreData);
}

// SRL ([MS-RDPEGFX] 3.2.8.1.5.2): the zero run-length engine is the RLGR one
// with KP initialised to 8 (K = 1); nonzero values are unary-coded (no
// Golomb-Rice). These vectors are the reference implementation's own tests,
// transposed to this codec's signature (one decoder per stream, state
// retained across calls is exercised by the round-trip test).
RTSC_TEST(progressive_srl_reference_vectors) {
    // KP=8 -> K=1. Bits: zero run 0 ("10"), positive sign "0", magnitude 3
    // ("001").
    {
        const uint8_t raw[2] = {0x84, 0x00};
        std::vector<int16_t> out;
        CHECK(rtsc::proto::RfxSrlDecode(raw, sizeof(raw), 1, 4, out) ==
              rtsc::proto::Status::Ok);
        CHECK(out == std::vector<int16_t>{3});
    }
    // A two-zero run ("010") then a positive magnitude-one value.
    {
        const uint8_t raw[2] = {0x48, 0x00};
        std::vector<int16_t> out;
        CHECK(rtsc::proto::RfxSrlDecode(raw, sizeof(raw), 3, 4, out) ==
              rtsc::proto::Status::Ok);
        CHECK(out == std::vector<int16_t>({0, 0, 1}));
    }
    // The unary terminator is omitted for the maximum magnitude: zero run 0,
    // negative sign, six unary zeros for -7 (3-bit band).
    {
        const uint8_t raw[3] = {0xA0, 0x00, 0x00};
        std::vector<int16_t> out;
        CHECK(rtsc::proto::RfxSrlDecode(raw, sizeof(raw), 1, 3, out) ==
              rtsc::proto::Status::Ok);
        CHECK(out == std::vector<int16_t>{-7});
    }
    // Bits past the end read as zeros (FreeRDP tolerance): positive sign then
    // unary zeros up to the 4-bit maximum.
    {
        const uint8_t raw[2] = {0x80, 0x00};
        std::vector<int16_t> out;
        CHECK(rtsc::proto::RfxSrlDecode(raw, sizeof(raw), 1, 4, out) ==
              rtsc::proto::Status::Ok);
        CHECK(out == std::vector<int16_t>{15});
    }
}

// The encoder is the decoder's inverse (round trip).
RTSC_TEST(progressive_srl_round_trip) {
    const std::vector<int16_t> original = {0, 0, 1, -1, 0, 3};
    std::vector<uint8_t> encoded;
    rtsc::proto::RfxSrlEncode(original, 4, encoded);
    // The reference implementation produces 0x4F 0x44 0x00 for this input.
    CHECK(encoded == std::vector<uint8_t>({0x4F, 0x44, 0x00}));
    std::vector<int16_t> decoded;
    CHECK(rtsc::proto::RfxSrlDecode(encoded.data(), encoded.size(),
                                    original.size(), 4, decoded) ==
          rtsc::proto::Status::Ok);
    CHECK(decoded == original);
}

// A magnitude past the band's bit width is rejected, not silently truncated.
RTSC_TEST(progressive_srl_magnitude_out_of_range) {
    // 8 does not fit in a 3-bit band (max 7). The encoder emits the run header
    // for the zero run it accumulated, but no magnitude bits: the value is
    // skipped, so the stream carries no decodable value.
    const std::vector<int16_t> too_big = {8};
    std::vector<uint8_t> encoded;
    rtsc::proto::RfxSrlEncode(too_big, 3, encoded);
    // The run header for the single skipped value is a whole byte (0x80: a
    // run of 0 zeros followed by a nonzero value), then the trailing zero
    // byte. No magnitude bits follow the header.
    CHECK(encoded.size() == 2);
    CHECK((encoded[0] & 0x80) != 0);
    CHECK(encoded[1] == 0x00);
    // A 16-bit width is outside the SRL range (1..15).
    std::vector<int16_t> out;
    CHECK(rtsc::proto::RfxSrlDecode(nullptr, 0, 1, 16, out) ==
          rtsc::proto::Status::InvalidField);
    CHECK(rtsc::proto::RfxSrlDecode(nullptr, 0, 1, 0, out) ==
          rtsc::proto::Status::InvalidField);
}

// An upgrade pass refines a zero-DAS coefficient from the SRL stream and a
// nonzero-DAS coefficient from the raw stream ([MS-RDPEGFX] 3.3.8.2.1.2).
// The bit positions are in progressive band order; HL1 is index 7.
RTSC_TEST(progressive_upgrade_component_zero_das_from_srl) {
    rtsc::proto::RfxProgressiveComponent comp;
    comp.coefficients.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                             0);
    comp.sign.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels), 0);
    // HL1 (band 7) BitPos 4 -> 2: two refinement bits per coefficient.
    uint8_t prev[10] = {0, 0, 0, 0, 0, 0, 0, 4, 0, 0};
    uint8_t curr[10] = {0, 0, 0, 0, 0, 0, 0, 2, 0, 0};
    // SRL: zero run 0 ("10"), positive sign "0", magnitude 1 ("01").
    const uint8_t srl[2] = {0x84, 0x00};
    const uint8_t raw[1] = {0x00};
    CHECK(rtsc::proto::RfxProgressiveUpgradeComponent(
              srl, sizeof(srl), raw, sizeof(raw), prev, curr, comp) ==
          rtsc::proto::Status::Ok);
    // HL1 occupies coefficients 0..1023; the SRL stream refines the first
    // zero-DAS position. 0x84 decodes to +3 under a 2-bit band (the unary
    // bits are 0,0,1), so 3 << 2 = 12.
    CHECK(comp.coefficients[0] == 12);
    CHECK(comp.sign[0] == 1);
}

// A nonzero-DAS coefficient is refined from the raw stream, with the sign
// deciding add or subtract.
RTSC_TEST(progressive_upgrade_component_nonzero_das_from_raw) {
    rtsc::proto::RfxProgressiveComponent comp;
    comp.coefficients.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                             0);
    comp.sign.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels), 1);
    // HL1 (band 7) BitPos 4 -> 2: two refinement bits per coefficient.
    uint8_t prev[10] = {0, 0, 0, 0, 0, 0, 0, 4, 0, 0};
    uint8_t curr[10] = {0, 0, 0, 0, 0, 0, 0, 2, 0, 0};
    const uint8_t srl[1] = {0x00};
    // Raw: magnitude 1 in two bits ("01").
    const uint8_t raw[1] = {0x40};
    CHECK(rtsc::proto::RfxProgressiveUpgradeComponent(
              srl, sizeof(srl), raw, sizeof(raw), prev, curr, comp) ==
          rtsc::proto::Status::Ok);
    // Positive DAS adds: 1 << 2 = 4.
    CHECK(comp.coefficients[0] == 4);
}

// A TILE_FIRST decodes into the same DecDwtQ as a TILE_SIMPLE at full quality
// and reconstructs to the same pixels ([MS-RDPEGFX] 3.3.8.2.1.1: at 100%
// quality PQF is 1 and DTS equals DwtQ).
RTSC_TEST(progressive_tile_first_equals_simple_at_full_quality) {
    std::vector<int16_t> coeff(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                               0);
    coeff[4032] = 64;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::RfxRlgr1Encode(coeff, cb);
    rtsc::proto::RfxRlgr1Encode(coeff, cr);

    rtsc::proto::ProgressiveTile first;
    first.type = rtsc::proto::ProgressiveBlockType::kTileFirst;
    first.y_data = y;
    first.cb_data = cb;
    first.cr_data = cr;

    // All-zero progressive BitPos: the progressive dequantization is a no-op.
    uint8_t prog_bit_pos[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    rtsc::proto::RfxProgressiveTileState state;
    CHECK(rtsc::proto::RfxDecodeProgressiveTileFirst(first, prog_bit_pos,
                                                     state) ==
          rtsc::proto::Status::Ok);
    // The retained coefficients equal the classic packed tile.
    std::vector<int16_t> ref_coeff(static_cast<size_t>(
                                       rtsc::proto::kRfxTilePixels),
                                   0);
    rtsc::proto::RfxRlgr1Decode(y.data(), y.size(),
                                rtsc::proto::kRfxTilePixels, ref_coeff);
    rtsc::proto::RfxDifferentialDecode(ref_coeff.data() + 4032, 64);
    CHECK(state.y.coefficients == ref_coeff);
    // The DC coefficient is positive, so its DAS sign is +1.
    CHECK(state.y.sign[4032] == 1);

    // Reconstructing must reproduce the classic tile decode.
    const rtsc::proto::RfxQuant quant;  // all 6
    std::vector<uint8_t> out(static_cast<size_t>(rtsc::proto::kRfxTilePixels) *
                                 4,
                             0);
    rtsc::proto::RfxProgressiveReconstruct(state, quant, quant, quant,
                                           out.data());
    rtsc::proto::ProgressiveTile simple;
    simple.type = rtsc::proto::ProgressiveBlockType::kTileSimple;
    simple.y_data = y;
    simple.cb_data = cb;
    simple.cr_data = cr;
    std::vector<uint8_t> ref(static_cast<size_t>(rtsc::proto::kRfxTilePixels) *
                                 4,
                             0);
    CHECK(rtsc::proto::RfxDecodeProgressiveTileSimple(simple, quant, quant,
                                                      quant, ref.data()) ==
          rtsc::proto::Status::Ok);
    CHECK(out == ref);
}

// BitPos is a 4-bit wire field: RFX_COMPONENT_CODEC_QUANT packs ten values as
// nibbles ([MS-RDPEGFX] 2.2.4.2.1.5.2), and the client unpacks them with
// `& 0x0F` / `>> 4` (graphics.cpp:1531). The public entry point takes a
// `uint8_t*` though, so 16..255 are representable, and each value is used
// directly as a shift amount in ProgressiveDequantizeComponent -- 1 << 200 is
// undefined behaviour that happens before any pixel is written.
RTSC_TEST(progressive_tile_first_rejects_out_of_range_bit_pos) {
    std::vector<int16_t> coeff(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                               0);
    coeff[4032] = 64;
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::RfxRlgr1Encode(coeff, cb);
    rtsc::proto::RfxRlgr1Encode(coeff, cr);
    rtsc::proto::ProgressiveTile first;
    first.type = rtsc::proto::ProgressiveBlockType::kTileFirst;
    first.y_data = y;
    first.cb_data = cb;
    first.cr_data = cr;
    for (uint8_t bad : {static_cast<uint8_t>(16), static_cast<uint8_t>(31),
                        static_cast<uint8_t>(200)}) {
        uint8_t pos[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        pos[7] = bad;
        rtsc::proto::RfxProgressiveTileState state;
        CHECK(rtsc::proto::RfxDecodeProgressiveTileFirst(first, pos, state) ==
              rtsc::proto::Status::InvalidField);
    }
}

// The upgrade pass validates only the bit *difference* (num_bits <= 15) but
// then shifts by curr_bit_pos itself. prev=200 / curr=190 yields a legal
// 10-bit difference while the shift amount is far outside the 4-bit wire
// range, so the same undefined behaviour is reachable through this entry.
RTSC_TEST(progressive_upgrade_rejects_out_of_range_bit_pos) {
    rtsc::proto::RfxProgressiveComponent comp;
    comp.coefficients.assign(
        static_cast<size_t>(rtsc::proto::kRfxTilePixels), 0);
    comp.sign.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels), 0);
    const uint8_t srl[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t raw[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    for (uint8_t bad : {static_cast<uint8_t>(16), static_cast<uint8_t>(190),
                        static_cast<uint8_t>(200)}) {
        uint8_t prev[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        uint8_t curr[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        prev[7] = bad;
        curr[7] = static_cast<uint8_t>(bad - 10);
        comp.coefficients.assign(
            static_cast<size_t>(rtsc::proto::kRfxTilePixels), 0);
        comp.sign.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels), 0);
        CHECK(rtsc::proto::RfxProgressiveUpgradeComponent(
                  srl, sizeof(srl), raw, sizeof(raw), prev, curr, comp) ==
              rtsc::proto::Status::InvalidField);
    }
}

RTSC_TEST(progressive_accepts_in_range_bit_pos) {
    // A 4-bit BitPos (0..15) must keep working through both entry points: the
    // guard must bound the shift, not forbid progressive decoding.
    std::vector<int16_t> coeff(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                               0);
    coeff[4032] = 64;
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::RfxRlgr1Encode(coeff, cb);
    rtsc::proto::RfxRlgr1Encode(coeff, cr);
    rtsc::proto::ProgressiveTile first;
    first.type = rtsc::proto::ProgressiveBlockType::kTileFirst;
    first.y_data = y;
    first.cb_data = cb;
    first.cr_data = cr;
    uint8_t pos[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    pos[7] = 15;
    rtsc::proto::RfxProgressiveTileState state;
    CHECK(rtsc::proto::RfxDecodeProgressiveTileFirst(first, pos, state) ==
          rtsc::proto::Status::Ok);
    // And the upgrade pass still applies a legal 4-bit pair.
    rtsc::proto::RfxProgressiveComponent comp;
    comp.coefficients.assign(
        static_cast<size_t>(rtsc::proto::kRfxTilePixels), 0);
    comp.sign.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels), 1);
    uint8_t prev[10] = {0, 0, 0, 0, 0, 0, 0, 12, 0, 0};
    uint8_t curr[10] = {0, 0, 0, 0, 0, 0, 0, 10, 0, 0};
    const uint8_t raw[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t srl[1] = {0x00};
    CHECK(rtsc::proto::RfxProgressiveUpgradeComponent(
              srl, sizeof(srl), raw, sizeof(raw), prev, curr, comp) ==
          rtsc::proto::Status::Ok);
}
// batch668: [MS-RDPEGFX] "Extra Quantization" defines BitPos(0%) = 15 as
// legal, so a first pass may legitimately shift a coefficient by 15. The
// product is a DecDwtQ value that must survive the int16 domain: coercing the
// widened int32 back with static_cast truncates instead of saturating, so a
// coefficient of 64 in LL3 became 0 (64 << 15 = 2097152 -> int16 0). That is
// a silent picture corruption on a conformant stream, not a malformed one.
// IronRDP clamps to the i16 range for exactly this reason.
RTSC_TEST(progressive_first_pass_saturates_instead_of_truncating) {
    std::vector<int16_t> coeff(static_cast<size_t>(rtsc::proto::kRfxTilePixels),
                               0);
    coeff[4032] = 64;  // LL3, first coefficient
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::RfxRlgr1Encode(coeff, cb);
    rtsc::proto::RfxRlgr1Encode(coeff, cr);
    rtsc::proto::ProgressiveTile first;
    first.type = rtsc::proto::ProgressiveBlockType::kTileFirst;
    first.y_data = y;
    first.cb_data = cb;
    first.cr_data = cr;
    uint8_t pos[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    pos[0] = 15;  // LL3 BitPos at the 0% chunk
    rtsc::proto::RfxProgressiveTileState state;
    CHECK(rtsc::proto::RfxDecodeProgressiveTileFirst(first, pos, state) ==
          rtsc::proto::Status::Ok);
    // 64 << 15 overflows int16: the value must clamp to INT16_MAX, not wrap.

    CHECK(state.y.coefficients[4032] == 32767);
}

// batch668: the upgrade pass has the same truncation. curr_bit_pos is a legal
// 4-bit value (0..15), so an existing coefficient plus a shifted delta can
// exceed int16. Saturation is required here too.
RTSC_TEST(progressive_upgrade_saturates_instead_of_truncating) {
    rtsc::proto::RfxProgressiveComponent comp;
    comp.coefficients.assign(
        static_cast<size_t>(rtsc::proto::kRfxTilePixels), 0);
    comp.sign.assign(static_cast<size_t>(rtsc::proto::kRfxTilePixels), 1);
    // LL3 (band 0) refines from BitPos 15 to 14: one raw bit, worth 1 << 14.
    comp.coefficients[4032] = 32760;
    uint8_t prev[10] = {15, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    uint8_t curr[10] = {14, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    // One raw bit set: the refinement delta is 1 << 14 = 16384.
    const uint8_t raw[1] = {0x80};
    const uint8_t srl[1] = {0x00};
    CHECK(rtsc::proto::RfxProgressiveUpgradeComponent(
              srl, sizeof(srl), raw, sizeof(raw), prev, curr, comp) ==
          rtsc::proto::Status::Ok);
    CHECK(comp.coefficients[4032] == 32767);
}

int main() { return ::rtsc::test::run_all("rtsc_rfx_progressive_tests"); }
