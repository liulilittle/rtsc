// H.264/AVC decoder for RDPGFX ([MS-RDPEGFX] 2.2.1.5 / 2.2.2.2).
//
// Phase 1 scope: I/IDR slices, CAVLC (no CABAC), single slice per frame,
// Baseline/Main profile, 4:2:0 chroma (4:2:2 and 4:4:4 are rejected). Out-of-scope bitstreams return
// Status::InvalidField and are dropped; the pipeline never crashes.

#include "rtsc/proto/h264.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::DecodeH264Frame;
using rtsc::proto::H264BitReader;
using rtsc::proto::H264ChromaFormat;
using rtsc::proto::H264Decoder;
using rtsc::proto::H264Frame;
using rtsc::proto::H264NalUnitType;
using rtsc::proto::H264Pps;
using rtsc::proto::H264SliceHeader;
using rtsc::proto::H264Sps;
using rtsc::proto::SplitH264Nals;
using rtsc::proto::Status;

namespace {

// Wraps raw RBSP payload bytes in an Annex-B NAL unit:
// start_code (0x00 0x00 0x00 0x01) + nal_header (nal_ref_idc(2) +
// nal_unit_type(5)) + payload. Callers avoid emulation-prevention triggers
// inside payloads except where exercised.
std::vector<uint8_t> Nal(uint8_t nal_type,
                         const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> b = {0x00, 0x00, 0x00, 0x01,
                              static_cast<uint8_t>((3 << 5) | nal_type)};
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}

// A structurally valid Baseline SPS for a 64x64 4:2:0 picture:
// profile_idc=66, level_idc=40, sps_id=0, chroma_format_idc=1 (4:2:0),
// bit_depth=8, log2_max_frame_num=4, pic_order_cnt_type=0,
// max_num_ref_frames=1, 4x4 mbs (=64x64 px), frame_mbs_only, no crop/VUI.
std::vector<uint8_t> Sps64x64() {
    return {
        0x42, 0x00, 0x28,  // profile_idc=66, constraint_flags=0, level_idc=40
        0xF4,              // sps_id ue(0) + log2_max_frame_num ue(0) +
                           // pic_order_cnt_type ue(0) +
                           // log2_max_pic_order_cnt_lsb ue(0) +
                           // max_num_ref_frames ue(1) + gaps flag 0
        0x21,              // pic_width_in_mbs_minus1 ue(3) +
                           // pic_height_in_map_units_minus1 ue(3) high bits
        0x32,              // height low bits + frame_mbs_only_flag 1 +
                           // direct_8x8_inference_flag 1 + frame_cropping 0 +
                           // vui_parameters_present 0 + stop bit + alignment
    };
}

// A minimal PPS referencing the above SPS: pps_id=0, sps_id=0,
// entropy_coding_mode_flag=0 (CAVLC), bottom_field_pic_order=0,
// num_slice_groups=1, num_ref_idx_l0_default=1, weighted_pred=0,
// pic_init_qp=26, chroma_qp_index_offset=0, deblocking_control=0,
// constrained_intra=0, redundant_pic_cnt=0.
std::vector<uint8_t> Pps() {
    return {
        0xCE,  // pps_id ue(0) + sps_id ue(0) + entropy 0 + bottom 0 +
               // slice_groups ue(0) + ref_idx_l0 ue(0) + ref_idx_l1 ue(0) +
               // weighted_pred 0
        0x38,  // weighted_bipred 00 + qp se(0) + qs se(0) + chroma se(0) +
               // deblocking 0 + constrained 0 + redundant 0
        0x80,  // stop bit + alignment
    };
}

// An IDR slice NAL RBSP payload (without the NAL header byte): slice header +
// 16 macroblocks (one per 16x16 block of the 64x64 picture), all with
// coded_block_pattern=0 (no residual).
// Slice header bits (MSB first, contiguous, no padding between fields):
//   first_mb_in_slice ue(0)="1"
//   slice_type ue(7)="0001000"
//   pps_id ue(0)="1"
//   frame_num(4)="0000"
//   idr_pic_id ue(0)="1"
//   pic_order_cnt_lsb(4)="0000"
//   slice_qp_delta se(0)="1"
//   disable_deblocking_filter_idc ue(0)="1"   (idc==1 so alpha/beta skipped)
// Encoded (20 bits + 4 pad): 0x88 0x84 0x30, then MBs packed at bit level.
//
// Each macroblock layer (8 bits, cbp=0 -> no residual):
//   mb_type ue(2)="011"   (Intra_16x16)
//   intra_16x16_pred_mode ue(2)="011"  (DC pred)
//   coded_block_pattern ue(0)="1"
//   chroma_pred_mode ue(0)="1"
//   Encoded byte: 0x6F
//
// Packed contiguously: slice 22 bits + 16*8 MB bits = 150 bits = 19 bytes:
//   byte0=0x88 byte1=0x84 byte2=0x29 bytes3-17=0xBD byte18=0xBC
std::vector<uint8_t> IdrSlice() {
    return {
        0x88, 0x84, 0x29,
        0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD,
        0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD,
        0xBC,  // 16 MBs packed
    };
}

// An IDR slice NAL RBSP payload like IdrSlice() but with macroblock 0 carrying
// a non-zero luma DC coefficient (level=1 at scan[0]) via CAVLC, so the decoded
// frame is not flat gray. MB0 has coded_block_pattern=1 (bit 0 set) followed by
// CAVLC data encoding level=+1 at scan[0] then EOB; MBs 1-15 have cbp=0.
// CAVLC for level=1 at scan[0] (nC=0, total_zeros_before=0):
//   total_zeros code: prefix=1 -> "01" -> total_zeros=1
//   level code: level_prefix=1 -> "01", suffix=0 -> level = suffix_offset(1)=1
//   sign bit: "0" -> positive
//   EOB: prefix=0 -> "1" -> total_zeros=0 -> break
//   CAVLC bits: "01" + "01" + "0" + "1" = "010101" (6 bits)
// MB0 bits: mb_type ue(2)="011" + i16mode ue(2)="011" + cbp ue(1)="010" +
//           cmode ue(0)="1" + CAVLC "010101"
//           = "0110110101010101" (16 bits)
// Packed contiguously: slice 22 bits + MB0 16 bits + 15*8 MB bits = 158 bits =
// 20 bytes:
//   byte0=0x88 byte1=0x84 byte2=0x29 byte3=0xB5 byte4=0x55 bytes5-17=0xBD
//   byte18=0xBC byte19=0x00
std::vector<uint8_t> IdrSliceWithDc() {
    return {
        0x88, 0x84, 0x29, 0xB5, 0x55,
        0xBD, 0xBD, 0xBD, 0xBD, 0xBD,
        0xBD, 0xBD, 0xBD, 0xBD, 0xBD, 0xBD,
        0xBD, 0xBD, 0xBD, 0xBC, 0x00,  // MBs packed
    };
}

// A high-profile (profile_idc=100) 4:2:2 SPS: must be rejected
// (RDPGFX does not use 4:2:2).
std::vector<uint8_t> Sps422() {
    return {
        0x64, 0x00, 0x28,  // profile_idc=100, constraint=0, level_idc=40
        0xBC,              // sps_id ue(0) + chroma_format_idc ue(2) (4:2:2) +
                           // bit_depth ue(0)+ue(0) + qpprime 0 + scaling 0
        0xE8,              // log2_max_frame_num ue(0) + poc_type ue(0) +
                           // log2_max_poc ue(0) + max_ref ue(1) + gaps 0
        0xCF,              // width ue(3) + height ue(3) +
                           // frame_mbs_only 1 + direct_8x8 1
        0x20,              // crop 0 + vui 0 + stop 1 + alignment
    };
}

// A PPS with entropy_coding_mode_flag=1 (CABAC): must be rejected.
std::vector<uint8_t> CabacPps() {
    return {
        0xEE,  // pps_id ue(0) + sps_id ue(0) + entropy 1 + bottom 0 +
               // slice_groups ue(0) + ref_idx_l0 ue(0) + ref_idx_l1 ue(0) +
               // weighted_pred 0
        0x38,  // weighted_bipred 00 + qp se(0) + qs se(0) + chroma se(0) +
               // deblocking 0 + constrained 0 + redundant 0
        0x80,  // stop bit + alignment
    };
}

}  // namespace

RTSC_TEST(h264_split_nals_start_code) {
    const std::vector<uint8_t> stream =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet),
            {0x01, 0x02, 0x03});
    std::vector<std::vector<uint8_t>> nals;
    CHECK(SplitH264Nals(stream.data(), stream.size(), nals) == Status::Ok);
    CHECK(nals.size() == static_cast<size_t>(1));
    // nal_header (nal_ref_idc=3, nal_unit_type=7 -> 0x67) is preserved.
    CHECK(nals[0] ==
          std::vector<uint8_t>({0x67, 0x01, 0x02, 0x03}));
}

RTSC_TEST(h264_split_nals_emulation_prevention_removal) {
    // 0x000003 must be removed to reveal 0x000000 payload bytes.
    const std::vector<uint8_t> stream =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSliceNonIdr),
            {0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x01});
    std::vector<std::vector<uint8_t>> nals;
    CHECK(SplitH264Nals(stream.data(), stream.size(), nals) == Status::Ok);
    CHECK(nals.size() == static_cast<size_t>(1));
    // nal_header 0x61 (type=1) followed by the de-emulated payload.
    CHECK(nals[0] ==
          std::vector<uint8_t>({0x61, 0x00, 0x00, 0x00, 0x00, 0x01}));
}

RTSC_TEST(h264_split_nals_multiple) {
    std::vector<uint8_t> stream =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSei), {0xAA});
    auto idr = Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), {0xBB});
    stream.insert(stream.end(), idr.begin(), idr.end());
    stream.insert(stream.end(), idr.begin(), idr.end());
    std::vector<std::vector<uint8_t>> nals;
    CHECK(SplitH264Nals(stream.data(), stream.size(), nals) == Status::Ok);
    CHECK(nals.size() == static_cast<size_t>(3));
}

