// RemoteFX message-block parser ([MS-RDPRFX] 2.2.2.1).
//
// The parser walks the RemoteFX encode-message stream carried by a Stream
// Surface Bits Surface Command (TS_RFX_SYNC, CODEC_VERSIONS, CHANNELS, CONTEXT,
// FRAME_BEGIN, REGION, TILESET, FRAME_END). It validates the TS_RFX_BLOCKT
// header, the WBT_* subtypes, the channel/codec ids and the fixed message
// payloads, and rejects a truncated or malformed stream rather than guessing a
// length.

#include "rtsc/proto/rfx.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::DecodeRfxMessages;
using rtsc::proto::RfxBlock;
using rtsc::proto::RfxBlockType;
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
    // WBT_SYNC (0xCCC0): magic WF_MAGIC (0xCACCACCA) + version 0x0100.
    return Block(0xCCC0, 12, {0xCA, 0xAC, 0xCC, 0xCA, 0x00, 0x01});
}

std::vector<uint8_t> CodecVersions() {
    // WBT_CODEC_VERSIONS (0xCCC1): numCodecs=1 + codecId=1 + version=0x0100.
    return Block(0xCCC1, 10, {0x01, 0x01, 0x00, 0x01});
}

std::vector<uint8_t> Channels(uint16_t width, uint16_t height) {
    // WBT_CHANNELS (0xCCC2): numChannels=1 + channelId=0 + width + height.
    return Block(0xCCC2, 12,
                 {0x01, 0x00, static_cast<uint8_t>(width),
                  static_cast<uint8_t>(width >> 8),
                  static_cast<uint8_t>(height),
                  static_cast<uint8_t>(height >> 8)});
}

std::vector<uint8_t> Context() {
    // WBT_CONTEXT (0xCCC3): codecId=1 + channelId=0xFF + ctxId=0 +
    // tileSize=0x0040 + properties (flags=0, cct=1, xft=1, et=1, qt=1).
    // The block carries one trailing padding byte so blockLen (16) covers the
    // 6-byte header plus the 10-byte CodecChannelT+ctxId+tileSize+properties.
    return Block(0xCCC3, 16,
                 {0x01, 0xFF, 0x00, 0x40, 0x00, 0x87, 0x21, 0x00, 0x00, 0x00});
}

std::vector<uint8_t> FrameBegin(uint32_t frame_idx, uint16_t num_regions) {
    // WBT_FRAME_BEGIN (0xCCC4): codecId=1 + channelId=0 + frameIdx +
    // numRegions.
    return Block(0xCCC4, 14,
                 {0x01, 0x00, static_cast<uint8_t>(frame_idx),
                  static_cast<uint8_t>(frame_idx >> 8),
                  static_cast<uint8_t>(frame_idx >> 16),
                  static_cast<uint8_t>(frame_idx >> 24),
                  static_cast<uint8_t>(num_regions),
                  static_cast<uint8_t>(num_regions >> 8)});
}

std::vector<uint8_t> FrameEnd() {
    // WBT_FRAME_END (0xCCC5): codecId=1 + channelId=0.
    return Block(0xCCC5, 8, {0x01, 0x00});
}

std::vector<uint8_t> Region() {
    // WBT_REGION (0xCCC6): codecId=1 + channelId=0 + regionFlags=1 +
    // numRects=1 + rect(x=0,y=0,w=10,h=10) + regionType=0xCAC1 +
    // numTilesets=1.
    std::vector<uint8_t> payload = {0x01, 0x00, 0x01, 0x01, 0x00};
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x0A, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    payload.push_back(0xC1);
    payload.push_back(0xCA);
    payload.push_back(0x01);
    payload.push_back(0x00);
    return Block(0xCCC6, 6 + static_cast<uint32_t>(payload.size()), payload);
}

}  // namespace

