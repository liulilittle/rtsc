// RDPGFX protocol framing ([MS-RDPEGFX] 2.2.1 / 2.2.2).

#include "rtsc/proto/rdpgfx.h"

#include <cstddef>
#include <cstdint>

namespace rtsc::proto {

namespace {

bool ReadU16(const uint8_t* data, size_t size, size_t pos, uint16_t& out) {
    if (pos + 2 > size) return false;
    out = static_cast<uint16_t>(data[pos] |
                                (static_cast<uint16_t>(data[pos + 1]) << 8));
    return true;
}

bool ReadU32(const uint8_t* data, size_t size, size_t pos, uint32_t& out) {
    if (pos + 4 > size) return false;
    out = static_cast<uint32_t>(data[pos]) |
          (static_cast<uint32_t>(data[pos + 1]) << 8) |
          (static_cast<uint32_t>(data[pos + 2]) << 16) |
          (static_cast<uint32_t>(data[pos + 3]) << 24);
    return true;
}

bool IsKnownCmdId(uint16_t cmd) {
    switch (cmd) {
        case 0x0001:
        case 0x0002:
        case 0x0003:
        case 0x0004:
        case 0x0005:
        case 0x0006:
        case 0x0007:
        case 0x0008:
        case 0x0009:
        case 0x000A:
        case 0x000B:
        case 0x000C:
        case 0x000D:
        case 0x000E:
        case 0x000F:
        case 0x0010:
        case 0x0011:
        case 0x0012:
        case 0x0013:
        case 0x0015:
        case 0x0016:
        case 0x0017:
        case 0x0018:
            return true;
        default:
            return false;
    }
}

}  // namespace

Status RdpGfxHeader::parse(const uint8_t* data, size_t size,
                           RdpGfxHeader& out) {
    out = RdpGfxHeader{};
    if (data == nullptr || size < 8) return Status::NeedMoreData;
    uint16_t cmd = 0;
    if (!ReadU16(data, size, 0, cmd)) return Status::NeedMoreData;
    if (!IsKnownCmdId(cmd)) return Status::InvalidField;
    out.cmd_id = static_cast<RdpGfxCmdId>(cmd);
    uint16_t flags = 0;
    if (!ReadU16(data, size, 2, flags)) return Status::NeedMoreData;
    out.flags = flags;
    uint32_t length = 0;
    if (!ReadU32(data, size, 4, length)) return Status::NeedMoreData;
    // pduLength includes the 8-byte header.
    if (length < 8) return Status::InvalidLength;
    if (length > size) return Status::NeedMoreData;
    out.pdu_length = length;
    return Status::Ok;
}

Status RdpGfxCapSet::parse(const uint8_t* data, size_t size,
                           RdpGfxCapSet& out) {
    out = RdpGfxCapSet{};
    if (data == nullptr || size < 8) return Status::NeedMoreData;
    uint32_t version = 0;
    uint32_t length = 0;
    if (!ReadU32(data, size, 0, version)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 4, length)) return Status::NeedMoreData;
    if (length > size - 8) return Status::NeedMoreData;
    out.version = version;
    out.caps_data_length = length;
    out.caps_data.assign(data + 8, data + 8 + length);
    return Status::Ok;
}

Status ParseRdpGfxCapsAdvertise(const uint8_t* data, size_t size,
                                std::vector<RdpGfxCapSet>& out) {
    out.clear();
    if (data == nullptr || size < 10) return Status::NeedMoreData;

    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kCapsAdvertise) return Status::InvalidType;

    size_t at = 8;
    uint16_t count = 0;
    if (!ReadU16(data, size, at, count)) return Status::NeedMoreData;
    at += 2;
    for (uint16_t i = 0; i < count; ++i) {
        RdpGfxCapSet set;
        st = RdpGfxCapSet::parse(data + at, size - at, set);
        if (st != Status::Ok) return st;
        at += 8 + set.caps_data_length;
        out.push_back(std::move(set));
    }
    return Status::Ok;
}

Status ParseRdpGfxCapsConfirm(const uint8_t* data, size_t size,
                              RdpGfxCapSet& out) {
    out = RdpGfxCapSet{};
    if (data == nullptr || size < 16) return Status::NeedMoreData;

    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kCapsConfirm) return Status::InvalidType;

    return RdpGfxCapSet::parse(data + 8, size - 8, out);
}