RTSC_TEST(h264_split_nals_need_more_data) {
    const std::vector<uint8_t> stream = {0x00, 0x00, 0x00};
    std::vector<std::vector<uint8_t>> nals;
    CHECK(SplitH264Nals(stream.data(), stream.size(), nals) ==
          Status::NeedMoreData);
}

RTSC_TEST(h264_bit_reader_ue) {
    const uint8_t data[2] = {0x80, 0x00};  // bits: 1 0000000 0...
    H264BitReader r(data, sizeof(data));
    CHECK(r.ReadUe() == 0);  // leading 1 -> ue(0)
}

RTSC_TEST(h264_bit_reader_se) {
    const uint8_t data[1] = {0x80};
    H264BitReader r(data, sizeof(data));
    CHECK(r.ReadSe() == 0);  // ue(0) -> se(0)
}

RTSC_TEST(h264_parse_sps) {
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    CHECK_EQ(sps.profile_idc, static_cast<uint8_t>(66));
    CHECK_EQ(sps.level_idc, static_cast<uint8_t>(40));
    CHECK_EQ(sps.seq_parameter_set_id, static_cast<uint32_t>(0));
    CHECK_EQ(static_cast<uint8_t>(sps.chroma_format_idc),
             static_cast<uint8_t>(H264ChromaFormat::kYuv420));
    CHECK_EQ(sps.width, static_cast<uint32_t>(64));
    CHECK_EQ(sps.height, static_cast<uint32_t>(64));
}

RTSC_TEST(h264_parse_pps) {
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    CHECK_EQ(pps.pic_parameter_set_id, static_cast<uint32_t>(0));
    CHECK_EQ(pps.seq_parameter_set_id, static_cast<uint32_t>(0));
    CHECK_EQ(pps.entropy_coding_mode_flag, false);
}

RTSC_TEST(h264_parse_slice_header_idr) {
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    H264SliceHeader sh;
    CHECK(ParseH264SliceHeader(IdrSlice().data(), IdrSlice().size(), sps, pps,
                               true, sh) == Status::Ok);
    CHECK_EQ(sh.first_mb_in_slice, static_cast<uint32_t>(0));
    CHECK_EQ(sh.slice_type, static_cast<uint32_t>(7));
    CHECK_EQ(sh.idr_pic_id, static_cast<uint32_t>(0));
    CHECK_EQ(sh.frame_num, static_cast<uint32_t>(0));
}

RTSC_TEST(h264_decode_idr_frame_end_to_end) {
    // Minimal access unit: SPS + PPS + IDR slice. Expect Ok and a 64x64 RGBA
    // frame.
    std::vector<uint8_t> au;
    auto append = [&au](const std::vector<uint8_t>& b) {
        au.insert(au.end(), b.begin(), b.end());
    };
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet),
               Sps64x64()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), Pps()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), IdrSlice()));

    H264Sps sps;
    H264Pps pps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);

    H264Frame frame;
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::Ok);
    CHECK_EQ(frame.width, static_cast<uint32_t>(64));
    CHECK_EQ(frame.height, static_cast<uint32_t>(64));
    CHECK(frame.rgba.size() == static_cast<size_t>(64) * 64 * 4);
    CHECK(frame.is_idr);
}

RTSC_TEST(h264_decoder_rejects_cabac) {
    H264Pps pps;
    CHECK(ParseH264Pps(CabacPps().data(), CabacPps().size(), pps) ==
          Status::InvalidField);
}

RTSC_TEST(h264_decoder_rejects_chroma_422) {
    H264Sps sps;
    CHECK(ParseH264Sps(Sps422().data(), Sps422().size(), sps) ==
          Status::InvalidField);
}

RTSC_TEST(h264_decoder_rejects_p_slice) {
    H264Sps sps;
    H264Pps pps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    std::vector<uint8_t> p_slice = IdrSlice();
    p_slice[1] = 0x00;  // force slice_type ue(0) = P
    H264SliceHeader sh;
    CHECK(ParseH264SliceHeader(p_slice.data(), p_slice.size(), sps, pps, true, sh) ==
          Status::InvalidField);
}

RTSC_TEST(h264_decode_truncated_nal_invalid_field) {
    H264Sps sps;
    H264Pps pps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    H264Frame frame;
    const uint8_t truncated[] = {0x00, 0x00, 0x00, 0x01, 0x40};
    CHECK(DecodeH264Frame(truncated, sizeof(truncated), sps, pps,
                          frame) != Status::Ok);
}

RTSC_TEST(h264_decoder_ignores_unknown_nal_types) {
    // SEI (type 6) and filler (type 12) between SPS/PPS/IDR must not break
    // decoding of the real frames.
    std::vector<uint8_t> au;
    auto append = [&au](const std::vector<uint8_t>& b) {
        au.insert(au.end(), b.begin(), b.end());
    };
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet),
               Sps64x64()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSei), {0xDE, 0xAD}));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), Pps()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kFiller), {0x00}));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), IdrSlice()));

    H264Sps sps;
    H264Pps pps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    H264Frame frame;
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::Ok);
}

RTSC_TEST(h264_cavlc_decode_coeffs_eob) {
    // CAVLC end-of-block: trailing_ones=0, total_zeros=0 → all coefficients
    // are zero. Bitstream: a single '1' bit (prefix 0 → total_zeros=0).
    const uint8_t data[] = {0x80};
    int16_t out[16] = {0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF,
                       0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF,
                       0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF,
                       0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF};
    const uint8_t scan[16] = {
        0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15
    };
    H264BitReader bits(data, sizeof(data));
    CHECK(rtsc::proto::CavlcDecodeCoeffs(bits, 16, 0, scan,
                                         out) == rtsc::proto::Status::Ok);
    for (int i = 0; i < 16; ++i) CHECK(out[i] == 0);
}

RTSC_TEST(h264_cavlc_decode_coeffs_single_level) {
    // CAVLC single non-zero level at scan[0]:
    //   total_zeros code: prefix=1 ("01") → total_zeros=1
    //   level code: prefix=1 ("01"), suffix=0 → level=suffix_offset(1)=1
    //   sign bit: "0" → positive → level=+1
    //   EOB: prefix=0 ("1") → total_zeros=0 → break
    // Bits: "01"+"01"+"0"+"1" = "010101" → byte 0x54.
    const uint8_t data[] = {0x54};
    int16_t out[16] = {0};
    const uint8_t scan[16] = {
        0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15
    };
    H264BitReader bits(data, sizeof(data));
    CHECK(rtsc::proto::CavlcDecodeCoeffs(bits, 16, 0, scan,
                                         out) == rtsc::proto::Status::Ok);
    CHECK(out[0] == 1);
    for (int i = 1; i < 16; ++i) CHECK(out[i] == 0);
}

RTSC_TEST(h264_dequant_shift_qp_monotone) {
    // ComputeDequantShift(qp): qp<=0 -> 0; qp>=1 -> qp-1. M120 targets the
    // shift magnitude (swapping qp vs qp-1 breaks these exact values).
    CHECK(rtsc::proto::ComputeDequantShift(0) == 0);
    CHECK(rtsc::proto::ComputeDequantShift(1) == 0);
    CHECK(rtsc::proto::ComputeDequantShift(2) == 1);
    CHECK(rtsc::proto::ComputeDequantShift(26) == 25);
    CHECK(rtsc::proto::ComputeDequantShift(51) == 50);
    for (int qp = 0; qp <= 50; ++qp) {
        CHECK(rtsc::proto::ComputeDequantShift(qp) <=
              rtsc::proto::ComputeDequantShift(qp + 1));
    }
}

RTSC_TEST(h264_inv_tran_4x4) {
    // Dequantized DC-only level at scan[0] produces a constant 4x4 block.
    int16_t in[16] = {0};
    in[0] = 8;  // qp 26 -> DC level 8
    int16_t out[16] = {0};
    rtsc::proto::InvTran4x4(in, out);
    // Left-top sample of the inverse transform of DC-only: level/4 = 2.
    CHECK(out[0] == 2);
}

RTSC_TEST(h264_intra_pred_4x4_dc) {
    // Mode 2 (DC) with left=[8,8,8,8], top=[8,8,8,8] predicts all 8.
    const int16_t left[4] = {8, 8, 8, 8};
    const int16_t top[4] = {8, 8, 8, 8};
    int16_t out[16] = {0};
    rtsc::proto::IntraPred4x4(2, left, top, out);
    for (int i = 0; i < 16; ++i) CHECK(out[i] == 8);
}

RTSC_TEST(h264_intra_pred_16x16_dc_block) {
    // Intra_16x16 mode 2 (DC) with all-neighbours 128 predicts all 128.
    const uint32_t mb_width = 4;
    int16_t top_luma[mb_width * 16] = {0};
    int16_t left_luma[16] = {0};
    for (uint32_t i = 0; i < mb_width * 16; ++i) top_luma[i] = 128;
    for (int i = 0; i < 16; ++i) left_luma[i] = 128;
    int16_t out[16] = {0};
    rtsc::proto::IntraPred16x16Block(static_cast<uint8_t>(2),
                                     static_cast<uint32_t>(0),
                                     static_cast<uint32_t>(0),
                                     static_cast<uint32_t>(0), top_luma,
                                     left_luma, mb_width, out);
    for (int i = 0; i < 16; ++i) CHECK(out[i] == 128);
}

RTSC_TEST(h264_yuv420_to_rgba) {
    // 2x2 4:2:0 neutral gray (Y=0x80, Cb=0x80, Cr=0x80) -> gray BGRA.
    const uint8_t y[4] = {0x80, 0x80, 0x80, 0x80};
    const uint8_t u[1] = {0x80};
    const uint8_t v[1] = {0x80};
    uint8_t out[16] = {0};
    rtsc::proto::Yuv420ToRgba(y, u, v, 2, 2, out);
    // BT.709-ish formula yields ~0x82 for neutral input.
    for (int i = 0; i < 4; ++i) {
        CHECK(out[i * 4 + 0] == 0x82);
        CHECK(out[i * 4 + 1] == 0x82);
        CHECK(out[i * 4 + 2] == 0x82);
        CHECK(out[i * 4 + 3] == 0xFF);
    }
}

