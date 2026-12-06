#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/share.h"

namespace rtsc::proto {

// Capability exchange: Demand Active / Confirm Active and the capability sets
// ([MS-RDPBCGR] 2.2.1.13, 2.2.7).

// capabilitySetType ([MS-RDPBCGR] 2.2.1.13.1.1.1). The table has 28 assigned
// values; 0x0006 and 0x000B are holes inside the 0x0001..0x001E range.
enum class CapabilityType : uint16_t {
    kGeneral = 0x0001,
    kBitmap = 0x0002,
    kOrder = 0x0003,
    kBitmapCacheRev1 = 0x0004,
    kControl = 0x0005,
    kActivation = 0x0007,
    kPointer = 0x0008,
    kShare = 0x0009,
    kColorCache = 0x000A,
    kSound = 0x000C,
    kInput = 0x000D,
    kFont = 0x000E,
    kBrush = 0x000F,
    kGlyphCache = 0x0010,
    kOffscreenCache = 0x0011,
    kBitmapCacheHostSupport = 0x0012,
    kBitmapCacheRev2 = 0x0013,
    kVirtualChannel = 0x0014,
    kDrawNineGridCache = 0x0015,
    kDrawGdiPlus = 0x0016,
    kRail = 0x0017,
    kWindow = 0x0018,
    kCompDesk = 0x0019,
    kMultifragmentUpdate = 0x001A,
    kLargePointer = 0x001B,
    kSurfaceCommands = 0x001C,
    kBitmapCodecs = 0x001D,
    kFrameAcknowledge = 0x001E,
};

const char* to_string(CapabilityType type);

// Returns false for 0x0000, 0x0006, 0x000B, and anything above 0x001E.
bool IsAssignedCapabilityType(uint16_t raw);

// Expected total length (including the 4-byte header) of a fixed-size
// capability set, or 0 when the type is variable-length (0x001D) or unknown.
//
// These lengths are derived from the field tables in 2.2.7, not from a MUST in
// the specification: [MS-RDPBCGR] never fixes lengthCapability itself. The
// value is used only to validate and to pad, never to reject outright, because
// real servers deviate (the Font set is commonly sent as 4 bytes).
uint16_t ExpectedCapabilityLength(uint16_t raw);

// One capability set as it appears on the wire: a 4-byte header plus an opaque
// payload. Individual set layouts are decoded by the typed helpers below.
struct CapabilitySet {
    static constexpr size_t kHeaderSize = 4;

    CapabilityType type = CapabilityType::kGeneral;
    // Bytes after the 4-byte header (i.e. lengthCapability - 4).
    std::vector<uint8_t> data;

    size_t wire_size() const { return kHeaderSize + data.size(); }
};

// A parsed list of capability sets plus the framing that contained them.
//
// Parsing is defensive because the three length fields (totalLength,
// lengthCombinedCapabilities, and the sum of lengthCapability) are independent
// on the wire and can disagree. Every set is bounds-checked against the
// combined-capabilities window, not just against the received byte count.
struct CapabilitySetList {
    // numberCapabilities from the header.
    uint16_t declared_count = 0;
    // lengthCombinedCapabilities from the header.
    uint16_t combined_length = 0;
    std::vector<CapabilitySet> sets;
    // True when the sum of lengthCapability did not reach the end of the
    // combined window (trailing slack) or the declared count disagreed with the
    // number of sets actually walked.
    bool count_mismatch = false;
    bool trailing_slack = false;

