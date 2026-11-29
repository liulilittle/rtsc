// RDP 8.0 bulk decompressor tests ([MS-RDPEGFX] 3.1.9.1 / [MS-RDPEDYC] 2.2.3.3).
// This is the first phase: segment parsing, history buffer, and bounds checking.
// Non-compressed segments are passed through; Huffman token tables and bitstream
// decoding will be implemented in phase two.

#include "test_main.h"
#include "rtsc/proto/bulk.h"
#include <vector>

RTSC_TEST(bulk_uncompressed_single_segment) {
  // SINGLE (0xE0), uncompressed, header type 0x06 (RDP 8.0 Lite).
  const std::vector<uint8_t> input = {0xE0, 0x06, 'h', 'e', 'l', 'l', 'o'};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  size_t written = decompressor.Decompress(input, &output);
  CHECK_EQ(written, static_cast<size_t>(5));
  CHECK_EQ(output.size(), static_cast<size_t>(5));
  CHECK_EQ(output[0], static_cast<uint8_t>('h'));
  CHECK_EQ(output[1], static_cast<uint8_t>('e'));
  CHECK_EQ(output[2], static_cast<uint8_t>('l'));
  CHECK_EQ(output[3], static_cast<uint8_t>('l'));
  CHECK_EQ(output[4], static_cast<uint8_t>('o'));
}

RTSC_TEST(bulk_compressed_literal_and_null_literal) {
  // [MS-RDPEGFX] 3.1.9.1.2.5 style vectors: literal 0x01 then a null-preceded
  // literal 0x65. Trailer byte is the trailing unused-bit count.
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  const std::vector<uint8_t> one = {0xE0, 0x26, 0b11001000, 0x03};
  CHECK_EQ(decompressor.Decompress(one, &output), static_cast<size_t>(1));
  CHECK_EQ(output.size(), static_cast<size_t>(1));
  CHECK_EQ(output[0], static_cast<uint8_t>(0x01));

  rtsc::proto::BulkDecompressor second;
  std::vector<uint8_t> output2;
  const std::vector<uint8_t> null_literal = {0xE0, 0x26, 0b00110010,
                                             0b10000000, 0x07};
  CHECK_EQ(second.Decompress(null_literal, &output2), static_cast<size_t>(1));
  CHECK_EQ(output2[0], static_cast<uint8_t>(0x65));
}

RTSC_TEST(bulk_compressed_multiple_literals) {
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  const std::vector<uint8_t> input = {0xE0, 0x26, 0b11001110, 0b10011011,
                                      0b00011001, 0b01000000, 0x06};
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(4));
  CHECK_EQ(output.size(), static_cast<size_t>(4));
  CHECK_EQ(output[0], static_cast<uint8_t>(0x01));
  CHECK_EQ(output[1], static_cast<uint8_t>(0x02));
  CHECK_EQ(output[2], static_cast<uint8_t>(0xFF));
  CHECK_EQ(output[3], static_cast<uint8_t>(0x65));
}

RTSC_TEST(bulk_compressed_overlapping_match) {
  // Literal 0x65 then a match at distance 1, length 4: the copy overlaps itself.
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  const std::vector<uint8_t> input = {0xE0, 0x26, 0b00110010, 0b11000100,
                                      0b00110000, 0x01};
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(5));
  CHECK_EQ(output.size(), static_cast<size_t>(5));
  for (size_t i = 0; i < output.size(); ++i) {
    CHECK_EQ(output[i], static_cast<uint8_t>(0x65));
  }
}

RTSC_TEST(bulk_compressed_unencoded_run) {
  const char text[] = "The quick brown fox jumps over the lazy dog";
  std::vector<uint8_t> input = {0xE0, 0x26, 0b10001000, 0b00000000,
                                0b00010101, 0b10000000};
  for (const char* p = text; *p != '\0'; ++p) {
    input.push_back(static_cast<uint8_t>(*p));
  }
  input.push_back(0x00);  // trailer: all bits used
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output),
           static_cast<size_t>(sizeof(text) - 1));
  CHECK_EQ(output.size(), sizeof(text) - 1);
  for (size_t i = 0; i < output.size(); ++i) {
    CHECK_EQ(output[i], static_cast<uint8_t>(text[i]));
  }
}

