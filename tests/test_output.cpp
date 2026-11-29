// Server fast-path output updates ([MS-RDPBCGR] 2.2.9.1.2).

#include "rtsc/proto/output.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using namespace rtsc::proto;

RTSC_TEST(fastpath_output_synchronize_update) {
    // fpOutputHeader(0x00) + length(0x05) + updateHeader(0x03) + size(0x0000).
    const std::vector<uint8_t> pdu = {0x00, 0x05, 0x03, 0x00, 0x00};
    FastPathOutputPdu out;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].code == FastPathUpdateCode::kSynchronize);
    CHECK(out.updates[0].data.empty());
    CHECK(out.updates[0].fragmentation == FastPathFragmentation::kSingle);
}

RTSC_TEST(fastpath_output_two_updates) {
    // synchronize(3 bytes) + pointer-position(code 8, 4-byte payload).
    const std::vector<uint8_t> pdu = {
        0x00, 0x0C,        // header + length = 12
        0x03, 0x00, 0x00,  // synchronize
        0x08, 0x04, 0x00,  // pointer position, size 4
        0x34, 0x12, 0x78, 0x56};
    FastPathOutputPdu out;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(2));
    CHECK(out.updates[0].code == FastPathUpdateCode::kSynchronize);
    CHECK(out.updates[1].code == FastPathUpdateCode::kPtrPosition);
    CHECK_EQ(out.updates[1].data.size(), static_cast<size_t>(4));
    CHECK_EQ(out.updates[1].data[0], static_cast<uint8_t>(0x34));
}

RTSC_TEST(fastpath_output_compression_flags_present) {
    // updateHeader 0x83 -> updateCode 3, frag 0, compression 2.
    const std::vector<uint8_t> pdu = {
        0x00, 0x06,        // header + length = 6
        0x83,              // updateCode 3, frag 0, compression 2
        0x20,              // compressionFlags (PACKET_COMPRESSED)
        0x00, 0x00};       // size 0
    FastPathOutputPdu out;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].has_compression_flags);
    CHECK_EQ(out.updates[0].compression_flags, static_cast<uint8_t>(0x20));
    CHECK(out.updates[0].is_compressed());
}

RTSC_TEST(fastpath_output_rejects_truncated_update) {
    // Declares 16 bytes of update data but only 3 follow.
    const std::vector<uint8_t> pdu = {0x00, 0x08, 0x01, 0x10, 0x00, 0xAA,
                                      0xBB, 0xCC};
    FastPathOutputPdu out;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), out) ==
          Status::NeedMoreData);
}

// A fast-path update header whose compression field is 0x1 or 0x3 has no
// compressionFlags byte ([MS-RDPBCGR] 2.2.9.1.2.1: only 0x2 introduces one).
// Treating the size bytes as a flags byte would shift the framing by one.
RTSC_TEST(fastpath_output_non_flag_compression_uses_size_directly) {
    // updateHeader 0x43 -> updateCode 3 (synchronize), frag 0, compression 1.
    // The next two bytes are the size, not a compressionFlags byte.
    const std::vector<uint8_t> pdu = {0x00, 0x05, 0x43, 0x00, 0x00};
    FastPathOutputPdu out;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].code == FastPathUpdateCode::kSynchronize);
    CHECK(!out.updates[0].has_compression_flags);
    CHECK(out.updates[0].data.empty());
}

// Fragmentation bits are carried in the update header; a kFirst update must be
// parsed with its payload intact, not dropped as a continuation.
RTSC_TEST(fastpath_output_fragmentation_bits_are_parsed) {
    // updateHeader 0x21 -> updateCode 1 (bitmap), frag 2 (kFirst), compression 0.
    const std::vector<uint8_t> pdu = {0x00, 0x06, 0x21, 0x01, 0x00, 0xAA};
    FastPathOutputPdu out;
    CHECK(FastPathOutputPdu::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].code == FastPathUpdateCode::kBitmap);
    CHECK(out.updates[0].fragmentation == FastPathFragmentation::kFirst);
    CHECK_EQ(out.updates[0].data.size(), static_cast<size_t>(1));
    CHECK_EQ(out.updates[0].data[0], static_cast<uint8_t>(0xAA));
}