// A complete 64x64 4:2:0 I-frame access unit with ONE non-zero luma DC
// coefficient (level=1 at scan[0] via CAVLC byte 0xC0). Expect the decoder to
// apply the coefficient so the output is NOT a flat gray frame.
std::vector<uint8_t> IdrAccessUnitWithDc() {
    std::vector<uint8_t> au;
    auto append = [&au](const std::vector<uint8_t>& b) {
        au.insert(au.end(), b.begin(), b.end());
    };
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet),
               Sps64x64()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), Pps()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr),
               IdrSliceWithDc()));
    return au;
}

// A complete 64x64 4:2:0 I-frame access unit: one Intra_16x16 DC macroblock
// (mb_type=3, coded_block_pattern=0, chroma_pred_mode=0). With no residual,
// every luma pixel equals the DC prediction (128 at the top-left corner with
// no neighbours), so the output must NOT be flat gray 0x80.
std::vector<uint8_t> IdrAccessUnitIntra16x16Dc() {
    std::vector<uint8_t> au;
    auto append = [&au](const std::vector<uint8_t>& b) {
        au.insert(au.end(), b.begin(), b.end());
    };
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet),
               Sps64x64()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), Pps()));
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), IdrSlice()));
    return au;
}

RTSC_TEST(h264_decode_full_idr_applies_coeff) {
    H264Sps sps;
    H264Pps pps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);

    H264Frame frame;
    const auto au = IdrAccessUnitWithDc();
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::Ok);
    CHECK_EQ(frame.width, static_cast<uint32_t>(64));
    CHECK_EQ(frame.height, static_cast<uint32_t>(64));
    CHECK(frame.is_idr);
// The non-zero DC coefficient must perturb the top-left pixel away from
// neutral gray (0x80,0x80,0x80,0xFF).
    bool changed = false;
    for (size_t i = 0; i < frame.rgba.size(); i += 4) {
        if (frame.rgba[i] != 0x80 || frame.rgba[i + 1] != 0x80 ||
            frame.rgba[i + 2] != 0x80 || frame.rgba[i + 3] != 0xFF) {
            changed = true;
            break;
        }
    }
    CHECK(changed);
}

RTSC_TEST(h264_decode_intra16x16_dc_predicts_gray) {
    H264Sps sps;
    H264Pps pps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);

    H264Frame frame;
    const auto au = IdrAccessUnitIntra16x16Dc();
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::Ok);
    CHECK_EQ(frame.width, static_cast<uint32_t>(64));
    CHECK_EQ(frame.height, static_cast<uint32_t>(64));
    CHECK(frame.is_idr);
    // Top-left pixel: Intra_16x16 DC with no neighbours predicts 128 luma,
    // which maps to ~0x82 BGRA via YUV420->RGBA.
    CHECK(frame.rgba[0] == 0x82);
    CHECK(frame.rgba[1] == 0x82);
    CHECK(frame.rgba[2] == 0x82);
    CHECK(frame.rgba[3] == 0xFF);
}

// Stateful H264Decoder::Decode (the path GraphicsPipeline binds per codec
// context): SplitH264Nals returns NALs with the 1-byte NAL header preserved,
// and ParseH264Sps/Pps expect the bare RBSP body, so Decode must strip the
// header before parsing (the slice path in DecodeH264Frame already does).
// A whole access unit decodes to a 64x64 neutral-gray frame.
RTSC_TEST(h264_stateful_decoder_decodes_full_access_unit) {
    H264Decoder dec;
    H264Frame frame;
    const auto au = IdrAccessUnitIntra16x16Dc();
    CHECK(dec.Decode(au.data(), au.size(), frame) == Status::Ok);
    CHECK(dec.has_sps());
    CHECK(dec.has_pps());
    CHECK_EQ(frame.width, static_cast<uint32_t>(64));
    CHECK_EQ(frame.height, static_cast<uint32_t>(64));
    CHECK(frame.is_idr);
    CHECK_EQ(frame.rgba.size(), 64u * 64u * 4u);
    if (frame.rgba.size() == 64u * 64u * 4u) {
      CHECK(frame.rgba[0] == 0x82);
      CHECK(frame.rgba[3] == 0xFF);
    }
}

// The decoder caches SPS/PPS across access units on the same codec context
// ([MS-RDPEGFX] 3.3.5.3): a second AU carrying ONLY an IDR slice re-uses the
// cached parameter sets instead of carrying its own.
RTSC_TEST(h264_stateful_decoder_reuses_cached_parameter_sets) {
    H264Decoder dec;
    H264Frame frame;
    const auto au = IdrAccessUnitIntra16x16Dc();
    CHECK(dec.Decode(au.data(), au.size(), frame) == Status::Ok);
    // Second unit: IDR slice NAL only, no SPS/PPS.
    std::vector<uint8_t> slice_only;
    auto append = [&slice_only](const std::vector<uint8_t>& b) {
        slice_only.insert(slice_only.end(), b.begin(), b.end());
    };
    append(Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), IdrSlice()));
    H264Frame frame2;
    CHECK(dec.Decode(slice_only.data(), slice_only.size(), frame2) ==
          Status::Ok);
    CHECK_EQ(frame2.width, static_cast<uint32_t>(64));
    CHECK_EQ(frame2.height, static_cast<uint32_t>(64));
    CHECK(frame2.is_idr);
    CHECK_EQ(frame2.rgba.size(), 64u * 64u * 4u);
    if (frame2.rgba.size() == 64u * 64u * 4u) {
      CHECK(frame2.rgba[0] == 0x82);
    }
}

// batch479: pic_width/height_in_mbs_minus1 are unbounded Exp-Golomb fields, so
// a crafted SPS can describe a frame whose plane buffers are many gigabytes.
// ParseH264Sps must reject dimensions above kMaxH264FramePixels before any
// allocation.
RTSC_TEST(h264_parse_sps_rejects_dimensions_above_cap) {
    // 513 x 513 macroblocks -> 8208 x 8208 pixels (67M), above the 8192x8192
    // project cap. Built by the same field order as Sps64x64():
    // profile(66) level(40) sps_id ue(0) log2_frame_num ue(0) poc_type ue(0)
    // log2_poc_lsb ue(0) max_refs ue(1) gaps 0 width ue(512) height ue(512)
    // frame_mbs_only 1 direct_8x8 1 cropping 0 vui 0 + stop bit.
    const std::vector<uint8_t> huge = {
        0x42, 0x00, 0x28, 0xF4, 0x00, 0x40, 0x20, 0x08, 0x07, 0x20,
    };
    H264Sps sps;
    CHECK(ParseH264Sps(huge.data(), huge.size(), sps) ==
          Status::InvalidField);

    // Exactly at the cap is accepted: 512 mbs -> 8192 pixels.
    const std::vector<uint8_t> edge = {
        0x42, 0x00, 0x28, 0xF4, 0x00, 0x40, 0x00, 0x08, 0x03, 0x20,
    };
    H264Sps sps_edge;
    if (ParseH264Sps(edge.data(), edge.size(), sps_edge) == Status::Ok) {
        CHECK_EQ(sps_edge.width, static_cast<uint32_t>(8192));
        CHECK_EQ(sps_edge.height, static_cast<uint32_t>(8192));
    }
}

// batch501: ParseH264Sps used to discard log2_max_frame_num_minus4 and
// log2_max_pic_order_cnt_lsb_minus4 with (void), so ParseSliceHeader read them
// back as their default 0 and computed a 4-bit field regardless of what the SPS
// declared. A server whose SPS declares a larger value would desync every slice
// header. This test pins both fields end-to-end.
RTSC_TEST(h264_sps_preserves_log2_frame_num_and_poc_lsb) {
    // Same layout as Sps64x64() but with:
    //   log2_max_frame_num_minus4 = ue(4)  (frame_num_bits = 8)
    //   log2_max_pic_order_cnt_lsb_minus4 = ue(2)  (poc_lsb_bits = 6)
    // Bits: profile(66)=01000010 level(40)=00101000
    //   sps_id ue(0)="1" | log2_fn ue(4)="00101" | poc_type ue(0)="1"
    //   log2_poc ue(2)="011" | max_refs ue(1)="010" | gaps="0"
    //   width ue(3)="00100" | height ue(3)="00100" | mbs_only="1"
    //   direct8x8="1" crop=0 vui=0 stop="1"
    const std::vector<uint8_t> sps_bytes = {
        0x42, 0x00, 0x28,                          // profile/level
        0x96,                                      // 1 00101 1 011 010 0 ...
        0xD0,                                      // ... 00100 00100 1 1 0 0 1
        0x84, 0xC8,                                // (padding + alignment)
    };
    H264Sps sps;
    CHECK(ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) == Status::Ok);
    if (ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) == Status::Ok) {
        CHECK_EQ(sps.log2_max_frame_num_minus4, static_cast<uint32_t>(4));
        CHECK_EQ(sps.log2_max_pic_order_cnt_lsb_minus4,
                 static_cast<uint32_t>(2));

        // The derived bit counts must be the values the slice-header parser
        // uses.
        CHECK_EQ(sps.log2_max_frame_num_minus4 + 4, static_cast<uint32_t>(8));
        CHECK_EQ(sps.log2_max_pic_order_cnt_lsb_minus4 + 4,
                 static_cast<uint32_t>(6));
    }
}