namespace {

struct CapSet {
    uint32_t version;
    uint32_t length;
    uint32_t flags;
};

std::vector<uint8_t> BuildRdpGfxCapsAdvertise(const CapSet* sets, size_t count) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    uint32_t pdu_length = 8 + 2;  // header + capsSetCount
    for (size_t i = 0; i < count; ++i) {
        pdu_length += 8 + sets[i].length;
    }
    // RDPGFX_HEADER: cmdId = CAPSADVERTISE, flags = 0.
    u16(static_cast<uint16_t>(RdpGfxCmdId::kCapsAdvertise));
    u16(0);
    u32(pdu_length);
    u16(static_cast<uint16_t>(count));  // capsSetCount
    for (size_t i = 0; i < count; ++i) {
        u32(sets[i].version);
        u32(sets[i].length);
        if (sets[i].length == 4) {
            u32(sets[i].flags);
        } else {
            // VERSION101: 16 reserved bytes, all zero ([MS-RDPEGFX] 2.2.3.4).
            for (uint32_t j = 0; j < sets[i].length; ++j) {
                pdu.push_back(0);
            }
        }
    }
    return pdu;
}

}  // namespace

std::vector<uint8_t> WriteRdpGfxCapsAdvertise() {
    return WriteRdpGfxCapsAdvertiseFull(kRdpGfxCapsFlagAvcDisabled);
}

// The full 10-capset advertise with caller-selected VERSION10.x flags.
// [MS-RDPEGFX] 2.2.3.3 / 3.3.5.18: a real server confirms one of the offered
// sets; the flags of the confirmed set decide the codec path, so a set whose
// flags the server cannot accept keeps the graphics channel silent. Known-
// good clients differ in exactly this field (FreeRDP h264 builds advertise
// flags = 0, i.e. AVC enabled), which makes the flags the live byte to A/B
// on a real server (批379).
std::vector<uint8_t> WriteRdpGfxCapsAdvertiseFull(uint32_t v10_flags) {
    const CapSet sets[] = {
        {kRdpGfxCapVersion8, 4, 0},
        {kRdpGfxCapVersion81, 4, 0},
        {kRdpGfxCapVersion10, 4, v10_flags},
        // [MS-RDPEGFX] 2.2.3.4: VERSION101 carries a 16-byte reserved
        // all-zero capsData array.
        {kRdpGfxCapVersion101, 0x10, 0},
        {kRdpGfxCapVersion102, 4, v10_flags},
        // [MS-RDPEGFX] 2.2.3.6: VERSION103 reuses the VERSION10 flags with
        // SMALL_CACHE cleared.
        {kRdpGfxCapVersion103, 4, v10_flags & ~kRdpGfxCapsFlagSmallCache},
        {kRdpGfxCapVersion104, 4, v10_flags},
        {kRdpGfxCapVersion105, 4, v10_flags},
        {kRdpGfxCapVersion106, 4, v10_flags},
        {kRdpGfxCapVersion107, 4, v10_flags},
    };
    return BuildRdpGfxCapsAdvertise(sets, sizeof(sets) / sizeof(sets[0]));
}

// Builds the minimal RDPGFX_CAPS_ADVERTISE_PDU: one RDPGFX_CAPSET_VERSION8 and
// one RDPGFX_CAPSET_VERSION81, both flags = 0. This is exactly what FreeRDP
// sends by default with H.264 enabled (rdpgfx_main.c rdpgfx_send_supported_caps
// skips the whole VERSION10 block when h264 is on and AVC444 is off). A/B
// against the 10-capset advertise on a real server (批379).
std::vector<uint8_t> WriteRdpGfxCapsAdvertiseMinimal() {
    const CapSet sets[] = {
        {kRdpGfxCapVersion8, 4, 0},
        {kRdpGfxCapVersion81, 4, 0},
    };
    return BuildRdpGfxCapsAdvertise(sets, sizeof(sets) / sizeof(sets[0]));
}