// A fragmented fast-path update (FASTPATH_FRAGMENT_FIRST/NEXT/LAST) carries only
// part of the updateData in each fragment; the client must reassemble the
// fragments before dispatching the update ([MS-RDPBCGR] 2.2.9.1.2.1 /
// 2.2.7.2.6). SINGLE (0x0) passes through untouched.
namespace {

// Feeds a raw PDU (already framed) into the reassembler and returns its result.
FastPathReassembler::Result FeedPdu(FastPathReassembler& reasm,
                                     const std::vector<uint8_t>& raw,
                                     FastPathOutputPdu& out) {
    FastPathOutputPdu parsed;
    CHECK(FastPathOutputPdu::parse(raw.data(), raw.size(), parsed) ==
          Status::Ok);
    return reasm.Feed(parsed, out);
}

}  // namespace

RTSC_TEST(fastpath_reassembler_joins_first_next_last) {
    // Fragment 1 (FIRST, 0x21): updateCode 1 (bitmap), 1 payload byte.
    const std::vector<uint8_t> first = {0x00, 0x06, 0x21, 0x01, 0x00, 0xAA};
    // Fragment 2 (NEXT, 0x31): 1 payload byte.
    const std::vector<uint8_t> next = {0x00, 0x06, 0x31, 0x01, 0x00, 0xBB};
    // Fragment 3 (LAST, 0x11): 1 payload byte.
    const std::vector<uint8_t> last = {0x00, 0x06, 0x11, 0x01, 0x00, 0xCC};

    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    CHECK(FeedPdu(reasm, first, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, next, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, last, out) == FastPathReassembler::Result::kComplete);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].code == FastPathUpdateCode::kBitmap);
    CHECK(out.updates[0].fragmentation == FastPathFragmentation::kSingle);
    CHECK(out.updates[0].data == std::vector<uint8_t>({0xAA, 0xBB, 0xCC}));
}

