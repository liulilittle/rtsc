// H.264/AVC decoder for RDPGFX ([MS-RDPEGFX] 2.2.1.5 / 2.2.2.2).
//
// RDPGFX_WIRE_TO_SURFACE_PDU_2 carries codecId kAvc420 (0x000B) / kAvc444
// (0x000E) / kAvc444v2 (0x000F) with an H.264 Access Unit as bitmapData. This
// header declares the decoder surface: NAL splitting, SPS/PPS parsing, slice
// header parsing, CAVLC entropy, dequantization, 4x4 inverse transform,
// intra prediction and YUV -> RGBA reconstruction.
//
// Scope (design docs/superpowers/specs/2026-11-11-avc-h264-decoder-design.md):
// only the RDPGFX-relevant subset: I/IDR slices, CAVLC (no CABAC), single
// slice per frame, Baseline/Main profile, 4:2:0 chroma, no inter P/B
// prediction in phase 1. Out-of-scope bitstreams return Status::InvalidField
// and are dropped; the pipeline never crashes on malformed input.
//
// This is a pure-C++ implementation, zero new external dependencies, mirroring
// the existing rfx.cpp / rfx_progressive.cpp layering: rtsc_proto owns the
// decoder; GraphicsPipeline owns per-codecContextId decoder instances and the
// surface blit.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/proto/byte_order.h"
#include "rtsc/proto/rdpgfx.h"

namespace rtsc::proto {

// H.264 profile_idc values relevant to RDPGFX (Baseline / Constrained Baseline
// / Main all share profile_idc 66 in practice; kept for documentation).
inline constexpr uint8_t kH264ProfileBaseline = 66;
inline constexpr uint8_t kH264ProfileMain = 77;
inline constexpr uint8_t kH264ProfileHigh = 100;

// Upper bound on a decoded H.264 frame (8192 x 8192, the project's maximum
// desktop). pic_width_in_mbs_minus1 comes from an unbounded Exp-Golomb field in
// the SPS, so without a cap a few bytes of SPS can describe a frame whose plane
// buffers are many gigabytes ([MS-RDPEGFX] 2.2.1.5 / [MS-RDPEGDI] 2.2.2.5).
inline constexpr uint32_t kMaxH264FramePixels = 8192u * 8192u;

// NAL unit type (H.264 7.3.1): only the types below are decoded; everything
// else is ignored.
enum class H264NalUnitType : uint8_t {
    kUnspecified = 0,
    kSliceNonIdr = 1,
    kSliceDataPartitionA = 2,
    kSliceDataPartitionB = 3,
    kSliceDataPartitionC = 4,
    kSliceIdr = 5,
    kSei = 6,
    kSeqParameterSet = 7,
    kPicParameterSet = 8,
    kAccessUnitDelimiter = 9,
    kEndOfSequence = 10,
    kEndOfStream = 11,
    kFiller = 12,
    kSeqParameterSetExt = 13,
};

// Chroma format (H.264 7.3.2.1.1): only 4:2:0 (1) and 4:4:4 (3) are relevant
// to RDPGFX; 4:2:2 (2) is rejected.
enum class H264ChromaFormat : uint8_t {
    kMonochrome = 0,
    kYuv420 = 1,
    kYuv422 = 2,
    kYuv444 = 3,
};

// Parsed Sequence Parameter Set (H.264 7.3.2.1.1), fields the decoder needs.
struct H264Sps {
    uint8_t profile_idc = 0;
    uint8_t constraint_flags = 0;
    uint8_t level_idc = 0;
    uint32_t seq_parameter_set_id = 0;
    H264ChromaFormat chroma_format_idc = H264ChromaFormat::kYuv420;
    uint32_t bit_depth_luma_minus8 = 0;
    uint32_t bit_depth_chroma_minus8 = 0;
    uint32_t log2_max_frame_num_minus4 = 0;
    uint32_t pic_order_cnt_type = 0;
    uint32_t log2_max_pic_order_cnt_lsb_minus4 = 0;
    uint32_t max_num_ref_frames = 0;
    bool gaps_in_frame_num_value_allowed_flag = false;
    uint32_t pic_width_in_mbs_minus1 = 0;
    uint32_t pic_height_in_map_units_minus1 = 0;
    bool frame_mbs_only_flag = false;
    bool frame_cropping_flag = false;
    uint32_t frame_crop_left_offset = 0;
    uint32_t frame_crop_right_offset = 0;
    uint32_t frame_crop_top_offset = 0;
    uint32_t frame_crop_bottom_offset = 0;
    bool vui_parameters_present_flag = false;