std::vector<uint8_t> WriteRdpGfxCapsConfirm(uint32_t version, uint32_t flags) {
    // A version outside the RDPGFX_CAPVERSION_* set is one the client cannot
    // have advertised; [MS-RDPEGFX] 3.3.5.19 makes the client ignore it and the
    // whole graphics stream stays black.
    if (!IsKnownRdpGfxCapVersion(version)) return {};
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    // VERSION101 carries 16 reserved bytes ([MS-RDPEGFX] 2.2.3.4); every other
    // confirmed set carries exactly 4 bytes of capsData.
    const uint32_t caps_len =
        version == kRdpGfxCapVersion101 ? 0x10u : 4u;
    u16(static_cast<uint16_t>(RdpGfxCmdId::kCapsConfirm));
    u16(0);
    u32(8 + 8 + caps_len);
    u32(version);
    u32(caps_len);
    if (caps_len == 4) {
        u32(flags);
    } else {
        for (uint32_t i = 0; i < caps_len; ++i) pdu.push_back(0);
    }
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxCreateSurface(uint16_t surface_id, uint16_t width,
                                              uint16_t height,
                                              uint8_t pixel_format) {
    if (width == 0 || height == 0) return {};
    if (pixel_format != kRdpGfxPixelFormatXrgb8888 &&
        pixel_format != kRdpGfxPixelFormatArgb8888) {
        return {};
    }
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    u16(static_cast<uint16_t>(RdpGfxCmdId::kCreateSurface));
    u16(0);
    u32(8 + 2 + 2 + 2 + 1);
    u16(surface_id);
    u16(width);
    u16(height);
    pdu.push_back(pixel_format);
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxMapSurfaceToOutput(uint16_t surface_id,
                                                   uint32_t origin_x,
                                                   uint32_t origin_y) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    u16(static_cast<uint16_t>(RdpGfxCmdId::kMapSurfaceToOutput));
    u16(0);
    u32(8 + 2 + 2 + 4 + 4);
    u16(surface_id);
    u16(0);  // reserved
    u32(origin_x);
    u32(origin_y);
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxStartFrame(uint32_t timestamp,
                                           uint32_t frame_id) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    u16(static_cast<uint16_t>(RdpGfxCmdId::kStartFrame));
    u16(0);
    u32(8 + 4 + 4);
    u32(timestamp);
    u32(frame_id);
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxEndFrame(uint32_t frame_id) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    u16(static_cast<uint16_t>(RdpGfxCmdId::kEndFrame));
    u16(0);
    u32(8 + 4);
    u32(frame_id);
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxWireToSurface1(uint16_t surface_id,
                                               uint8_t pixel_format,
                                               uint16_t left, uint16_t top,
                                               uint16_t width, uint16_t height,
                                               const std::vector<uint8_t>& rgba) {
    // UNCOMPRESSED pixels are 4 bytes per pixel ([MS-RDPEGFX] 2.2.2.1), so a
    // body shorter than width*height*4 would make the declared
    // bitmapDataLength disagree with the actual buffer and the client reject it.
    if (width == 0 || height == 0) return {};
    if (pixel_format != kRdpGfxPixelFormatXrgb8888 &&
        pixel_format != kRdpGfxPixelFormatArgb8888) {
        return {};
    }
    if (rgba.size() < static_cast<size_t>(width) * height * 4) return {};
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t data_length =
        static_cast<uint32_t>(static_cast<size_t>(width) * height * 4);
    u16(static_cast<uint16_t>(RdpGfxCmdId::kWireToSurface1));
    u16(0);
    u32(8 + 2 + 2 + 1 + 8 + 4 + data_length);
    u16(surface_id);
    u16(static_cast<uint16_t>(RdpGfxCodecId::kUncompressed));
    pdu.push_back(pixel_format);
    // destRect is EXCLUSIVE on the wire ([MS-RDPEGFX] 2.2.1.2).
    u16(left);
    u16(top);
    u16(static_cast<uint16_t>(left + width));
    u16(static_cast<uint16_t>(top + height));
    u32(data_length);
    pdu.insert(pdu.end(), rgba.begin(),
               rgba.begin() + static_cast<std::ptrdiff_t>(data_length));
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxResetGraphics(
    uint32_t width, uint32_t height,
    const std::vector<MonitorDef>& monitors) {
    // [MS-RDPEGFX] 2.2.2.14: the Graphics Output Buffer is at most 32766 x
    // 32766 and the layout holds at most 16 definitions. Emitting a larger value
    // would put a number the client must reject on the wire.
    if (width == 0 || width > 0x7FFE || height == 0 || height > 0x7FFE) {
        return {};
    }
    if (monitors.size() > MonitorDef::kMaxMonitors) return {};
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    // The PDU is exactly 340 bytes, header included ([MS-RDPEGFX] 2.2.2.14).
    constexpr size_t kPduLength = 340;
    u16(static_cast<uint16_t>(RdpGfxCmdId::kResetGraphics));
    u16(0);
    u32(static_cast<uint32_t>(kPduLength));
    u32(width);
    u32(height);
    u32(static_cast<uint32_t>(monitors.size()));
    ByteWriter w;
    for (const auto& m : monitors) m.write(w);
    pdu.insert(pdu.end(), w.data().begin(), w.data().end());
    // pad: contents are ignored by the receiver, but the length is not.
    pdu.insert(pdu.end(), kPduLength - pdu.size(), 0);
    return pdu;
}

Status ParseRdpGfxFrameAcknowledge(const uint8_t* data, size_t size,
                                   RdpGfxFrameAcknowledge& out) {
    out = RdpGfxFrameAcknowledge{};
    // header(8) + queueDepth(4) + frameId(4) + totalFramesDecoded(4).
    if (data == nullptr || size < 8 + 4 + 4 + 4) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kFrameAcknowledge) {
        return Status::InvalidType;
    }
    if (!ReadU32(data, size, 8, out.queue_depth)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 12, out.frame_id)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 16, out.total_frames_decoded)) {
        return Status::NeedMoreData;
    }
    return Status::Ok;
}

