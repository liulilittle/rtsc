// RDP 8.0 bulk decompressor ([MS-RDPEGFX] 3.1.9.1 / [MS-RDPEDYC] 2.2.3.3).
// Decodes both flavours of RDP_SEGMENTED_DATA: RDP 8.0 (compression type 0x04,
// 2,500,000-byte history, 65,535-byte segment ceiling) and RDP 8.0 Lite (type
// 0x06, 8,192-byte history, 8,192-byte ceiling) as carried by
// DYNVC_DATA_FIRST_COMPRESSED / DYNVC_DATA_COMPRESSED.
//
// The history window is therefore per-type, not fixed at the Lite size: the
// official [MS-RDPEGFX] 4.2.1.1 samples use type 0x04 and would otherwise be
// rejected as a distance beyond the Lite history.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rtsc::proto {

class BulkDecompressor {
 public:
  BulkDecompressor();

  // Decompresses one RDP_SEGMENTED_DATA structure, appending the result to
  // `output`. Returns the number of bytes appended, or 0 when the input is
  // malformed or uses an unsupported descriptor/compression type.
size_t Decompress(const std::vector<uint8_t>& input,
                  std::vector<uint8_t>* output);

    // Total uncompressed bytes this context has produced. Segment bodies may
    // reference earlier bytes, so a consumer that resets the protocol has to be
    // able to tell whether the shared history is still populated.
    size_t written() const { return written_; }

  // Validates that `input` is a single RDP 8.0 Lite segment, the only form the
  // DVC compressed-data transport allows ([MS-RDPEDYC] 2.2.3.3/2.2.3.4):
  // SINGLE descriptor, compression type 0x06, no MULTIPART, no full RDP 8.0.
  // Returns true when Decompress may be called on it.
  static bool IsLiteSingleSegment(const std::vector<uint8_t>& input);

  // The RDP_SEGMENTED_DATA descriptor bytes ([MS-RDPEGFX] 2.1).
  static constexpr uint8_t kSegmentedDescriptorSingle = 0xE0;
  static constexpr uint8_t kSegmentedDescriptorMultipart = 0xE1;

  // Maximum uncompressed bytes in a single RDP 8.0 segment
  // ([MS-RDPEGFX] 3.1.9.1: 65,535).
  static constexpr size_t kMaxRdp8SegmentSize = 65535;
  // RDP 8.0 history window, which bounds the maximum match distance
  // ([MS-RDPEGFX] 3.1.9.1: 2,500,000).
  static constexpr size_t kRdp8HistorySize = 2500000;
  // Maximum uncompressed bytes in a single RDP 8.0 Lite segment
  // ([MS-RDPEDYC] 2.2.3.3 / [MS-RDPEGFX] 3.1.9.1).
  static constexpr size_t kMaxSegmentSize = 8192;
  // RDP 8.0 Lite history window, which bounds the maximum match distance.
  static constexpr size_t kHistorySize = 8192;

 private:
  // Decompresses the bulkData of one RDP8_BULK_ENCODED_DATA structure (a SINGLE
  // descriptor body, or one element of a MULTIPART segmentArray).
  size_t DecompressSingle(const std::vector<uint8_t>& input,
                          std::vector<uint8_t>* output);

  // Decodes an RDP_SEGMENTED_DATA with the MULTIPART descriptor (0xE1):
  // segmentCount (2 bytes LE), uncompressedSize (4 bytes LE), then that many
  // RDP_DATA_SEGMENT entries (4-byte LE size + bulkData).
  size_t DecompressMultipart(const std::vector<uint8_t>& input,
                             std::vector<uint8_t>* output);

  void AppendRaw(const std::vector<uint8_t>& input, size_t offset,
                 size_t count, std::vector<uint8_t>* output);
  void PushLiteral(uint8_t value, std::vector<uint8_t>* output);
  void CopyMatch(uint32_t distance, size_t length,
                 std::vector<uint8_t>* output);
  // Resizes the history to `size` bytes, preserving the bytes already written
  // (a larger window must not discard what a previous segment produced).
  void EnsureHistory(size_t size);

  std::vector<uint8_t> history_;
  size_t position_ = 0;
  // Total bytes ever written. Distinguishes an empty window (position_ == 0,
  // nothing to migrate) from a full one (position_ == 0, oldest byte at index 0).
  size_t written_ = 0;
};

}  // namespace rtsc::proto
