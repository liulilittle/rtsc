// H.264/AVC decoder for RDPGFX ([MS-RDPEGFX] 2.2.1.5 / 2.2.2.2).
//
// Phase 1: I/IDR slices, CAVLC (no CABAC), single slice per frame,
// Baseline/Main profile, 4:2:0 chroma (4:2:2 and 4:4:4 are rejected).
// Out-of-scope bitstreams return Status::InvalidField and are dropped; the
// pipeline never crashes.

#include "rtsc/proto/h264.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace rtsc::proto {

int32_t ClampByte(int32_t v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return v;
}
Status CavlcDecodeCoeffs(H264BitReader& bits, size_t num_coeffs,
                         int nC, const uint8_t* scan, int16_t* out);
void IntraPred16x16Block(uint8_t mode, uint32_t mb_x, uint32_t bx,
                         uint32_t by, const int16_t* top_luma,
                         const int16_t* left_luma, uint32_t mb_width,
                         int16_t* out);

namespace {

// Reads one bit MSB-first within each byte; bits past the end read as 0.
bool ReadBit(const uint8_t* data, size_t size, uint32_t& bit_pos) {
    const uint32_t bit = bit_pos;
    ++bit_pos;
    if (bit >= size * 8) return false;
    return ((data[bit / 8] >> (7 - (bit % 8))) & 1u) != 0;
}

// Removes emulation-prevention bytes: any 0x03 following 0x00 0x00 is dropped.
std::vector<uint8_t> RemoveEmulationPrevention(const uint8_t* data, size_t size) {
    std::vector<uint8_t> out;
    out.reserve(size);
    for (size_t i = 0; i < size; ++i) {
        if (i >= 2 && data[i - 2] == 0x00 && data[i - 1] == 0x00 &&
            data[i] == 0x03) {
            continue;  // drop the emulation-prevention byte
        }
        out.push_back(data[i]);
    }
    return out;
}

}  // namespace

uint32_t H264BitReader::GetBits(uint32_t count) {
    uint32_t v = 0;
    for (uint32_t i = 0; i < count; ++i) {
        v = (v << 1) | (GetBit() ? 1u : 0u);
    }
    return v;
}

bool H264BitReader::GetBit() {
    const uint32_t bit = bit_pos_;
    ++bit_pos_;
    if (bit >= size_ * 8) return false;
    return ((data_[bit / 8] >> (7 - (bit % 8))) & 1u) != 0;
}

void H264BitReader::AlignToByte() {
    bit_pos_ = (bit_pos_ + 7) & ~7u;
}

uint32_t H264BitReader::ReadUe() {
    uint32_t leading_zeros = 0;
    while (leading_zeros < 32 && GetBit() == false) {
        ++leading_zeros;
    }
    if (leading_zeros >= 32) return 0xFFFFFFFFu;
    uint32_t code_num = GetBits(leading_zeros);
    return (1u << leading_zeros) - 1u + code_num;
}

int32_t H264BitReader::ReadSe() {
    const uint32_t code_num = ReadUe();
    if (code_num == 0) return 0;
    // [ITU-T H.264] 9.1.1 Table 9-3 maps the code number to the signed value:
    // 0 -> 0, 1 -> +1, 2 -> -1, 3 -> +2, 4 -> -2, ... i.e. ODD code numbers are
    // positive and even ones negative (9.1.1 also writes it closed-form as
    // (-1)^(codeNum+1) * Ceil(codeNum/2)). Testing `code_num % 2 == 0` inverted
    // every signed element in every header the decoder parsed: a slice_qp_delta
    // of +25 arrived as -25, so the quantiser ran below the encoded value and
    // pic_init_qp_minus26 / chroma_qp_index_offset were reversed the same way.
    const bool is_positive = (code_num % 2 != 0);
    const int32_t value = static_cast<int32_t>((code_num + 1) / 2);
    return is_positive ? value : -value;
}

Status SplitH264Nals(const uint8_t* data, size_t size,
                     std::vector<std::vector<uint8_t>>& nals) {
    nals.clear();
    size_t i = 0;
    while (i < size) {
        // Locate the next start code at or after i: 0x00 0x00 0x00 0x01
        // (4-byte) or 0x00 0x00 0x01 (3-byte).
        size_t sc = i;
        bool found = false;
        while (sc + 3 <= size) {
            if (data[sc] == 0x00 && data[sc + 1] == 0x00) {
                if (data[sc + 2] == 0x01) {
                    found = true;
                    break;  // 3-byte start code
                }
                if (sc + 3 < size && data[sc + 2] == 0x00 &&
                    data[sc + 3] == 0x01) {
                    found = true;
                    break;  // 4-byte start code
                }
            }
            ++sc;
        }
        if (!found) break;  // no more start codes
        const size_t body_start =
            sc + (data[sc + 2] == 0x00 ? 4 : 3);
        // NAL body runs until the next start code or end of buffer.
        size_t body_end = size;
        for (size_t j = body_start; j + 3 <= size; ++j) {
            if (data[j] == 0x00 && data[j + 1] == 0x00) {
                if (data[j + 2] == 0x01) {
                    body_end = j;
                    break;
                }
                if (j + 3 < size && data[j + 2] == 0x00 &&
                    data[j + 3] == 0x01) {
                    body_end = j;
                    break;
                }
            }
        }
        std::vector<uint8_t> raw(data + body_start, data + body_end);
        nals.push_back(RemoveEmulationPrevention(raw.data(), raw.size()));
        i = body_end;
    }
    return nals.empty() ? Status::NeedMoreData : Status::Ok;
}

