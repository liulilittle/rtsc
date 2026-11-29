// RDPGFX protocol framing ([MS-RDPEGFX] 2.2.1 / 2.2.2).
//
// The RemoteFX codec runs over the "Microsoft::Windows::RDS::Graphics"
// dynamic virtual channel. Every PDU starts with an RDPGFX_HEADER; the
// capability exchange (RDPGFX_CAPS_ADVERTISE_PDU from the client,
// RDPGFX_CAPS_CONFIRM_PDU from the server) selects the codec version before
// any graphics message flows.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/multimon.h"

namespace rtsc::proto {

// RDPGFX_HEADER.cmdId ([MS-RDPEGFX] 2.2.1.5).
enum class RdpGfxCmdId : uint16_t {
    kWireToSurface1 = 0x0001,
    kWireToSurface2 = 0x0002,
    kDeleteEncodingContext = 0x0003,
    kSolidFill = 0x0004,
    kSurfaceToSurface = 0x0005,
    kSurfaceToCache = 0x0006,
    kCacheToSurface = 0x0007,
    kEvictCacheEntry = 0x0008,
    kCreateSurface = 0x0009,
    kDeleteSurface = 0x000A,
    kStartFrame = 0x000B,
    kEndFrame = 0x000C,
    kFrameAcknowledge = 0x000D,
    kResetGraphics = 0x000E,
    kMapSurfaceToOutput = 0x000F,
    kCacheImportOffer = 0x0010,
    kCacheImportReply = 0x0011,
    kCapsAdvertise = 0x0012,
    kCapsConfirm = 0x0013,
    kMapSurfaceToWindow = 0x0015,
    kQoeFrameAcknowledge = 0x0016,
    kMapSurfaceToScaledOutput = 0x0017,
    kMapSurfaceToScaledWindow = 0x0018,
};

// RDPGFX capability-set versions ([MS-RDPEGFX] 2.2.3). These are the
// RDPGFX_CAPVERSION_* constants; the client advertises VERSION8 and the server
// confirms one of these.
inline constexpr uint32_t kRdpGfxCapVersion8 = 0x00080004;
inline constexpr uint32_t kRdpGfxCapVersion81 = 0x00080105;
inline constexpr uint32_t kRdpGfxCapVersion10 = 0x000A0002;
inline constexpr uint32_t kRdpGfxCapVersion101 = 0x000A0100;
inline constexpr uint32_t kRdpGfxCapVersion102 = 0x000A0200;
inline constexpr uint32_t kRdpGfxCapVersion103 = 0x000A0301;
inline constexpr uint32_t kRdpGfxCapVersion104 = 0x000A0400;
inline constexpr uint32_t kRdpGfxCapVersion105 = 0x000A0502;
inline constexpr uint32_t kRdpGfxCapVersion106 = 0x000A0600;
inline constexpr uint32_t kRdpGfxCapVersion107 = 0x000A0701;

// True when `version` is one of the RDPGFX_CAPVERSION_* constants
// ([MS-RDPEGFX] 2.2.3). The client MUST ignore a CAPS_CONFIRM whose version is
// not in this set (3.3.5.19).
inline bool IsKnownRdpGfxCapVersion(uint32_t version) {
    switch (version) {
        case kRdpGfxCapVersion8:
        case kRdpGfxCapVersion81:
        case kRdpGfxCapVersion10:
        case kRdpGfxCapVersion101:
        case kRdpGfxCapVersion102:
        case kRdpGfxCapVersion103:
        case kRdpGfxCapVersion104:
        case kRdpGfxCapVersion105:
        case kRdpGfxCapVersion106:
        case kRdpGfxCapVersion107:
            return true;
        default:
            return false;
    }
}

// True when a confirmed capability set of `version` allows the client to
// resend CAPS_ADVERTISE to reset the protocol ([MS-RDPEGFX] 3.3.5.19): only
// VERSION103 and later.
inline bool IsResettableRdpGfxCapVersion(uint32_t version) {
    switch (version) {
        case kRdpGfxCapVersion103:
        case kRdpGfxCapVersion104:
        case kRdpGfxCapVersion105:
        case kRdpGfxCapVersion106:
        case kRdpGfxCapVersion107:
            return true;
        default:
            return false;
    }
}

// RDPGFX_CAPS_FLAG_THINCLIENT ([MS-RDPEGFX] 2.2.3.1): use the RemoteFX codec
// instead of the RemoteFX Progressive codec.
inline constexpr uint32_t kRdpGfxCapsFlagThinclient = 0x00000001;
inline constexpr uint32_t kRdpGfxCapsFlagSmallCache = 0x00000002;
// RDPGFX_CAPS_FLAG_AVC_DISABLED ([MS-RDPEGFX] 2.2.3.3): when set, the client
// does not accept the MPEG-4 AVC/H.264 codec, so the server falls back to the
// ClearCodec / NSCodec / RemoteFX path.
inline constexpr uint32_t kRdpGfxCapsFlagAvcDisabled = 0x00000020;

// RDPGFX_HEADER ([MS-RDPEGFX] 2.2.1.5), 8 bytes.
struct RdpGfxHeader {
    RdpGfxCmdId cmd_id = RdpGfxCmdId::kWireToSurface1;
    uint16_t flags = 0;
    uint32_t pdu_length = 0;  // includes the 8-byte header