    const CapabilitySet* find(CapabilityType type) const;
    bool has(CapabilityType type) const { return find(type) != nullptr; }
};

// Parses `count` capability sets out of [data, data+size).
//
// `combined_length` is lengthCombinedCapabilities, which covers numberCapabilities
// (2) + pad2Octets (2) + capabilitySets. `size` must therefore be at least
// combined_length - 4.
//
// Rejects with InvalidLength when:
//   - combined_length < 4 (the window would underflow)
//   - size < combined_length - 4 (truncated capability data)
//   - a set's lengthCapability < 4 (the walk could not advance)
//   - a set would extend past the combined window
Status ParseCapabilitySets(const uint8_t* data, size_t size, uint16_t count,
                           uint16_t combined_length, CapabilitySetList& out);

// Serialises a capability list. `combined_length` and the returned set count are
// computed from the sets themselves.
bool WriteCapabilitySets(ByteWriter& w, const std::vector<CapabilitySet>& sets,
                         uint16_t& out_count, uint16_t& out_combined);

// TS_BITMAPCODEC.codecGUID ([MS-RDPBCGR] 2.2.7.2.10.1.1.1). The NSCodec GUID
// is the only codec this client implements; the RemoteFX GUIDs and
// CODEC_GUID_IGNORE are not decoded.
struct BitmapCodecGuid {
    // The GUID is stored as four little-endian 32-bit words followed by eight
    // bytes, matching the wire layout of a Windows GUID's first three fields.
    uint32_t data1 = 0;
    uint16_t data2 = 0;
    uint16_t data3 = 0;
    uint8_t data4[8] = {0, 0, 0, 0, 0, 0, 0, 0};

    bool operator==(const BitmapCodecGuid& other) const {
        return data1 == other.data1 && data2 == other.data2 &&
               data3 == other.data3 &&
               std::memcmp(data4, other.data4, sizeof(data4)) == 0;
    }
    bool operator!=(const BitmapCodecGuid& other) const {
        return !(*this == other);
    }
};

// CODEC_GUID_NSCODEC {0xCA8D1BB9, 0x000F, 0x154F, 0x58, 0x9F, 0xAE, 0x2D,
// 0x1A, 0x87, 0xE2, 0xD6}.
constexpr BitmapCodecGuid kCodecGuidNscodec = {
    0xCA8D1BB9, 0x000F, 0x154F,
    {0x58, 0x9F, 0xAE, 0x2D, 0x1A, 0x87, 0xE2, 0xD6}};

// TS_BITMAPCODEC ([MS-RDPBCGR] 2.2.7.2.10.1.1): codecGUID(16) + codecID(1) +
// codecPropertiesLength(2) + codecProperties(variable).
struct BitmapCodec {
    BitmapCodecGuid guid;
    uint8_t codec_id = 0;
    std::vector<uint8_t> properties;

    bool is_nscodec() const { return guid == kCodecGuidNscodec; }
};

// TS_BITMAPCODECS ([MS-RDPBCGR] 2.2.7.2.10.1): bitmapCodecCount(1) +
// bitmapCodecArray (that many TS_BITMAPCODEC).
struct BitmapCodecs {
    std::vector<BitmapCodec> codecs;
};

// Parses a TS_BITMAPCODECS structure. Returns NeedMoreData for a short buffer
// and InvalidLength when a codec entry is truncated or its declared
// codecPropertiesLength exceeds the remaining bytes.
Status ParseBitmapCodecs(const uint8_t* data, size_t size, BitmapCodecs& out);

// Serialises a TS_BITMAPCODECS structure.
std::vector<uint8_t> WriteBitmapCodecs(const BitmapCodecs& codecs);

// Builds the NSCodec entry for the Bitmap Codecs capability set: the client
// assigns codec ID 0x01 (the only ID the specification allows for NSCodec) and
// the 3-byte TS_NSCODEC_CAPABILITYSET ([MS-RDPNSC] 2.2.1).
CapabilitySet MakeNscodecCapabilitySet();

// TS_MULTIFRAGMENTUPDATE_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.2.6), 8 bytes total:
// MaxRequestSize (4). The buffer size the receiver uses to reassemble the
// fragments of a Fast-Path Update; it caps the largest update that may be
// fragmented.
struct MultifragmentUpdateCapabilitySet {
    uint32_t max_request_size = 0;