Status ParseRdpGfxQoeFrameAcknowledge(const uint8_t* data, size_t size,
                                      RdpGfxQoeFrameAcknowledge& out) {
    out = RdpGfxQoeFrameAcknowledge{};
    // header(8) + frameId(4) + timestamp(4) + timeDiffSE(2) + timeDiffEDR(2).
    if (data == nullptr || size < 8 + 4 + 4 + 2 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kQoeFrameAcknowledge) {
        return Status::InvalidType;
    }
    if (!ReadU32(data, size, 8, out.frame_id)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 12, out.timestamp)) return Status::NeedMoreData;
    if (!ReadU16(data, size, 16, out.time_diff_se)) return Status::NeedMoreData;
    if (!ReadU16(data, size, 18, out.time_diff_edr)) return Status::NeedMoreData;
    return Status::Ok;
}

std::vector<uint8_t> WriteRdpGfxFrameAcknowledge(uint32_t queue_depth,
                                                uint32_t frame_id,
                                                uint32_t total_frames_decoded) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    // RDPGFX_HEADER: cmdId = FRAMEACKNOWLEDGE, flags = 0.
    u16(static_cast<uint16_t>(RdpGfxCmdId::kFrameAcknowledge));
    u16(0);
    u32(8 + 4 + 4 + 4);  // header + queueDepth + frameId + totalFramesDecoded
    u32(queue_depth);
    u32(frame_id);
    u32(total_frames_decoded);
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxCacheImportOffer(
    const std::vector<RdpGfxCacheEntryMetadata>& entries) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    auto u64 = [&pdu](uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            pdu.push_back(static_cast<uint8_t>(v >> (8 * i)));
        }
    };
    // cacheEntriesCount is a u16 and each entry is 12 bytes ([MS-RDPEGFX]
    // 2.2.2.2); a wrapped count would advertise fewer entries than the body
    // carries, so the receiver would leave the tail unparsed.
    if (entries.size() > 0xFFFF) return {};
    // RDPGFX_HEADER: cmdId = CACHEIMPORTOFFER, flags = 0.
    u16(static_cast<uint16_t>(RdpGfxCmdId::kCacheImportOffer));
    u16(0);
    u32(static_cast<uint32_t>(8 + 2 + 12 * entries.size()));
    u16(static_cast<uint16_t>(entries.size()));
    for (const auto& e : entries) {
        u64(e.cache_key);
        u32(e.bitmap_length);
    }
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxQoeFrameAcknowledge(
    uint32_t frame_id, uint32_t timestamp, uint16_t time_diff_se,
    uint16_t time_diff_edr) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    // RDPGFX_HEADER: cmdId = QOEFRAMEACKNOWLEDGE, flags = 0.
    u16(static_cast<uint16_t>(RdpGfxCmdId::kQoeFrameAcknowledge));
    u16(0);
    u32(8 + 4 + 4 + 2 + 2);  // header + frameId + timestamp + SE + EDR
    u32(frame_id);
    u32(timestamp);
    u16(time_diff_se);
    u16(time_diff_edr);
    return pdu;
}

std::vector<uint8_t> WriteRdpGfxCacheImportReply(
    const std::vector<uint16_t>& cache_slots) {
    std::vector<uint8_t> pdu;
    auto u16 = [&pdu](uint16_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&pdu](uint32_t v) {
        pdu.push_back(static_cast<uint8_t>(v));
        pdu.push_back(static_cast<uint8_t>(v >> 8));
        pdu.push_back(static_cast<uint8_t>(v >> 16));
        pdu.push_back(static_cast<uint8_t>(v >> 24));
    };
    // importedEntriesCount is a u16 and each slot is 2 bytes.
    if (cache_slots.size() > 0xFFFF) return {};
    u16(static_cast<uint16_t>(RdpGfxCmdId::kCacheImportReply));
    u16(0);
    u32(static_cast<uint32_t>(8 + 2 + 2 * cache_slots.size()));
    u16(static_cast<uint16_t>(cache_slots.size()));
    for (const uint16_t slot : cache_slots) u16(slot);
    return pdu;
}