    static Status parse(const uint8_t* data, size_t size, RdpGfxHeader& out);
};

// RDPGFX_CAPSET ([MS-RDPEGFX] 2.2.1.6): version(4) + capsDataLength(4) +
// capsData(variable).
struct RdpGfxCapSet {
    uint32_t version = 0;
    uint32_t caps_data_length = 0;
    std::vector<uint8_t> caps_data;

    static Status parse(const uint8_t* data, size_t size, RdpGfxCapSet& out);
};

// Parses an RDPGFX_CAPS_ADVERTISE_PDU ([MS-RDPEGFX] 2.2.2.18):
// header(8) + capsSetCount(2) + capsSets.
Status ParseRdpGfxCapsAdvertise(const uint8_t* data, size_t size,
                                std::vector<RdpGfxCapSet>& out);

// Parses an RDPGFX_CAPS_CONFIRM_PDU ([MS-RDPEGFX] 2.2.2.19):
// header(8) + capsSet.
Status ParseRdpGfxCapsConfirm(const uint8_t* data, size_t size,
                              RdpGfxCapSet& out);

// Builds an RDPGFX_CAPS_ADVERTISE_PDU advertising one VERSION8 set with the
// THINCLIENT flag (RemoteFX codec) and the SMALL_CACHE flag.
std::vector<uint8_t> WriteRdpGfxCapsAdvertise();

// Builds the minimal RDPGFX_CAPS_ADVERTISE_PDU (VERSION8 + VERSION81, both
// flags = 0): the exact list FreeRDP advertises by default with H.264 enabled.
std::vector<uint8_t> WriteRdpGfxCapsAdvertiseMinimal();

// The full 10-capset advertise with caller-selected VERSION10.x flags
// (VERSION103 keeps SMALL_CACHE cleared per [MS-RDPEGFX] 2.2.3.6). A/B knob
// for the real-server confirm issue (批379).
std::vector<uint8_t> WriteRdpGfxCapsAdvertiseFull(uint32_t v10_flags);

// Builds an RDPGFX_CAPS_CONFIRM_PDU ([MS-RDPEGFX] 2.2.2.19) selecting one of
// the capability sets the client advertised. This is the server half of the
// exchange and the gate every later graphics PDU depends on: a client ignores
// all graphics messages until it receives a confirm whose version it offered.
//
// `version` must be one of the kRdpGfxCapVersion* constants (a version the
// client could not have offered makes the peer ignore the whole stream, so an
// unknown value is refused here) and `flags` is the capsData payload for the
// VERSION8/8.1 layout (4 bytes). For VERSION101 the capsData is 16 reserved
// bytes, which this builder writes as zero regardless of `flags`.
std::vector<uint8_t> WriteRdpGfxCapsConfirm(uint32_t version, uint32_t flags);

// Builds an RDPGFX_CREATE_SURFACE_PDU ([MS-RDPEGFX] 2.2.2.9): surfaceId(2) +
// width(2) + height(2) + pixelFormat(1). Returns an empty vector when either
// dimension is zero or the pixel format is not one of the two defined layouts
// ([MS-RDPEGFX] 2.2.1.4), because such a surface would be rejected by the
// client's own validation and silently paint nothing.
std::vector<uint8_t> WriteRdpGfxCreateSurface(uint16_t surface_id, uint16_t width,
                                              uint16_t height,
                                              uint8_t pixel_format);

// Builds an RDPGFX_MAP_SURFACE_TO_OUTPUT_PDU ([MS-RDPEGFX] 2.2.2.15):
// surfaceId(2) + reserved(2) + outputOriginX(4) + outputOriginY(4).
std::vector<uint8_t> WriteRdpGfxMapSurfaceToOutput(uint16_t surface_id,
                                                   uint32_t origin_x,
                                                   uint32_t origin_y);

// Builds an RDPGFX_START_FRAME_PDU ([MS-RDPEGFX] 2.2.2.11): timestamp(4) +
// frameId(4). The pair brackets exactly one WIRE_TO_SURFACE group, so the
// client can match the END_FRAME against the START_FRAME frameId.
std::vector<uint8_t> WriteRdpGfxStartFrame(uint32_t timestamp, uint32_t frame_id);

// Builds an RDPGFX_END_FRAME_PDU ([MS-RDPEGFX] 2.2.2.12): frameId(4). MUST be
// sent for every START_FRAME, and the frameId MUST match it (3.3.5.12 -- a
// matching END_FRAME is acknowledged by the client, a mismatched one is dropped
// and its Unacknowledged Frames element grows without bound).
std::vector<uint8_t> WriteRdpGfxEndFrame(uint32_t frame_id);

// Builds an RDPGFX_WIRE_TO_SURFACE_PDU_1 ([MS-RDPEGFX] 2.2.2.1) carrying an
// UNCOMPRESSED bitmap: surfaceId(2) + codecId(2) + pixelFormat(1) + destRect(8)
// + bitmapDataLength(4) + bitmapData.
//
// destRect is EXCLUSIVE on the wire ([MS-RDPEGFX] 2.2.1.2); this builder takes
// left/top plus the dimensions and converts, so a caller cannot emit an
// off-by-one rectangle. An empty bitmap or a pixel format outside the two
// defined layouts yields an empty vector: the client rejects those anyway, and
// a silent truncation would make the declared length disagree with the body.
std::vector<uint8_t> WriteRdpGfxWireToSurface1(uint16_t surface_id,
                                               uint8_t pixel_format,
                                               uint16_t left, uint16_t top,
                                               uint16_t width, uint16_t height,
                                               const std::vector<uint8_t>& rgba);

// One parsed RDPGFX_FRAME_ACKNOWLEDGE_PDU ([MS-RDPEGFX] 2.2.2.13), sent by the
// client in response to an RDPGFX_END_FRAME_PDU.
struct RdpGfxFrameAcknowledge {
    uint32_t queue_depth = 0;
    uint32_t frame_id = 0;
    uint32_t total_frames_decoded = 0;
};

// SUSPEND_FRAME_ACKNOWLEDGEMENT ([MS-RDPEGFX] 2.2.2.13): with this queueDepth
// the client stops acknowledging, so the server MUST clear its Unacknowledged
// Frames ADM element and MUST NOT wait on acknowledgements.
inline constexpr uint32_t kRdpGfxSuspendFrameAcknowledgement = 0xFFFFFFFFu;

Status ParseRdpGfxFrameAcknowledge(const uint8_t* data, size_t size,
                                   RdpGfxFrameAcknowledge& out);

// One parsed RDPGFX_QOE_FRAME_ACKNOWLEDGE_PDU ([MS-RDPEGFX] 2.2.2.21).
struct RdpGfxQoeFrameAcknowledge {
    uint32_t frame_id = 0;
    uint32_t timestamp = 0;
    uint16_t time_diff_se = 0;
    uint16_t time_diff_edr = 0;
};

Status ParseRdpGfxQoeFrameAcknowledge(const uint8_t* data, size_t size,
                                      RdpGfxQoeFrameAcknowledge& out);

// Builds an RDPGFX_RESET_GRAPHICS_PDU ([MS-RDPEGFX] 2.2.2.14) announcing the
// Graphics Output Buffer size and the monitor layout. The PDU is fixed at 340
// bytes, so the pad fills whatever the header + dimensions + monitor array do
// not use. Returns an empty vector when a dimension exceeds the specified
// maximum (32766) or the layout has more than 16 entries -- emitting those would
// produce a PDU the client rejects outright.
std::vector<uint8_t> WriteRdpGfxResetGraphics(
    uint32_t width, uint32_t height,
    const std::vector<MonitorDef>& monitors);

// Builds an RDPGFX_FRAME_ACKNOWLEDGE_PDU ([MS-RDPEGFX] 2.2.2.13) sent by the
// client in response to an RDPGFX_END_FRAME_PDU. `queue_depth` is the number
// of unprocessed bytes buffered at the client (0 = unavailable), `frame_id` is
// the frame being acknowledged, and `total_frames_decoded` counts every frame
// decoded since the connection was initiated.
std::vector<uint8_t> WriteRdpGfxFrameAcknowledge(uint32_t queue_depth,
                                                uint32_t frame_id,
                                                uint32_t total_frames_decoded);

// One RDPGFX_CACHE_ENTRY_METADATA ([MS-RDPEGFX] 2.2.2.16.1): the 64-bit cache
// key and the bitmap size in bytes.
struct RdpGfxCacheEntryMetadata {
    uint64_t cache_key = 0;
    uint32_t bitmap_length = 0;
};

// Builds an RDPGFX_CACHE_IMPORT_OFFER_PDU ([MS-RDPEGFX] 2.2.2.16) sent by the
// client to inform the server of bitmap data present in the client's
// persistent bitmap cache. `entries.size()` MUST be < 5462 (0x1556).
std::vector<uint8_t> WriteRdpGfxCacheImportOffer(
    const std::vector<RdpGfxCacheEntryMetadata>& entries);

// Builds an RDPGFX_CACHE_IMPORT_REPLY_PDU ([MS-RDPEGFX] 2.2.2.17) sent by the
// server to report which entries of the most recent CACHE_IMPORT_OFFER were
// imported and the cache slot each was assigned. `cache_slots.size()` becomes
// importedEntriesCount; a list longer than 0xFFFF is refused (the count is a
// u16), because emitting it would advertise more entries than the body holds.
std::vector<uint8_t> WriteRdpGfxCacheImportReply(
    const std::vector<uint16_t>& cache_slots);

// One parsed RDPGFX_CACHE_IMPORT_OFFER_PDU ([MS-RDPEGFX] 2.2.2.16): the client's
// persistent bitmap cache entries. The server MUST answer with a
// CACHE_IMPORT_REPLY (3.2.5.16).
struct RdpGfxCacheImportOffer {
    uint16_t cache_entries_count = 0;
    std::vector<RdpGfxCacheEntryMetadata> entries;
};

Status ParseRdpGfxCacheImportOffer(const uint8_t* data, size_t size,
                                   RdpGfxCacheImportOffer& out);

// One parsed RDPGFX_CACHE_IMPORT_REPLY_PDU ([MS-RDPEGFX] 2.2.2.17), sent by
// the server to report which entries of the most recent CACHE_IMPORT_OFFER
// were imported and the cache slot each was assigned.
struct RdpGfxCacheImportReply {
    uint16_t imported_entries_count = 0;
    std::vector<uint16_t> cache_slots;
};

Status ParseRdpGfxCacheImportReply(const uint8_t* data, size_t size,
                                   RdpGfxCacheImportReply& out);

// One parsed RDPGFX_DELETE_ENCODING_CONTEXT_PDU ([MS-RDPEGFX] 2.2.2.3), sent
// by the server to delete a compression context used by WIRE_TO_SURFACE_2.
struct RdpGfxDeleteEncodingContext {
    uint16_t surface_id = 0;
    uint32_t codec_context_id = 0;
};

Status ParseRdpGfxDeleteEncodingContext(
    const uint8_t* data, size_t size, RdpGfxDeleteEncodingContext& out);

// One parsed RDPGFX_MAP_SURFACE_TO_WINDOW_PDU ([MS-RDPEGFX] 2.2.2.20), sent by
// the server to map a surface to a RAIL window on the client.
struct RdpGfxMapSurfaceToWindow {
    uint16_t surface_id = 0;
    uint64_t window_id = 0;
    uint32_t mapped_width = 0;
    uint32_t mapped_height = 0;
};

Status ParseRdpGfxMapSurfaceToWindow(const uint8_t* data, size_t size,
                                     RdpGfxMapSurfaceToWindow& out);

// One parsed RDPGFX_MAP_SURFACE_TO_SCALED_OUTPUT_PDU ([MS-RDPEGFX] 2.2.2.22),
// sent by the server to map a surface to the Graphics Output Buffer with a
// target size to scale to.
struct RdpGfxMapSurfaceToScaledOutput {
    uint16_t surface_id = 0;
    uint32_t output_origin_x = 0;
    uint32_t output_origin_y = 0;
    uint32_t target_width = 0;
    uint32_t target_height = 0;
};

Status ParseRdpGfxMapSurfaceToScaledOutput(
    const uint8_t* data, size_t size, RdpGfxMapSurfaceToScaledOutput& out);

// One parsed RDPGFX_MAP_SURFACE_TO_SCALED_WINDOW_PDU ([MS-RDPEGFX] 2.2.2.23),
// sent by the server to map a surface to a RAIL window with a target size.
struct RdpGfxMapSurfaceToScaledWindow {
    uint16_t surface_id = 0;
    uint64_t window_id = 0;
    uint32_t mapped_width = 0;
    uint32_t mapped_height = 0;
    uint32_t target_width = 0;
    uint32_t target_height = 0;
};

Status ParseRdpGfxMapSurfaceToScaledWindow(
    const uint8_t* data, size_t size, RdpGfxMapSurfaceToScaledWindow& out);

// Builds an RDPGFX_QOE_FRAME_ACKNOWLEDGE_PDU ([MS-RDPEGFX] 2.2.2.21) sent by
// the client for Quality-of-Experience metrics. `frame_id` is the annotated
// frame, `timestamp` the client's decode-start time in milliseconds,
// `time_diff_se` the START->END decode time and `time_diff_edr` the
// END->render-complete time (each 0 when over 65 seconds).
std::vector<uint8_t> WriteRdpGfxQoeFrameAcknowledge(
    uint32_t frame_id, uint32_t timestamp, uint16_t time_diff_se,
    uint16_t time_diff_edr);

// RDPGFX_HEADER.codecId ([MS-RDPEGFX] 2.2.1.5 / 2.2.2.1).
enum class RdpGfxCodecId : uint16_t {
    kUncompressed = 0x0000,
    kCaVideo = 0x0003,
    kClearCodec = 0x0008,
    kPlanar = 0x000A,
    kAvc420 = 0x000B,
    kAlpha = 0x000C,
    kAvc444 = 0x000E,
    kAvc444v2 = 0x000F,
    kCaprogressive = 0x0009,
};

// RDPGFX_PIXELFORMAT.format ([MS-RDPEGFX] 2.2.1.4).
inline constexpr uint8_t kRdpGfxPixelFormatXrgb8888 = 0x20;
inline constexpr uint8_t kRdpGfxPixelFormatArgb8888 = 0x21;

// ALPHACODEC_BITMAP_STREAM.alphaSig ([MS-RDPEGFX] 2.2.4.3): MUST be 0x414C.
inline constexpr uint16_t kAlphaCodecSignature = 0x414C;

// RDPGFX_RECT16 ([MS-RDPEGFX] 2.2.1.2): exclusive bounds.
struct RdpGfxRect16 {
    uint16_t left = 0;
    uint16_t top = 0;
    uint16_t right = 0;
    uint16_t bottom = 0;