    static Status parse(const CapabilitySet& set,
                        MultifragmentUpdateCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_BITMAPCODECS_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.2.10) is decoded by
// ParseBitmapCodecs below.

// ---- Demand Active / Confirm Active ---------------------------------------

// TS_DEMAND_ACTIVE_PDU ([MS-RDPBCGR] 2.2.1.13.1.1).
struct DemandActivePdu {
    uint16_t total_length = 0;
    uint16_t pdu_source = 0;
    uint32_t share_id = 0;
    std::vector<uint8_t> source_descriptor;
    CapabilitySetList capabilities;
    uint32_t session_id = 0;  // ignored by the client

    // Parses the PDU starting at the share control header (no security header,
    // no MCS framing).
    static Status parse(const uint8_t* data, size_t size, DemandActivePdu& out);
};

// TS_CONFIRM_ACTIVE_PDU ([MS-RDPBCGR] 2.2.1.13.2.1).
struct ConfirmActivePdu {
    uint16_t total_length = 0;
    uint16_t pdu_source = 0;   // MUST be the user channel ID
    uint32_t share_id = 0;     // should echo the Demand Active shareID
    uint16_t originator_id = 0;  // MUST be the server channel ID (0x03EA)
    std::vector<uint8_t> source_descriptor;
    CapabilitySetList capabilities;

    static Status parse(const uint8_t* data, size_t size, ConfirmActivePdu& out);

    // Builds a Confirm Active PDU. `share_id` and `originator_id` must come from
    // the Demand Active PDU and the Server Channel ID store respectively; the
    // server may reject a wrong value with ERRINFO_CONFIRMACTIVEWRONGSHAREID.
    static std::vector<uint8_t> encode(uint16_t pdu_source, uint32_t share_id,
                                       uint16_t originator_id,
                                       const std::string& source_descriptor,
                                       const std::vector<CapabilitySet>& sets);
};

// ---- Typed capability sets ------------------------------------------------

// TS_GENERAL_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.1), 24 bytes total.
struct GeneralCapabilitySet {
    static constexpr uint16_t kProtocolVersion = 0x0200;
    static constexpr uint16_t kEncSaltedChecksum = 0x0010;
    // FASTPATH_OUTPUT_SUPPORTED. 0x0400 is NO_BITMAP_COMPRESSION_HDR, a
    // different flag of the same field; using it here told a server the client
    // could not take fast-path output at all. [MS-RDPBCGR] 2.2.7.2.10 makes
    // this flag mandatory together with the Surface Commands capability, so
    // getting it wrong also costs the Frame Marker picture boundary.
    static constexpr uint16_t kFastpathOutputSupported = 0x0001;
    static constexpr uint16_t kLongCredentialsSupported = 0x0004;
    static constexpr uint16_t kNoBitmapCompressionHdr = 0x0400;

    uint16_t os_major_type = 0;
    uint16_t os_minor_type = 0;
    uint16_t protocol_version = kProtocolVersion;
    uint16_t compression_types = 0;
    uint16_t extra_flags = 0;
    uint16_t update_capability_flag = 0;
    uint16_t remote_unshare_flag = 0;
    uint16_t compression_level = 0;
    // mstsc advertises both as supported; a server that gates desktop output
    // (Suppress Output) only honours a Refresh Rect from a client that
    // declared these ([MS-RDPBCGR] 2.2.7.1.1 tail).
    uint8_t refresh_rect_support = 1;
    uint8_t suppress_output_support = 1;

    static Status parse(const CapabilitySet& set, GeneralCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_BITMAP_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.2), 28 bytes total.
struct BitmapCapabilitySet {
    uint16_t preferred_bits_per_pixel = 24;
    uint16_t desktop_width = 0;
    uint16_t desktop_height = 0;
    uint16_t desktop_resize_flag = 0;
    // MUST be TRUE: compressed bitmap support is required for the connection to
    // proceed ([MS-RDPBCGR] 2.2.7.1.2).
    uint16_t bitmap_compression_flag = 1;
    uint8_t high_color_flags = 0;
    uint8_t drawing_flags = 0;
    // MUST be TRUE for the same reason as bitmap_compression_flag.
    uint16_t multiple_rectangle_support = 1;