    // Derived picture size in luma samples (after cropping).
    uint32_t width = 0;
    uint32_t height = 0;
};

// Parsed Picture Parameter Set (H.264 7.3.2.2).
struct H264Pps {
    uint32_t pic_parameter_set_id = 0;
    uint32_t seq_parameter_set_id = 0;
    bool entropy_coding_mode_flag = false;  // 0 = CAVLC (supported), 1 = CABAC
    bool bottom_field_pic_order_in_frame_present_flag = false;
    uint32_t num_slice_groups_minus1 = 0;
    uint32_t num_ref_idx_l0_default_active_minus1 = 0;
    uint32_t num_ref_idx_l1_default_active_minus1 = 0;
    bool weighted_pred_flag = false;
    uint32_t weighted_bipred_idc = 0;
    int32_t pic_init_qp_minus26 = 0;
    int32_t pic_init_qs_minus26 = 0;
    int32_t chroma_qp_index_offset = 0;
    bool deblocking_filter_control_present_flag = false;
    bool constrained_intra_pred_flag = false;
    bool redundant_pic_cnt_present_flag = false;
};

// Parsed slice header (H.264 7.3.3), fields the decoder needs.
struct H264SliceHeader {
    uint32_t first_mb_in_slice = 0;
    uint32_t slice_type = 0;       // raw slice_type value (0..9 / I/P/B aliases)
    uint32_t pic_parameter_set_id = 0;
    uint32_t frame_num = 0;
    bool field_pic_flag = false;
    bool bottom_field_flag = false;
    uint32_t idr_pic_id = 0;
    uint32_t pic_order_cnt_lsb = 0;
    int32_t delta_pic_order_cnt_bottom = 0;
    int32_t delta_pic_order_cnt[2] = {0, 0};
    uint32_t redundant_pic_cnt = 0;
    int32_t slice_qp_delta = 0;
    uint32_t disable_deblocking_filter_idc = 0;
    int32_t slice_alpha_c0_offset_div2 = 0;
    int32_t slice_beta_offset_div2 = 0;
};

// One decoded frame: luma + chroma planes (4:2:0: chroma is half each axis),
// then RGBA8888 output.
struct H264Frame {
    std::vector<uint8_t> y;   // width * height
    std::vector<uint8_t> u;   // chroma_width * chroma_height
    std::vector<uint8_t> v;   // chroma_width * chroma_height
    std::vector<uint8_t> rgba; // width * height * 4
    uint32_t width = 0;
    uint32_t height = 0;
    H264ChromaFormat chroma_format = H264ChromaFormat::kYuv420;
    uint32_t chroma_width = 0;
    uint32_t chroma_height = 0;
    bool is_idr = false;
};

// Exp-Golomb reader over a caller-owned byte span. Reads bits MSB-first within
// each byte (H.264 bitstream convention).
class H264BitReader {
 public:
    H264BitReader(const uint8_t* data, size_t size)
        : data_(data), size_(size), bit_pos_(0) {}

    // Reads `count` bits (1..32) MSB-first; bits past the end read as 0.
    uint32_t GetBits(uint32_t count);
    // Reads one bit; bits past the end read as 0.
    bool GetBit();
    // Reads an unsigned Exp-Golomb code (ue(v)).
    uint32_t ReadUe();
    // Reads a signed Exp-Golomb code (se(v)).
    int32_t ReadSe();
    // Byte alignment: advance bit_pos_ to the next byte boundary.
    void AlignToByte();
    size_t byte_offset() const { return bit_pos_ / 8; }