RTSC_TEST(rfx_parse_header_only) {
    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    add(Sync());
    add(CodecVersions());
    add(Channels(1280, 1024));
    add(Context());

    std::vector<RfxBlock> blocks;
    const Status st = DecodeRfxMessages(stream.data(), stream.size(), blocks);
    CHECK_EQ(static_cast<int>(st), static_cast<int>(Status::Ok));
    CHECK_EQ(blocks.size(), static_cast<size_t>(4));
    CHECK_EQ(static_cast<uint16_t>(blocks[0].type), static_cast<uint16_t>(RfxBlockType::kSync));
    CHECK_EQ(blocks[0].length, static_cast<uint32_t>(12));
    CHECK_EQ(static_cast<uint16_t>(blocks[1].type), static_cast<uint16_t>(RfxBlockType::kCodecVersions));
    CHECK_EQ(static_cast<uint16_t>(blocks[2].type), static_cast<uint16_t>(RfxBlockType::kChannels));
    CHECK_EQ(blocks[2].channel_width, static_cast<uint16_t>(1280));
    CHECK_EQ(blocks[2].channel_height, static_cast<uint16_t>(1024));
    CHECK_EQ(static_cast<uint16_t>(blocks[3].type), static_cast<uint16_t>(RfxBlockType::kContext));
    CHECK_EQ(blocks[3].tile_size, static_cast<uint16_t>(64));
}
RTSC_TEST(rfx_parse_frame_with_region) {
    std::vector<uint8_t> stream;
    auto add = [&stream](const std::vector<uint8_t>& b) {
        stream.insert(stream.end(), b.begin(), b.end());
    };
    add(Sync());
    add(FrameBegin(3, 1));
    add(Region());
    add(FrameEnd());

    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) == Status::Ok);
    CHECK_EQ(blocks.size(), static_cast<size_t>(4));
    CHECK_EQ(static_cast<uint16_t>(blocks[1].type), static_cast<uint16_t>(RfxBlockType::kFrameBegin));
    CHECK_EQ(blocks[1].frame_index, static_cast<uint32_t>(3));
    CHECK_EQ(blocks[1].num_regions, static_cast<uint16_t>(1));
    CHECK_EQ(static_cast<uint16_t>(blocks[2].type), static_cast<uint16_t>(RfxBlockType::kRegion));
    CHECK_EQ(static_cast<uint16_t>(blocks[3].type), static_cast<uint16_t>(RfxBlockType::kFrameEnd));
}

RTSC_TEST(rfx_truncated_header_need_more_data) {
    const std::vector<uint8_t> stream = {0xC0, 0xCC, 0x0C, 0x00};
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::NeedMoreData);
}

RTSC_TEST(rfx_truncated_payload_need_more_data) {
    // Declares 12 bytes but carries only the 6-byte header.
    const std::vector<uint8_t> stream = {0xC0, 0xCC, 0x0C, 0x00,
                                         0x00, 0x00};
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::NeedMoreData);
}

RTSC_TEST(rfx_unknown_block_type_invalid_field) {
    const std::vector<uint8_t> stream = {0x00, 0x00, 0x06, 0x00,
                                         0x00, 0x00};
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(rfx_sync_bad_magic_invalid_field) {
    const std::vector<uint8_t> stream =
        Block(0xCCC0, 12, {0x00, 0x00, 0x00, 0x00, 0x00, 0x01});
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(rfx_sync_bad_version_invalid_field) {
    const std::vector<uint8_t> stream =
        Block(0xCCC0, 12, {0xCA, 0xAC, 0xCC, 0xCA, 0x00, 0x02});
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(rfx_codec_versions_must_be_one_invalid_field) {
    const std::vector<uint8_t> stream =
        Block(0xCCC1, 10, {0x00, 0x01, 0x00, 0x01});
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(rfx_context_bad_channel_invalid_field) {
    // WBT_CONTEXT requires channelId = 0xFF.
    const std::vector<uint8_t> stream =
        Block(0xCCC3, 16, {0x01, 0x00, 0x00, 0x40, 0x00, 0x87, 0x21, 0x00, 0x00, 0x00});
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(rfx_context_bad_tile_size_invalid_field) {
    const std::vector<uint8_t> stream =
        Block(0xCCC3, 16, {0x01, 0xFF, 0x00, 0x20, 0x00, 0x87, 0x21, 0x00, 0x00, 0x00});
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(rfx_region_bad_num_tilesets_invalid_field) {
    std::vector<uint8_t> payload = {0x01, 0x00, 0x01, 0x01, 0x00};
    const uint8_t rect[8] = {0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x0A, 0x00};
    payload.insert(payload.end(), rect, rect + 8);
    payload.push_back(0xC1);
    payload.push_back(0xCA);
    payload.push_back(0x00);  // numTilesets must be 1
    payload.push_back(0x00);
    const std::vector<uint8_t> stream =
        Block(0xCCC6, 6 + static_cast<uint32_t>(payload.size()), payload);
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

RTSC_TEST(rfx_block_len_below_header_invalid_field) {
    // blockLen must include the 6-byte TS_RFX_BLOCKT.
    const std::vector<uint8_t> stream = {0xC0, 0xCC, 0x05, 0x00,
                                         0x00, 0x00};
    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(stream.data(), stream.size(), blocks) ==
          Status::InvalidField);
}

int main() { return ::rtsc::test::run_all("rtsc_rfx_tests"); }