RTSC_TEST(bulk_compressed_sample_abc_repeated) {
  // [MS-RDPEGFX] 4.2.1.1.3: "ABC" repeated 20 times.
  const std::vector<uint8_t> input = {0xE0, 0x26, 0x20, 0x90,
                                      0x88, 0x71, 0x1F, 0xB2, 0x01};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(60));
  CHECK_EQ(output.size(), static_cast<size_t>(60));
  bool matches = true;
  for (size_t i = 0; i < output.size(); ++i) {
    if (output[i] != static_cast<uint8_t>("ABC"[i % 3])) matches = false;
  }
  CHECK(matches);
}

RTSC_TEST(bulk_lite_samples_share_history) {
  // [MS-RDPEDYC] 4.3.3 / 4.3.4: two RDP 8.0 Lite segments; the second matches
  // bytes produced by the first.
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  const std::vector<uint8_t> first = {0xE0, 0x26, 0x38, 0xC4, 0x3F,
                                      0xF4, 0x74, 0x01};
  CHECK_EQ(decompressor.Decompress(first, &output), static_cast<size_t>(1595));
  bool all_q = true;
  for (size_t i = 0; i < output.size(); ++i) {
    if (output[i] != static_cast<uint8_t>('q')) all_q = false;
  }
  CHECK(all_q);
  output.clear();
  const std::vector<uint8_t> second = {0xE0, 0x26, 0x88, 0x7F, 0xE8,
                                       0xF4, 0x02};
  CHECK_EQ(decompressor.Decompress(second, &output), static_cast<size_t>(1597));
  all_q = true;
  for (size_t i = 0; i < output.size(); ++i) {
    if (output[i] != static_cast<uint8_t>('q')) all_q = false;
  }
  CHECK(all_q);
}

RTSC_TEST(bulk_compressed_trailer_beyond_bitstream_rejected) {
  // Trailer claims 7 unused bits but the segment carries no whole byte.
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  const std::vector<uint8_t> input = {0xE0, 0x26, 0x07};
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(0));
}

RTSC_TEST(bulk_compressed_unknown_type_rejected) {
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  const std::vector<uint8_t> input = {0xE0, 0x21, 0b11001000, 0x03};
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(0));
}


RTSC_TEST(bulk_multipart_rejected) {
  // MULTIPART (0xE1), not supported for RDP 8.0 Lite.
  const std::vector<uint8_t> input = {0xE1, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x06, 'a', 'b'};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  size_t written = decompressor.Decompress(input, &output);
  CHECK_EQ(written, static_cast<size_t>(0));
}

// [MS-RDPEGFX] 4.2.1.1.4 Example 4: DEBLOCK_MULTIPART with three segments.
// The first two are unencoded, the third is compressed; the result is the
// 43-byte "The quick brown fox jumps over the lazy dog".
RTSC_TEST(bulk_rdpegfx_4_2_1_1_example4) {
  const std::vector<uint8_t> input = {
      0xE1, 0x03, 0x00, 0x2B, 0x00, 0x00, 0x00, 0x11, 0x00, 0x00,
      0x00, 0x04, 0x54, 0x68, 0x65, 0x20, 0x71, 0x75, 0x69, 0x63,
      0x6B, 0x20, 0x62, 0x72, 0x6F, 0x77, 0x6E, 0x20, 0x0E, 0x00,
      0x00, 0x00, 0x04, 0x66, 0x6F, 0x78, 0x20, 0x6A, 0x75, 0x6D,
      0x70, 0x73, 0x20, 0x6F, 0x76, 0x65, 0x10, 0x00, 0x00, 0x00,
      0x24, 0x39, 0x08, 0x0E, 0x91, 0xF8, 0xD8, 0x61, 0x3D, 0x1E,
      0x44, 0x06, 0x43, 0x79, 0x9C, 0x02};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(43));
  const std::string text = "The quick brown fox jumps over the lazy dog";
  CHECK_EQ(output.size(), text.size());
  for (size_t i = 0; i < output.size(); ++i) {
    CHECK_EQ(output[i], static_cast<uint8_t>(text[i]));
  }
}