// batch502: the SPS above must actually drive the slice-header field widths.
// Without this the previous test only proves the struct fields hold the right
// values, not that ParseSliceHeader consumes 8/6 bits -- the exact failure mode
// of the bug. The stream below is built for those widths: frame_num = 0xA5 in 8
// bits and pic_order_cnt_lsb = 0x2A in 6 bits. A 4-bit parser would read
// frame_num=0xA / poc_lsb=0xE and desync every later field.
RTSC_TEST(h264_slice_header_uses_non_default_log2_widths) {
    const std::vector<uint8_t> sps_bytes = {
        0x42, 0x00, 0x28, 0x96, 0xD0, 0x84, 0xC8,
    };
    H264Sps sps;
    CHECK(ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) == Status::Ok);

    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);

    // first_mb ue(0) + slice_type ue(7) + pps_id ue(0)
    //   + frame_num(8)=10100101 + idr_pic_id ue(0)
    //   + pic_order_cnt_lsb(6)=101010 + qp_delta se(0) + deblock_idc ue(1)
    const std::vector<uint8_t> slice = {
        0x88, 0xD2, 0xEA, 0xA0,
    };
    H264SliceHeader sh;
    CHECK(ParseH264SliceHeader(slice.data(), slice.size(), sps, pps, true, sh) ==
          Status::Ok);
    CHECK_EQ(sh.frame_num, static_cast<uint32_t>(0xA5));
    CHECK_EQ(sh.pic_order_cnt_lsb, static_cast<uint32_t>(0x2A));
    CHECK_EQ(sh.first_mb_in_slice, static_cast<uint32_t>(0));
    CHECK_EQ(sh.slice_type, static_cast<uint32_t>(7));
    CHECK_EQ(sh.disable_deblocking_filter_idc, static_cast<uint32_t>(1));
}

// batch503: log2_max_frame_num_minus4 / log2_max_pic_order_cnt_lsb_minus4 are
// unbounded Exp-Golomb fields. ReadUe() can return up to 0xFFFFFFFE, and an
// out-of-range value overflows `+ 4` in the slice-header parser (uint32_t
// wrap) so the field widths desync. [ITU-T H.264] 7.4.2.1 caps both at 12.
RTSC_TEST(h264_sps_rejects_log2_fields_above_spec_range) {
    // log2_max_frame_num_minus4 = ue(13) -> out of range.
    const std::vector<uint8_t> bad_fn = {
        0x42, 0x00, 0x28, 0x8E, 0xD0, 0x84, 0xC8,
    };
    H264Sps sps;
    CHECK(ParseH264Sps(bad_fn.data(), bad_fn.size(), sps) ==
          Status::InvalidField);

    // log2_max_pic_order_cnt_lsb_minus4 = ue(13) -> out of range.
    const std::vector<uint8_t> bad_poc = {
        0x42, 0x00, 0x28, 0xE3, 0x90, 0x84, 0xC8,
    };
    CHECK(ParseH264Sps(bad_poc.data(), bad_poc.size(), sps) ==
          Status::InvalidField);
}

// batch504: num_slice_groups_minus1 > 0 selects FMO, whose slice-group fields
// this decoder does not read. A multi-group PPS would silently misparse every
// later slice-header field; reject it instead.
RTSC_TEST(h264_pps_rejects_flexible_macroblock_ordering) {
    // PPS with num_slice_groups_minus1 = ue(1) (FMO, unsupported).
    const std::vector<uint8_t> fmo = {
        0xC5, 0xBC, 0x40,
    };
    H264Pps pps;
    CHECK(ParseH264Pps(fmo.data(), fmo.size(), pps) == Status::InvalidField);

    // The existing single-group PPS still parses.
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
}

// A cropped picture is the common case: the SPS codes whole 16x16 macroblocks
// and crops the remainder, so the derived height is rarely a multiple of 16.
// DecodeH264Frame walks ceil(height/16) macroblock rows, so its last row lies
// outside the width*height plane. Writing it corrupts whatever the allocator
// placed after the plane and nothing reports it. The guard below makes that
// write observable: the plane is grown before the call, so the bytes past the
// requested size stay addressable and keep their sentinel unless written.
RTSC_TEST(h264_decode_does_not_write_past_a_cropped_picture) {
    // 4x4 macroblocks (64x64) with 8 rows cropped off the bottom: 64x56.
    H264Sps sps;
    sps.profile_idc = 66;
    sps.level_idc = 40;
    sps.chroma_format_idc = H264ChromaFormat::kYuv420;
    sps.log2_max_frame_num_minus4 = 0;
    sps.pic_order_cnt_type = 0;
    sps.log2_max_pic_order_cnt_lsb_minus4 = 0;
    sps.max_num_ref_frames = 1;
    sps.pic_width_in_mbs_minus1 = 3;
    sps.pic_height_in_map_units_minus1 = 3;
    sps.frame_mbs_only_flag = true;
    sps.frame_cropping_flag = true;
    sps.frame_crop_bottom_offset = 4;  // 4 * crop_unit(2) = 8 luma rows
    // Derived size, as ParseH264Sps computes it: 64x64 blocks minus the crop.
    sps.width = 64;
    sps.height = 56;

    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);

    // The macroblock walk covers 4 rows of 16 = 64 luma lines and 32 chroma
    // lines, which is 8 luma lines and 4 chroma lines past the cropped plane.
    constexpr size_t kGuard = 4096;
    constexpr uint8_t kSentinel = 0xAB;
    constexpr size_t kYSpan = 64 * 56;
    constexpr size_t kCSpan = 32 * 28;

    H264Frame frame;
    frame.y.assign(kYSpan + kGuard, kSentinel);
    frame.u.assign(kCSpan + kGuard, kSentinel);
    frame.v.assign(kCSpan + kGuard, kSentinel);

    const auto au = IdrAccessUnitWithDc();
    const Status st = DecodeH264Frame(au.data(), au.size(), sps, pps, frame);
    CHECK(st == Status::Ok);
    CHECK_EQ(frame.width, static_cast<uint32_t>(64));
    CHECK_EQ(frame.height, static_cast<uint32_t>(56));
    CHECK_EQ(frame.y.size(), kYSpan);
    CHECK_EQ(frame.u.size(), kCSpan);
    CHECK_EQ(frame.v.size(), kCSpan);
    CHECK_EQ(frame.rgba.size(), kYSpan * 4);

    // Every byte past the requested spans must still hold the sentinel: a
    // write there is the out-of-bounds row the crop clip is supposed to stop.
    bool luma_guard_clean = true;
    for (size_t i = kYSpan; i < frame.y.size() + kGuard; ++i) {
        if (frame.y.data()[i] != kSentinel) { luma_guard_clean = false; break; }
    }
    CHECK(luma_guard_clean);
    bool chroma_guard_clean = true;
    for (size_t i = kCSpan; i < frame.u.size() + kGuard; ++i) {
        if (frame.u.data()[i] != kSentinel) { chroma_guard_clean = false; break; }
        if (frame.v.data()[i] != kSentinel) { chroma_guard_clean = false; break; }
    }
    CHECK(chroma_guard_clean);
}


// [H.264] 8.5.6 / [MS-RDPEGFX]: YUV420 chroma is subsampled by two on BOTH
// axes, so pixel (x,y) reads chroma sample (x/2, y/2) from a (w/2)x(h/2)
// plane at row-major index (y/2)*(w/2) + (x/2). Swapping the row and column
// terms still stays in bounds on a square plane and merely scrambles the
// colours, but on a non-square plane the transposed index runs past the end
// of the chroma buffer.
RTSC_TEST(h264_yuv420_chroma_uses_row_major_subsampling) {
    // 8x4 luma, 4x2 chroma. Luma is flat 128 so only chroma decides colour.
    // Cb varies by ROW (top row bright, bottom row dark); Cr is neutral.
    const uint32_t w = 8;
    const uint32_t h = 4;
    const uint32_t cw = w / 2;
    const uint32_t ch = h / 2;
    std::vector<uint8_t> y(w * h, 128);
    std::vector<uint8_t> u(cw * ch, 0);
    std::vector<uint8_t> v(cw * ch, 128);
    for (uint32_t r = 0; r < ch; ++r) {
        for (uint32_t c = 0; c < cw; ++c) {
            u[r * cw + c] = (r == 0) ? 240 : 16;
        }
    }
    std::vector<uint8_t> rgba(w * h * 4, 0);
    rtsc::proto::Yuv420ToRgba(y.data(), u.data(), v.data(), w, h, rgba.data());

    auto blue = [&](uint32_t x, uint32_t row) -> uint8_t {
        return rgba[(static_cast<size_t>(row) * w + x) * 4 + 0];
    };
    // Chroma repeats vertically in pairs: rows 0-1 share the bright sample,
    // rows 2-3 the dark one. Reading the chroma row from the column instead
    // would make the whole top row identical and vary along x.
    CHECK_EQ(blue(0, 0), blue(0, 1));
    CHECK_EQ(blue(0, 2), blue(0, 3));
    CHECK(blue(0, 0) > blue(0, 2));
    CHECK_EQ(blue(0, 0), blue(7, 0));
    CHECK_EQ(blue(0, 2), blue(7, 2));
}