Status ParseRdpGfxCacheImportOffer(const uint8_t* data, size_t size,
                                   RdpGfxCacheImportOffer& out) {
    out = RdpGfxCacheImportOffer{};
    // header(8) + cacheEntriesCount(2) + 12 bytes per entry.
    if (data == nullptr || size < 8 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kCacheImportOffer) {
        return Status::InvalidType;
    }
    uint16_t count = 0;
    if (!ReadU16(data, size, 8, count)) return Status::NeedMoreData;
    // The specification caps the count below 5462; a larger one cannot be a
    // well-formed offer. Checking before the loop also bounds the reservation.
    if (count >= 5462) return Status::InvalidLength;
    const size_t body = 8 + 2;
    if (static_cast<size_t>(count) * 12 > size - body) {
        return Status::NeedMoreData;
    }
    out.entries.reserve(count);
    size_t at = body;
    for (uint16_t i = 0; i < count; ++i) {
        RdpGfxCacheEntryMetadata e;
        if (at + 8 > size) return Status::NeedMoreData;
        e.cache_key = static_cast<uint64_t>(data[at]) |
                      (static_cast<uint64_t>(data[at + 1]) << 8) |
                      (static_cast<uint64_t>(data[at + 2]) << 16) |
                      (static_cast<uint64_t>(data[at + 3]) << 24) |
                      (static_cast<uint64_t>(data[at + 4]) << 32) |
                      (static_cast<uint64_t>(data[at + 5]) << 40) |
                      (static_cast<uint64_t>(data[at + 6]) << 48) |
                      (static_cast<uint64_t>(data[at + 7]) << 56);
        if (!ReadU32(data, size, at + 8, e.bitmap_length)) {
            return Status::NeedMoreData;
        }
        at += 12;
        out.entries.push_back(e);
    }
    out.cache_entries_count = count;
    return Status::Ok;
}

Status ParseRdpGfxCacheImportReply(const uint8_t* data, size_t size,
                                   RdpGfxCacheImportReply& out) {
    out = RdpGfxCacheImportReply{};
    if (data == nullptr || size < 8 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kCacheImportReply) {
        return Status::InvalidType;
    }
    if (!ReadU16(data, size, 8, out.imported_entries_count)) {
        return Status::NeedMoreData;
    }
    // Every counted slot must be present; a short array is a protocol error.
    const size_t body = 8 + 2;
    if (static_cast<size_t>(out.imported_entries_count) * 2 > size - body) {
        return Status::NeedMoreData;
    }
    out.cache_slots.resize(out.imported_entries_count);
    size_t at = body;
    for (uint16_t i = 0; i < out.imported_entries_count; ++i) {
        if (!ReadU16(data, size, at, out.cache_slots[i])) {
            return Status::NeedMoreData;
        }
        at += 2;
    }
    return Status::Ok;
}

Status ParseRdpGfxDeleteEncodingContext(
    const uint8_t* data, size_t size, RdpGfxDeleteEncodingContext& out) {
    out = RdpGfxDeleteEncodingContext{};
    // header(8) + surfaceId(2) + codecContextId(4).
    if (data == nullptr || size < 8 + 2 + 4) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kDeleteEncodingContext) {
        return Status::InvalidType;
    }
    if (!ReadU16(data, size, 8, out.surface_id)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 10, out.codec_context_id)) {
        return Status::NeedMoreData;
    }
    return Status::Ok;
}

Status ParseRdpGfxMapSurfaceToWindow(const uint8_t* data, size_t size,
                                     RdpGfxMapSurfaceToWindow& out) {
    out = RdpGfxMapSurfaceToWindow{};
    // header(8) + surfaceId(2) + windowId(8) + mappedWidth(4) + mappedHeight(4).
    if (data == nullptr || size < 8 + 2 + 8 + 4 + 4) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kMapSurfaceToWindow) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    if (at + 8 > size) return Status::NeedMoreData;
    out.window_id = static_cast<uint64_t>(data[at]) |
                    (static_cast<uint64_t>(data[at + 1]) << 8) |
                    (static_cast<uint64_t>(data[at + 2]) << 16) |
                    (static_cast<uint64_t>(data[at + 3]) << 24) |
                    (static_cast<uint64_t>(data[at + 4]) << 32) |
                    (static_cast<uint64_t>(data[at + 5]) << 40) |
                    (static_cast<uint64_t>(data[at + 6]) << 48) |
                    (static_cast<uint64_t>(data[at + 7]) << 56);
    at += 8;
    if (!ReadU32(data, size, at, out.mapped_width)) return Status::NeedMoreData;
    at += 4;
    if (!ReadU32(data, size, at, out.mapped_height)) {
        return Status::NeedMoreData;
    }
    return Status::Ok;
}