    static Status parse(const CapabilitySet& set, BitmapCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_ORDER_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.3), 88 bytes total.
struct OrderCapabilitySet {
    static constexpr size_t kOrderSupportSize = 32;
    static constexpr uint16_t kNegotiateOrderSupport = 0x0002;
    static constexpr uint16_t kZeroBoundsDeltaSupport = 0x0008;
    // [MS-RDPBCGR] 2.2.7.1.3 orderSupportExFlags: the receiver supports the
    // Cache Bitmap - Revision 3 secondary drawing order.
    static constexpr uint16_t kOrderFlagsExCacheBitmapRev3 = 0x0002;
    // [MS-RDPBCGR] 2.2.7.1.3: the receiver can only handle solid and pattern
    // brushes (not cached brushes).
    //
    // This constant is used only by tests as a regression guard: the production
    // encoder deliberately never sets it (see the note in capabilities.cpp).
    static constexpr uint16_t kSolidPatternBrushOnly = 0x0040;

    uint16_t order_flags = kNegotiateOrderSupport | kZeroBoundsDeltaSupport;
    std::vector<uint8_t> order_support = std::vector<uint8_t>(kOrderSupportSize, 0);
    uint16_t text_flags = 0;
    uint16_t order_support_ex_flags = 0;
    uint16_t text_ansi_code_page = 0;

    static Status parse(const CapabilitySet& set, OrderCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_INPUT_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.6), 88 bytes total.
//
// inputFlags values verified against the published specification text
// (https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/
//  b3bc76ae-9ee5-454f-b197-ede845ca69cc, retrieved 2026-11-01):
//   0x0001 INPUT_FLAG_SCANCODES       (MUST be set)
//   0x0004 INPUT_FLAG_MOUSEX
//   0x0008 INPUT_FLAG_FASTPATH_INPUT  (RDP 5.0 and 5.1 servers)
//   0x0010 INPUT_FLAG_UNICODE
//   0x0020 INPUT_FLAG_FASTPATH_INPUT2 (all servers except RDP 4.0/5.0/5.1)
//   0x0040 INPUT_FLAG_UNUSED1
//   0x0080 INPUT_FLAG_MOUSE_RELATIVE
//   0x0100 TS_INPUT_FLAG_MOUSE_HWHEEL
//   0x0200 TS_INPUT_FLAG_QOE_TIMESTAMPS
// The table has NO 0x0002 entry (see kInputFlagMouse below).
struct InputCapabilitySet {
    static constexpr uint16_t kInputFlagScancodes = 0x0001;
    // NOT a flag of [MS-RDPBCGR] 2.2.7.1.6: the published flag table has no
    // 0x0002 value. This is a historical repo artifact that predates the spec
    // check; it is kept only because the protocol unit test still names it and
    // MUST NOT be advertised (see input_flags below).
    static constexpr uint16_t kInputFlagMouse = 0x0002;
    static constexpr uint16_t kInputFlagMouseX = 0x0004;
    // "Advertised by RDP 5.0 and 5.1 servers to indicate support for fast-path
    // input." This server decodes fast-path input, so the older flag is set
    // alongside FASTPATH_INPUT2 for a pre-5.2 client.
    static constexpr uint16_t kInputFlagFastPathInput = 0x0008;
    static constexpr uint16_t kInputFlagUnicode = 0x0010;
    // "Advertised by all RDP servers, except for RDP 4.0, 5.0, and 5.1 servers,
    // to indicate support for fast-path input. Clients that do not support this
    // flag will not be able to use fast-path input when connecting to RDP 5.2,
    // 6.0, ... 10.5 servers." A modern client checks this bit before it sends
    // fast-path input; without it the client falls back to slow-path input
    // (which HandleSlowPathPdu now decodes).
    static constexpr uint16_t kInputFlagFastPathInput2 = 0x0020;
    static constexpr uint16_t kInputFlagMouseHWheel = 0x0100;
    static constexpr uint16_t kInputFlagQoeTimestamps = 0x0200;
    // INPUT_FLAG_MOUSE_RELATIVE (0x0080): the server accepts relative pointer
    // deltas (TS_FP_RELPOINTER_EVENT / TS_POINTERX_EVENT). Without it those
    // bodies would be read as absolute positions.
    static constexpr uint16_t kInputFlagMouseRelative = 0x0080;