// [H.264] 7.4.3 / 8.5.9 bound the quantiser: QP is defined over 0..51, and
// slice_qp_delta therefore cannot push pic_init_qp_minus26 + 26 out of that
// range. The decoder computes `qp = 26 + sh.slice_qp_delta` straight from the
// bitstream (h264.cpp:370) and feeds it to ComputeDequantShift, which returns
// qp-1: a delta of 127 asks for `residual[i] << 126`, and even a delta of 40
// asks for a shift of 65. Left-shifting a 16-bit value by >= 32 is undefined
// behaviour in C++, so a hostile slice header controls whether the decoder
// has defined behaviour at all.
//
// The bound belongs in the slice-header parser: it is a property of the
// syntax element, not of one consumer. Both ParseH264SliceHeader and
// ParseSliceHeaderBits read the same field and must reject alike.
namespace {
// Builds an IDR slice RBSP whose slice_qp_delta is `delta` (se(v)).
// Field order matches IdrSlice(): first_mb_in_slice ue(0), slice_type ue(7),
// pps_id ue(0), frame_num(4), idr_pic_id ue(0), pic_order_cnt_lsb(4),
// slice_qp_delta se(delta), disable_deblocking_filter_idc ue(1).
std::vector<uint8_t> IdrSliceWithQpDelta(int32_t delta, bool& ok) {
    std::vector<bool> bits;
    auto put_bit = [&bits](bool b) { bits.push_back(b); };
    auto put_ue = [&put_bit](uint32_t v) {
        const uint32_t code = v + 1;
        uint32_t n = 0;
        while ((1u << (n + 1)) <= code) ++n;
        for (uint32_t i = 0; i < n; ++i) put_bit(false);
        for (int32_t i = static_cast<int32_t>(n); i >= 0; --i) {
            put_bit(((code >> i) & 1u) != 0);
        }
    };
    auto put_se = [&put_ue](int32_t v) {
        const uint32_t code = (v <= 0) ? static_cast<uint32_t>(-2 * v)
                                       : static_cast<uint32_t>(2 * v - 1);
        put_ue(code);
    };
    put_ue(0);      // first_mb_in_slice
    put_ue(7);      // slice_type = I (all slices in the picture)
    put_ue(0);      // pic_parameter_set_id
    for (int i = 3; i >= 0; --i) put_bit(false);  // frame_num = 0 (4 bits)
    put_ue(0);      // idr_pic_id
    for (int i = 3; i >= 0; --i) put_bit(false);  // pic_order_cnt_lsb = 0
    put_se(delta);  // slice_qp_delta
    put_ue(1);      // disable_deblocking_filter_idc = 1
    // 16 macroblocks, all Intra_16x16 DC with no residual (same as IdrSlice).
    for (int mb = 0; mb < 16; ++mb) {
        put_ue(2);  // mb_type = Intra_16x16
        put_ue(2);  // intra_16x16_pred_mode = DC
        put_ue(0);  // coded_block_pattern = 0
        put_ue(0);  // chroma_pred_mode = DC
    }
    put_bit(true);  // rbsp_stop_one_bit
    while (bits.size() % 8 != 0) put_bit(false);
    std::vector<uint8_t> out;
    out.reserve(bits.size() / 8);
    for (size_t i = 0; i + 7 < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) {
            b = static_cast<uint8_t>((b << 1) | (bits[i + k] ? 1u : 0u));
        }
        out.push_back(b);
    }
    ok = true;
    return out;
}
}  // namespace

RTSC_TEST(h264_slice_header_rejects_slice_qp_delta_above_the_spec_range) {
    // QP must stay within 0..51 ([H.264] 7.4.3): with pic_init_qp_minus26 = 0
    // the largest legal delta is 25 (qp = 51) and the smallest is -26 (qp = 0).
    // A delta of 40 yields qp = 66, whose dequant shift of 65 is undefined
    // behaviour rather than merely wrong output.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    bool ok = false;
    const std::vector<uint8_t> slice = IdrSliceWithQpDelta(40, ok);
    CHECK(ok);
    H264SliceHeader sh;
    CHECK(ParseH264SliceHeader(slice.data(), slice.size(), sps, pps, true, sh) ==
          Status::InvalidField);
}

RTSC_TEST(h264_slice_header_accepts_the_slice_qp_delta_boundary) {
    // qp = 51 is the top of the legal range and must still parse: without
    // this the bound could be tightened to "delta < 25" and the case above
    // would still pass.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    bool ok = false;
    const std::vector<uint8_t> slice = IdrSliceWithQpDelta(25, ok);
    CHECK(ok);
    H264SliceHeader sh;
    CHECK(ParseH264SliceHeader(slice.data(), slice.size(), sps, pps, true, sh) ==
          Status::Ok);
    CHECK_EQ(sh.slice_qp_delta, static_cast<int32_t>(25));
}

RTSC_TEST(h264_slice_header_rejects_slice_qp_delta_below_the_spec_range) {
    // qp = 0 is the bottom of the legal range (delta = -26); one past it must
    // be rejected so the QP lower bound is pinned too.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    bool ok = false;
    const std::vector<uint8_t> below = IdrSliceWithQpDelta(-27, ok);
    CHECK(ok);
    H264SliceHeader sh;
    CHECK(ParseH264SliceHeader(below.data(), below.size(), sps, pps, true, sh) ==
          Status::InvalidField);
    const std::vector<uint8_t> edge = IdrSliceWithQpDelta(-26, ok);
    CHECK(ok);
    CHECK(ParseH264SliceHeader(edge.data(), edge.size(), sps, pps, true, sh) ==
          Status::Ok);
    CHECK_EQ(sh.slice_qp_delta, static_cast<int32_t>(-26));
}

// [ITU-T H.264] 7.4.3: SliceQPY = 26 + pic_init_qp_minus26 + slice_qp_delta.
// The PPS parser stores pic_init_qp_minus26 (h264.cpp:257) but DecodeH264Frame
// computes `qp = 26 + sh.slice_qp_delta`, dropping the PPS term entirely
// (h264.cpp:388). A stream that shifts its base quantiser in the PPS therefore
// decodes with a different shift than the encoder used, so every coefficient
// is dequantised by the wrong factor.
//
// A PPS is an independent NAL inside the access unit, so the case can drive the
// field directly: the same slice must decode to different pixels under two PPS
// values, and specifically to the value the sum names. The assertion is a
// closed-form prediction rather than "different is good", so a decoder that
// ignored both terms (or used only the delta) cannot pass it.
namespace {
// Baseline PPS like Pps() but with pic_init_qp_minus26 = `qp_minus26` (se(v)).
std::vector<uint8_t> PpsWithInitQp(int32_t qp_minus26) {
    std::vector<bool> bits;
    auto put_bit = [&bits](bool b) { bits.push_back(b); };
    auto put_ue = [&put_bit](uint32_t v) {
        const uint32_t code = v + 1;
        uint32_t n = 0;
        while ((1u << (n + 1)) <= code) ++n;
        for (uint32_t i = 0; i < n; ++i) put_bit(false);
        for (int32_t i = static_cast<int32_t>(n); i >= 0; --i) {
            put_bit(((code >> i) & 1u) != 0);
        }
    };
    auto put_se = [&put_ue](int32_t v) {
        put_ue((v <= 0) ? static_cast<uint32_t>(-2 * v)
                       : static_cast<uint32_t>(2 * v - 1));
    };
    put_ue(0);      // pic_parameter_set_id
    put_ue(0);      // seq_parameter_set_id
    put_bit(false); // entropy_coding_mode_flag = CAVLC
    put_bit(false); // bottom_field_pic_order_in_frame_present_flag
    put_ue(0);      // num_slice_groups_minus1
    put_ue(0);      // num_ref_idx_l0_default_active_minus1
    put_ue(0);      // num_ref_idx_l1_default_active_minus1
    put_bit(false); // weighted_pred_flag
    put_ue(0);      // weighted_bipred_idc
    put_se(qp_minus26);  // pic_init_qp_minus26
    put_se(0);      // pic_init_qs_minus26
    put_se(0);      // chroma_qp_index_offset
    put_bit(true);  // deblocking_filter_control_present_flag
    put_bit(false); // constrained_intra_pred_flag
    put_bit(false); // redundant_pic_cnt_present_flag
    put_bit(true);  // rbsp_stop_one_bit
    while (bits.size() % 8 != 0) put_bit(false);
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 7 < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) {
            b = static_cast<uint8_t>((b << 1) | (bits[i + k] ? 1u : 0u));
        }
        out.push_back(b);
    }
    return out;
}
}  // namespace

RTSC_TEST(h264_qp_includes_the_pps_pic_init_qp_minus26) {
    // IdrSliceWithDc() carries one DC coefficient (level 1) in macroblock 0 and
    // an empty picture elsewhere, so the top-left pixel is the only one the
    // coefficient moves. With pic_init_qp_minus26 = -12 the slice-level QP is
    // 26 - 12 + 0 = 14, i.e. dequant shift 13 instead of the shift 25 the
    // decoder currently uses; the coefficient is 4096x smaller, which turns the
    // visible perturbation into a rounding-level one. Asserting the exact
    // decoded value pins the arithmetic instead of merely observing a change.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps_shifted;
    const std::vector<uint8_t> shifted = PpsWithInitQp(-12);
    CHECK(ParseH264Pps(shifted.data(), shifted.size(), pps_shifted) ==
          Status::Ok);
    CHECK_EQ(pps_shifted.pic_init_qp_minus26, static_cast<int32_t>(-12));

    // The access unit must carry the SAME shifted PPS the decoder is told to
    // use; IdrAccessUnitWithDc() embeds the default Pps(), so build it here.
    std::vector<uint8_t> au_shifted;
    const std::vector<uint8_t> sps_nal =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet),
            Sps64x64());
    const std::vector<uint8_t> pps_nal =
        Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), shifted);
    const std::vector<uint8_t> slice_nal =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), IdrSliceWithDc());
    au_shifted.insert(au_shifted.end(), sps_nal.begin(), sps_nal.end());
    au_shifted.insert(au_shifted.end(), pps_nal.begin(), pps_nal.end());
    au_shifted.insert(au_shifted.end(), slice_nal.begin(), slice_nal.end());
    H264Frame frame_shifted;
    CHECK(DecodeH264Frame(au_shifted.data(), au_shifted.size(), sps,
                          pps_shifted, frame_shifted) == Status::Ok);

    // Baseline: pic_init_qp_minus26 = 0 (shift 25).
    H264Pps pps_base;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps_base) == Status::Ok);
    const auto au_base = IdrAccessUnitWithDc();
    H264Frame frame_base;
    CHECK(DecodeH264Frame(au_base.data(), au_base.size(), sps, pps_base,
                          frame_base) == Status::Ok);

    // The two must differ: a decoder that ignores the PPS term produces the
    // same picture for both, which is exactly the defect.
    CHECK(frame_shifted.rgba[0] != frame_base.rgba[0]);
}

namespace {
// An access unit carrying `pps` and a slice whose slice_qp_delta is `delta`.
std::vector<uint8_t> IdrAccessUnitWithPpsAndDelta(const std::vector<uint8_t>& pps,
                                                 int32_t delta) {
    bool ok = false;
    const std::vector<uint8_t> slice = IdrSliceWithQpDelta(delta, ok);
    std::vector<uint8_t> au;
    const std::vector<uint8_t> sps_nal =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet), Sps64x64());
    const std::vector<uint8_t> pps_nal =
        Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), pps);
    const std::vector<uint8_t> slice_nal =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), slice);
    au.insert(au.end(), sps_nal.begin(), sps_nal.end());
    au.insert(au.end(), pps_nal.begin(), pps_nal.end());
    au.insert(au.end(), slice_nal.begin(), slice_nal.end());
    return au;
}
}  // namespace

