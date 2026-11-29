// Audio Input Redirection structure layer ([MS-RDPEAI] 2.2). See rdpei.h.

#include "rtsc/proto/rdpei.h"

#include <algorithm>
#include <cstring>

namespace rtsc::proto {

const char* to_string(SndinMsg msg) {
    switch (msg) {
        case SndinMsg::kVersion: return "version";
        case SndinMsg::kFormats: return "formats";
        case SndinMsg::kOpen: return "open";
        case SndinMsg::kOpenReply: return "open-reply";
        case SndinMsg::kDataIncoming: return "data-incoming";
        case SndinMsg::kData: return "data";
        case SndinMsg::kFormatChange: return "format-change";
    }
    return "unknown";
}

bool SndinAudioFormat::operator==(const SndinAudioFormat& other) const {
    return format_tag == other.format_tag &&
           channels == other.channels &&
           samples_per_sec == other.samples_per_sec &&
           avg_bytes_per_sec == other.avg_bytes_per_sec &&
           block_align == other.block_align &&
           bits_per_sample == other.bits_per_sample &&
           cb_size == other.cb_size && extra == other.extra;
}

size_t SndinAudioFormat::frame_bytes() const {
    if (bits_per_sample == 0 || (bits_per_sample % 8) != 0) return 0;
    return static_cast<size_t>(channels) * (bits_per_sample / 8);
}

namespace {

// Encodes one AUDIO_FORMAT into `w`, returning false when the extension length
// contradicts cbSize (a broken encoder must not be silently accepted).
bool WriteFormat(ByteWriter& w, const SndinAudioFormat& f) {
    if (f.cb_size != f.extra.size()) return false;
    w.u16le(f.format_tag);
    w.u16le(f.channels);
    w.u32le(f.samples_per_sec);
    w.u32le(f.avg_bytes_per_sec);
    w.u16le(f.block_align);
    w.u16le(f.bits_per_sample);
    w.u16le(f.cb_size);
    w.bytes(f.extra.data(), f.extra.size());
    return true;
}

// Reads one AUDIO_FORMAT; `remaining` bounds the whole PDU so a lying cbSize
// cannot make the reader walk off the buffer.
bool ReadFormat(ByteReader& r, SndinAudioFormat& f) {
    uint16_t cb = 0;
    if (!r.u16le(f.format_tag)) return false;
    if (!r.u16le(f.channels)) return false;
    if (!r.u32le(f.samples_per_sec)) return false;
    if (!r.u32le(f.avg_bytes_per_sec)) return false;
    if (!r.u16le(f.block_align)) return false;
    if (!r.u16le(f.bits_per_sample)) return false;
    if (!r.u16le(cb)) return false;
    // A declared extension longer than what is left is a malformed packet,
    // not a short read: refuse it (fail closed).
    if (static_cast<size_t>(cb) > r.remaining()) return false;
    f.cb_size = cb;
    f.extra.assign(r.cursor(), r.cursor() + cb);
    return r.skip(cb);
}

}  // namespace

Status SndinVersionPdu::parse(const std::vector<uint8_t>& body,
                              SndinVersionPdu& out) {
    ByteReader r(body.data(), body.size());
    uint32_t v = 0;
    if (!r.u32le(v)) return Status::InvalidLength;
    // [MS-RDPEAI] 2.2.2.1 defines exactly {1,2}; anything else cannot be
    // interpreted (version 1 has no Format Change), so refuse rather than guess.
    if (v != kSndinVersion1 && v != kSndinVersion2) {
        return Status::InvalidVersion;
    }
    out.version = v;
    return Status::Ok;
}

std::vector<uint8_t> SndinVersionPdu::encode() const {
    ByteWriter w;
    w.u32le(version);
    return w.take();
}

Status SndinFormatsPdu::parse(const std::vector<uint8_t>& body,
                              SndinFormatsPdu& out,
                              bool validate_cb_size) {
    ByteReader r(body.data(), body.size());
    uint32_t count = 0;
    uint32_t cb = 0;
    if (!r.u32le(count)) return Status::InvalidLength;
    if (!r.u32le(cb)) return Status::InvalidLength;

    // Bound the loop by both the declared count and the bytes actually present:
    // a lying count must not cause an unbounded allocation or a long spin.
    std::vector<SndinAudioFormat> formats;
    formats.reserve(std::min<size_t>(count, r.remaining() / SndinAudioFormat::kFixedSize + 1));
    for (uint32_t i = 0; i < count; ++i) {
        SndinAudioFormat f;
        if (!ReadFormat(r, f)) return Status::InvalidLength;
        formats.push_back(std::move(f));
    }
    // Every byte of the fixed part plus the declared formats must have been
    // consumed exactly: a trailing-short or trailing-long body is malformed.
    if (!r.empty()) return Status::InvalidLength;

    if (validate_cb_size) {
        // Client->server form: cbSizeFormatsPacket MUST be the whole PDU minus
        // ExtraData, i.e. the fixed 8 bytes plus the encoded formats.
        ByteWriter probe;
        for (const auto& f : formats) {
            if (!WriteFormat(probe, f)) return Status::InvalidField;
        }
        const uint32_t expected =
            static_cast<uint32_t>(SndinFormatsPdu::kFixedSize + probe.size());
        if (cb != expected) return Status::InvalidLength;
    }
    // Server->client: cb is arbitrary and ignored, per the spec.
    out.num_formats = count;
    out.cb_size_formats_packet = cb;
    out.formats = std::move(formats);
    return Status::Ok;
}

std::vector<uint8_t> SndinFormatsPdu::encode() const {
    ByteWriter w;
    w.u32le(num_formats);
    // Computed rather than copied from num_formats: encode() is the
    // client->server direction, where the field carries a required value.
    ByteWriter body;
    for (const auto& f : formats) {
        // A format whose cb_size disagrees with its extension cannot be
        // encoded faithfully; skip it instead of writing a self-contradiction.
        if (f.cb_size != f.extra.size()) continue;
        WriteFormat(body, f);
    }
    w.u32le(static_cast<uint32_t>(SndinFormatsPdu::kFixedSize + body.size()));
    w.bytes(body.data().data(), body.data().size());
    return w.take();
}

bool SndinFormatsPdu::IsSubsetOf(const SndinFormatsPdu& server_formats) const {
    for (const auto& f : formats) {
        const bool found = std::any_of(
            server_formats.formats.begin(), server_formats.formats.end(),
            [&f](const SndinAudioFormat& s) { return s == f; });
        if (!found) return false;
    }
    return true;
}

Status SndinOpenPdu::parse(const std::vector<uint8_t>& body,
                           SndinOpenPdu& out) {
    ByteReader r(body.data(), body.size());
    if (!r.u32le(out.frames_per_packet)) return Status::InvalidLength;
    if (!r.u32le(out.initial_format)) return Status::InvalidLength;
    if (!ReadFormat(r, out.capture_format)) return Status::InvalidLength;
    if (!r.empty()) return Status::InvalidLength;
    return Status::Ok;
}

std::vector<uint8_t> SndinOpenPdu::encode() const {
    ByteWriter w;
    w.u32le(frames_per_packet);
    w.u32le(initial_format);
    WriteFormat(w, capture_format);
    return w.take();
}

Status SndinOpenReplyPdu::parse(const std::vector<uint8_t>& body,
                                SndinOpenReplyPdu& out) {
    ByteReader r(body.data(), body.size());
    if (!r.u32le(out.result_hresult)) return Status::InvalidLength;
    if (!r.empty()) return Status::InvalidLength;
    return Status::Ok;
}

std::vector<uint8_t> SndinOpenReplyPdu::encode() const {
    ByteWriter w;
    w.u32le(result_hresult);
    return w.take();
}

Status SndinDataIncomingPdu::parse(const std::vector<uint8_t>& body,
                                   SndinDataIncomingPdu& /*out*/) {
    if (!body.empty()) return Status::InvalidLength;
    return Status::Ok;
}

std::vector<uint8_t> SndinDataIncomingPdu::encode() const { return {}; }

Status SndinDataPdu::parse(const std::vector<uint8_t>& body,
                           SndinDataPdu& out) {
    out.pcm = body;
    return Status::Ok;
}

std::vector<uint8_t> SndinDataPdu::encode() const { return pcm; }

Status SndinFormatChangePdu::parse(const std::vector<uint8_t>& body,
                                   SndinFormatChangePdu& out) {
    ByteReader r(body.data(), body.size());
    if (!r.u32le(out.new_format)) return Status::InvalidLength;
    if (!r.empty()) return Status::InvalidLength;
    return Status::Ok;
}

std::vector<uint8_t> SndinFormatChangePdu::encode() const {
    ByteWriter w;
    w.u32le(new_format);
    return w.take();
}

}  // namespace rtsc::proto