// batch454: every rejected fragment must leave the reassembler in a clean state
// (D18). A malformed fragmented PDU (a FIRST/NEXT/LAST that carries further
// updates) used to return kError but leave the sequence open, so the following
// PDU would be appended to an orphaned buffer as if it were a valid fragment.
RTSC_TEST(fastpath_reassembler_rejected_fragmented_pdu_leaves_no_open_sequence) {
    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;

    // A FIRST followed by another update in the SAME PDU: malformed.
    FastPathOutputPdu mixed_first;
    FastPathUpdate first;
    first.code = FastPathUpdateCode::kBitmap;
    first.fragmentation = FastPathFragmentation::kFirst;
    first.data = {0xAA};
    FastPathUpdate extra;
    extra.code = FastPathUpdateCode::kBitmap;
    extra.fragmentation = FastPathFragmentation::kSingle;
    extra.data = {0xBB};
    mixed_first.updates.push_back(first);
    mixed_first.updates.push_back(extra);
    CHECK(reasm.Feed(mixed_first, out) == FastPathReassembler::Result::kError);

    // The rejection must have closed the sequence: a bare LAST now fails
    // instead of being appended to the orphaned FIRST payload.
    FastPathOutputPdu last_only;
    FastPathUpdate last;
    last.code = FastPathUpdateCode::kBitmap;
    last.fragmentation = FastPathFragmentation::kLast;
    last.data = {0xCC};
    last_only.updates.push_back(last);
    CHECK(reasm.Feed(last_only, out) == FastPathReassembler::Result::kError);

    // A fresh valid sequence still works (no stale bytes in the buffer).
    FastPathOutputPdu open;
    FastPathUpdate f2;
    f2.code = FastPathUpdateCode::kBitmap;
    f2.fragmentation = FastPathFragmentation::kFirst;
    f2.data = {0x11};
    open.updates.push_back(f2);
    FastPathOutputPdu close;
    FastPathUpdate l2;
    l2.code = FastPathUpdateCode::kBitmap;
    l2.fragmentation = FastPathFragmentation::kLast;
    l2.data = {0x22};
    close.updates.push_back(l2);
    CHECK(reasm.Feed(open, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(reasm.Feed(close, out) == FastPathReassembler::Result::kComplete);
    CHECK(out.updates[0].data == std::vector<uint8_t>({0x11, 0x22}));
}

// batch454: a fragmented PDU must carry exactly one update. A LAST followed by
// another update used to be silently truncated; it now fails closed.
RTSC_TEST(fastpath_reassembler_rejects_a_last_followed_by_another_update) {
    FastPathOutputPdu parsed;
    FastPathUpdate last;
    last.code = FastPathUpdateCode::kBitmap;
    last.fragmentation = FastPathFragmentation::kLast;
    last.data = {0xAA};
    FastPathUpdate extra;
    extra.code = FastPathUpdateCode::kBitmap;
    extra.fragmentation = FastPathFragmentation::kSingle;
    extra.data = {0xBB};
    parsed.updates.push_back(last);
    parsed.updates.push_back(extra);

    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    // Open a sequence first so the LAST branch is reached.
    FastPathOutputPdu open;
    FastPathUpdate first;
    first.code = FastPathUpdateCode::kBitmap;
    first.fragmentation = FastPathFragmentation::kFirst;
    first.data = {0x11};
    open.updates.push_back(first);
    CHECK(reasm.Feed(open, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(reasm.Feed(parsed, out) == FastPathReassembler::Result::kError);
}

// A SINGLE fragment is dispatched as-is, without buffering.
RTSC_TEST(fastpath_reassembler_single_passes_through) {
    const std::vector<uint8_t> pdu = {0x00, 0x06, 0x01, 0x01, 0x00, 0xAA};
    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    CHECK(FeedPdu(reasm, pdu, out) == FastPathReassembler::Result::kComplete);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK_EQ(out.updates[0].data.size(), static_cast<size_t>(1));
}

// A FIRST fragment that is never completed (no LAST) is discarded when a new
// FIRST arrives: an orphaned fragment must not be prepended to the next update.
RTSC_TEST(fastpath_reassembler_new_first_discards_previous) {
    const std::vector<uint8_t> first = {0x00, 0x06, 0x21, 0x01, 0x00, 0xAA};
    const std::vector<uint8_t> second_first = {0x00, 0x06, 0x21, 0x01, 0x00, 0xBB};
    const std::vector<uint8_t> last = {0x00, 0x06, 0x11, 0x01, 0x00, 0xCC};

    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    CHECK(FeedPdu(reasm, first, out) == FastPathReassembler::Result::kNeedMore);
    // A new FIRST while a sequence is open discards the orphaned one.
    CHECK(FeedPdu(reasm, second_first, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, last, out) == FastPathReassembler::Result::kComplete);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].data == std::vector<uint8_t>({0xBB, 0xCC}));
}

// The reassembly buffer is capped by the MaxRequestSize the client advertised in
// the Multifragment Update Capability Set ([MS-RDPBCGR] 2.2.7.2.6). A fragment
// sequence that would exceed it is rejected and the reassembler resets.
RTSC_TEST(fastpath_reassembler_rejects_oversized_sequence) {
    // MaxRequestSize 1: a first fragment of 2 bytes already exceeds it.
    FastPathReassembler reasm(1);
    FastPathOutputPdu out;
    const std::vector<uint8_t> first = {0x00, 0x07, 0x21, 0x02, 0x00, 0xAA, 0xBB};
    CHECK(FeedPdu(reasm, first, out) == FastPathReassembler::Result::kError);
    // After an error the reassembler is reset: a subsequent SINGLE passes.
    const std::vector<uint8_t> single = {0x00, 0x06, 0x01, 0x01, 0x00, 0x11};
    CHECK(FeedPdu(reasm, single, out) == FastPathReassembler::Result::kComplete);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK_EQ(out.updates[0].data[0], static_cast<uint8_t>(0x11));
}

// A SINGLE update that arrives while a FIRST/NEXT sequence is still open means
// the previous sequence was never completed; the orphan must be dropped, not
// prepended to the SINGLE update's payload.
RTSC_TEST(fastpath_reassembler_single_discards_orphan) {
    const std::vector<uint8_t> first = {0x00, 0x06, 0x21, 0x01, 0x00, 0xAA};
    const std::vector<uint8_t> single = {0x00, 0x06, 0x01, 0x01, 0x00, 0xBB};

    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    CHECK(FeedPdu(reasm, first, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, single, out) == FastPathReassembler::Result::kComplete);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].data == std::vector<uint8_t>({0xBB}));
    // The orphan is gone: a NEXT with no open sequence must be rejected rather
    // than appended to the stale buffer.
    const std::vector<uint8_t> stray_next = {0x00, 0x06, 0x31, 0x01, 0x00, 0xDD};
    CHECK(FeedPdu(reasm, stray_next, out) ==
          FastPathReassembler::Result::kError);
}