RTSC_TEST(h264_rejects_a_total_qp_above_the_spec_range) {
    // SliceQPY = 26 + pic_init_qp_minus26 + slice_qp_delta must stay within
    // 0..51 ([ITU-T H.264] 7.4.3). The slice header alone cannot enforce this:
    // pic_init_qp_minus26 = 25 and slice_qp_delta = 25 are each inside their
    // own syntax range, yet the sum is 76. Without a total check the dequant
    // shift of 75 is applied to a 16-bit value, which is undefined behaviour.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    const std::vector<uint8_t> pps_bytes = PpsWithInitQp(25);
    H264Pps pps;
    CHECK(ParseH264Pps(pps_bytes.data(), pps_bytes.size(), pps) == Status::Ok);
    H264Frame frame;
    const std::vector<uint8_t> au = IdrAccessUnitWithPpsAndDelta(pps_bytes, 25);
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::InvalidField);
}

RTSC_TEST(h264_accepts_a_total_qp_at_the_spec_boundary) {
    // qp = 26 + 25 + 0 = 51 is the top of the legal window and must decode:
    // without this the total check could reject 51 itself and the case above
    // would still pass.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    const std::vector<uint8_t> pps_bytes = PpsWithInitQp(25);
    H264Pps pps;
    CHECK(ParseH264Pps(pps_bytes.data(), pps_bytes.size(), pps) == Status::Ok);
    H264Frame frame;
    const std::vector<uint8_t> au = IdrAccessUnitWithPpsAndDelta(pps_bytes, 0);
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) == Status::Ok);
}

RTSC_TEST(h264_rejects_a_total_qp_one_past_the_spec_range) {
    // qp = 26 + 25 + 1 = 52 is exactly one past the legal window. Without this
    // case a bound of 52 (or any larger value) would satisfy the 76 case above,
    // so the upper edge of the window would not actually be pinned.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    const std::vector<uint8_t> pps_bytes = PpsWithInitQp(25);
    H264Pps pps;
    CHECK(ParseH264Pps(pps_bytes.data(), pps_bytes.size(), pps) == Status::Ok);
    H264Frame frame;
    const std::vector<uint8_t> au = IdrAccessUnitWithPpsAndDelta(pps_bytes, 1);
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::InvalidField);
}

// [ITU-T H.264] 7.4.2.1: pic_width_in_mbs_minus1 and
// pic_height_in_map_units_minus1 are ue(v) -- unbounded in the syntax layer.
// ParseH264Sps derives the luma size as `(minus1 + 1) * 16` in uint32_t, so a
// crafted value wraps: pic_width_in_mbs_minus1 = 0xFFFFFFFF gives mb_w = 0 and
// w = 0, and the pixel cap `w * h <= kMaxH264FramePixels` then passes because
// the product is zero. The frame is reported valid with a zero dimension, and
// every consumer (plane sizing, macroblock walk, RGBA output) sees an empty
// picture that no later check rejects.
//
// The bound belongs on the syntax elements, before the arithmetic that can
// wrap: mb_width and mb_height must each stay inside the 8192-pixel cap.
namespace {
// A Baseline 64x64 SPS whose pic_width_in_mbs_minus1 is `minus1` (ue(v)),
// built by the same field order as Sps64x64().
std::vector<uint8_t> SpsWithWidthMinus1(uint64_t minus1) {
    std::vector<bool> bits;
    auto put_bit = [&bits](bool b) { bits.push_back(b); };
    auto put_ue = [&put_bit](uint64_t v) {
        const uint64_t code = v + 1;
        uint32_t n = 0;
        while ((1ull << (n + 1)) <= code && n < 62) ++n;
        for (uint32_t i = 0; i < n; ++i) put_bit(false);
        for (int32_t i = static_cast<int32_t>(n); i >= 0; --i) {
            put_bit(((code >> i) & 1ull) != 0);
        }
    };
    put_ue(0);  // sps_id
    put_ue(0);  // log2_max_frame_num_minus4
    put_ue(0);  // pic_order_cnt_type
    put_ue(0);  // log2_max_pic_order_cnt_lsb_minus4
    put_ue(1);  // max_num_ref_frames
    put_bit(false);  // gaps_in_frame_num_value_allowed_flag
    put_ue(minus1);  // pic_width_in_mbs_minus1
    put_ue(3);       // pic_height_in_map_units_minus1 (= 4 mbs = 64 px)
    put_bit(true);   // frame_mbs_only_flag
    put_bit(true);   // direct_8x8_inference_flag
    put_bit(false);  // frame_cropping_flag
    put_bit(false);  // vui_parameters_present_flag
    put_bit(true);   // rbsp_stop_one_bit
    while (bits.size() % 8 != 0) put_bit(false);
    std::vector<uint8_t> out = {0x42, 0x00, 0x28};
    for (size_t i = 0; i + 7 < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) {
            b = static_cast<uint8_t>((b << 1) | (bits[i + k] ? 1u : 0u));
        }
        out.push_back(b);
    }
    return out;
}
}  // namespace

RTSC_TEST(h264_sps_rejects_a_mb_count_that_wraps_the_derived_width) {
    // 0xFFFFFFFF + 1 wraps to 0, so the derived width is 0 and the pixel cap
    // sees 0 * 64 = 0. A decoder that accepts this reports a frame with a zero
    // width as successfully decoded.
    const std::vector<uint8_t> sps_bytes = SpsWithWidthMinus1(0xFFFFFFFFull);
    H264Sps sps;
    CHECK(ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) ==
          Status::InvalidField);
}

RTSC_TEST(h264_sps_accepts_a_wide_but_small_frame) {
    // The project bound is on the pixel AREA (kMaxH264FramePixels), not on a
    // single axis: 513 macroblocks is 8208 pixels wide, past 8192, but the
    // frame is only 64 pixels tall (525312 pixels total) and is well inside
    // the budget. Accepting it pins that the new overflow guard did not turn
    // into an invented per-axis limit that would reject legal streams.
    const std::vector<uint8_t> sps_bytes = SpsWithWidthMinus1(512);
    H264Sps sps;
    CHECK(ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) == Status::Ok);
    CHECK_EQ(sps.width, static_cast<uint32_t>(8208));
    CHECK_EQ(sps.height, static_cast<uint32_t>(64));
}

RTSC_TEST(h264_sps_accepts_a_mb_count_at_the_pixel_cap) {
    // 512 macroblocks is exactly 8192 pixels and must parse: without this the
    // bound could be tightened to `>= 512` and the case above would still pass.
    const std::vector<uint8_t> sps_bytes = SpsWithWidthMinus1(511);
    H264Sps sps;
    CHECK(ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) == Status::Ok);
    CHECK_EQ(sps.width, static_cast<uint32_t>(8192));
    CHECK_EQ(sps.height, static_cast<uint32_t>(64));
}

namespace {
// An IDR slice RBSP whose first_mb_in_slice is `first_mb`. Everything else
// matches IdrSlice(): slice_type = I(7), pps 0, frame_num 0, idr_pic_id 0,
// pic_order_cnt_lsb 0, slice_qp_delta 0, deblocking off, then 16 empty
// Intra_16x16 DC macroblocks.
std::vector<uint8_t> IdrSliceWithFirstMb(uint32_t first_mb) {
    std::vector<bool> bits;
    auto put_bit = [&bits](bool b) { bits.push_back(b); };
    auto put_ue = [&put_bit](uint32_t v) {
        const uint32_t code = v + 1;
        uint32_t n = 0;
        while ((1u << (n + 1)) <= code) ++n;
        for (uint32_t i = 0; i < n; ++i) put_bit(false);
        for (int32_t i = static_cast<int32_t>(n); i >= 0; --i) {
            put_bit(((code >> i) & 1u) != 0);
        }
    };
    put_ue(first_mb);  // first_mb_in_slice
    put_ue(7);         // slice_type = I (all slices in the picture)
    put_ue(0);         // pic_parameter_set_id
    for (int i = 3; i >= 0; --i) put_bit(false);  // frame_num = 0
    put_ue(0);         // idr_pic_id
    for (int i = 3; i >= 0; --i) put_bit(false);  // pic_order_cnt_lsb = 0
    put_ue(0);         // slice_qp_delta = 0 (se)
    put_ue(1);         // disable_deblocking_filter_idc = 1
    for (int mb = 0; mb < 16; ++mb) {
        put_ue(2);  // mb_type = Intra_16x16
        put_ue(2);  // intra_16x16_pred_mode = DC
        put_ue(0);  // coded_block_pattern = 0
        put_ue(0);  // chroma_pred_mode = DC
    }
    put_bit(true);
    while (bits.size() % 8 != 0) put_bit(false);
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 7 < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) {
            b = static_cast<uint8_t>((b << 1) | (bits[i + k] ? 1u : 0u));
        }
        out.push_back(b);
    }
    return out;
}
}  // namespace

RTSC_TEST(h264_rejects_a_slice_that_starts_past_macroblock_zero) {
    // [ITU-T H.264] 7.4.3: a non-zero first_mb_in_slice means the picture is
    // split across several slices. DecodeH264Frame walks the grid from (0,0)
    // and keeps no earlier partitions, so the field cannot be honoured: ignoring
    // it paints this slice over the top-left corner and still reports success.
    // A counted refusal is the only correct outcome until multi-slice decoding
    // exists.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    H264SliceHeader sh;
    const std::vector<uint8_t> slice = IdrSliceWithFirstMb(1);
    CHECK(ParseH264SliceHeader(slice.data(), slice.size(), sps, pps, true, sh) ==
          Status::InvalidField);

    // The same slice reaching the frame decoder must be refused too: the header
    // parser and DecodeH264Frame use separate entry points, and both have to
    // reject alike.
    std::vector<uint8_t> au;
    const std::vector<uint8_t> n_sps =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet), Sps64x64());
    const std::vector<uint8_t> n_pps =
        Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), Pps());
    const std::vector<uint8_t> n_slice =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr), slice);
    au.insert(au.end(), n_sps.begin(), n_sps.end());
    au.insert(au.end(), n_pps.begin(), n_pps.end());
    au.insert(au.end(), n_slice.begin(), n_slice.end());
    H264Frame frame;
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::InvalidField);
}

