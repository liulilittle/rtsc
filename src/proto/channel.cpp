// Static virtual channel PDU framing ([MS-RDPBCGR] 2.2.6.1).

#include "rtsc/proto/channel.h"

#include <algorithm>

namespace rtsc::proto {

Status ChannelPduHeader::parse(const uint8_t* data, size_t size,
                               ChannelPduHeader& out) {
    if (data == nullptr || size < kSize) return Status::NeedMoreData;
    ByteReader r(data, size);
    r.u32le(out.length);
    r.u32le(out.flags);
    return Status::Ok;
}

Status ChannelReassembler::Feed(const ChannelPduHeader& header,
                                const uint8_t* data, size_t size, bool& complete,
                                std::vector<uint8_t>& message, bool* overflowed) {
    complete = false;
    message.clear();
    if (overflowed != nullptr) *overflowed = false;

    if ((header.flags & kChannelFirst) != 0) {
        // A second FIRST while a message is still open means the previous one
        // lost a chunk; it can never complete, so report the framing error
        // instead of silently discarding it ([MS-RDPBCGR] 2.2.6.1).
        if (started_) {
            Reset();
            return Status::InvalidField;
        }
        // A new message begins.
        // A declared total above the cap is rejected before a single byte is
        // buffered: the sequence could otherwise stay open forever with a
        // 4 GiB header while the sum of chunk payloads grows unbounded.
        buffer_.clear();
        if (header.length > kMaxChannelMessageBytes) {
            Reset();
            if (overflowed != nullptr) *overflowed = true;
            return Status::InvalidLength;
        }
        expected_length_ = header.length;
        started_ = true;
    } else {
        // A middle/last chunk with no open sequence cannot be placed.
        if (!started_) return Status::InvalidField;
        // Every chunk of one message carries the same total length
        // ([MS-RDPBCGR] 2.2.6.1.1); a changed declaration is a framing error.
        if (header.length != expected_length_) {
            Reset();
            return Status::InvalidLength;
        }
    }

    if (data != nullptr && size > 0) {
        // Two independent bounds. The first keeps the sum inside the absolute
        // cap; the second keeps it inside what this message declared, because
        // a peer that announces N bytes and then sends more can never produce a
        // valid message -- waiting for LAST would leave the surplus buffered
        // while the next message's chunks are appended to it ([MS-RDPBCGR]
        // 2.2.6.1: one message per FIRST..LAST run).
        // Both checks use subtraction so the sums cannot wrap around size_t.
        if (size > kMaxChannelMessageBytes ||
            buffer_.size() > kMaxChannelMessageBytes - size ||
            size > expected_length_ - buffer_.size()) {
            Reset();
            if (overflowed != nullptr) *overflowed = true;
            return Status::InvalidLength;
        }
        buffer_.insert(buffer_.end(), data, data + size);
    }

    if ((header.flags & kChannelLast) != 0) {
        if (buffer_.size() != expected_length_) {
            Reset();
            return Status::InvalidLength;
        }
        message = std::move(buffer_);
        buffer_.clear();
        started_ = false;
        complete = true;
    }
    return Status::Ok;
}

void ChannelReassembler::Reset() {
    buffer_.clear();
    expected_length_ = 0;
    started_ = false;
}

std::vector<std::vector<uint8_t>> FragmentChannelMessage(
    const std::vector<uint8_t>& message, size_t chunk_size) {
    std::vector<std::vector<uint8_t>> chunks;
    if (message.empty() || chunk_size == 0) return chunks;
    // The peer's ChannelReassembler rejects any message whose declared Length
    // exceeds kMaxChannelMessageBytes (channel.cpp:37) and refuses to buffer
    // past it (:57-58). The Length field written below is the message size, so
    // emitting chunks for a larger message dies at the receiver while this
    // side reports success; refuse to fragment it.
    if (message.size() > kMaxChannelMessageBytes) return chunks;

    const size_t total = message.size();
    size_t pos = 0;
    while (pos < total) {
        const size_t n = std::min(chunk_size, total - pos);
        uint32_t flags = kChannelShowProtocol;
        if (pos == 0) flags |= kChannelFirst;
        if (pos + n == total) flags |= kChannelLast;

        ByteWriter w;
        w.u32le(static_cast<uint32_t>(total));
        w.u32le(flags);
        w.bytes(message.data() + pos, n);
        chunks.push_back(w.take());
        pos += n;
    }
    return chunks;
}

}  // namespace rtsc::proto