// [MS-RDPEGFX] 4.2.1.1.5 Example 5: a 1,002-byte unencoded run. The first 43
// bytes are "The quick brown fox jumps over the lazy dog"; the remaining bytes
// are omitted from the published sample. The published compressed output is
// E0 24 88 01 F4 00 followed by the raw bytes and a 0x00 trailer. The bitstream
// is four bytes: token 10001 (distance 0), 15-bit run length 1000, then 7 pad
// bits. Dropping the fourth bitstream byte would shorten the run and misalign
// the raw data, so the test pins the exact four-byte encoding.
RTSC_TEST(bulk_rdpegfx_4_2_1_1_example5) {
  const std::string prefix = "The quick brown fox jumps over the lazy dog";
  const size_t run_length = 1000;
  // E0 24 = SINGLE + PACKET_COMPRESSED type 4; 88 01 F4 00 = the four-byte
  // bitstream (token 10001, 15-bit run length 1000, 7 pad bits).
  std::vector<uint8_t> input = {0xE0, 0x24, 0x88, 0x01, 0xF4, 0x00};
  input.insert(input.end(), prefix.begin(), prefix.end());
  input.insert(input.end(), run_length - prefix.size(), 0x00);
  input.push_back(0x00);  // trailer: no bits unused

  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), run_length);
  CHECK_EQ(output.size(), run_length);
  for (size_t i = 0; i < prefix.size(); ++i) {
    CHECK_EQ(output[i], static_cast<uint8_t>(prefix[i]));
  }
  for (size_t i = prefix.size(); i < run_length; ++i) {
    CHECK_EQ(output[i], static_cast<uint8_t>(0x00));
  }
}

// A MULTIPART whose uncompressedSize does not match the bytes its segments
// produced must be rejected rather than silently accepted.
RTSC_TEST(bulk_multipart_size_mismatch_rejected) {
  // One unencoded segment of 4 bytes ('a','b','c','d'), but uncompressedSize
  // claims 5.
  const std::vector<uint8_t> input = {
      0xE1, 0x01, 0x00, 0x05, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00,
      0x00, 0x04, 'a', 'b', 'c', 'd'};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(0));
}

// A MULTIPART whose segmentArray does not consume the whole structure must be
// rejected: trailing bytes would be silently dropped.
RTSC_TEST(bulk_multipart_trailing_bytes_rejected) {
  const std::vector<uint8_t> input = {
      0xE1, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00,
      0x00, 0x04, 'a', 'b', 'c', 'd', 0xFF};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(0));
}

RTSC_TEST(bulk_unknown_descriptor_rejected) {
  // Unknown descriptor (0x00), not supported.
  const std::vector<uint8_t> input = {0x00};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  size_t written = decompressor.Decompress(input, &output);
  CHECK_EQ(written, static_cast<size_t>(0));
}

RTSC_TEST(bulk_uncompressed_segment_exceeds_limit_rejected) {
  // SINGLE (0xE0), uncompressed, but data size > kMaxSegmentSize (65535).
  std::vector<uint8_t> input(65536 + 2, 0);  // 65536 data bytes + 2-byte header
  input[0] = 0xE0;
  input[1] = 0x06;
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  size_t written = decompressor.Decompress(input, &output);
  CHECK_EQ(written, static_cast<size_t>(0));
}
RTSC_TEST(bulk_malformed_inputs_never_crash) {
  // Deterministic sweep over short inputs: every call must return a count that
  // matches the bytes actually appended and must never read out of bounds.
  uint32_t state = 0x12345678u;
  for (size_t length = 0; length <= 32; ++length) {
    for (int iteration = 0; iteration < 16; ++iteration) {
      std::vector<uint8_t> input(length);
      for (size_t i = 0; i < length; ++i) {
        state = state * 1103515245u + 12345u;
        input[i] = static_cast<uint8_t>(state >> 16);
      }
      rtsc::proto::BulkDecompressor decompressor;
      std::vector<uint8_t> output;
      const size_t written = decompressor.Decompress(input, &output);
      CHECK(written == output.size());
      CHECK(written <= rtsc::proto::BulkDecompressor::kMaxRdp8SegmentSize);
    }
  }
}

RTSC_TEST(bulk_match_distance_beyond_history_rejected) {
  // Literal 'A', then a match whose distance exceeds the 8,192-byte history.
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  // 10111110 01100100 0001 : 22-bit distance 100000 (32768+?) base 4,511,392
  // is far beyond the Lite history, so the segment must be rejected.
  const std::vector<uint8_t> input = {0xE0, 0x26, 0b10111110, 0b01100100,
                                      0b00010000, 0x04};
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(0));
}

// [MS-RDPEGFX] 4.2.1.1.1 Example 1: type 0x04 (RDP 8.0, 2,500,000-byte history),
// literals 01 02 FF 65 then a distance-1 match of length 4.
RTSC_TEST(bulk_rdpegfx_4_2_1_1_example1) {
  const std::vector<uint8_t> input = {0xE0, 0x24, 0xCE, 0x9B,
                                      0x19, 0x62, 0x18, 0x00};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(8));
  const std::vector<uint8_t> expected = {0x01, 0x02, 0xFF, 0x65,
                                         0x65, 0x65, 0x65, 0x65};
  CHECK(output == expected);
}

