// RemoteFX message-block parser ([MS-RDPRFX] 2.2.2.1).

#include "rtsc/proto/rfx.h"

namespace rtsc::proto {

namespace {

// Reads a 16-bit little-endian value from `data` at `pos` when `size` allows.
bool ReadU16(const uint8_t* data, size_t size, size_t pos, uint16_t& out) {
    if (pos + 2 > size) return false;
    out = static_cast<uint16_t>(data[pos] |
                                (static_cast<uint16_t>(data[pos + 1]) << 8));
    return true;
}

// TS_RFX_BLOCKT is blockType(2) + blockLen(4). Returns false when the header
// is truncated.
bool ReadBlockHeader(const uint8_t* data, size_t size, size_t pos,
                     RfxBlockType& type, uint32_t& length) {
    uint16_t raw_type = 0;
    if (!ReadU16(data, size, pos, raw_type)) return false;
    if (pos + 6 > size) return false;
    length = static_cast<uint32_t>(data[pos + 2]) |
             (static_cast<uint32_t>(data[pos + 3]) << 8) |
             (static_cast<uint32_t>(data[pos + 4]) << 16) |
             (static_cast<uint32_t>(data[pos + 5]) << 24);
    switch (raw_type) {
        case 0xCCC0: type = RfxBlockType::kSync; break;
        case 0xCCC1: type = RfxBlockType::kCodecVersions; break;
        case 0xCCC2: type = RfxBlockType::kChannels; break;
        case 0xCCC3: type = RfxBlockType::kContext; break;
        case 0xCCC4: type = RfxBlockType::kFrameBegin; break;
        case 0xCCC5: type = RfxBlockType::kFrameEnd; break;
        case 0xCCC6: type = RfxBlockType::kRegion; break;
        case 0xCCC7: type = RfxBlockType::kTileset; break;
        case 0xCAC3: type = RfxBlockType::kTile; break;
        default: return true;  // type is left at kSync; caller rejects it
    }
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
        case 0xCAC3:
            return true;
        default:
            return false;
    }
}

// Reads the TS_RFX_CODEC_CHANNELT extension (codecId + channelId) that the
// WBT_* subtypes carry. `expected_channel` is 0xFF for WBT_CONTEXT and 0x00
// for the other channel-scoped messages.
bool ReadChannelIds(const uint8_t* data, size_t size, size_t pos,
                    uint8_t expected_channel, RfxBlock& out) {
    if (pos + 2 > size) return false;
    out.codec_id = data[pos];
    out.channel_id = data[pos + 1];
    // [MS-RDPRFX] 2.2.2.1.2: codecId MUST be 0x01.
    if (out.codec_id != 0x01) return false;
    if (out.channel_id != expected_channel) return false;
    return true;
}

}  // namespace