    // At a minimum INPUT_FLAG_SCANCODES MUST be set. INPUT_FLAG_MOUSE_HWHEEL is
    // advertised because the client can send PTRFLAGS_HWHEEL; [MS-RDPBCGR]
    // 2.2.8.1.1.3.1.1.1 forbids sending it to a server that did not indicate
    // support in its own Input Capability Set. The two fast-path flags match
    // what the server actually implements (fast-path input decoding).
    uint16_t input_flags = kInputFlagScancodes | kInputFlagFastPathInput |
                           kInputFlagFastPathInput2 | kInputFlagMouseX |
                           kInputFlagUnicode | kInputFlagMouseHWheel;
    uint32_t keyboard_layout = 0x00000409;
    uint32_t keyboard_type = 4;  // IBM enhanced 101/102
    uint32_t keyboard_sub_type = 0;
    uint32_t keyboard_function_key = 12;
    std::vector<uint8_t> ime_file_name;  // 64 bytes, UTF-16LE, NUL padded

    static Status parse(const CapabilitySet& set, InputCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_POINTER_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.5), 10 bytes total.
//
// Both cache sizes being zero makes the server report ERRINFO_NOCURSORCACHE, so
// a working client declares at least one non-zero size.
struct PointerCapabilitySet {
    uint16_t color_pointer_flag = 1;
    uint16_t color_pointer_cache_size = 0;
    uint16_t pointer_cache_size = 0;

    static Status parse(const CapabilitySet& set, PointerCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_SHARE_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.2.4), 8 bytes total.
struct ShareCapabilitySet {
    uint16_t node_id = 0;  // the client SHOULD send 0

    static Status parse(const CapabilitySet& set, ShareCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_VIRTUALCHANNEL_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.10), 8 or 12 bytes.
// VCChunkSize is optional, so both lengths are legal on the wire.
struct VirtualChannelCapabilitySet {
    static constexpr uint32_t kNoComp = 0x00000000;
    static constexpr uint32_t kComprSc = 0x00000001;
    static constexpr uint32_t kComprCs8k = 0x00000002;

    uint32_t flags = kNoComp;
    bool has_chunk_size = false;
    uint32_t chunk_size = 0;

    static Status parse(const CapabilitySet& set, VirtualChannelCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_FONT_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.2.5), nominally 8 bytes.
//
// The reference server sends 4 bytes (fontSupportFlags/pad2octets absent), which
// the specification itself annotates as a server bug. Both forms must parse.
struct FontCapabilitySet {
    static constexpr uint16_t kFontSupportFontList = 0x0001;

    bool has_support_flags = false;
    uint16_t font_support_flags = 0;