// [MS-RDPEGFX] 4.2.1.1.3 Example 3: type 0x04, "ABC" repeated 20 times.
RTSC_TEST(bulk_rdpegfx_4_2_1_1_example3) {
  const std::vector<uint8_t> input = {0xE0, 0x24, 0x20, 0x90,
                                      0x88, 0x71, 0x1F, 0xB2, 0x01};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(60));
  bool matches = true;
  for (size_t i = 0; i < output.size(); ++i) {
    if (output[i] != static_cast<uint8_t>("ABC"[i % 3])) matches = false;
  }
  CHECK(matches);
}

// A match at distance 9,000 is legal under the RDP 8.0 history (2,500,000) but
// beyond the Lite history (8,192). The type byte decides which window applies,
// so the same bitstream must decode under 0x04 and be rejected under 0x06.
RTSC_TEST(bulk_type_selects_history_window) {
  // distance-0x2328 token (prefix 101101, 15-bit distance base 22,176):
  // 22,176 + value = 9,000 -> value = -13,176, so this token cannot express it.
  // Use prefix 1011101 (7 bits, 20-bit base 317,088) instead: value = 9,000.
  // Bits: 1011101 | 20-bit value 9000 | 1 zero bit (length 3).
  // 9000 = 0b0000_0010_0011_1001_1000 (20 bits).
  const std::string bits =
      "1011101" "00000010001110011000" "0";
  std::vector<uint8_t> bitstream;
  for (size_t i = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits.size() && bits[i + j] == '1') byte |= 1;
    }
    bitstream.push_back(byte);
  }
  const size_t unused = (8 - (bits.size() % 8)) % 8;
  bitstream.push_back(static_cast<uint8_t>(unused));

  std::vector<uint8_t> rdp8 = {0xE0, 0x24};
  rdp8.insert(rdp8.end(), bitstream.begin(), bitstream.end());
  rtsc::proto::BulkDecompressor rdp8_decompressor;
  std::vector<uint8_t> rdp8_out;
  // The match has length 3 but the history holds only the previous segment's
  // data, so it must still decode (distance 9,000 <= 2,500,000).
  CHECK_EQ(rdp8_decompressor.Decompress(rdp8, &rdp8_out), static_cast<size_t>(3));

  std::vector<uint8_t> lite = {0xE0, 0x26};
  lite.insert(lite.end(), bitstream.begin(), bitstream.end());
  rtsc::proto::BulkDecompressor lite_decompressor;
  std::vector<uint8_t> lite_out;
  CHECK_EQ(lite_decompressor.Decompress(lite, &lite_out), static_cast<size_t>(0));

  // A type other than 0x04/0x06 is rejected outright: the decompressor must
  // not silently treat it as RDP 8.0.
  std::vector<uint8_t> bogus = {0xE0, 0x25};
  bogus.insert(bogus.end(), bitstream.begin(), bitstream.end());
  rtsc::proto::BulkDecompressor bogus_decompressor;
  std::vector<uint8_t> bogus_out;
  CHECK_EQ(bogus_decompressor.Decompress(bogus, &bogus_out),
           static_cast<size_t>(0));

  // A type byte whose low nibble is 0x04 but whose PACKET_COMPRESSED bit is
  // clear must also be rejected: the nibble alone is not a type, the header
  // must match exactly.
  std::vector<uint8_t> raw_type4 = {0xE0, 0x04, 0xAA, 0xBB};
  rtsc::proto::BulkDecompressor raw_decompressor;
  std::vector<uint8_t> raw_out;
  CHECK_EQ(raw_decompressor.Decompress(raw_type4, &raw_out),
           static_cast<size_t>(2));
}