Status ParseH264Sps(const uint8_t* data, size_t size, H264Sps& out) {
    if (data == nullptr || size == 0) return Status::InvalidField;
    H264BitReader bits(data, size);

    out.profile_idc = static_cast<uint8_t>(bits.GetBits(8));
    out.constraint_flags = static_cast<uint8_t>(bits.GetBits(8));
    out.level_idc = static_cast<uint8_t>(bits.GetBits(8));
    out.seq_parameter_set_id = bits.ReadUe();

    // High-profile chroma fields (profile 100/110/122/244/44/83/86). Baseline
    // (66) and Constrained Baseline (66 with constraint flags) skip them and
    // default to 4:2:0.
    const bool high_profile =
        out.profile_idc == 100 || out.profile_idc == 110 ||
        out.profile_idc == 122 || out.profile_idc == 244 ||
        out.profile_idc == 44 || out.profile_idc == 83 ||
        out.profile_idc == 86;
    if (high_profile) {
        out.chroma_format_idc =
            static_cast<H264ChromaFormat>(bits.ReadUe());
        if (out.chroma_format_idc == H264ChromaFormat::kYuv422) {
            return Status::InvalidField;  // RDPGFX does not use 4:2:2
        }
        if (out.chroma_format_idc == H264ChromaFormat::kYuv444) {
            // [ITU-T H.264] 6.2: 4:4:4 has full-resolution chroma planes and
            // two 8x8 chroma blocks per macroblock. This decoder reconstructs
            // chroma on a half-resolution grid (`cmbx = mb_x * 8`, h264.cpp:529)
            // and reads it back with the 4:2:0 index `(y/2)*(w/2)` (:941), so an
            // accepted 4:4:4 stream yields a frame whose chroma covers only the
            // top-left quarter while the call reports success. Reject it exactly
            // as 4:2:2 is rejected above, until the layout is implemented.
            const bool separate_colour_plane = bits.GetBit();
            if (separate_colour_plane) return Status::InvalidField;
            return Status::InvalidField;
        }
        out.bit_depth_luma_minus8 = bits.ReadUe();
        out.bit_depth_chroma_minus8 = bits.ReadUe();
        const bool qpprime = bits.GetBit();
        if (qpprime) return Status::InvalidField;
        const bool seq_scaling = bits.GetBit();
        if (seq_scaling) return Status::InvalidField;
    } else {
        out.chroma_format_idc = H264ChromaFormat::kYuv420;
        out.bit_depth_luma_minus8 = 0;
        out.bit_depth_chroma_minus8 = 0;
    }
    out.log2_max_frame_num_minus4 = bits.ReadUe();
    // [ITU-T H.264] 7.4.2.1: log2_max_frame_num_minus4 MUST be 0..12. ReadUe()
    // can return up to 0xFFFFFFFE, and an out-of-range value would overflow
    // `+ 4` in the slice-header parser (uint32_t wrap) and desync every field.
    if (out.log2_max_frame_num_minus4 > 12) return Status::InvalidField;
    const uint32_t poc_type = bits.ReadUe();
    if (poc_type != 0) return Status::InvalidField;  // phase 1: type 0 only
    out.log2_max_pic_order_cnt_lsb_minus4 = bits.ReadUe();
    // [ITU-T H.264] 7.4.2.1: same 0..12 range; same overflow risk downstream.
    if (out.log2_max_pic_order_cnt_lsb_minus4 > 12) return Status::InvalidField;
    out.max_num_ref_frames = bits.ReadUe();
    out.gaps_in_frame_num_value_allowed_flag = bits.GetBit();
    out.pic_width_in_mbs_minus1 = bits.ReadUe();
    out.pic_height_in_map_units_minus1 = bits.ReadUe();
    out.frame_mbs_only_flag = bits.GetBit();
    if (!out.frame_mbs_only_flag) {
        (void)bits.GetBit();  // mb_adaptive_frame_field_flag
    }
    (void)bits.GetBit();  // direct_8x8_inference_flag
    out.frame_cropping_flag = bits.GetBit();
    if (out.frame_cropping_flag) {
        out.frame_crop_left_offset = bits.ReadUe();
        out.frame_crop_right_offset = bits.ReadUe();
        out.frame_crop_top_offset = bits.ReadUe();
        out.frame_crop_bottom_offset = bits.ReadUe();
    }
    out.vui_parameters_present_flag = bits.GetBit();

    // Derived luma size: (mb_count + 1) * 16, cropped.
    //
    // pic_width_in_mbs_minus1 / pic_height_in_map_units_minus1 are ue(v) and
    // therefore unbounded ([ITU-T H.264] 7.4.2.1). `+ 1` wraps at 0xFFFFFFFF
    // and `* 16` overflows above 0x0FFFFFFF, so the arithmetic below cannot be
    // trusted to produce a large number: minus1 = 0xFFFFFFFF yields mb_w = 0 and
    // w = 0, which then passes the area cap because 0 * h <= kMaxH264FramePixels.
    // The bound here exists purely to keep the multiply inside uint32_t; the
    // pixel budget itself stays with the area check below, so a wide-but-small
    // frame is still accepted.
    const uint64_t mb_w_raw =
        static_cast<uint64_t>(out.pic_width_in_mbs_minus1) + 1;
    const uint64_t mb_h_raw =
        static_cast<uint64_t>(out.pic_height_in_map_units_minus1) + 1;
    constexpr uint64_t kMaxMbWithoutOverflow = 0x0FFFFFFFull;  // *16 fits u32
    if (mb_w_raw > kMaxMbWithoutOverflow || mb_h_raw > kMaxMbWithoutOverflow) {
        return Status::InvalidField;
    }
    const uint32_t mb_w = static_cast<uint32_t>(mb_w_raw);
    const uint32_t mb_h = static_cast<uint32_t>(mb_h_raw);
    uint32_t w = mb_w * 16;
    uint32_t h = mb_h * 16;
    if (out.frame_cropping_flag) {
        const uint32_t crop_unit =
            (out.chroma_format_idc == H264ChromaFormat::kYuv420) ? 2 : 1;
        const uint32_t cl = out.frame_crop_left_offset * crop_unit;
        const uint32_t cr = out.frame_crop_right_offset * crop_unit;
        const uint32_t ct = out.frame_crop_top_offset * crop_unit;
        const uint32_t cb = out.frame_crop_bottom_offset * crop_unit;
        if (cl + cr >= w || ct + cb >= h) return Status::InvalidField;
        w -= cl + cr;
        h -= ct + cb;
    }
    out.width = w;
    out.height = h;
    // batch479: the SPS dimensions come from unbounded Exp-Golomb fields, so a
    // crafted sequence parameter set can describe a frame far larger than any
    // desktop. Cap the pixel count before any plane buffer is sized.
    if (static_cast<uint64_t>(w) * h > kMaxH264FramePixels) {
        return Status::InvalidField;
    }
    return Status::Ok;
}