 private:
    const uint8_t* data_;
    size_t size_;
    uint32_t bit_pos_ = 0;
};

// Splits an H.264 byte stream into NAL units on 0x00000001 start codes (with
// emulation-prevention removal of 0x000003). Returns Ok when at least one NAL
// was found, NeedMoreData when the buffer is shorter than a start code,
// InvalidField when the stream is structurally malformed.
Status SplitH264Nals(const uint8_t* data, size_t size,
                     std::vector<std::vector<uint8_t>>& nals);

// Parses one SPS NAL payload (without start code) into `out`.
Status ParseH264Sps(const uint8_t* data, size_t size, H264Sps& out);

// Parses one PPS NAL payload (without start code) into `out`.
Status ParseH264Pps(const uint8_t* data, size_t size, H264Pps& out);

// Parses one slice-header NAL payload (without start code) into `out`,
// consulting `sps`/`pps` for defaults.
Status ParseH264SliceHeader(const uint8_t* data, size_t size,
                            const H264Sps& sps, const H264Pps& pps,
                            bool idr_nal, H264SliceHeader& out);

// Decodes one complete H.264 access unit (one or more NAL units carrying a
// single picture) into `out`. Requires an SPS and PPS to have been seen first;
// `active_sps`/`active_pps` are the currently-active parameter sets (keyed by
// their ids). Returns Ok when a full picture was reconstructed.
Status DecodeH264Frame(const uint8_t* data, size_t size,
                       const H264Sps& active_sps, const H264Pps& active_pps,
                       H264Frame& out);

// CAVLC coefficient decode ([H.264] 9.3.1 / 9.3.1.1): decodes
// `num_coeffs` transform-coefficient levels from `bits` into `out` using the
// `nC` context (total zeros / trailing ones state). Returns Ok on success,
// NeedMoreData on a short stream, InvalidField on a malformed code. `scan`
// is the 4x4 zigzag scan (16 entries) the levels fill.
Status CavlcDecodeCoeffs(H264BitReader& bits, size_t num_coeffs,
                         int nC, const uint8_t* scan, int16_t* out);

// 4x4 inverse integer transform ([H.264] 8.5.2): `in` holds 16 dequantized
// levels in scan order; `out` receives 16 spatial samples (row-major).
void InvTran4x4(int16_t* in, int16_t* out);

// Intra 4x4 luma prediction ([H.264] 8.3.2.1): `mode` is the prediction mode
// (0..8), `left`/`top` are the 4-sample arrays to the left/above (already
// filtered at the boundary), `out` receives 16 predicted samples row-major.
void IntraPred4x4(uint8_t mode, const int16_t* left, const int16_t* top,
                  int16_t* out);

// YUV420 → RGBA8888 ([H.264] 8.6 / BT.709-ish, matches FreeRDP): `y` is
// w×h, `u`/`v` are (w/2)×(h/2); `out` receives w×h×4 bytes (BGRA, alpha
// 0xFF). `w`/`h` must be even.
void Yuv420ToRgba(const uint8_t* y, const uint8_t* u, const uint8_t* v,
                  uint32_t w, uint32_t h, uint8_t* out);

// Intra_16x16 prediction for one 4x4 block at (bx, by) within a 16x16
// macroblock ([H.264] 8.3.2.2): `top_luma`/`left_luma` hold reconstructed edge
// samples; `out` receives 16 predicted samples row-major.
void IntraPred16x16Block(uint8_t mode, uint32_t mb_x, uint32_t bx,
                         uint32_t by, const int16_t* top_luma,
                         const int16_t* left_luma, uint32_t mb_width,
                         int16_t* out);

// Phase-1 dequant shift ([H.264] 8.4.1 simplified): level * (1 << (qp % 6))
// >> (qp / 6) is approximated by a single left shift of (qp - 1) for qp >= 1,
// and 0 for qp <= 0. Extracted as a pure function so the shift magnitude is
// directly mutation-testable without building a full bitstream.
inline int ComputeDequantShift(int qp) { return qp > 0 ? qp - 1 : 0; }

// Parse a slice header from an already-positioned BitReader, leaving the
// reader at the first macroblock bit. Called by DecodeH264Frame so macroblock
// data can be read afterwards.
Status ParseSliceHeaderBits(H264BitReader& bits, const H264Sps& sps,
                            const H264Pps& pps, bool idr_nal,
                            H264SliceHeader& out);

// H.264 decoder instance tied to one RDPGFX codec_context_id. Keeps the active
// SPS/PPS and the previous reconstructed frame (for future P-frame prediction;
// phase 1 only decodes I/IDR and rejects P with InvalidField).
class H264Decoder {
 public:
    H264Decoder() = default;
    ~H264Decoder() = default;
    H264Decoder(const H264Decoder&) = delete;
    H264Decoder& operator=(const H264Decoder&) = delete;

    // Feeds one RDPGFX WIRE_TO_SURFACE_2 bitmapData access unit. `out` receives
    // the reconstructed RGBA frame on Ok. CABAC/inter/unsupported profiles
    // return InvalidField and leave state unchanged.
    Status Decode(const uint8_t* data, size_t size, H264Frame& out);

    const H264Sps* active_sps() const { return &sps_; }
    const H264Pps* active_pps() const { return &pps_; }
    bool has_sps() const { return has_sps_; }
    bool has_pps() const { return has_pps_; }

 private:
    bool has_sps_ = false;
    bool has_pps_ = false;
    H264Sps sps_;
    H264Pps pps_;
    // Previous reconstructed luma/chroma for inter prediction (phase 1 unused).
    std::vector<uint8_t> prev_y_;
    std::vector<uint8_t> prev_u_;
    std::vector<uint8_t> prev_v_;
};

}  // namespace rtsc::proto