    static Status parse(const uint8_t* data, size_t size, size_t pos,
                        RdpGfxRect16& out);
};

// One parsed RDPGFX_WIRE_TO_SURFACE_PDU_1 ([MS-RDPEGFX] 2.2.2.1).
struct RdpGfxWireToSurface1 {
    uint16_t surface_id = 0;
    RdpGfxCodecId codec_id = RdpGfxCodecId::kUncompressed;
    uint8_t pixel_format = 0;
    RdpGfxRect16 dest_rect;
    uint32_t bitmap_data_length = 0;
    const uint8_t* bitmap_data = nullptr;
};

// One parsed RDPGFX_WIRE_TO_SURFACE_PDU_2 ([MS-RDPEGFX] 2.2.2.2).
struct RdpGfxWireToSurface2 {
    uint16_t surface_id = 0;
    RdpGfxCodecId codec_id = RdpGfxCodecId::kUncompressed;
    uint32_t codec_context_id = 0;
    uint8_t pixel_format = 0;
    uint32_t bitmap_data_length = 0;
    const uint8_t* bitmap_data = nullptr;
};

// Parses an RDPGFX_WIRE_TO_SURFACE_PDU_1: header(8) + surfaceId(2) + codecId(2)
// + pixelFormat(1) + destRect(8) + bitmapDataLength(4) + bitmapData.
Status ParseRdpGfxWireToSurface1(const uint8_t* data, size_t size,
                                 RdpGfxWireToSurface1& out);

// Parses an RDPGFX_WIRE_TO_SURFACE_PDU_2: header(8) + surfaceId(2) + codecId(2)
// + codecContextId(4) + pixelFormat(1) + bitmapDataLength(4) + bitmapData.
Status ParseRdpGfxWireToSurface2(const uint8_t* data, size_t size,
                                 RdpGfxWireToSurface2& out);

// RDPGFX_POINT16 ([MS-RDPEGFX] 2.2.1.1): a signed 16-bit point.
struct RdpGfxPoint16 {
    int16_t x = 0;
    int16_t y = 0;