// A NEXT fragment with no sequence open is a protocol error, not a silently
// accepted continuation.
RTSC_TEST(fastpath_reassembler_rejects_next_without_first) {
    const std::vector<uint8_t> next = {0x00, 0x06, 0x31, 0x01, 0x00, 0xBB};
    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    CHECK(FeedPdu(reasm, next, out) == FastPathReassembler::Result::kError);
}

RTSC_TEST(update_bitmap_data_parses_one_rectangle) {
    ByteWriter d;
    d.u16le(1);       // numberRectangles
    d.u16le(0);       // destLeft
    d.u16le(0);       // destTop
    d.u16le(9);       // destRight
    d.u16le(9);       // destBottom
    d.u16le(10);      // width
    d.u16le(10);      // height
    d.u16le(32);      // bitsPerPixel
    d.u16le(0);       // flags
    d.u16le(4);       // bitmapLength
    d.u32le(0x11223344);
    const auto data = d.take();

    UpdateBitmapData bm;
    CHECK(UpdateBitmapData::parse(data.data(), data.size(), bm) == Status::Ok);
    CHECK_EQ(bm.number_rectangles, static_cast<uint16_t>(1));
    CHECK_EQ(bm.rectangles.size(), static_cast<size_t>(1));
    CHECK_EQ(bm.rectangles[0].width, static_cast<uint16_t>(10));
    CHECK_EQ(bm.rectangles[0].height, static_cast<uint16_t>(10));
    CHECK_EQ(bm.rectangles[0].bits_per_pixel, static_cast<uint16_t>(32));
    CHECK_EQ(bm.rectangles[0].dest_right, static_cast<uint16_t>(9));
    CHECK_EQ(bm.rectangles[0].bitmap_data.size(), static_cast<size_t>(4));
    CHECK_EQ(bm.rectangles[0].bitmap_data[0], static_cast<uint8_t>(0x44));
}

RTSC_TEST(update_bitmap_data_rejects_truncated_rectangles) {
    // Declares 2 rectangles but no rectangle data follows.
    ByteWriter d;
    d.u16le(2);  // numberRectangles
    const auto data = d.take();
    UpdateBitmapData bm;
    CHECK(UpdateBitmapData::parse(data.data(), data.size(), bm) ==
          Status::NeedMoreData);
}

RTSC_TEST(update_palette_data_parses_entries) {
    // TS_UPDATE_PALETTE_DATA ([MS-RDPBCGR] 2.2.9.1.1.3.1.2.3): numberColors is
    // a 32-bit field, so the palette entries start 4 bytes after the pad, not
    // 2 — a u16 read would shift every entry by two bytes.
    ByteWriter d;
    d.u16le(0x0002);  // UPDATETYPE_PALETTE
    d.u16le(0);       // pad2Octets
    d.u32le(3);       // numberColors
    d.u8(0x11); d.u8(0x22); d.u8(0x33);
    d.u8(0x44); d.u8(0x55); d.u8(0x66);
    d.u8(0x77); d.u8(0x88); d.u8(0x99);
    const auto data = d.take();

    UpdatePaletteData pal;
    CHECK(UpdatePaletteData::parse(data.data(), data.size(), pal) == Status::Ok);
    CHECK_EQ(pal.number_colors, static_cast<uint32_t>(3));
    CHECK_EQ(pal.entries.size(), static_cast<size_t>(9));
    CHECK_EQ(pal.entries[0], static_cast<uint8_t>(0x11));
    CHECK_EQ(pal.entries[8], static_cast<uint8_t>(0x99));
}