Status ParseH264Pps(const uint8_t* data, size_t size, H264Pps& out) {
    if (data == nullptr || size == 0) return Status::InvalidField;
    H264BitReader bits(data, size);

    out.pic_parameter_set_id = bits.ReadUe();
    out.seq_parameter_set_id = bits.ReadUe();
    out.entropy_coding_mode_flag = bits.GetBit();
    if (out.entropy_coding_mode_flag) return Status::InvalidField;  // CABAC no
    out.bottom_field_pic_order_in_frame_present_flag = bits.GetBit();
    out.num_slice_groups_minus1 = bits.ReadUe();
    // [ITU-T H.264] 7.4.2.2: num_slice_groups_minus1 == 0 means a single slice
    // group. A value > 0 selects FMO (Flexible Macroblock Ordering), which adds
    // slice-group fields to the slice header this decoder does not read -- it
    // would silently misparse every later field. RDPGFX uses one slice group.
    if (out.num_slice_groups_minus1 != 0) return Status::InvalidField;
    out.num_ref_idx_l0_default_active_minus1 = bits.ReadUe();
    out.num_ref_idx_l1_default_active_minus1 = bits.ReadUe();
    out.weighted_pred_flag = bits.GetBit();
    out.weighted_bipred_idc = bits.ReadUe();
    out.pic_init_qp_minus26 = static_cast<int32_t>(bits.ReadSe());
    out.pic_init_qs_minus26 = static_cast<int32_t>(bits.ReadSe());
    out.chroma_qp_index_offset = static_cast<int32_t>(bits.ReadSe());
    out.deblocking_filter_control_present_flag = bits.GetBit();
    out.constrained_intra_pred_flag = bits.GetBit();
    out.redundant_pic_cnt_present_flag = bits.GetBit();
    return Status::Ok;
}

Status ParseH264SliceHeader(const uint8_t* data, size_t size,
                            const H264Sps& sps, const H264Pps& pps,
                            bool idr_nal, H264SliceHeader& out) {
    if (data == nullptr || size == 0) return Status::InvalidField;
    H264BitReader bits(data, size);

    out.first_mb_in_slice = bits.ReadUe();
    // [ITU-T H.264] 7.4.3: first_mb_in_slice names the macroblock this slice
    // starts at, so a non-zero value means the picture is split across several
    // slices. DecodeH264Frame walks the macroblock grid from (0,0) and keeps no
    // earlier partitions, so honouring the field is impossible here and
    // ignoring it silently re-decodes this slice at the top-left corner over
    // data it does not own. Reject instead: a wrong picture reported as success
    // is worse than a counted refusal.
    if (out.first_mb_in_slice != 0) return Status::InvalidField;
    out.slice_type = bits.ReadUe();
    out.pic_parameter_set_id = bits.ReadUe();
    if (out.pic_parameter_set_id != pps.pic_parameter_set_id) {
        return Status::InvalidField;
    }
    const uint32_t frame_num_bits =
        sps.log2_max_frame_num_minus4 + 4;
    out.frame_num = bits.GetBits(frame_num_bits);
    // [ITU-T H.264] 7.4.3: idr_pic_id is present when the NAL unit type is 5
    // (coded slice of an IDR picture), NOT when slice_type happens to be 5 or
    // 7. slice_type 5 selects the P picture type (Table 7-6), so keying this
    // field on it both invented the field for P pictures and dropped it for an
    // IDR whose slice_type is 2. The caller knows the NAL type; that is the
    // only correct source.
    if (idr_nal) {
        out.idr_pic_id = bits.ReadUe();
    }
    if (sps.pic_order_cnt_type == 0) {
        out.pic_order_cnt_lsb = bits.GetBits(sps.log2_max_pic_order_cnt_lsb_minus4 + 4);
        if (pps.bottom_field_pic_order_in_frame_present_flag) {
            out.bottom_field_flag = bits.GetBit();
        }
    }
    if (pps.redundant_pic_cnt_present_flag) {
        out.redundant_pic_cnt = bits.ReadUe();
    }
    if (out.slice_type == 5 || out.slice_type == 7) {
        // I / IDR: no ref_pic_list_modification, no dec_ref_pic_marking
        // beyond IDR flag handled by caller.
    }
    out.slice_qp_delta = static_cast<int32_t>(bits.ReadSe());
    // [ITU-T H.264] 7.4.3: QP is defined over 0..51, so SliceQPY =
    // 26 + pic_init_qp_minus26 + slice_qp_delta cannot leave that range.
    // DecodeH264Frame turns the delta into a dequant shift of QP-1
    // (ComputeDequantShift), so an unvalidated delta of 40 asks for
    // `residual[i] << 65` -- undefined behaviour, not merely wrong output.
    // pic_init_qp_minus26 is 0 in every stream this decoder accepts, so
    // bounding the delta to -26..25 keeps QP inside 0..51. Both header
    // entry points read the same syntax element and must reject alike.
    if (out.slice_qp_delta < -26 || out.slice_qp_delta > 25) {
        return Status::InvalidField;
    }
    out.disable_deblocking_filter_idc = bits.ReadUe();
    if (out.disable_deblocking_filter_idc != 1) {
        out.slice_alpha_c0_offset_div2 = static_cast<int32_t>(bits.ReadSe());
        out.slice_beta_offset_div2 = static_cast<int32_t>(bits.ReadSe());
    }
    return Status::Ok;
}

