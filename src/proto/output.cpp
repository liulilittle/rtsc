// Server fast-path output updates ([MS-RDPBCGR] 2.2.9.1.2).

#include "rtsc/proto/output.h"

namespace rtsc::proto {

const char* to_string(FastPathUpdateCode code) {
    switch (code) {
        case FastPathUpdateCode::kOrders: return "orders";
        case FastPathUpdateCode::kBitmap: return "bitmap";
        case FastPathUpdateCode::kPalette: return "palette";
        case FastPathUpdateCode::kSynchronize: return "synchronize";
        case FastPathUpdateCode::kSurfaceCommands: return "surface-commands";
        case FastPathUpdateCode::kPtrNull: return "pointer-null";
        case FastPathUpdateCode::kPtrDefault: return "pointer-default";
        case FastPathUpdateCode::kPtrPosition: return "pointer-position";
        case FastPathUpdateCode::kColorPointer: return "color-pointer";
        case FastPathUpdateCode::kCachedPointer: return "cached-pointer";
        case FastPathUpdateCode::kPointer: return "pointer";
        case FastPathUpdateCode::kLargePointer: return "large-pointer";
    }
    return "unknown";
}

namespace {

// Parses one TS_FP_UPDATE and reports the bytes consumed. A zero-length update
// is legal (synchronize, pointer hide/default).
Status ParseUpdate(const uint8_t* data, size_t size, FastPathUpdate& out,
                   size_t& consumed) {
    if (data == nullptr || size < 1) return Status::NeedMoreData;
    const uint8_t h = data[0];
    out.code = static_cast<FastPathUpdateCode>(h & 0x0F);
    out.fragmentation = static_cast<FastPathFragmentation>((h >> 4) & 0x03);
    out.compression = static_cast<uint8_t>((h >> 6) & 0x03);

    size_t pos = 1;
    if (out.compression == 0x2) {
        if (pos >= size) return Status::NeedMoreData;
        out.has_compression_flags = true;
        out.compression_flags = data[pos++];
    }

    if (pos + 2 > size) return Status::NeedMoreData;
    const uint16_t len = static_cast<uint16_t>(data[pos]) |
                         (static_cast<uint16_t>(data[pos + 1]) << 8);
    pos += 2;

    if (pos + len > size) return Status::NeedMoreData;
    out.data.assign(data + pos, data + pos + len);
    pos += len;
    consumed = pos;
    return Status::Ok;
}

}  // namespace

FastPathReassembler::FastPathReassembler(size_t max_request_size)
    : max_request_size_(max_request_size == 0 ? 1 : max_request_size) {}

void FastPathReassembler::Reset() noexcept {
    buffer_.clear();
    sequence_open_ = false;
    first_code_ = FastPathUpdateCode::kSynchronize;
    first_compression_ = 0;
    first_has_compression_flags_ = false;
    first_compression_flags_ = 0;
}

FastPathReassembler::Result FastPathReassembler::Feed(
    const FastPathOutputPdu& pdu, FastPathOutputPdu& out) {
    // A fragmented update is a single TS_FP_UPDATE whose updateData is split
    // across several PDUs; only the first carries the updateHeader of the
    // logical update. The reassembler therefore operates on the first update of
    // each PDU (a fragmented sequence never mixes updates inside one PDU).
    if (pdu.updates.empty()) {
        out = pdu;
        return Result::kComplete;
    }
    const FastPathUpdate& first = pdu.updates[0];
    const bool has_more_in_pdu = pdu.updates.size() > 1;

    if (first.fragmentation == FastPathFragmentation::kSingle) {
        // SINGLE passes straight through, but a SINGLE while a sequence is open
        // means the previous sequence was never completed: drop the orphan.
        Reset();
        out = pdu;
        return Result::kComplete;
    }    if (first.fragmentation == FastPathFragmentation::kFirst) {
        // A new FIRST discards any in-progress sequence ([MS-RDPEGR]
        // 2.2.9.1.2.1: the fragments of one update form a sequence).
        Reset();
        buffer_.assign(first.data.begin(), first.data.end());
        if (buffer_.size() > max_request_size_) {
            // D18 (batch454): a failed fragment must leave the reassembler as it
            // was. Without this Reset the oversized payload stays buffered and
            // the next kNext/kLast would keep appending to a doomed sequence.
            Reset();
            return Result::kError;
        }
        sequence_open_ = true;
        // batch470: remember the FIRST fragment's header; the merged update
        // must carry it (the LAST fragment's copy is not authoritative).
        first_code_ = first.code;
        first_compression_ = first.compression;
        first_has_compression_flags_ = first.has_compression_flags;
        first_compression_flags_ = first.compression_flags;
        if (has_more_in_pdu) {
            // A fragmented sequence never mixes updates inside one PDU; a PDU
            // that does so is malformed and the open sequence is dropped.
            Reset();
            return Result::kError;
        }
        return Result::kNeedMore;
    }

    if (first.fragmentation == FastPathFragmentation::kNext) {
        if (!sequence_open_) return Result::kError;
        if (buffer_.size() + first.data.size() > max_request_size_) {
            Reset();
            return Result::kError;
        }
        buffer_.insert(buffer_.end(), first.data.begin(), first.data.end());
        if (has_more_in_pdu) {
            Reset();
            return Result::kError;
        }
        return Result::kNeedMore;
    }

    // kLast completes the sequence.
    if (!sequence_open_) return Result::kError;
    if (buffer_.size() + first.data.size() > max_request_size_) {
        Reset();
        return Result::kError;
    }
    buffer_.insert(buffer_.end(), first.data.begin(), first.data.end());
    sequence_open_ = false;

    // kLast completes the sequence. A PDU that carries further updates after a
    // LAST is malformed (batch454: it used to be silently dropped); fail closed
    // so the caller sees the desynchronisation instead of losing updates.
    if (has_more_in_pdu) {
        Reset();
        return Result::kError;
    }

    // The completed update carries the header of the FIRST fragment and the
    // concatenated updateData of every fragment.
    FastPathOutputPdu completed;
    completed.flags = pdu.flags;
    FastPathUpdate merged;
    merged.code = first_code_;
    merged.fragmentation = FastPathFragmentation::kSingle;
    merged.compression = first_compression_;
    merged.has_compression_flags = first_has_compression_flags_;
    merged.compression_flags = first_compression_flags_;
    merged.data = std::move(buffer_);
    completed.updates.push_back(std::move(merged));
    buffer_.clear();
    out = std::move(completed);
    return Result::kComplete;
}

Status FastPathOutputPdu::parse(const uint8_t* data, size_t size,
                                FastPathOutputPdu& out) {
    out.updates.clear();
    if (data == nullptr || size < 2) return Status::NeedMoreData;

    FastPathHeader hdr;
    Status s = FastPathHeader::parse(data, size, /*input=*/false, hdr);
    if (s != Status::Ok) return s;
    if (hdr.action != FastPathAction::kFastPath) return Status::InvalidType;
    out.flags = hdr.flags;

    FastPathLength len;
    s = FastPathLength::parse(data + 1, size - 1, len);
    if (s != Status::Ok) return s;
    const size_t len_bytes = len.two_byte ? 2 : 1;
    if (len.value < 1 + len_bytes || len.value > size) {
        return Status::InvalidLength;
    }

    size_t pos = 1 + len_bytes;
    while (pos < len.value) {
        FastPathUpdate up;
        size_t consumed = 0;
        s = ParseUpdate(data + pos, len.value - pos, up, consumed);
        if (s != Status::Ok) return s;
        if (consumed == 0) return Status::InvalidLength;  // cannot advance
        out.updates.push_back(std::move(up));
        pos += consumed;
    }
    return Status::Ok;
}

Status UpdateBitmapData::parse(const uint8_t* data, size_t size,
                               UpdateBitmapData& out) {
    out.rectangles.clear();
    if (data == nullptr || size < 2) return Status::NeedMoreData;

    // TS_UPDATE_BITMAP_DATA ([MS-RDPBCGR] 2.2.9.1.1.3.1.2.1): numberRectangles
    // followed by that many TS_BITMAP_DATA rectangles. The updateType is NOT
    // part of this structure: the dispatcher (slow-path TS_GRAPHICS_UPDATE or
    // fast-path updateHeader) consumes it before this parser runs.
    ByteReader r(data, size);
    if (!r.u16le(out.number_rectangles)) return Status::NeedMoreData;

    for (uint16_t i = 0; i < out.number_rectangles; ++i) {
        if (r.remaining() < BitmapData::kHeaderSize) return Status::NeedMoreData;
        BitmapData bd;
        uint16_t dest_left = 0, dest_top = 0;
        r.u16le(dest_left);
        r.u16le(dest_top);
        bd.dest_left = static_cast<int16_t>(dest_left);
        bd.dest_top = static_cast<int16_t>(dest_top);
        r.u16le(bd.dest_right);
        r.u16le(bd.dest_bottom);
        r.u16le(bd.width);
        r.u16le(bd.height);
        r.u16le(bd.bits_per_pixel);
        r.u16le(bd.flags);
        r.u16le(bd.bitmap_length);
        if (r.remaining() < bd.bitmap_length) return Status::NeedMoreData;
        bd.bitmap_data.assign(r.cursor(), r.cursor() + bd.bitmap_length);
        if (!r.skip(bd.bitmap_length)) return Status::NeedMoreData;
        out.rectangles.push_back(std::move(bd));
    }
    return Status::Ok;
}

Status UpdatePaletteData::parse(const uint8_t* data, size_t size,
                                UpdatePaletteData& out) {
    out.entries.clear();
    if (data == nullptr || size < 8) return Status::NeedMoreData;

    ByteReader r(data, size);
    uint16_t update_type = 0;
    if (!r.u16le(update_type)) return Status::NeedMoreData;
    if (update_type != 0x0002) return Status::InvalidType;  // UPDATETYPE_PALETTE
    uint16_t pad = 0;
    r.u16le(pad);
    // numberColors is a 32-bit field ([MS-RDPBCGR] 2.2.9.1.1.3.1.2.3; FreeRDP
    // reads it the same way) — reading it as u16 shifted every palette entry
    // by two bytes.
    if (!r.u32le(out.number_colors)) return Status::NeedMoreData;

    const size_t need = static_cast<size_t>(out.number_colors) * 3;
    if (r.remaining() < need) return Status::NeedMoreData;
    out.entries.assign(r.cursor(), r.cursor() + need);
    if (!r.skip(need)) return Status::NeedMoreData;
    return Status::Ok;
}

Status SlowPathGraphicsUpdate::parse(const uint8_t* data, size_t size,
                                     SlowPathGraphicsUpdate& out) {
    out.update_data.clear();
    if (data == nullptr || size < ShareDataHeader::kSize + 2) {
        return Status::NeedMoreData;
    }

    ShareDataHeader hdr;
    Status s = ShareDataHeader::parse(data, size, hdr);
    if (s != Status::Ok) return s;
    if (hdr.pdu_type2 != ShareDataPduType::kUpdate) return Status::InvalidType;
    // totalLength is the authoritative share PDU size ([MS-RDPBCGR]
    // 2.2.8.1.1.1.2); any mismatch would let bytes outside the declared PDU
    // join the update data (and, for orders, desync the order stream).
    if (static_cast<size_t>(hdr.control.total_length) != size) {
        return Status::InvalidLength;
    }
    // [MS-RDPBCGR] 3.2.5.2: the compression usage information in the share data
    // header MUST be examined, and compressed data MUST be decompressed before
    // it is processed. This parser has no decompression step, so a PDU that
    // declares a compressed payload is rejected rather than decoded as raw
    // bitmap/order bytes from the compressed stream.
    if ((hdr.compressed_type & kPacketCompressed) != 0) {
        return Status::InvalidField;
    }

    ByteReader r(data + ShareDataHeader::kSize,
                 size - ShareDataHeader::kSize);
    if (!r.u16le(out.update_type)) return Status::NeedMoreData;
    out.update_data.assign(r.cursor(), r.cursor() + r.remaining());
    return Status::Ok;
}

}  // namespace rtsc::proto