namespace {

// Builds a slow-path graphics update PDU (share data header + updateType + data).
std::vector<uint8_t> SlowPathUpdate(uint16_t update_type,
                                    const std::vector<uint8_t>& data) {
    ByteWriter w;
    w.u16le(static_cast<uint16_t>(ShareDataHeader::kSize + 2 + data.size()));
    w.u16le(0x0017);      // pduType: type=7 (datapdu), version=1
    w.u16le(0x03EF);      // pduSource
    w.u32le(0x000103EA);  // shareID
    w.u8(0);              // pad1
    w.u8(0x01);           // streamID
    w.u16le(0);           // uncompressedLength
    w.u8(0x02);           // pduType2 = PDUTYPE2_UPDATE
    w.u8(0);              // compressedType
    w.u16le(0);           // compressedLength
    w.u16le(update_type);
    if (!data.empty()) w.bytes(data.data(), data.size());
    return w.take();
}

}  // namespace

RTSC_TEST(slowpath_graphics_update_parses_bitmap) {
    // updateData = TS_UPDATE_BITMAP_DATA with 0 rectangles; the updateType is
    // consumed by SlowPathGraphicsUpdate::parse and is not part of the body.
    ByteWriter d;
    d.u16le(0);  // numberRectangles
    const auto pdu = SlowPathUpdate(kUpdateBitmap, d.take());

    SlowPathGraphicsUpdate out;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.update_type, static_cast<uint16_t>(kUpdateBitmap));
    CHECK_EQ(out.update_data.size(), static_cast<size_t>(2));

    UpdateBitmapData bm;
    CHECK(UpdateBitmapData::parse(out.update_data.data(), out.update_data.size(),
                                  bm) == Status::Ok);
    CHECK_EQ(bm.number_rectangles, static_cast<uint16_t>(0));
}

// [MS-RDPBCGR] 3.2.5.2: the compression usage information in the share data
// header MUST be examined, and compressed data MUST be decompressed before it
// is processed. A graphics update that declares a compressed payload but is
// parsed as raw bytes would decode the compressed stream as bitmap/orders.
RTSC_TEST(slowpath_graphics_update_rejects_compressed_payload) {
    ByteWriter d;
    d.u16le(0);  // numberRectangles
    auto pdu = SlowPathUpdate(kUpdateBitmap, d.take());
    CHECK_EQ(static_cast<size_t>(pdu[15]), static_cast<size_t>(0));
    pdu[15] = kPacketCompressed | 0x02;  // PACKET_COMPRESSED | RDP 6.0

    SlowPathGraphicsUpdate out;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), out) ==
          Status::InvalidField);
}

RTSC_TEST(slowpath_graphics_update_parses_synchronize) {
    // A synchronize update has no update data.
    const auto pdu = SlowPathUpdate(kUpdateSynchronize, {});
    SlowPathGraphicsUpdate out;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), out) == Status::Ok);
    CHECK_EQ(out.update_type, static_cast<uint16_t>(kUpdateSynchronize));
    CHECK(out.update_data.empty());
}

RTSC_TEST(slowpath_graphics_update_rejects_wrong_pdu_type2) {
    // pduType2 = PDUTYPE2_SYNCHRONIZE (0x1F) instead of PDUTYPE2_UPDATE.
    ByteWriter w;
    w.u16le(22);
    w.u16le(0x0017);
    w.u16le(0x03EF);
    w.u32le(0x000103EA);
    w.u8(0);
    w.u8(0x01);
    w.u16le(0);
    w.u8(0x1F);  // wrong pduType2
    w.u8(0);
    w.u16le(0);
    w.u16le(0x0001);
    const auto pdu = w.take();
    SlowPathGraphicsUpdate out;
    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), out) ==
          Status::InvalidType);
}