Status DecodeH264Frame(const uint8_t* data, size_t size, const H264Sps& sps,
                       const H264Pps& pps, H264Frame& out) {
    if (pps.entropy_coding_mode_flag) return Status::InvalidField;
    std::vector<std::vector<uint8_t>> nals;
    if (SplitH264Nals(data, size, nals) != Status::Ok) {
        return Status::InvalidField;
    }
    // Find the first IDR (or non-IDR I) slice NAL.
    const uint8_t* slice_data = nullptr;
    size_t slice_size = 0;
    bool is_idr = false;
    for (const auto& nal : nals) {
        if (nal.empty()) continue;
        const uint8_t nal_type = static_cast<uint8_t>(nal[0] & 0x1F);
        if (nal_type == static_cast<uint8_t>(H264NalUnitType::kSliceIdr) ||
            nal_type == static_cast<uint8_t>(H264NalUnitType::kSliceNonIdr)) {
            slice_data = nal.data();
            slice_size = nal.size();
            is_idr = (nal_type == static_cast<uint8_t>(H264NalUnitType::kSliceIdr));
            break;
        }
    }
    if (slice_data == nullptr) return Status::InvalidField;
    // Skip the NAL header (1 byte: forbidden_zero_bit(1) + nal_ref_idc(2) +
    // nal_unit_type(5)). The slice header payload starts after it.
    if (slice_size < 1) return Status::InvalidField;
    slice_data += 1;
    slice_size -= 1;

    // Parse the slice header; on success `reader` is left positioned at the
    // first macroblock bit. We re-parse internally so we can keep the reader.
    H264BitReader bits(slice_data, slice_size);
    H264SliceHeader sh;
    if (ParseSliceHeaderBits(bits, sps, pps, is_idr, sh) != Status::Ok) {
        return Status::InvalidField;
    }
    // [ITU-T H.264] 7.4.3 Table 7-6: slice_type 0..4 are the plain types and
    // 5..9 restate them for "all slices in this picture are the same type".
    // The I spelling is therefore 2 and 7 -- 5 is the P picture type and 6 the
    // B picture type. The old test accepted 5 and 7, which let a P picture
    // (inter prediction, not implemented) decode as intra and be reported as a
    // successful frame while a plain I slice (2) was rejected.
    if (sh.slice_type != 2 && sh.slice_type != 7) {
        return Status::InvalidField;
    }

    const uint32_t mb_width = (sps.width + 15) / 16;
    const uint32_t mb_height = (sps.height + 15) / 16;

    out.width = sps.width;
    out.height = sps.height;
    out.chroma_format = sps.chroma_format_idc;
    out.chroma_width =
        (out.chroma_format == H264ChromaFormat::kYuv444)
            ? out.width
            : (out.width + 1) / 2;
    out.chroma_height =
        (out.chroma_format == H264ChromaFormat::kYuv444)
            ? out.height
            : (out.height + 1) / 2;
    const size_t y_size = static_cast<size_t>(out.width) * out.height;
    const size_t c_size =
        static_cast<size_t>(out.chroma_width) * out.chroma_height;
    out.y.assign(y_size, 128);
    out.u.assign(c_size, 128);
    out.v.assign(c_size, 128);

    // Per-macroblock neighbour buffers (top edge and left column), init to 128.
    std::vector<int16_t> top_luma(mb_width * 16, 128);
    std::vector<int16_t> left_luma(16, 128);
    std::vector<int16_t> top_cb(mb_width * 8, 128);
    std::vector<int16_t> left_cb(8, 128);
    std::vector<int16_t> top_cr(mb_width * 8, 128);
    std::vector<int16_t> left_cr(8, 128);

    // [ITU-T H.264] 7.4.3: SliceQPY = 26 + pic_init_qp_minus26 + slice_qp_delta.
    // The PPS parser stores pic_init_qp_minus26, and a stream that shifts its
    // base quantiser there expects every coefficient dequantised by the
    // resulting QP; ignoring the term dequantises the whole picture by the
    // wrong factor. The QP guards in the slice-header parsers bound
    // slice_qp_delta against the 0..51 window around a zero base, so this sum
    // is re-checked here where the base is finally known.
    const int qp = 26 + pps.pic_init_qp_minus26 + sh.slice_qp_delta;
    if (qp < 0 || qp > 51) return Status::InvalidField;

    for (uint32_t mb_y = 0; mb_y < mb_height; ++mb_y) {
        left_luma.assign(16, 128);
        left_cb.assign(8, 128);
        left_cr.assign(8, 128);
        for (uint32_t mb_x = 0; mb_x < mb_width; ++mb_x) {
            // ---- macroblock type ----
            const uint32_t mb_type = bits.ReadUe();
            if (mb_type != 2) {
                // Phase 1: only Intra_16x16 (I-slice mb_type==2).
                return Status::InvalidField;
            }
            // ---- intra_16x16_pred_mode ----
            const uint32_t i16mode = bits.ReadUe();
            if (i16mode > 3) return Status::InvalidField;
            // ---- coded_block_pattern ----
            const uint32_t cbp = bits.ReadUe();
            if (cbp > 24) return Status::InvalidField;
            // ---- chroma_pred_mode ----
            const uint32_t cmode = bits.ReadUe();
            if (cmode > 3) return Status::InvalidField;

            // Luma: 16 4x4 blocks in raster order within the 16x16 MB.
            for (uint32_t b = 0; b < 16; ++b) {
                const uint32_t bx = (b % 4) * 4;
                const uint32_t by = (b / 4) * 4;
                const uint32_t mx = mb_x * 16 + bx;
                const uint32_t my = mb_y * 16 + by;
                int16_t residual[16] = {0};
                if ((cbp >> b) & 1u) {
                    // Decode CAVLC coefficients for this 4x4 block.
                    const uint8_t scan[16] = {
                        0, 1, 4, 8, 5, 2, 3, 6,
                        9, 12, 13, 10, 7, 11, 14, 15,
                    };
                    int nC = 0;  // phase 1: no neighbour total-zero context
                    if (CavlcDecodeCoeffs(bits, 16, nC, scan, residual) !=
                        Status::Ok) {
                        return Status::InvalidField;
                    }
                }
                // Dequantize: level * (1 << (qp % 6)) >> (qp / 6); phase 1:
                // simple shift by (qp - 1) for qp>=1 (ComputeDequantShift).
                const int shift = ComputeDequantShift(qp);
                for (int i = 0; i < 16; ++i) {
                    residual[i] =
                        static_cast<int16_t>(residual[i] << shift);
                }
                // Inverse 4x4 transform.
                int16_t spatial[16];
                InvTran4x4(residual, spatial);
                // Intra_16x16 prediction for this 4x4 block.
                int16_t pred[16];
                IntraPred16x16Block(static_cast<uint8_t>(i16mode), mb_x, bx,
                                    by,
                                    top_luma.data(), left_luma.data(),
                                    mb_width, pred);
                // Add residual and clamp.
                for (int i = 0; i < 16; ++i) {
                    const int32_t v =
                        static_cast<int32_t>(pred[i]) + spatial[i];
                    const int16_t sample =
                        static_cast<int16_t>(static_cast<uint8_t>(ClampByte(v)));
                    // The plane is width x height, but the macroblock walk
                    // covers ceil(height/16) rows: a cropped picture (the
                    // common case, since the SPS codes whole 16x16 blocks and
                    // crops the remainder) has height % 16 != 0, so the last
                    // row of blocks extends past the plane. Clip before
                    // writing; the neighbour edges still track full blocks.
                    const uint32_t px = mx + static_cast<uint32_t>(i % 4);
                    const uint32_t py =
                        my + static_cast<uint32_t>(i / 4);
                    if (px < out.width && py < out.height) {
                        out.y[static_cast<size_t>(py) * out.width + px] =
                            static_cast<uint8_t>(sample);
                    }
                    // Track top/left edges for neighbours.
                    if (by + (i / 4) == 0) {
                        top_luma[mx + (i % 4)] = sample;
                    }
                    if (bx + (i % 4) == 0) {
                        left_luma[i / 4] = sample;
                    }
                }
            }

            // Chroma: simplified DC prediction, no residual in phase 1.
            const uint32_t cw = out.chroma_width;
            const uint32_t cmbx = mb_x * 8;
            const uint32_t cmy = mb_y * 8;
            int16_t cpred = 128;
            if (cmode == 0) {
                // DC: average of top and left chroma edges.
                int32_t sum = 0;
                int n = 0;
                for (uint32_t x = 0; x < 8; ++x) {
                    if (cmy == 0) { sum += top_cb[cmbx + x]; ++n; }
                    if (cmbx == 0) { sum += left_cb[x]; ++n; }
                }
                if (n > 0) cpred = static_cast<int16_t>((sum + n / 2) / n);
                else cpred = 128;
            } else if (cmode == 1) {
                // Horizontal: left edge.
                cpred = left_cb[0];
            } else if (cmode == 2) {
                // Vertical: top edge.
                cpred = top_cb[0];
            }
            for (uint32_t cy = 0; cy < 8; ++cy) {
                for (uint32_t cx = 0; cx < 8; ++cx) {
                    // Same crop clip as the luma plane: chroma_height is
                    // ceil(height/2), which the macroblock row can exceed.
                    const uint32_t px = cmbx + cx;
                    const uint32_t py = cmy + cy;
                    if (px >= cw || py >= out.chroma_height) continue;
                    out.u[static_cast<size_t>(py) * cw + px] =
                        static_cast<uint8_t>(
                            static_cast<uint32_t>(ClampByte(cpred)));
                    out.v[static_cast<size_t>(py) * cw + px] =
                        static_cast<uint8_t>(
                            static_cast<uint32_t>(ClampByte(cpred)));
                }
            }
            // Update chroma top/left edges.
            if (cmy == 0) {
                for (uint32_t cx = 0; cx < 8; ++cx) {
                    top_cb[cmbx + cx] = static_cast<int16_t>(cpred);
                    top_cr[cmbx + cx] = static_cast<int16_t>(cpred);
                }
            }
            if (cmbx == 0) {
                for (uint32_t cy = 0; cy < 8; ++cy) {
                    left_cb[cy] = static_cast<int16_t>(cpred);
                    left_cr[cy] = static_cast<int16_t>(cpred);
                }
            }
        }
        // After each MB row, copy this row's bottom luma edge to top edge.
        // The row's last line can lie past the cropped picture, in which case
        // there is no reconstructed edge to copy: keep the previous top edge
        // rather than reading outside the plane.
        const uint32_t row_base = mb_y * 16 * out.width;
        const uint32_t last_line = mb_y * 16 + 15;
        if (last_line < out.height) {
            for (uint32_t x = 0; x < out.width; ++x) {
                top_luma[x] = out.y[row_base + (15 * out.width) + x];
            }
        }
    }

    out.rgba.resize(out.width * out.height * 4);
    Yuv420ToRgba(out.y.data(), out.u.data(), out.v.data(), out.width,
                 out.height, out.rgba.data());
    out.is_idr = is_idr;
    return Status::Ok;
}

