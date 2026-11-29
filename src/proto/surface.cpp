// Surface Commands framing ([MS-RDPBCGR] 2.2.9.2).
//
// TS_SURFCMD is `cmdType(2) + cmdData(variable)`; there is no cmdLength field.
// The length of cmdData is implied by the command type, so each command parser
// knows exactly how many bytes to consume and a truncated command is rejected
// instead of being guessed at.

#include "rtsc/proto/surface.h"

namespace rtsc::proto {

namespace {

// TS_BITMAP_DATA_EX fixed part: bpp(1) + flags(1) + reserved(1) + codecID(1) +
// width(2) + height(2) + bitmapDataLength(4) = 12 bytes.
constexpr size_t kExtendedBitmapFixedSize = 12;
constexpr uint8_t kExCompressedBitmapHeaderPresent = 0x01;

// Consumes a TS_BITMAP_DATA_EX and returns the number of bytes it occupied, or
// 0 when the buffer is too short or declares more data than remains.
size_t ParseExtendedBitmapData(const uint8_t* data, size_t size,
                               std::vector<uint8_t>* out) {
    if (size < kExtendedBitmapFixedSize) return 0;
    const uint8_t flags = data[1];
    const uint32_t data_length = static_cast<uint32_t>(data[8]) |
                                 (static_cast<uint32_t>(data[9]) << 8) |
                                 (static_cast<uint32_t>(data[10]) << 16) |
                                 (static_cast<uint32_t>(data[11]) << 24);
    size_t offset = kExtendedBitmapFixedSize;
    if ((flags & kExCompressedBitmapHeaderPresent) != 0) {
        // TS_COMPRESSED_BITMAP_HEADER_EX: highUniqueId(4) + lowUniqueId(4) +
        // tmMilliseconds(8) + tmSeconds(8) = 24 bytes.
        if (offset + 24 > size) return 0;
        offset += 24;
    }
    if (data_length > size - offset) return 0;
    out->assign(data, data + offset + data_length);
    return offset + data_length;
}

}  // namespace

Status ParseSurfaceCommands(const uint8_t* data, size_t size,
                            std::vector<SurfaceCommand>& out) {
    out.clear();
    if (data == nullptr) return Status::NeedMoreData;

    size_t pos = 0;
    while (pos < size) {
        if (pos + 2 > size) return Status::InvalidLength;
        const uint16_t type =
            static_cast<uint16_t>(data[pos] | (data[pos + 1] << 8));
        pos += 2;

        SurfaceCommand cmd;
        cmd.cmd_type = type;
        size_t consumed = 0;
        switch (type) {
            case kSetSurfaceBits:
            case kStreamSurfaceBits: {
                // destLeft(2) + destTop(2) + destRight(2) + destBottom(2) +
                // TS_BITMAP_DATA_EX. The rectangle is protocol framing, not
                // part of cmdData; cmdData is the TS_BITMAP_DATA_EX alone.
                if (pos + 8 > size) return Status::InvalidLength;
                cmd.dest_left = static_cast<int16_t>(
                    static_cast<uint16_t>(data[pos]) |
                    (static_cast<uint16_t>(data[pos + 1]) << 8));
                cmd.dest_top = static_cast<int16_t>(
                    static_cast<uint16_t>(data[pos + 2]) |
                    (static_cast<uint16_t>(data[pos + 3]) << 8));
                const size_t rect = 8;
                const size_t bitmap = ParseExtendedBitmapData(
                    data + pos + rect, size - pos - rect, &cmd.data);
                if (bitmap == 0) return Status::InvalidLength;
                consumed = rect + bitmap;
                break;
            }
            case kFrameMarker: {
                // frameAction(2) + frameId(4).
                if (pos + 6 > size) return Status::InvalidLength;
                cmd.data.assign(data + pos, data + pos + 6);
                consumed = 6;
                break;
            }
            default:
                // 0x0002/0x0003 are unassigned, and unknown types are not
                // implemented.
                return Status::InvalidLength;
        }
        out.push_back(std::move(cmd));
        pos += consumed;
    }
    return Status::Ok;
}

}  // namespace rtsc::proto