Status DecodeRfxMessages(const uint8_t* data, size_t size,
                         std::vector<RfxBlock>& out) {
    out.clear();
    if (data == nullptr) return Status::NeedMoreData;

    size_t pos = 0;
    while (pos < size) {
        if (pos + 2 > size) return Status::NeedMoreData;
        const uint16_t raw_type =
            static_cast<uint16_t>(data[pos] |
                                  (static_cast<uint16_t>(data[pos + 1]) << 8));
        if (!IsKnownBlockType(raw_type)) return Status::InvalidField;

        RfxBlockType type = RfxBlockType::kSync;
        uint32_t length = 0;
        if (!ReadBlockHeader(data, size, pos, type, length)) {
            return Status::NeedMoreData;
        }
        // blockLen includes the 6-byte TS_RFX_BLOCKT.
        if (length < 6) return Status::InvalidField;
        if (length > size - pos) return Status::NeedMoreData;

        RfxBlock block;
        block.type = type;
        block.length = length;
        size_t payload = pos + 6;
        size_t payload_end = pos + length;

        switch (type) {
            case RfxBlockType::kSync: {
                // magic(4) + version(2).
                if (payload + 6 > payload_end) return Status::InvalidField;
                const uint32_t magic = static_cast<uint32_t>(data[payload]) |
                                       (static_cast<uint32_t>(data[payload + 1])
                                        << 8) |
                                       (static_cast<uint32_t>(data[payload + 2])
                                        << 16) |
                                       (static_cast<uint32_t>(data[payload + 3])
                                        << 24);
                if (magic != kRfxMagic) return Status::InvalidField;
                uint16_t version = 0;
                if (!ReadU16(data, payload_end, payload + 4, version)) {
                    return Status::InvalidField;
                }
                if (version != kRfxVersion10) return Status::InvalidField;
                break;
            }
            case RfxBlockType::kCodecVersions: {
                // numCodecs(1) + codecId(1) + version(2).
                if (payload + 4 > payload_end) return Status::InvalidField;
                if (data[payload] != 0x01) return Status::InvalidField;
                if (data[payload + 1] != 0x01) return Status::InvalidField;
                uint16_t version = 0;
                if (!ReadU16(data, payload_end, payload + 2, version)) {
                    return Status::InvalidField;
                }
                if (version != kRfxVersion10) return Status::InvalidField;
                break;
            }
            case RfxBlockType::kChannels: {
                // numChannels(1) + channelId(1) + width(2) + height(2).
                if (payload + 6 > payload_end) return Status::InvalidField;
                if (data[payload] == 0x00) return Status::InvalidField;
                if (data[payload + 1] != 0x00) return Status::InvalidField;
                uint16_t width = 0;
                uint16_t height = 0;
                if (!ReadU16(data, payload_end, payload + 2, width) ||
                    !ReadU16(data, payload_end, payload + 4, height)) {
                    return Status::InvalidField;
                }
                block.channel_width = width;
                block.channel_height = height;
                break;
            }
            case RfxBlockType::kContext: {
                // codecId(1) + channelId(1) + ctxId(1) + tileSize(2) +
                // properties(2).
                if (payload + 4 > payload_end) return Status::NeedMoreData;
                if (!ReadChannelIds(data, payload_end, payload, 0xFF, block)) {
                    return Status::InvalidField;
                }
                size_t at = payload + 2;
                if (at + 5 > payload_end) return Status::InvalidField;
                if (!ReadU16(data, payload_end, at + 1, block.tile_size)) {
                    return Status::InvalidField;
                }
                if (block.tile_size != kRfxTileSize) {
                    return Status::InvalidField;
                }
                if (!ReadU16(data, payload_end, at + 3, block.properties)) {
                    return Status::InvalidField;
                }
                break;
            }
            case RfxBlockType::kFrameBegin: {
                // codecId(1) + channelId(1) + frameIdx(4) + numRegions(2).
                if (payload + 4 > payload_end) return Status::NeedMoreData;
                if (!ReadChannelIds(data, payload_end, payload, 0x00, block)) {
                    return Status::InvalidField;
                }
                size_t at = payload + 2;
                if (at + 6 > payload_end) return Status::InvalidField;
                block.frame_index = static_cast<uint32_t>(data[at]) |
                                    (static_cast<uint32_t>(data[at + 1]) << 8) |
                                    (static_cast<uint32_t>(data[at + 2]) << 16) |
                                    (static_cast<uint32_t>(data[at + 3]) << 24);
                if (!ReadU16(data, payload_end, at + 4, block.num_regions)) {
                    return Status::InvalidField;
                }
                break;
            }
            case RfxBlockType::kFrameEnd: {
                // codecId(1) + channelId(1).
                if (payload + 2 > payload_end) return Status::NeedMoreData;
                if (!ReadChannelIds(data, payload_end, payload, 0x00, block)) {
                    return Status::InvalidField;
                }
                break;
            }
            case RfxBlockType::kRegion: {
                // codecId(1) + channelId(1) + regionFlags(1) + numRects(2) +
                // rects(8 each) + regionType(2) + numTilesets(2).
                if (payload + 4 > payload_end) return Status::NeedMoreData;
                if (!ReadChannelIds(data, payload_end, payload, 0x00, block)) {
                    return Status::InvalidField;
                }
                size_t at = payload + 2;
                if (at + 5 > payload_end) return Status::InvalidField;
                if (!ReadU16(data, payload_end, at + 1, block.num_rects)) {
                    return Status::InvalidField;
                }
                at += 3;  // regionFlags(1) + numRects(2)
                at += static_cast<size_t>(block.num_rects) * 8;
                if (at + 4 > payload_end) return Status::InvalidField;
                uint16_t region_type = 0;
                if (!ReadU16(data, payload_end, at, region_type)) {
                    return Status::InvalidField;
                }
                if (region_type != kRfxRegionType) return Status::InvalidField;
                if (!ReadU16(data, payload_end, at + 2, block.num_tilesets)) {
                    return Status::InvalidField;
                }
                if (block.num_tilesets != 0x0001) {
                    return Status::InvalidField;
                }
                break;
            }
            case RfxBlockType::kTileset: {
                // TS_RFX_CODEC_CHANNELT(8) + subtype(2) + idx(2) +
                // properties(2) + numQuant(1) + tileSize(1) + numTiles(2) +
                // tilesDataSize(4) + quantVals + tiles.
                if (payload + 8 > payload_end) return Status::NeedMoreData;
                if (!ReadChannelIds(data, payload_end, payload, 0x00, block)) {
                    return Status::InvalidField;
                }
                size_t at = payload + 2;
                if (at + 2 > payload_end) return Status::InvalidField;
                uint16_t subtype = 0;
                if (!ReadU16(data, payload_end, at, subtype)) {
                    return Status::InvalidField;
                }
                if (subtype != kRfxSubtypeTileset) return Status::InvalidField;
                at += 4;  // subtype(2) + idx(2)
                // properties(2) + numQuant(1) + tileSize(1) + numTiles(2) +
                // tilesDataSize(4).
                if (at + 10 > payload_end) return Status::InvalidField;
                const uint8_t num_quant = data[at + 2];
                if (!ReadU16(data, payload_end, at + 4, block.num_tiles)) {
                    return Status::InvalidField;
                }
                block.tiles_data_size = static_cast<uint32_t>(data[at + 6]) |
                                        (static_cast<uint32_t>(data[at + 7])
                                         << 8) |
                                        (static_cast<uint32_t>(data[at + 8])
                                         << 16) |
                                        (static_cast<uint32_t>(data[at + 9])
                                         << 24);
                at += 10;
                // quantVals: numQuant * TS_RFX_CODEC_QUANT (5 bytes each).
                if (at + static_cast<size_t>(num_quant) * 5 > payload_end) {
                    return Status::InvalidField;
                }
                block.num_quant = num_quant;
                block.quant_data.assign(
                    data + at, data + at + static_cast<size_t>(num_quant) * 5);
                at += static_cast<size_t>(num_quant) * 5;
                if (at + block.tiles_data_size > payload_end) {
                    return Status::InvalidField;
                }
                block.tiles_data.assign(data + at,
                                        data + at + block.tiles_data_size);
                break;
            }
            case RfxBlockType::kTile: {
                // CBT_TILE: TS_RFX_CODEC_CHANNELT(8) + quantIdxY/Cb/Cr(3) +
                // xIdx(2) + yIdx(2) + YLen(2) + CbLen(2) + CrLen(2) + data.
                if (payload + 8 > payload_end) return Status::NeedMoreData;
                if (!ReadChannelIds(data, payload_end, payload, 0x00, block)) {
                    return Status::InvalidField;
                }
                if (payload + 19 > payload_end) return Status::InvalidField;
                break;
            }
        }

        out.push_back(block);
        pos += length;
    }
    return Status::Ok;
}

}  // namespace rtsc::proto