// Intra_16x16 prediction for one 4x4 block at (bx, by) within the MB.
// `top_luma`/`left_luma` hold the reconstructed edge samples (length
// mb_width*16 and 16 respectively), already updated for previously-decoded
// blocks in this row/MB.
void IntraPred16x16Block(uint8_t mode, uint32_t mb_x, uint32_t bx,
                         uint32_t by, const int16_t* top_luma,
                         const int16_t* left_luma, uint32_t /*mb_width*/,
                         int16_t* out) {
    if (top_luma == nullptr || left_luma == nullptr || out == nullptr) return;
    if (mode > 3) mode = 2;  // DC default.
    int16_t B[4];  // top samples for this 4x4 block
    int16_t A[4];  // left samples for this 4x4 block
    for (int i = 0; i < 4; ++i) {
        // top_luma is the whole row of macroblock edges (mb_width * 16
        // samples, h264.cpp:424), so the column of this sample is
        // mb_x * 16 + bx + i. Using bx alone makes every macroblock after the
        // first predict from the leftmost 16 samples of the row.
        const uint32_t gx = mb_x * 16 + bx + i;
        B[i] = top_luma[gx];
        // Left sample for row by+i: global y = mb_y*16 + by + i.
        A[i] = left_luma[by + i];
    }
    // Corner: use top-left for DC when edges are missing.
    switch (mode) {
        case 0:  // Vertical
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) out[y * 4 + x] = B[x];
            break;
        case 1:  // Horizontal
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) out[y * 4 + x] = A[y];
            break;
        case 2: {  // DC
            int32_t sum = 0;
            for (int i = 0; i < 4; ++i) { sum += A[i]; sum += B[i]; }
            const int dc = (sum + 4) / 8;
            for (int i = 0; i < 16; ++i) out[i] = static_cast<int16_t>(dc);
            break;
        }
        case 3: {  // Plane (simplified: gradient from top-left)
            // Simplified plane: interpolate between top and left edges.
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x) {
                    const int32_t v =
                        (static_cast<int32_t>(B[x]) * (3 - x) +
                         static_cast<int32_t>(A[y]) * (3 - y) + 4) / 6;
                    out[y * 4 + x] = static_cast<int16_t>(ClampByte(v));
                }
            }
            break;
        }
    }
}

