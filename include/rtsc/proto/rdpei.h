// Audio Input Redirection virtual channel extension structure layer
// ([MS-RDPEAI] 2.2), the client-to-server counterpart of rdpsnd.
//
// Reference: [MS-RDPEAI] 2.1 (transport: drdynvc dynamic channel "AUDIO_INPUT"),
// 2.2.1 (SNDIN_PDU header), 2.2.2.1 (Version PDU), 2.2.2.2 (Sound Formats PDU),
// 2.2.2.3 (Open PDU), 2.2.2.4 (Open Reply PDU), 2.2.2.5/6 (Data Incoming /
// Data PDU), 2.2.2.7 (Format Change PDU).
//
// Every PDU starts with a one-byte MessageId. The payload is little-endian,
// matching [MS-RDPEDYC] and the rest of the RDP protocol family.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/proto/byte_order.h"

namespace rtsc::proto {

// SNDIN_PDU.MessageId ([MS-RDPEAI] 2.2.1).
enum class SndinMsg : uint8_t {
    kVersion = 0x01,
    kFormats = 0x02,
    kOpen = 0x03,
    kOpenReply = 0x04,
    kDataIncoming = 0x05,
    kData = 0x06,
    kFormatChange = 0x07,
};

const char* to_string(SndinMsg msg);

// Protocol versions in the Version PDU ([MS-RDPEAI] 2.2.2.1). Version 2 adds
// the Format Change PDU; anything else is refused rather than guessed.
enum SndinVersion : uint32_t {
    kSndinVersion1 = 0x00000001,
    kSndinVersion2 = 0x00000002,
};

// AUDIO_FORMAT ([MS-RDPEAI] 2.2.2.2 refers to [MS-RDPEA] 2.2.2.1.1): the same
// 16-byte fixed layout plus cbSize bytes of extension.
struct SndinAudioFormat {
    static constexpr size_t kFixedSize = 18;
    static constexpr uint16_t kFormatPcm = 0x0001;

    uint16_t format_tag = 0;
    uint16_t channels = 0;
    uint32_t samples_per_sec = 0;
    uint32_t avg_bytes_per_sec = 0;
    uint16_t block_align = 0;
    uint16_t bits_per_sample = 0;
    uint16_t cb_size = 0;
    std::vector<uint8_t> extra;

    bool operator==(const SndinAudioFormat& other) const;
    // Frame bytes implied by this format, or 0 when it is not a whole number of
    // bytes (used to validate Open.FramesPerPacket against the negotiated list).
    size_t frame_bytes() const;
};

// Version PDU body ([MS-RDPEAI] 2.2.2.1): Version(4).
struct SndinVersionPdu {
    uint32_t version = 0;

    static Status parse(const std::vector<uint8_t>& body, SndinVersionPdu& out);
    std::vector<uint8_t> encode() const;
};

// Sound Formats PDU body ([MS-RDPEAI] 2.2.2.2):
// NumFormats(4) + cbSizeFormatsPacket(4) + AUDIO_FORMAT[NumFormats].
// Server->client: cbSizeFormatsPacket is arbitrary and MUST be ignored on
// receipt. Client->server: it MUST equal the whole-PDU size minus ExtraData,
// i.e. 8 + the encoded formats -- compute_sizes() enforces that for encode().
struct SndinFormatsPdu {
    uint32_t num_formats = 0;
    uint32_t cb_size_formats_packet = 0;
    std::vector<SndinAudioFormat> formats;

    // Fixed part is 8 bytes: NumFormats + cbSizeFormatsPacket.
    static constexpr size_t kFixedSize = 8;

    // Parses the body. `server_side_cb_size_is_meaningless` mirrors the spec:
    // a non-zero cbSize from the server is accepted without validation, while
    // a client's value must match the computed size (checked here so a broken
    // encoder cannot pass silently).
    static Status parse(const std::vector<uint8_t>& body, SndinFormatsPdu& out,
                        bool validate_cb_size);
    std::vector<uint8_t> encode() const;
    // True when every entry is present in `server_formats` (the client's list
    // MUST be a subset of the server's, [MS-RDPEAI] 3.2.5.1.5).
    bool IsSubsetOf(const SndinFormatsPdu& server_formats) const;
};

// Open PDU body ([MS-RDPEAI] 2.2.2.3):
// FramesPerPacket(4) + initialFormat(4) + WAVEFORMATEX + ExtraFormatData.
struct SndinOpenPdu {
    static constexpr size_t kFixedSize = 8;

    uint32_t frames_per_packet = 0;
    uint32_t initial_format = 0;
    SndinAudioFormat capture_format;

    static Status parse(const std::vector<uint8_t>& body, SndinOpenPdu& out);
    std::vector<uint8_t> encode() const;
};

// Open Reply PDU body ([MS-RDPEAI] 2.2.2.4): Result HRESULT(4).
struct SndinOpenReplyPdu {
    uint32_t result_hresult = 0;

    static Status parse(const std::vector<uint8_t>& body,
                        SndinOpenReplyPdu& out);
    std::vector<uint8_t> encode() const;
};

// Data Incoming PDU body ([MS-RDPEAI] 2.2.2.5): empty.
struct SndinDataIncomingPdu {
    static Status parse(const std::vector<uint8_t>& body,
                        SndinDataIncomingPdu& out);
    std::vector<uint8_t> encode() const;
};

// Data PDU body ([MS-RDPEAI] 2.2.2.6): the encoded audio payload.
struct SndinDataPdu {
    std::vector<uint8_t> pcm;

    static Status parse(const std::vector<uint8_t>& body, SndinDataPdu& out);
    std::vector<uint8_t> encode() const;
};

// Format Change PDU body ([MS-RDPEAI] 2.2.2.7): NewFormat(4).
struct SndinFormatChangePdu {
    uint32_t new_format = 0;

    static Status parse(const std::vector<uint8_t>& body,
                        SndinFormatChangePdu& out);
    std::vector<uint8_t> encode() const;
};

}  // namespace rtsc::proto