Status ParseRdpGfxMapSurfaceToScaledOutput(
    const uint8_t* data, size_t size, RdpGfxMapSurfaceToScaledOutput& out) {
    out = RdpGfxMapSurfaceToScaledOutput{};
    // header(8) + surfaceId(2) + reserved(2) + originX(4) + originY(4) +
    // targetWidth(4) + targetHeight(4).
    if (data == nullptr || size < 8 + 2 + 2 + 4 + 4 + 4 + 4) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kMapSurfaceToScaledOutput) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 4;  // surfaceId(2) + reserved(2)
    if (!ReadU32(data, size, at, out.output_origin_x)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (!ReadU32(data, size, at, out.output_origin_y)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (!ReadU32(data, size, at, out.target_width)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (!ReadU32(data, size, at, out.target_height)) {
        return Status::NeedMoreData;
    }
    return Status::Ok;
}

Status ParseRdpGfxMapSurfaceToScaledWindow(
    const uint8_t* data, size_t size, RdpGfxMapSurfaceToScaledWindow& out) {
    out = RdpGfxMapSurfaceToScaledWindow{};
    // header(8) + surfaceId(2) + windowId(8) + mappedWidth(4) +
    // mappedHeight(4) + targetWidth(4) + targetHeight(4).
    if (data == nullptr || size < 8 + 2 + 8 + 4 + 4 + 4 + 4) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kMapSurfaceToScaledWindow) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    if (at + 8 > size) return Status::NeedMoreData;
    out.window_id = static_cast<uint64_t>(data[at]) |
                    (static_cast<uint64_t>(data[at + 1]) << 8) |
                    (static_cast<uint64_t>(data[at + 2]) << 16) |
                    (static_cast<uint64_t>(data[at + 3]) << 24) |
                    (static_cast<uint64_t>(data[at + 4]) << 32) |
                    (static_cast<uint64_t>(data[at + 5]) << 40) |
                    (static_cast<uint64_t>(data[at + 6]) << 48) |
                    (static_cast<uint64_t>(data[at + 7]) << 56);
    at += 8;
    if (!ReadU32(data, size, at, out.mapped_width)) return Status::NeedMoreData;
    at += 4;
    if (!ReadU32(data, size, at, out.mapped_height)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (!ReadU32(data, size, at, out.target_width)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (!ReadU32(data, size, at, out.target_height)) {
        return Status::NeedMoreData;
    }
    return Status::Ok;
}

Status RdpGfxRect16::parse(const uint8_t* data, size_t size, size_t pos,
                           RdpGfxRect16& out) {
    out = RdpGfxRect16{};
    if (data == nullptr || pos + 8 > size) return Status::NeedMoreData;
    if (!ReadU16(data, size, pos, out.left)) return Status::NeedMoreData;
    if (!ReadU16(data, size, pos + 2, out.top)) return Status::NeedMoreData;
    if (!ReadU16(data, size, pos + 4, out.right)) return Status::NeedMoreData;
    if (!ReadU16(data, size, pos + 6, out.bottom)) return Status::NeedMoreData;
    return Status::Ok;
}

Status ParseRdpGfxWireToSurface1(const uint8_t* data, size_t size,
                                 RdpGfxWireToSurface1& out) {
    out = RdpGfxWireToSurface1{};
    if (data == nullptr || size < 8 + 2 + 2 + 1 + 8 + 4) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kWireToSurface1) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    uint16_t codec = 0;
    if (!ReadU16(data, size, at, codec)) return Status::NeedMoreData;
    out.codec_id = static_cast<RdpGfxCodecId>(codec);
    at += 2;
    out.pixel_format = data[at];
    at += 1;
    st = RdpGfxRect16::parse(data, size, at, out.dest_rect);
    if (st != Status::Ok) return st;
    at += 8;
    if (!ReadU32(data, size, at, out.bitmap_data_length)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (out.bitmap_data_length > size - at) return Status::NeedMoreData;
    out.bitmap_data = data + at;
    return Status::Ok;
}

Status ParseRdpGfxWireToSurface2(const uint8_t* data, size_t size,
                                 RdpGfxWireToSurface2& out) {
    out = RdpGfxWireToSurface2{};
    if (data == nullptr || size < 8 + 2 + 2 + 4 + 1 + 4) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kWireToSurface2) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    uint16_t codec = 0;
    if (!ReadU16(data, size, at, codec)) return Status::NeedMoreData;
    out.codec_id = static_cast<RdpGfxCodecId>(codec);
    at += 2;
    if (!ReadU32(data, size, at, out.codec_context_id)) {
        return Status::NeedMoreData;
    }
    at += 4;
    out.pixel_format = data[at];
    at += 1;
    if (!ReadU32(data, size, at, out.bitmap_data_length)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (out.bitmap_data_length > size - at) return Status::NeedMoreData;
    out.bitmap_data = data + at;
    return Status::Ok;
}

Status RdpGfxPoint16::parse(const uint8_t* data, size_t size, size_t pos,
                            RdpGfxPoint16& out) {
    out = RdpGfxPoint16{};
    if (data == nullptr || pos + 4 > size) return Status::NeedMoreData;
    const uint16_t x = static_cast<uint16_t>(data[pos] |
                                             (static_cast<uint16_t>(data[pos + 1]) << 8));
    const uint16_t y = static_cast<uint16_t>(data[pos + 2] |
                                             (static_cast<uint16_t>(data[pos + 3]) << 8));
    out.x = static_cast<int16_t>(x);
    out.y = static_cast<int16_t>(y);
    return Status::Ok;
}

Status RdpGfxColor32::parse(const uint8_t* data, size_t size, size_t pos,
                            RdpGfxColor32& out) {
    out = RdpGfxColor32{};
    if (data == nullptr || pos + 4 > size) return Status::NeedMoreData;
    out.b = data[pos];
    out.g = data[pos + 1];
    out.r = data[pos + 2];
    out.xa = data[pos + 3];
    return Status::Ok;
}

Status ParseRdpGfxSolidFill(const uint8_t* data, size_t size,
                            RdpGfxSolidFill& out) {
    out = RdpGfxSolidFill{};
    if (data == nullptr || size < 8 + 2 + 4 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kSolidFill) return Status::InvalidType;
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    st = RdpGfxColor32::parse(data, size, at, out.fill_pixel);
    if (st != Status::Ok) return st;
    at += 4;
    uint16_t count = 0;
    if (!ReadU16(data, size, at, count)) return Status::NeedMoreData;
    at += 2;
    out.fill_rects.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        RdpGfxRect16 r;
        st = RdpGfxRect16::parse(data, size, at, r);
        if (st != Status::Ok) return st;
        at += 8;
        out.fill_rects.push_back(r);
    }
    return Status::Ok;
}

Status ParseRdpGfxSurfaceToSurface(const uint8_t* data, size_t size,
                                   RdpGfxSurfaceToSurface& out) {
    out = RdpGfxSurfaceToSurface{};
    if (data == nullptr || size < 8 + 2 + 2 + 8 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kSurfaceToSurface) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id_src)) return Status::NeedMoreData;
    at += 2;
    if (!ReadU16(data, size, at, out.surface_id_dest)) return Status::NeedMoreData;
    at += 2;
    st = RdpGfxRect16::parse(data, size, at, out.rect_src);
    if (st != Status::Ok) return st;
    at += 8;
    uint16_t count = 0;
    if (!ReadU16(data, size, at, count)) return Status::NeedMoreData;
    at += 2;
    out.dest_pts.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        RdpGfxPoint16 p;
        st = RdpGfxPoint16::parse(data, size, at, p);
        if (st != Status::Ok) return st;
        at += 4;
        out.dest_pts.push_back(p);
    }
    return Status::Ok;
}