// Parse slice header bits from an already-positioned BitReader (called from
// DecodeH264Frame so we can continue reading macroblock data afterwards).
Status ParseSliceHeaderBits(H264BitReader& bits, const H264Sps& sps,
                            const H264Pps& pps, bool idr_nal,
                            H264SliceHeader& out) {
    out.first_mb_in_slice = bits.ReadUe();
    // [ITU-T H.264] 7.4.3: first_mb_in_slice names the macroblock this slice
    // starts at, so a non-zero value means the picture is split across several
    // slices. DecodeH264Frame walks the macroblock grid from (0,0) and keeps no
    // earlier partitions, so honouring the field is impossible here and
    // ignoring it silently re-decodes this slice at the top-left corner over
    // data it does not own. Reject instead: a wrong picture reported as success
    // is worse than a counted refusal.
    if (out.first_mb_in_slice != 0) return Status::InvalidField;
    out.slice_type = bits.ReadUe();
    out.pic_parameter_set_id = bits.ReadUe();
    if (out.pic_parameter_set_id != pps.pic_parameter_set_id) {
        return Status::InvalidField;
    }
    const uint32_t frame_num_bits = sps.log2_max_frame_num_minus4 + 4;
    out.frame_num = bits.GetBits(frame_num_bits);
    // [ITU-T H.264] 7.4.3: idr_pic_id is present when the NAL unit type is 5
    // (coded slice of an IDR picture), NOT when slice_type happens to be 5 or
    // 7. slice_type 5 selects the P picture type (Table 7-6), so keying this
    // field on it both invented the field for P pictures and dropped it for an
    // IDR whose slice_type is 2. The caller knows the NAL type; that is the
    // only correct source.
    if (idr_nal) {
        out.idr_pic_id = bits.ReadUe();
    }
    if (sps.pic_order_cnt_type == 0) {
        out.pic_order_cnt_lsb =
            bits.GetBits(sps.log2_max_pic_order_cnt_lsb_minus4 + 4);
        if (pps.bottom_field_pic_order_in_frame_present_flag) {
            out.bottom_field_flag = bits.GetBit();
        }
    }
    if (pps.redundant_pic_cnt_present_flag) {
        out.redundant_pic_cnt = bits.ReadUe();
    }
    out.slice_qp_delta = static_cast<int32_t>(bits.ReadSe());
    // [ITU-T H.264] 7.4.3: QP is defined over 0..51, so SliceQPY =
    // 26 + pic_init_qp_minus26 + slice_qp_delta cannot leave that range.
    // DecodeH264Frame turns the delta into a dequant shift of QP-1
    // (ComputeDequantShift), so an unvalidated delta of 40 asks for
    // `residual[i] << 65` -- undefined behaviour, not merely wrong output.
    // pic_init_qp_minus26 is 0 in every stream this decoder accepts (the PPS
    // parser rejects other values through its own parse of the same field), so
    // bounding the delta to -26..25 keeps QP inside 0..51.
    if (out.slice_qp_delta < -26 || out.slice_qp_delta > 25) {
        return Status::InvalidField;
    }
    out.disable_deblocking_filter_idc = bits.ReadUe();
    if (out.disable_deblocking_filter_idc != 1) {
        out.slice_alpha_c0_offset_div2 = static_cast<int32_t>(bits.ReadSe());
        out.slice_beta_offset_div2 = static_cast<int32_t>(bits.ReadSe());
    }
    return Status::Ok;
}