    static Status parse(const uint8_t* data, size_t size, size_t pos,
                        RdpGfxPoint16& out);
};

// RDPGFX_COLOR32 ([MS-RDPEGFX] 2.2.1.3): BGRA byte order on the wire.
struct RdpGfxColor32 {
    uint8_t b = 0;
    uint8_t g = 0;
    uint8_t r = 0;
    uint8_t xa = 0;

    static Status parse(const uint8_t* data, size_t size, size_t pos,
                        RdpGfxColor32& out);
};

// One parsed RDPGFX_SOLIDFILL_PDU ([MS-RDPEGFX] 2.2.2.4).
struct RdpGfxSolidFill {
    uint16_t surface_id = 0;
    RdpGfxColor32 fill_pixel;
    std::vector<RdpGfxRect16> fill_rects;
};

// One parsed RDPGFX_SURFACE_TO_SURFACE_PDU ([MS-RDPEGFX] 2.2.2.5).
struct RdpGfxSurfaceToSurface {
    uint16_t surface_id_src = 0;
    uint16_t surface_id_dest = 0;
    RdpGfxRect16 rect_src;
    std::vector<RdpGfxPoint16> dest_pts;
};

// One parsed RDPGFX_CACHE_TO_SURFACE_PDU ([MS-RDPEGFX] 2.2.2.7).
struct RdpGfxCacheToSurface {
    uint16_t cache_slot = 0;
    uint16_t surface_id = 0;
    std::vector<RdpGfxPoint16> dest_pts;
};

Status ParseRdpGfxSolidFill(const uint8_t* data, size_t size,
                            RdpGfxSolidFill& out);
Status ParseRdpGfxSurfaceToSurface(const uint8_t* data, size_t size,
                                   RdpGfxSurfaceToSurface& out);
Status ParseRdpGfxCacheToSurface(const uint8_t* data, size_t size,
                                 RdpGfxCacheToSurface& out);

// One parsed RDPGFX_CREATE_SURFACE_PDU ([MS-RDPEGFX] 2.2.2.9).
struct RdpGfxCreateSurface {
    uint16_t surface_id = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t pixel_format = 0;
};

// One parsed RDPGFX_DELETE_SURFACE_PDU ([MS-RDPEGFX] 2.2.2.10).
struct RdpGfxDeleteSurface {
    uint16_t surface_id = 0;
};

Status ParseRdpGfxCreateSurface(const uint8_t* data, size_t size,
                                RdpGfxCreateSurface& out);
Status ParseRdpGfxDeleteSurface(const uint8_t* data, size_t size,
                                RdpGfxDeleteSurface& out);

// One parsed RDPGFX_SURFACE_TO_CACHE_PDU ([MS-RDPEGFX] 2.2.2.6).
struct RdpGfxSurfaceToCache {
    uint16_t surface_id = 0;
    uint64_t cache_key = 0;
    uint16_t cache_slot = 0;
    RdpGfxRect16 rect_src;
};

// One parsed RDPGFX_EVICT_CACHE_ENTRY_PDU ([MS-RDPEGFX] 2.2.2.8).
struct RdpGfxEvictCacheEntry {
    uint16_t cache_slot = 0;
};

Status ParseRdpGfxSurfaceToCache(const uint8_t* data, size_t size,
                                 RdpGfxSurfaceToCache& out);
Status ParseRdpGfxEvictCacheEntry(const uint8_t* data, size_t size,
                                  RdpGfxEvictCacheEntry& out);

// One parsed RDPGFX_MAP_SURFACE_TO_OUTPUT_PDU ([MS-RDPEGFX] 2.2.2.15).
struct RdpGfxMapSurfaceToOutput {
    uint16_t surface_id = 0;
    uint32_t output_origin_x = 0;
    uint32_t output_origin_y = 0;
};

// One parsed RDPGFX_START_FRAME_PDU ([MS-RDPEGFX] 2.2.2.11).
struct RdpGfxStartFrame {
    uint32_t timestamp = 0;
    uint32_t frame_id = 0;
};

// One parsed RDPGFX_RESET_GRAPHICS_PDU ([MS-RDPEGFX] 2.2.2.14). The PDU is
// fixed at 340 bytes: header(8) + width(4) + height(4) + monitorCount(4) +
// monitorDefArray(20*count) + pad. `width`/`height` are the new Graphics
// Output Buffer size (each <= 32766); `monitorCount` is <= 16.
struct RdpGfxResetGraphics {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t monitor_count = 0;
    std::vector<MonitorDef> monitors;
};

// One parsed RDPGFX_END_FRAME_PDU ([MS-RDPEGFX] 2.2.2.12).
struct RdpGfxEndFrame {
    uint32_t frame_id = 0;
};

Status ParseRdpGfxMapSurfaceToOutput(const uint8_t* data, size_t size,
                                     RdpGfxMapSurfaceToOutput& out);
Status ParseRdpGfxResetGraphics(const uint8_t* data, size_t size,
                                RdpGfxResetGraphics& out);
Status ParseRdpGfxStartFrame(const uint8_t* data, size_t size,
                             RdpGfxStartFrame& out);
Status ParseRdpGfxEndFrame(const uint8_t* data, size_t size,
                           RdpGfxEndFrame& out);

}  // namespace rtsc::proto