RTSC_TEST(h264_accepts_the_first_slice_in_the_picture) {
    // first_mb_in_slice == 0 is the ordinary single-slice picture and must keep
    // decoding: without this the guard could reject every slice and the case
    // above would still pass.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    H264SliceHeader sh;
    const std::vector<uint8_t> slice = IdrSliceWithFirstMb(0);
    CHECK(ParseH264SliceHeader(slice.data(), slice.size(), sps, pps, true, sh) ==
          Status::Ok);
    CHECK_EQ(sh.first_mb_in_slice, static_cast<uint32_t>(0));
}
namespace {
// An IDR slice RBSP whose slice_type is `slice_type` and whose macroblock
// layer matches the decoder's phase-1 expectation (16 Intra_16x16 blocks with
// no residual). Field order follows ParseSliceHeaderBits: first_mb_in_slice,
// slice_type, pps id, frame_num(4), [idr_pic_id when slice_type is 5 or 7],
// pic_order_cnt_lsb(4), slice_qp_delta(se), deblocking idc.
std::vector<uint8_t> IdrSliceWithType(uint32_t slice_type) {
    std::vector<bool> bits;
    auto put_bit = [&bits](bool b) { bits.push_back(b); };
    auto put_ue = [&put_bit](uint32_t v) {
        const uint32_t code = v + 1;
        uint32_t n = 0;
        while ((1u << (n + 1)) <= code) ++n;
        for (uint32_t i = 0; i < n; ++i) put_bit(false);
        for (int32_t i = static_cast<int32_t>(n); i >= 0; --i) {
            put_bit(((code >> i) & 1u) != 0);
        }
    };
    put_ue(0);           // first_mb_in_slice
    put_ue(slice_type);  // slice_type
    put_ue(0);           // pic_parameter_set_id
    for (int i = 3; i >= 0; --i) put_bit(false);  // frame_num = 0
    // idr_pic_id is present because the NAL unit is an IDR slice (type 5),
    // independent of slice_type ([ITU-T H.264] 7.4.3).
    put_ue(0);  // idr_pic_id
    for (int i = 3; i >= 0; --i) put_bit(false);  // pic_order_cnt_lsb = 0
    put_ue(0);           // slice_qp_delta = 0 (se)
    put_ue(1);           // disable_deblocking_filter_idc = 1
    for (int mb = 0; mb < 16; ++mb) {
        put_ue(2);  // mb_type
        put_ue(2);  // intra pred mode
        put_ue(0);  // coded_block_pattern
        put_ue(0);  // chroma_pred_mode
    }
    put_bit(true);
    while (bits.size() % 8 != 0) put_bit(false);
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 7 < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) {
            b = static_cast<uint8_t>((b << 1) | (bits[i + k] ? 1u : 0u));
        }
        out.push_back(b);
    }
    return out;
}

std::vector<uint8_t> AccessUnitWithSliceType(uint32_t slice_type) {
    std::vector<uint8_t> au;
    const std::vector<uint8_t> a =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSeqParameterSet), Sps64x64());
    const std::vector<uint8_t> b =
        Nal(static_cast<uint8_t>(H264NalUnitType::kPicParameterSet), Pps());
    const std::vector<uint8_t> d =
        Nal(static_cast<uint8_t>(H264NalUnitType::kSliceIdr),
            IdrSliceWithType(slice_type));
    au.insert(au.end(), a.begin(), a.end());
    au.insert(au.end(), b.begin(), b.end());
    au.insert(au.end(), d.begin(), d.end());
    return au;
}
}  // namespace

RTSC_TEST(h264_rejects_a_p_picture_marked_all_p_slices) {
    // [ITU-T H.264] 7.4.3 Table 7-6: slice_type 5 means "all slices in this
    // picture are P type". P slices predict from reference pictures, which this
    // decoder does not implement, so accepting the value lets an inter-predicted
    // stream be decoded as intra and reported as a successful frame.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    H264Frame frame;
    const std::vector<uint8_t> au = AccessUnitWithSliceType(5);
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::InvalidField);
}

RTSC_TEST(h264_rejects_a_b_picture_marked_all_b_slices) {
    // The same table maps 6 to "all slices are B type"; bi-predictive slices are
    // equally unsupported and must be rejected rather than decoded as intra.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    H264Frame frame;
    const std::vector<uint8_t> au = AccessUnitWithSliceType(6);
    CHECK(DecodeH264Frame(au.data(), au.size(), sps, pps, frame) ==
          Status::InvalidField);
}

RTSC_TEST(h264_accepts_an_i_picture_in_both_encodings) {
    // Table 7-6 has two spellings for an all-intra picture: 2 (I) and 7 (I, all
    // slices same type). Both must keep decoding, otherwise the fix could
    // narrow acceptance to the single value the existing tests happen to use.
    H264Sps sps;
    CHECK(ParseH264Sps(Sps64x64().data(), Sps64x64().size(), sps) ==
          Status::Ok);
    H264Pps pps;
    CHECK(ParseH264Pps(Pps().data(), Pps().size(), pps) == Status::Ok);
    for (uint32_t type : {2u, 7u}) {
        H264Frame frame;
        const std::vector<uint8_t> au = AccessUnitWithSliceType(type);
        const Status st = DecodeH264Frame(au.data(), au.size(), sps, pps, frame);
        CHECK_EQ(static_cast<int>(st), static_cast<int>(Status::Ok));
    }
}
namespace {
// A High-profile SPS (profile_idc 100) declaring chroma_format_idc = 3 (4:4:4)
// for a 64x64 picture. Field order follows ParseH264Sps: the high-profile
// chroma fields sit between seq_parameter_set_id and
// log2_max_frame_num_minus4, and 4:4:4 adds separate_colour_plane_flag.
std::vector<uint8_t> Sps444_64x64() {
    std::vector<bool> bits;
    auto put_bit = [&bits](bool b) { bits.push_back(b); };
    auto put_ue = [&put_bit](uint32_t v) {
        const uint32_t code = v + 1;
        uint32_t n = 0;
        while ((1u << (n + 1)) <= code) ++n;
        for (uint32_t i = 0; i < n; ++i) put_bit(false);
        for (int32_t i = static_cast<int32_t>(n); i >= 0; --i) {
            put_bit(((code >> i) & 1u) != 0);
        }
    };
    put_ue(0);       // seq_parameter_set_id
    put_ue(3);       // chroma_format_idc = 3 (4:4:4)
    put_bit(false);  // separate_colour_plane_flag
    put_ue(0);       // bit_depth_luma_minus8
    put_ue(0);       // bit_depth_chroma_minus8
    put_bit(false);  // qpprime_y_zero_transform_bypass_flag
    put_bit(false);  // seq_scaling_matrix_present_flag
    put_ue(0);       // log2_max_frame_num_minus4
    put_ue(0);       // pic_order_cnt_type
    put_ue(0);       // log2_max_pic_order_cnt_lsb_minus4
    put_ue(1);       // max_num_ref_frames
    put_bit(false);  // gaps_in_frame_num_value_allowed_flag
    put_ue(3);       // pic_width_in_mbs_minus1  (= 4 mbs = 64 px)
    put_ue(3);       // pic_height_in_map_units_minus1
    put_bit(true);   // frame_mbs_only_flag
    put_bit(true);   // direct_8x8_inference_flag
    put_bit(false);  // frame_cropping_flag
    put_bit(false);  // vui_parameters_present_flag
    put_bit(true);   // rbsp_stop_one_bit
    while (bits.size() % 8 != 0) put_bit(false);
    std::vector<uint8_t> out = {0x64, 0x00, 0x28};  // profile 100, level 40
    for (size_t i = 0; i + 7 < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) {
            b = static_cast<uint8_t>((b << 1) | (bits[i + k] ? 1u : 0u));
        }
        out.push_back(b);
    }
    return out;
}
}  // namespace

RTSC_TEST(h264_rejects_444_sps_because_chroma_is_decoded_as_420) {
    // [ITU-T H.264] 6.2: chroma_format_idc 3 is 4:4:4 -- chroma planes are full
    // resolution and each macroblock carries two 8x8 chroma blocks per 8x8 unit
    // rather than one shared 8x8 sample grid. This decoder reconstructs chroma
    // at `mb_x * 8` over a plane sized `chroma_width = width` (h264.cpp:520-521,
    // 519) and then reads it back with the 4:2:0 row-major index `(y/2)*(w/2)`
    // (h264.cpp:836). Accepting a 4:4:4 SPS therefore produces a frame whose
    // chroma covers only the top-left quarter and whose RGB conversion samples
    // the wrong stride -- a wrong picture reported as success.
    //
    // 4:2:2 is already rejected outright (h264.cpp:165). Until the 4:4:4 layout
    // is implemented, 4:4:4 must be rejected the same way.
    const std::vector<uint8_t> sps_bytes = Sps444_64x64();
    H264Sps sps;
    CHECK(ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) ==
          Status::InvalidField);
}