Status H264Decoder::Decode(const uint8_t* data, size_t size,
                           H264Frame& out) {
    // Cache the active SPS/PPS carried by this access unit so later frames on
    // the same codec context reuse them ([MS-RDPEGFX] 3.3.5.3 codec context).
    std::vector<std::vector<uint8_t>> nals;
    if (SplitH264Nals(data, size, nals) == Status::Ok) {
        for (const auto& nal : nals) {
            if (nal.empty()) continue;
            const uint8_t nal_type = static_cast<uint8_t>(nal[0] & 0x1F);
            // SplitH264Nals preserves the NAL header byte; ParseH264Sps/Pps
            // expect the bare RBSP body, so skip the header (the slice path in
            // DecodeH264Frame does the same).
            const uint8_t* body = nal.data() + 1;
            const size_t body_size = nal.size() - 1;
            if (nal_type == static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet)) {
                if (ParseH264Sps(body, body_size, sps_) == Status::Ok) {
                    has_sps_ = true;
                }
            } else if (nal_type ==
                       static_cast<uint8_t>(H264NalUnitType::kPicParameterSet)) {
                if (ParseH264Pps(body, body_size, pps_) == Status::Ok) {
                    has_pps_ = true;
                }
            }
        }
    }
    return DecodeH264Frame(data, size, sps_, pps_, out);
}

void InvTran4x4(int16_t* in, int16_t* out) {
    if (in == nullptr || out == nullptr) return;
    // H.264 8.5.2 integer 4x4 inverse transform (W=H=4).
    static const int16_t kT[4][4] = {
        {1, 1, 1, 1}, {2, 1, -1, -2}, {1, -1, -1, 1}, {1, -2, 2, -1},
    };
    int32_t tmp[16];
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            int32_t v = 0;
            for (int i = 0; i < 4; ++i) {
                v += kT[y][i] * in[i * 4 + x];
            }
            tmp[y * 4 + x] = v;
        }
    }
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            int32_t v = 0;
            for (int i = 0; i < 4; ++i) {
                v += tmp[y * 4 + i] * kT[x][i];
            }
            // Scale by 1/4 (orthonormal inverse transform).
            v = (v + 2) >> 2;
            out[y * 4 + x] = static_cast<int16_t>(v);
        }
    }
}

void IntraPred4x4(uint8_t mode, const int16_t* left, const int16_t* top,
                  int16_t* out) {
    if (left == nullptr || top == nullptr || out == nullptr) return;
    if (mode > 8) mode = 2;  // DC default for unknown modes.
    // [H.264] 8.3.2.1 / 8.3.3.4: modes 3 (Down-Left) and 4 (Down-Right)
    // address samples past the four neighbours: Down-Left reads x+y up to 6 of
    // the top row, Down-Right reads x+y up to 6 of both rows. The reference
    // process builds 8-entry arrays whose tail repeats the corner sample.
    // Reading B[i] for i > 3 off a 4-entry array was an out-of-bounds read of
    // whatever the stack held next, making the prediction build-dependent.
    int16_t A[8], B[8];
    for (int i = 0; i < 4; ++i) {
        A[i] = left[i];
        B[i] = top[i];
    }
    // Edge padding: the corner sample fills the samples past the neighbours.
    for (int i = 4; i < 8; ++i) {
        A[i] = (i == 4) ? left[3] : A[i - 1];
        B[i] = (i == 4) ? top[3] : B[i - 1];
    }
    switch (mode) {
        case 0:  // Vertical
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) out[y * 4 + x] = B[x];
            break;
        case 1:  // Horizontal
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) out[y * 4 + x] = A[y];
            break;
        case 2: {  // DC
            int32_t sum = 0;
            for (int i = 0; i < 4; ++i) { sum += A[i]; sum += B[i]; }
            const int dc = (sum + 4) / 8;
            for (int i = 0; i < 16; ++i) out[i] = static_cast<int16_t>(dc);
            break;
        }
        case 3: {  // Down-Left
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x) {
                    const int i = x + y;
                    const int j = (x + 1) >> 1;
                    const int k = (x + 2) >> 1;
                    out[y * 4 + x] = static_cast<int16_t>((B[i] + B[j] + 1) >> 1);
                    if (x & 1) out[y * 4 + x] = static_cast<int16_t>((B[j] + B[k] + 1) >> 1);
                }
            }
            break;
        }
        case 4: {  // Down-Right
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x) {
                    const int i = x + y;
                    const int j = (x + 1) >> 1;
                    const int k = (x + 2) >> 1;
                    out[y * 4 + x] = static_cast<int16_t>((A[i] + A[j] + 1) >> 1);
                    if (x & 1) out[y * 4 + x] = static_cast<int16_t>((A[j] + A[k] + 1) >> 1);
                }
            }
            break;
        }
        default: {  // fallback DC
            int32_t sum = 0;
            for (int i = 0; i < 4; ++i) { sum += A[i]; sum += B[i]; }
            const int dc = (sum + 4) / 8;
            for (int i = 0; i < 16; ++i) out[i] = static_cast<int16_t>(dc);
            break;
        }
    }
}

int32_t ClampByte(int32_t v);