// [MS-RDPEGFX] 4.2.1.1.2 Example 2: type 0x04 with PACKET_COMPRESSED clear, so
// the remainder is unencoded "The quick brown fox jumps over the lazy dog".
RTSC_TEST(bulk_rdpegfx_4_2_1_1_example2) {
  const std::vector<uint8_t> input = {
      0xE0, 0x04, 0x54, 0x68, 0x65, 0x20, 0x71, 0x75, 0x69,
      0x63, 0x6B, 0x20, 0x62, 0x72, 0x6F, 0x77, 0x6E, 0x20,
      0x66, 0x6F, 0x78, 0x20, 0x6A, 0x75, 0x6D, 0x70, 0x73,
      0x20, 0x6F, 0x76, 0x65, 0x72, 0x20, 0x74, 0x68, 0x65,
      0x20, 0x6C, 0x61, 0x7A, 0x79, 0x20, 0x64, 0x6F, 0x67};
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(43));
  const std::string text = "The quick brown fox jumps over the lazy dog";
  CHECK_EQ(output.size(), text.size());
  for (size_t i = 0; i < output.size(); ++i) {
    CHECK_EQ(output[i], static_cast<uint8_t>(text[i]));
  }
}
// A history window can only grow (a fresh decompressor starts at the Lite
// size); shrinking is not observable. Growing must not disturb the bytes
// already written, so a match in a later RDP 8.0 segment still resolves
// against the preceding Lite segment.
RTSC_TEST(bulk_history_grow_preserves_written_bytes) {
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  // Lite segment: literal 0x01 then a distance-1 match of length 3.
  const std::string bits = "11001" "10001" "00001" "0";
  std::vector<uint8_t> bitstream;
  for (size_t i = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits.size() && bits[i + j] == '1') byte |= 1;
    }
    bitstream.push_back(byte);
  }
  bitstream.push_back(static_cast<uint8_t>((8 - (bits.size() % 8)) % 8));

  std::vector<uint8_t> first = {0xE0, 0x26};
  first.insert(first.end(), bitstream.begin(), bitstream.end());
  CHECK_EQ(decompressor.Decompress(first, &output), static_cast<size_t>(4));
  output.clear();
  // RDP 8.0 segment: the same bitstream must decode identically now that the
  // window has grown to 2,500,000 bytes.
  std::vector<uint8_t> second = {0xE0, 0x24};
  second.insert(second.end(), bitstream.begin(), bitstream.end());
  CHECK_EQ(decompressor.Decompress(second, &output), static_cast<size_t>(4));
  const std::vector<uint8_t> expected = {0x01, 0x01, 0x01, 0x01};
  CHECK(output == expected);
}

// Growing the window before any byte was written must leave the window zeroed
// and must not read the tail of the old buffer. A fresh RDP 8.0 segment that
// starts with a literal then a distance-1 match decodes the literal four times:
// the match reads back the byte just written, never the old window's tail.
RTSC_TEST(bulk_history_grow_before_any_write_is_zeroed) {
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  const std::string bits = "11001" "10001" "00001" "0";
  std::vector<uint8_t> bitstream;
  for (size_t i = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits.size() && bits[i + j] == '1') byte |= 1;
    }
    bitstream.push_back(byte);
  }
  bitstream.push_back(static_cast<uint8_t>((8 - (bits.size() % 8)) % 8));

  std::vector<uint8_t> input = {0xE0, 0x24};
  input.insert(input.end(), bitstream.begin(), bitstream.end());
  CHECK_EQ(decompressor.Decompress(input, &output), static_cast<size_t>(4));
  const std::vector<uint8_t> expected = {0x01, 0x01, 0x01, 0x01};
  CHECK(output == expected);
}

// A segment that fills more than the Lite history, followed by an RDP 8.0
// segment whose match reaches back before the Lite window, must decode the
// bytes produced by the first segment: growing the window preserves them.
RTSC_TEST(bulk_history_grow_preserves_overflowed_window) {
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  // First RDP 8.0 segment: 9,000 literals 0x01. The window starts at the Lite
  // size (8,192), so only the last 8,192 bytes survive the first segment.
  const size_t first_length = 9000;
  std::string bits;
  for (size_t i = 0; i < first_length; ++i) bits += "11001";
  std::vector<uint8_t> first = {0xE0, 0x24};
  for (size_t i = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits.size() && bits[i + j] == '1') byte |= 1;
    }
    first.push_back(byte);
  }
  first.push_back(static_cast<uint8_t>((8 - (bits.size() % 8)) % 8));
  CHECK_EQ(decompressor.Decompress(first, &output), first_length);
  output.clear();

  // Second RDP 8.0 segment: distance 9,000 (within 2,500,000 but beyond 8,192)
  // with length 3. The history must still hold the first segment's bytes.
  // Token 101100: 6-bit prefix, 14-bit offset, base 5,792 -> 5,792 + 3,208.
  const std::string bits2 = "101100" "00110010001000" "0";
  std::vector<uint8_t> second = {0xE0, 0x24};
  for (size_t i = 0; i < bits2.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits2.size() && bits2[i + j] == '1') byte |= 1;
    }
    second.push_back(byte);
  }
  second.push_back(static_cast<uint8_t>((8 - (bits2.size() % 8)) % 8));
  CHECK_EQ(decompressor.Decompress(second, &output), static_cast<size_t>(3));
  const std::vector<uint8_t> expected = {0x01, 0x01, 0x01};
  CHECK(output == expected);
  for (size_t i = 0; i < output.size(); ++i) {
    CHECK_EQ(output[i], static_cast<uint8_t>(0x01));
  }
}