// The share control header's totalLength is the authoritative PDU size
// ([MS-RDPBCGR] 2.2.8.1.1.1.2); a graphics update whose declared size differs
// from the MCS payload would let trailing bytes leak into the order stream.
RTSC_TEST(slowpath_graphics_update_rejects_total_length_mismatch) {
    ByteWriter d;
    d.u16le(0);  // numberRectangles
    auto pdu = SlowPathUpdate(kUpdateBitmap, d.take());

    SlowPathGraphicsUpdate out;
    const uint16_t actual = static_cast<uint16_t>(pdu.size());

    std::vector<uint8_t> shorter = pdu;
    shorter[0] = static_cast<uint8_t>((actual - 1) & 0xFF);
    shorter[1] = static_cast<uint8_t>((actual - 1) >> 8);
    CHECK(SlowPathGraphicsUpdate::parse(shorter.data(), shorter.size(), out) ==
          Status::InvalidLength);

    std::vector<uint8_t> longer = pdu;
    longer[0] = static_cast<uint8_t>((actual + 1) & 0xFF);
    longer[1] = static_cast<uint8_t>((actual + 1) >> 8);
    CHECK(SlowPathGraphicsUpdate::parse(longer.data(), longer.size(), out) ==
          Status::InvalidLength);

    CHECK(SlowPathGraphicsUpdate::parse(pdu.data(), pdu.size(), out) == Status::Ok);
}

// batch470: the updateCode and compression subfields belong to the FIRST
// fragment; every fragment must repeat them ([MS-RDPBCGR] 2.2.9.1.2.1 /
// docs/spec/share-data.md 3.11). The reassembler used to copy them from the
// LAST PDU, so a server (or a corrupt stream) that repeated a different code
// there silently mis-dispatched the completed update.
RTSC_TEST(fastpath_reassembler_uses_first_fragment_header) {
    // FIRST declares updateCode 1 (bitmap); NEXT and LAST repeat code 2 to
    // prove the merge takes the FIRST value.
    const std::vector<uint8_t> first = {0x00, 0x06, 0x21, 0x01, 0x00, 0xAA};
    const std::vector<uint8_t> next = {0x00, 0x06, 0x32, 0x01, 0x00, 0xBB};
    const std::vector<uint8_t> last = {0x00, 0x06, 0x12, 0x01, 0x00, 0xCC};

    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    CHECK(FeedPdu(reasm, first, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, next, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, last, out) == FastPathReassembler::Result::kComplete);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].code == FastPathUpdateCode::kBitmap);
    CHECK(out.updates[0].fragmentation == FastPathFragmentation::kSingle);
    CHECK(out.updates[0].data == std::vector<uint8_t>({0xAA, 0xBB, 0xCC}));

    // Reset drops the remembered header too: a fresh reassembler must not
    // replay the previous sequence's code after an orphaned LAST.
    reasm.Reset();
    FastPathOutputPdu orphan_last;
    FastPathUpdate l;
    l.code = FastPathUpdateCode::kPalette;
    l.fragmentation = FastPathFragmentation::kLast;
    l.data = {0xDD};
    orphan_last.updates.push_back(l);
    CHECK(reasm.Feed(orphan_last, out) == FastPathReassembler::Result::kError);
}

// batch474: compression/compressionFlags belong to the FIRST fragment too; the
// merge must carry them (spec share-data.md 3.11 requires every fragment to
// repeat the same values). The reassembler used to copy them from the LAST PDU.
RTSC_TEST(fastpath_reassembler_uses_first_fragment_compression) {
    // FIRST: code 1, frag FIRST, compression 2 + flags 0x20. NEXT/LAST declare
    // compression 0 and no flags byte at all.
    const std::vector<uint8_t> first = {0x00, 0x07, 0xA1, 0x20, 0x01, 0x00, 0xAA};
    const std::vector<uint8_t> next = {0x00, 0x06, 0x31, 0x01, 0x00, 0xBB};
    const std::vector<uint8_t> last = {0x00, 0x06, 0x11, 0x01, 0x00, 0xCC};

    FastPathReassembler reasm(4096);
    FastPathOutputPdu out;
    CHECK(FeedPdu(reasm, first, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, next, out) == FastPathReassembler::Result::kNeedMore);
    CHECK(FeedPdu(reasm, last, out) == FastPathReassembler::Result::kComplete);
    CHECK_EQ(out.updates.size(), static_cast<size_t>(1));
    CHECK(out.updates[0].compression == 2);
    CHECK(out.updates[0].has_compression_flags);
    CHECK_EQ(out.updates[0].compression_flags, static_cast<uint8_t>(0x20));
}

int main() { return ::rtsc::test::run_all("rtsc_output_tests"); }