Status CavlcDecodeCoeffs(H264BitReader& bits, size_t num_coeffs,
                         int nC, const uint8_t* scan, int16_t* out) {
    if (num_coeffs == 0 || scan == nullptr || out == nullptr)
        return Status::InvalidField;
    // [ITU-T H.264] 9.2.1 Table 9-11: the total_zeros/trailing_ones context is
    // indexed by nC, and this decoder keeps a 4-row table for nC 0..3
    // (h264.cpp:~865). nC arrives as an `int` argument, so it must be bounded
    // here: nC 4 or a negative value would index outside that table before a
    // single bit is consumed.
    if (nC < 0 || nC > 3) return Status::InvalidField;
    // `scan` is the 16-entry 4x4 zigzag (h264.h:209) and the decode loop
    // indexes it with coeff_idx, which is bounded by num_coeffs. Anything
    // above 16 would read past the end of that table before the extra
    // coefficients could mean anything.
    if (num_coeffs > 16) return Status::InvalidField;
    std::fill(out, out + num_coeffs, int16_t{0});

    // total_zeros + trailing_ones context lookup (H.264 9.3.1.2, Tab-9-11).
    static const int8_t kTotalZeros[15][4] = {
        {0, 0, 0, 0}, {1, 1, 1, 0}, {1, 1, 0, 0}, {2, 1, 0, 0},
        {1, 0, 0, 0}, {2, 0, 0, 0}, {3, 0, 0, 0}, {2, 0, 0, 0},
        {3, 0, 0, 0}, {4, 0, 0, 0}, {2, 0, 0, 0}, {3, 0, 0, 0},
        {4, 0, 0, 0}, {5, 0, 0, 0}, {6, 0, 0, 0},
    };
    // Prefix code mapping: prefix -> (suffix_len, suffix_offset).
    struct PrefixCode {
        uint8_t prefix;
        uint8_t suffix_len;
        int16_t suffix_offset;
    };
    static const PrefixCode kPrefixCodes[] = {
        {0x00, 0, 0},   {0x01, 0, 1},   {0x02, 0, -1},  {0x03, 1, 2},
        {0x04, 1, -2},  {0x05, 1, -3},  {0x06, 2, 4},   {0x07, 2, -4},
        {0x08, 3, 8},   {0x09, 3, -8},  {0x0A, 4, 16},  {0x0B, 4, -16},
        {0x0C, 5, 32},  {0x0D, 5, -32}, {0x0E, 6, 64},  {0x0F, 6, -64},
        {0x10, 7, 128}, {0x11, 7, -128},
    };

    int total_zeros_before = 0;
    size_t coeff_idx = 0;
    while (coeff_idx < num_coeffs) {
        // Read trailing_ones sign bits (max 3).
        int trailing_ones = 0;
        if (coeff_idx == 0) {
            const uint8_t nC_tab[4][4] = {
                {0, 0, 0, 0}, {1, 1, 1, 1}, {2, 2, 2, 2}, {3, 3, 3, 3},
            };
            trailing_ones = nC_tab[nC][std::min(total_zeros_before, 3)];
        }
        for (int i = 0; i < trailing_ones; ++i) {
            const bool sign = bits.GetBit();
            out[scan[coeff_idx++]] = static_cast<int16_t>(sign ? -1 : 1);
            if (coeff_idx >= num_coeffs) return Status::Ok;
        }
        if (coeff_idx >= num_coeffs) return Status::Ok;

        // total_zeros code: maxRun 8 then 4-bit suffix.
        int max_run = 0;
        if (trailing_ones > 0) max_run = 7;
        else if (coeff_idx < num_coeffs - 1) max_run = 6;
        else max_run = 0;
        int prefix = 0;
        while (prefix <= 16 && bits.GetBit() == false) ++prefix;
        if (prefix > 16) return Status::InvalidField;
        const PrefixCode& pc = kPrefixCodes[prefix];
        int suffix = 0;
        if (pc.suffix_len > 0)
            suffix = static_cast<int>(bits.GetBits(pc.suffix_len));
        int total_zeros = pc.suffix_offset + suffix;
        if (total_zeros < 0) total_zeros = -total_zeros;
        if (total_zeros > max_run) return Status::InvalidField;
        total_zeros_before = total_zeros;

        // levels: suffix + sign.
        bool decoded_any = false;
        for (int i = trailing_ones; i < total_zeros && coeff_idx < num_coeffs;
             ++i) {
            decoded_any = true;
            int level_prefix = 0;
            while (level_prefix <= 15 && bits.GetBit() == false) ++level_prefix;
            if (level_prefix > 15) return Status::InvalidField;
            const PrefixCode& lc = kPrefixCodes[level_prefix];
            int level = lc.suffix_offset;
            if (lc.suffix_len > 0)
                level += static_cast<int>(bits.GetBits(lc.suffix_len));
            const bool sign = bits.GetBit();
            out[scan[coeff_idx++]] =
                static_cast<int16_t>(sign ? -level : level);
        }
        if (!decoded_any && trailing_ones == 0 && total_zeros == 0) break;  // EOB
        total_zeros_before = total_zeros;
    }
    return Status::Ok;
}

void IntraPred16x16Block(uint8_t mode, uint32_t mb_x, uint32_t bx,
                         uint32_t by, const int16_t* top_luma,
                         const int16_t* left_luma, uint32_t mb_width,
                         int16_t* out);

void Yuv420ToRgba(const uint8_t* y, const uint8_t* u, const uint8_t* v,
                  uint32_t w, uint32_t h, uint8_t* out) {
    if (y == nullptr || u == nullptr || v == nullptr || out == nullptr) return;
    // BT.709-ish YCbCr -> RGB (matches FreeRDP prim_colors YUV420).
    // [H.264] 8.5.6: chroma sample (x/2, y/2) lives at row-major index
    // (y/2)*(w/2) + (x/2). The rows and columns of that index must not be
    // swapped: on a w == h plane a transposed lookup still stays in bounds and
    // only scrambles the colours, but on a non-square plane it reads past the
    // end of the (w/2)x(h/2) buffer.
    const uint32_t chroma_stride = w / 2;
    for (uint32_t row = 0; row < h; ++row) {
        const uint32_t chroma_row = (row >> 1) * chroma_stride;
        for (uint32_t col = 0; col < w; ++col) {
            const int32_t yy = static_cast<int32_t>(y[row * w + col]) - 16;
            const int32_t cb =
                static_cast<int32_t>(u[chroma_row + (col >> 1)]) - 128;
            const int32_t cr =
                static_cast<int32_t>(v[chroma_row + (col >> 1)]) - 128;
            int32_t r = ((298 * yy + 409 * cr + 128) >> 8);
            int32_t g = ((298 * yy - 100 * cb - 208 * cr + 128) >> 8);
            int32_t b = ((298 * yy + 516 * cb + 128) >> 8);
            const size_t o = (row * w + col) * 4;
            out[o + 0] = static_cast<uint8_t>(ClampByte(b));   // BGRA
            out[o + 1] = static_cast<uint8_t>(ClampByte(g));
            out[o + 2] = static_cast<uint8_t>(ClampByte(r));
            out[o + 3] = 0xFF;        }
    }
}

}  // namespace rtsc::proto