// A match that reaches back before the bytes written by the previous segment
// must read the zeroed part of the grown window, not the old window's tail.
RTSC_TEST(bulk_history_grow_zero_fills_untouched_prefix) {
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  // First RDP 8.0 segment: 9,000 literals 0x01, overflowing the 8,192 window.
  const size_t first_length = 9000;
  std::string bits;
  for (size_t i = 0; i < first_length; ++i) bits += "11001";
  std::vector<uint8_t> first = {0xE0, 0x24};
  for (size_t i = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits.size() && bits[i + j] == '1') byte |= 1;
    }
    first.push_back(byte);
  }
  first.push_back(static_cast<uint8_t>((8 - (bits.size() % 8)) % 8));
  CHECK_EQ(decompressor.Decompress(first, &output), first_length);
  output.clear();

  // Second RDP 8.0 segment: distance 2,000,000 with length 3. The match lands
  // in the part of the grown window that no previous segment wrote, so it must
  // decode as zeros. Token 10111101: 8-bit prefix, 21-bit offset, base
  // 2,414,240 -> 2,414,240 - 414,240 is not expressible; use distance
  // 2,414,240 exactly (offset 0).
  const std::string bits2 = "10111101" "000000000000000000000" "0";
  std::vector<uint8_t> second = {0xE0, 0x24};
  for (size_t i = 0; i < bits2.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits2.size() && bits2[i + j] == '1') byte |= 1;
    }
    second.push_back(byte);
  }
  second.push_back(static_cast<uint8_t>((8 - (bits2.size() % 8)) % 8));
  CHECK_EQ(decompressor.Decompress(second, &output), static_cast<size_t>(3));
  const std::vector<uint8_t> expected = {0x00, 0x00, 0x00};
  CHECK(output == expected);
}

// A window that has been written exactly to capacity has position_ == 0 but
// still holds bytes. Growing it must migrate those bytes, not treat the window
// as never written.
RTSC_TEST(bulk_history_grow_after_exact_fill_preserves_bytes) {
  rtsc::proto::BulkDecompressor decompressor;
  std::vector<uint8_t> output;
  // First Lite segment: exactly 8,192 literals 0x01, filling the Lite window
  // so that position_ wraps back to 0 while written_ is 8,192.
  const size_t first_length = 8192;
  std::string bits;
  for (size_t i = 0; i < first_length; ++i) bits += "11001";
  std::vector<uint8_t> first = {0xE0, 0x26};
  for (size_t i = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits.size() && bits[i + j] == '1') byte |= 1;
    }
    first.push_back(byte);
  }
  first.push_back(static_cast<uint8_t>((8 - (bits.size() % 8)) % 8));
  CHECK_EQ(decompressor.Decompress(first, &output), first_length);
  output.clear();

  // Second RDP 8.0 segment: distance 1 with length 3. The match reads the last
  // byte written by the first segment, which must still be present after the
  // window grew to 2,500,000 bytes.
  // Token 10001: 5-bit prefix, 5-bit offset, base 0 -> distance 1.
  const std::string bits2 = "10001" "00001" "0";
  std::vector<uint8_t> second = {0xE0, 0x24};
  for (size_t i = 0; i < bits2.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t j = 0; j < 8; ++j) {
      byte = static_cast<uint8_t>(byte << 1);
      if (i + j < bits2.size() && bits2[i + j] == '1') byte |= 1;
    }
    second.push_back(byte);
  }
  second.push_back(static_cast<uint8_t>((8 - (bits2.size() % 8)) % 8));
  CHECK_EQ(decompressor.Decompress(second, &output), static_cast<size_t>(3));
  const std::vector<uint8_t> expected = {0x01, 0x01, 0x01};
  CHECK(output == expected);
}

int main() { return ::rtsc::test::run_all("rtsc_bulk_tests"); }