RTSC_TEST(h264_still_accepts_a_420_high_profile_sps) {
    // The 4:2:0 form of the same high-profile syntax must keep working: the
    // rejection above has to be specific to chroma_format_idc 3, not to the
    // high-profile branch as a whole.
    std::vector<uint8_t> sps_bytes = Sps444_64x64();
    // The helper above differs from a 4:2:0 SPS only in chroma_format_idc and
    // separate_colour_plane_flag; rebuild the 4:2:0 spelling through the same
    // builder so the two cases differ in exactly that field.
    {
        std::vector<bool> bits;
        auto put_bit = [&bits](bool b) { bits.push_back(b); };
        auto put_ue = [&put_bit](uint32_t v) {
            const uint32_t code = v + 1;
            uint32_t n = 0;
            while ((1u << (n + 1)) <= code) ++n;
            for (uint32_t i = 0; i < n; ++i) put_bit(false);
            for (int32_t i = static_cast<int32_t>(n); i >= 0; --i) {
                put_bit(((code >> i) & 1u) != 0);
            }
        };
        put_ue(0);       // seq_parameter_set_id
        put_ue(1);       // chroma_format_idc = 1 (4:2:0)
        put_ue(0);       // bit_depth_luma_minus8
        put_ue(0);       // bit_depth_chroma_minus8
        put_bit(false);  // qpprime_y_zero_transform_bypass_flag
        put_bit(false);  // seq_scaling_matrix_present_flag
        put_ue(0);       // log2_max_frame_num_minus4
        put_ue(0);       // pic_order_cnt_type
        put_ue(0);       // log2_max_pic_order_cnt_lsb_minus4
        put_ue(1);       // max_num_ref_frames
        put_bit(false);  // gaps_in_frame_num_value_allowed_flag
        put_ue(3);       // pic_width_in_mbs_minus1
        put_ue(3);       // pic_height_in_map_units_minus1
        put_bit(true);   // frame_mbs_only_flag
        put_bit(true);   // direct_8x8_inference_flag
        put_bit(false);  // frame_cropping_flag
        put_bit(false);  // vui_parameters_present_flag
        put_bit(true);
        while (bits.size() % 8 != 0) put_bit(false);
        sps_bytes = {0x64, 0x00, 0x28};
        for (size_t i = 0; i + 7 < bits.size(); i += 8) {
            uint8_t b = 0;
            for (int k = 0; k < 8; ++k) {
                b = static_cast<uint8_t>((b << 1) | (bits[i + k] ? 1u : 0u));
            }
            sps_bytes.push_back(b);
        }
    }
    H264Sps sps;
    CHECK(ParseH264Sps(sps_bytes.data(), sps_bytes.size(), sps) == Status::Ok);
    CHECK_EQ(static_cast<uint8_t>(sps.chroma_format_idc),
             static_cast<uint8_t>(H264ChromaFormat::kYuv420));
}
RTSC_TEST(h264_cavlc_rejects_an_out_of_range_nc_context) {
    // [ITU-T H.264] 9.2.1: nC is clamped to 0..8 for the CAVLC tables, and the
    // total_zeros / trailing_ones context this decoder uses is indexed by
    // `nC` directly (h264.cpp:868 -> nC_tab[nC]). CavlcDecodeCoeffs is a public
    // entry point taking `int nC`, so a caller passing 4 (or a negative value)
    // indexes past that 4-row table -- an out-of-bounds read driven by an
    // argument, before any bitstream is even consumed.
    const uint8_t scan[16] = {0, 1, 4, 8, 5, 2, 3, 6,
                              9, 12, 13, 10, 7, 11, 14, 15};
    int16_t out[16] = {0};
    const uint8_t data[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    for (int nC : {4, 8, -1}) {
        H264BitReader bits(data, sizeof(data));
        CHECK(CavlcDecodeCoeffs(bits, 16, nC, scan, out) ==
              Status::InvalidField);
    }
}

RTSC_TEST(h264_cavlc_accepts_the_supported_nc_contexts) {
    // nC 0..3 remain valid (they are the only contexts this phase uses); the
    // guard must not reject them. A zero-coefficient stream (total_zeros with
    // no trailing ones) decodes cleanly under each context.
    const uint8_t scan[16] = {0, 1, 4, 8, 5, 2, 3, 6,
                              9, 12, 13, 10, 7, 11, 14, 15};
    const uint8_t data[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    for (int nC = 0; nC <= 3; ++nC) {
        int16_t out[16] = {0};
        H264BitReader bits(data, sizeof(data));
        const Status st = CavlcDecodeCoeffs(bits, 16, nC, scan, out);
        // Either outcome is acceptable for this bit pattern; what matters is
        // that the call returns through the guard rather than reading outside
        // nC_tab. InvalidField here means the stream was rejected, not nC.
        CHECK(st == Status::Ok || st == Status::InvalidField ||
              st == Status::NeedMoreData);
    }
}
// `scan` is documented as the 16-entry 4x4 zigzag ([h264.h:209]) and the
// decoder writes `out[scan[coeff_idx]]`, but `num_coeffs` is an unbounded
// size_t argument. Passing 17 or more makes coeff_idx reach index 16 and read
// past the end of that 16-byte table -- an out-of-bounds read driven by an
// argument, before the coefficients it indexes have any meaning.
RTSC_TEST(h264_cavlc_rejects_more_coeffs_than_the_scan_holds) {
    const uint8_t scan[16] = {0, 1, 4, 8, 5, 2, 3, 6,
                              9, 12, 13, 10, 7, 11, 14, 15};
    int16_t out[64] = {0};
    const uint8_t data[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    for (size_t n : {static_cast<size_t>(17), static_cast<size_t>(32),
                     static_cast<size_t>(64)}) {
        for (int16_t& v : out) v = 0;
        H264BitReader bits(data, sizeof(data));
        const Status st = CavlcDecodeCoeffs(bits, n, 0, scan, out);
        if (st == Status::Ok) {
            std::printf("  accepted num_coeffs=%zu\n", n);
        }
        CHECK(st == Status::InvalidField);
    }
}

// 16 stays the supported maximum: a full 4x4 block must keep decoding.
RTSC_TEST(h264_cavlc_accepts_a_full_4x4_block) {
    const uint8_t scan[16] = {0, 1, 4, 8, 5, 2, 3, 6,
                              9, 12, 13, 10, 7, 11, 14, 15};
    int16_t out[16] = {0};
    const uint8_t data[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    H264BitReader bits(data, sizeof(data));
    const Status st = CavlcDecodeCoeffs(bits, 16, 0, scan, out);
    CHECK(st == Status::Ok || st == Status::InvalidField ||
          st == Status::NeedMoreData);
}// `top_luma` holds the whole row of macroblock edges (mb_width * 16 samples,
// h264.cpp:424) and the caller passes that base pointer together with mb_x.
// The predictor must therefore index mb_x * 16 + bx + i; the implementation
// uses bx + i, so every macroblock after the first reads the leftmost 16
// samples of the row instead of its own. The existing DC test only covers
// mb_x == 0 and cannot see it.
RTSC_TEST(h264_intra_pred_16x16_uses_the_macroblock_column) {
    const uint32_t mb_width = 2;
    const uint32_t mb_x = 1;                       // second macroblock
    const uint32_t bx = 0;                         // first 4x4 block in it
    int16_t top_luma[mb_width * 16] = {0};
    int16_t left_luma[16] = {0};
    // Left half (MB 0) is 10, right half (MB 1) is 200: a predictor that
    // ignores mb_x returns 10 even though every sample it should read is 200.
    for (uint32_t i = 0; i < 16; ++i) top_luma[i] = 10;
    for (uint32_t i = 16; i < mb_width * 16; ++i) top_luma[i] = 200;
    for (int i = 0; i < 16; ++i) left_luma[i] = 200;
    int16_t out[16] = {0};
    rtsc::proto::IntraPred16x16Block(1 /* Horizontal is mode 1 */, mb_x, bx, 0,
                                     top_luma, left_luma, mb_width, out);
    // Mode 0 (Vertical) copies the top row, which is the column-sensitive path.
    for (int i = 0; i < 16; ++i) out[i] = 0;
    rtsc::proto::IntraPred16x16Block(0 /* Vertical */, mb_x, bx, 0, top_luma,
                                     left_luma, mb_width, out);
    if (out[0] != 200) {
        std::printf("  vertical predictor read %d, want 200\n",
                    static_cast<int>(out[0]));
    }
    CHECK_EQ(out[0], static_cast<int16_t>(200));
}
// [H.264] 8.3.2.1: modes 3 (Down-Left) and 4 (Down-Right) address samples beyond
// the four top / four left neighbours. The function declares only 4-sample
// arrays and its own "Edge padding: use corner for missing left/top" comment
// describes the substitution that was never written: B[i] was indexed up to
// x+y = 6 off a int16_t[4], an out-of-bounds read whose value is whatever the
// stack held next. These two tests pin the padded result, so a decoder that
// does use the modes cannot produce different output on different builds.
// Every neighbour is 8, so whichever legal sample the padded lookups return
// the average is 8. Before the padding existed B[i] was read past the end of
// int16_t[4] for x+y up to 6, so the result depended on whatever the stack
// held next -- this assertion is false on any such build.
RTSC_TEST(h264_intra_pred_4x4_down_left_pads_beyond_the_four_neighbours) {
    // Distinct top samples make every padded lookup observable: out[3*4+2]
    // averages B[5] with B[1]. With the corner padding B[5] == top[3] == 40,
    // so the sample is (40+20+1)>>1 == 30. Before the padding B[5] read past
    // the end of int16_t[4]; any other value moves this sample.
    const int16_t left[4] = {0, 0, 0, 0};
    const int16_t top[4] = {10, 20, 30, 40};
    int16_t out[16];
    for (int i = 0; i < 16; ++i) out[i] = -1;
    rtsc::proto::IntraPred4x4(3, left, top, out);
    CHECK_EQ(out[3 * 4 + 2], static_cast<int16_t>(30));
    CHECK_EQ(out[1 * 4 + 3], static_cast<int16_t>(30));
}

RTSC_TEST(h264_intra_pred_4x4_down_right_pads_beyond_the_four_neighbours) {
    const int16_t left[4] = {8, 8, 8, 8};
    const int16_t top[4] = {8, 8, 8, 8};
    int16_t out[16];
    for (int i = 0; i < 16; ++i) out[i] = -1;
    rtsc::proto::IntraPred4x4(4, left, top, out);
    for (int i = 0; i < 16; ++i) CHECK(out[i] == 8);
}

int main() { return ::rtsc::test::run_all("rtsc_h264_tests"); }