Status ParseRdpGfxCacheToSurface(const uint8_t* data, size_t size,
                                 RdpGfxCacheToSurface& out) {
    out = RdpGfxCacheToSurface{};
    if (data == nullptr || size < 8 + 2 + 2 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kCacheToSurface) return Status::InvalidType;
    size_t at = 8;
    if (!ReadU16(data, size, at, out.cache_slot)) return Status::NeedMoreData;
    at += 2;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    uint16_t count = 0;
    if (!ReadU16(data, size, at, count)) return Status::NeedMoreData;
    at += 2;
    out.dest_pts.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        RdpGfxPoint16 p;
        st = RdpGfxPoint16::parse(data, size, at, p);
        if (st != Status::Ok) return st;
        at += 4;
        out.dest_pts.push_back(p);
    }
    return Status::Ok;
}

Status ParseRdpGfxCreateSurface(const uint8_t* data, size_t size,
                                RdpGfxCreateSurface& out) {
    out = RdpGfxCreateSurface{};
    if (data == nullptr || size < 8 + 2 + 2 + 2 + 1) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kCreateSurface) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    if (!ReadU16(data, size, at, out.width)) return Status::NeedMoreData;
    at += 2;
    if (!ReadU16(data, size, at, out.height)) return Status::NeedMoreData;
    at += 2;
    out.pixel_format = data[at];
    return Status::Ok;
}

Status ParseRdpGfxDeleteSurface(const uint8_t* data, size_t size,
                                RdpGfxDeleteSurface& out) {
    out = RdpGfxDeleteSurface{};
    if (data == nullptr || size < 8 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kDeleteSurface) {
        return Status::InvalidType;
    }
    if (!ReadU16(data, size, 8, out.surface_id)) return Status::NeedMoreData;
    return Status::Ok;
}

Status ParseRdpGfxSurfaceToCache(const uint8_t* data, size_t size,
                                 RdpGfxSurfaceToCache& out) {
    out = RdpGfxSurfaceToCache{};
    if (data == nullptr || size < 8 + 2 + 8 + 2 + 8) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kSurfaceToCache) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 2;
    if (at + 8 > size) return Status::NeedMoreData;
    out.cache_key = static_cast<uint64_t>(data[at]) |
                    (static_cast<uint64_t>(data[at + 1]) << 8) |
                    (static_cast<uint64_t>(data[at + 2]) << 16) |
                    (static_cast<uint64_t>(data[at + 3]) << 24) |
                    (static_cast<uint64_t>(data[at + 4]) << 32) |
                    (static_cast<uint64_t>(data[at + 5]) << 40) |
                    (static_cast<uint64_t>(data[at + 6]) << 48) |
                    (static_cast<uint64_t>(data[at + 7]) << 56);
    at += 8;
    if (!ReadU16(data, size, at, out.cache_slot)) return Status::NeedMoreData;
    at += 2;
    st = RdpGfxRect16::parse(data, size, at, out.rect_src);
    if (st != Status::Ok) return st;
    return Status::Ok;
}