    static Status parse(const CapabilitySet& set, FontCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_CACHE_DEFINITION ([MS-RDPBCGR] 2.2.7.1.8.1).
struct CacheDefinition {
    uint16_t cache_entries = 0;
    uint16_t maximum_cell_size = 0;
};

// TS_GLYPHCACHE_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.8), 52 bytes total.
struct GlyphCacheCapabilitySet {
    static constexpr size_t kGlyphCaches = 10;

    std::vector<CacheDefinition> glyph_cache;  // 10 entries
    CacheDefinition frag_cache;
    uint16_t glyph_support_level = 0;
    uint16_t pad2octets = 0;

    static Status parse(const CapabilitySet& set, GlyphCacheCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_BITMAPCACHE_CAPABILITYSET_REV2 ([MS-RDPBCGR] 2.2.7.1.4.2), fixed 40 bytes
// (36-byte payload):
//   CacheFlags(2) | Pad2(1) | NumCellCaches(1) |
//   BitmapCache0..4CellInfo (5 x 4) | Pad3(12).
// All five cell-info slots are always present; slots beyond NumCellCaches are
// zero and each is "valid" only when NumCellCaches covers it.
struct BitmapCacheRev2CapabilitySet {
    // [MS-RDPBCGR] 2.2.7.1.4.2 CacheFlags: PERSISTENT_KEYS_EXPECTED_FLAG is
    // 0x0001 (the client will send a Persistent Key List PDU during Connection
    // Finalization) and ALLOW_CACHE_WAITING_LIST_FLAG is 0x0002. FreeRDP's
    // capabilities.h carries the same values.
    static constexpr uint16_t kPersistentKeysExpected = 0x0001;
    static constexpr uint16_t kAllowCacheWaitingList = 0x0002;
    // NumCellCaches maximum ([MS-RDPBCGR] 2.2.7.1.4.2): 5.
    static constexpr size_t kCellInfoSlots = 5;

    uint16_t cache_flags = 0;
    uint8_t num_cell_caches = 0;
    // Bitmap cache cell info, one per cache; the high bit marks a persistent
    // cache whose cell size is encoded differently.
    std::vector<uint32_t> cell_info;

    static Status parse(const CapabilitySet& set, BitmapCacheRev2CapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_RAIL_CAPS ([MS-RDPERP] 2.2.1.1.1), 8 bytes total: RailSupportLevel (4).
//
// Sent by the client in the Confirm Active PDU and by the server in the Demand
// Active PDU; it tells the peer that RAIL PDUs can be exchanged over the RAIL
// static virtual channel. The support-level flags MUST be zero unless
// kLevelSupported is set.
struct RailCapabilitySet {
    static constexpr uint32_t kLevelSupported = 0x00000001;
    static constexpr uint32_t kLevelDockedLangbarSupported = 0x00000002;
    static constexpr uint32_t kLevelShellIntegrationSupported = 0x00000004;
    static constexpr uint32_t kLevelLanguageImeSyncSupported = 0x00000008;
    static constexpr uint32_t kLevelServerToClientImeSyncSupported = 0x00000010;
    static constexpr uint32_t kLevelHideMinimizedAppsSupported = 0x00000020;
    static constexpr uint32_t kLevelWindowCloakingSupported = 0x00000040;
    static constexpr uint32_t kLevelHandshakeExSupported = 0x00000080;

    uint32_t rail_support_level = kLevelSupported;

    static Status parse(const CapabilitySet& set, RailCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_WINDOW_CAPABILITYSET ([MS-RDPERP] 2.2.1.1.2), 11 bytes total:
// capabilitySetType(2) + lengthCapability(2) + wndSupportLevel(4) +
// nIconCaches(1) + nIconCacheEntries(2). A RAIL client MUST send this in the
// Confirm Active PDU together with TS_RAIL_CAPS; without it the server does not
// create the RemoteApp window (observed: rail exec_results=0, no WindowMove).
struct WindowListCapabilitySet {
    static constexpr uint32_t kLevelNotSupported = 0x00000000;
    static constexpr uint32_t kLevelSupported = 0x00000001;

    uint32_t wnd_support_level = kLevelSupported;
    uint8_t num_icon_caches = 0;
    uint16_t num_icon_cache_entries = 0;

    static Status parse(const CapabilitySet& set, WindowListCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_SURFCMDS_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.2.10), 12 bytes total:
// cmdFlags(4) + reserved(4) + 4-byte header. The client claims the commands its
// parser implements (Set Surface Bits and Frame Marker; Stream Surface Bits is
// decoded but not yet claimed because its payload is not fully rendered).
//
// cmdFlags does NOT reuse the Surface Command type ids of [MS-RDPBCGR] 2.2.9.2
// (0x0001 Set Surface Bits, 0x0004 Frame Marker, 0x0006 Stream Surface Bits).
// The capability set assigns its own bits -- 0x00000002, 0x00000010 and
// 0x00000040 respectively -- and advertising the ids instead yields a set a
// Windows server does not recognize, so it never sends a Frame Marker and the
// client is left without a picture boundary (presenting half-updated frames is
// the drag tear). Verified against the specification table, xrdp's
// ms-rdpbcgr.h, FreeRDP's settings_types.h and rdp-proto.
struct SurfaceCommandsCapabilitySet {
    static constexpr uint32_t kCmdFlagSetSurfaceBits = 0x00000002;
    static constexpr uint32_t kCmdFlagFrameMarker = 0x00000010;
    static constexpr uint32_t kCmdFlagStreamSurfaceBits = 0x00000040;

    uint32_t cmd_flags = kCmdFlagSetSurfaceBits | kCmdFlagFrameMarker;

    static Status parse(const CapabilitySet& set, SurfaceCommandsCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_LARGE_POINTER_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.2.9), 8 bytes total:
// largePointerSupportFlags(2) + pad(2). Claimed by this client: the graphics
// pipeline decodes TS_LARGEPOINTERATTRIBUTE and draws the cached pointer shape.
struct LargePointerCapabilitySet {
    static constexpr uint16_t kFlagLargePointer = 0x0001;

    uint16_t support_flags = kFlagLargePointer;

    static Status parse(const CapabilitySet& set, LargePointerCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_FRAME_ACKNOWLEDGE_CAPABILITYSET ([MS-RDPRFX] 2.2.1.3), 8 bytes total:
// 4-byte header + maxUnacknowledgedFrameCount(4). Advertising it tells the
// server the client will acknowledge Frame Marker frames and how many in-flight
// frames it can buffer; the server then paces frames instead of slowing the
// whole session. Sending the set and never acknowledging would be worse than
// not sending it at all, which is why the render loop acknowledges every closed
// frame (see Client::SendFrameAcknowledge).
struct FrameAcknowledgeCapabilitySet {
    // A non-zero hint is what the specification asks for: 0 only says "the
    // client acknowledges frames" and gives the server nothing to pace with.
    static constexpr uint32_t kDefaultMaxUnacknowledged = 2;
    uint32_t max_unacknowledged_frame_count = kDefaultMaxUnacknowledged;

    static Status parse(const CapabilitySet& set,
                        FrameAcknowledgeCapabilitySet& out);
    CapabilitySet encode() const;
};

// TS_SOUND_CAPABILITYSET ([MS-RDPBCGR] 2.2.7.1.11), 8 bytes total:// soundFlags(2) + pad2octetsA(2). The client MUST send this set when the rdpsnd
// static virtual channel is advertised; without it the Windows server treats the
// session as audio-less and never streams SNDC_FORMATS / Wave2 PDUs on rdpsnd.
struct SoundCapabilitySet {
    // SOUND_BEEPS_FLAG: the client can play beeps (legacy slow-path sound).
    static constexpr uint16_t kSoundBeepsFlag = 0x0001;

    uint16_t sound_flags = 0;

    static Status parse(const CapabilitySet& set, SoundCapabilitySet& out);
    CapabilitySet encode() const;
};

// Builds the default client capability set used by this project: the sets that
// a working client must send, with conservative values.
//
// Deliberately excluded: capabilities that only the server sends, and codec sets
// whose payloads belong to other specifications.
//
// `rail_mode` opts into the RAIL capability ([MS-RDPERP]): only a RemoteApp
// session may claim TS_RAIL_CAPS. A desktop session that claims it makes the
// Windows server prepare a RemoteApp session whose desktop is never
// composited (the client sees a black screen).
//
// `audio_redirect` claims the Sound capability set when true (the rdpsnd static
// virtual channel was advertised). Without it the server streams no audio.
std::vector<CapabilitySet> BuildDefaultClientCapabilities(uint16_t desktop_width,
                                                           uint16_t desktop_height,
                                                           uint16_t color_depth,
                                                           bool rail_mode = false,
                                                           bool audio_redirect = false);

}  // namespace rtsc::proto