Status ParseRdpGfxEvictCacheEntry(const uint8_t* data, size_t size,
                                  RdpGfxEvictCacheEntry& out) {
    out = RdpGfxEvictCacheEntry{};
    if (data == nullptr || size < 8 + 2) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kEvictCacheEntry) {
        return Status::InvalidType;
    }
    if (!ReadU16(data, size, 8, out.cache_slot)) return Status::NeedMoreData;
    return Status::Ok;
}

Status ParseRdpGfxMapSurfaceToOutput(const uint8_t* data, size_t size,
                                     RdpGfxMapSurfaceToOutput& out) {
    out = RdpGfxMapSurfaceToOutput{};
    if (data == nullptr || size < 8 + 2 + 2 + 4 + 4) {
        return Status::NeedMoreData;
    }
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kMapSurfaceToOutput) {
        return Status::InvalidType;
    }
    size_t at = 8;
    if (!ReadU16(data, size, at, out.surface_id)) return Status::NeedMoreData;
    at += 4;  // reserved(2) + pad(2): the origin fields follow the 2-byte
              // reserved field, so skip surfaceId(2) + reserved(2).
    if (!ReadU32(data, size, at, out.output_origin_x)) {
        return Status::NeedMoreData;
    }
    at += 4;
    if (!ReadU32(data, size, at, out.output_origin_y)) {
        return Status::NeedMoreData;
    }
    return Status::Ok;
}

Status ParseRdpGfxStartFrame(const uint8_t* data, size_t size,
                             RdpGfxStartFrame& out) {
    out = RdpGfxStartFrame{};
    if (data == nullptr || size < 8 + 4 + 4) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kStartFrame) return Status::InvalidType;
    if (!ReadU32(data, size, 8, out.timestamp)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 12, out.frame_id)) return Status::NeedMoreData;
    return Status::Ok;
}

Status ParseRdpGfxEndFrame(const uint8_t* data, size_t size,
                           RdpGfxEndFrame& out) {
    out = RdpGfxEndFrame{};
    if (data == nullptr || size < 8 + 4) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kEndFrame) return Status::InvalidType;
    if (!ReadU32(data, size, 8, out.frame_id)) return Status::NeedMoreData;
    return Status::Ok;
}

Status ParseRdpGfxResetGraphics(const uint8_t* data, size_t size,
                                RdpGfxResetGraphics& out) {
    out = RdpGfxResetGraphics{};
    // The PDU is fixed at 340 bytes ([MS-RDPEGFX] 2.2.2.14).
    if (data == nullptr || size < 340) return Status::NeedMoreData;
    RdpGfxHeader header;
    Status st = RdpGfxHeader::parse(data, size, header);
    if (st != Status::Ok) return st;
    if (header.cmd_id != RdpGfxCmdId::kResetGraphics) {
        return Status::InvalidType;
    }
    // The PDU must carry the full 340 bytes; a short buffer is NeedMoreData.
    if (size < 340) return Status::NeedMoreData;
    // pduLength must be exactly 340 ([MS-RDPEGFX] 2.2.2.14).
    if (header.pdu_length != 340) return Status::InvalidLength;
    if (!ReadU32(data, size, 8, out.width)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 12, out.height)) return Status::NeedMoreData;
    if (!ReadU32(data, size, 16, out.monitor_count)) {
        return Status::NeedMoreData;
    }
    // monitorCount MUST be <= 16 ([MS-RDPEGFX] 2.2.2.14).
    if (out.monitor_count > MonitorDef::kMaxMonitors) {
        return Status::InvalidLength;
    }
    // The monitorDefArray must fit inside the 340-byte PDU.
    const size_t body = 8 + 4 + 4 + 4;
    if (out.monitor_count * MonitorDef::kWireSize > size - body) {
        return Status::NeedMoreData;
    }
    out.monitors.resize(out.monitor_count);
    size_t at = body;
    for (uint32_t i = 0; i < out.monitor_count; ++i) {
        uint32_t l = 0, t = 0, r = 0, b = 0;
        if (!ReadU32(data, size, at, l) || !ReadU32(data, size, at + 4, t) ||
            !ReadU32(data, size, at + 8, r) ||
            !ReadU32(data, size, at + 12, b) ||
            !ReadU32(data, size, at + 16, out.monitors[i].flags)) {
            return Status::NeedMoreData;
        }
        out.monitors[i].left = static_cast<int32_t>(l);
        out.monitors[i].top = static_cast<int32_t>(t);
        out.monitors[i].right = static_cast<int32_t>(r);
        out.monitors[i].bottom = static_cast<int32_t>(b);
        at += MonitorDef::kWireSize;
    }
    return Status::Ok;
}

}  // namespace rtsc::proto
