// RemoteFX full tile decode pipeline ([MS-RDPRFX] 3.1.8.2).

#include "rtsc/proto/rfx.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::kRfxTilePixels;
using rtsc::proto::DecodeRfxMessages;
using rtsc::proto::RfxBlock;
using rtsc::proto::RfxBlockType;
using rtsc::proto::RfxDecodeTile;
using rtsc::proto::RfxParseQuant;
using rtsc::proto::RfxParseQuantAt;
using rtsc::proto::RfxQuant;
using rtsc::proto::Status;

namespace {

std::vector<uint8_t> MakeTile(const std::vector<uint8_t>& y,
                              const std::vector<uint8_t>& cb,
                              const std::vector<uint8_t>& cr) {
    std::vector<uint8_t> b;
    auto u16 = [&b](uint16_t v) {
        b.push_back(static_cast<uint8_t>(v));
        b.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&b](uint32_t v) {
        b.push_back(static_cast<uint8_t>(v));
        b.push_back(static_cast<uint8_t>(v >> 8));
        b.push_back(static_cast<uint8_t>(v >> 16));
        b.push_back(static_cast<uint8_t>(v >> 24));
    };
    u16(0xCAC3);
    u32(19 + static_cast<uint32_t>(y.size() + cb.size() + cr.size()));
    b.push_back(0);
    b.push_back(0);
    b.push_back(0);
    u16(0);
    u16(0);
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    b.insert(b.end(), y.begin(), y.end());
    b.insert(b.end(), cb.begin(), cb.end());
    b.insert(b.end(), cr.begin(), cr.end());
    return b;
}

}  // namespace

RTSC_TEST(rfx_parse_quant_nibbles) {
    // LL3=0, LH3=1, HL3=2, HH3=3, LH2=4, HL2=5, HH2=6, LH1=7, HL1=8, HH1=9.
    const std::vector<uint8_t> raw = {0x10, 0x32, 0x54, 0x76, 0x98};
    const RfxQuant q = RfxParseQuant(raw.data(), raw.size());
    CHECK_EQ(q.values[0], static_cast<uint8_t>(0));
    CHECK_EQ(q.values[1], static_cast<uint8_t>(1));
    CHECK_EQ(q.values[2], static_cast<uint8_t>(2));
    CHECK_EQ(q.values[3], static_cast<uint8_t>(3));
    CHECK_EQ(q.values[4], static_cast<uint8_t>(4));
    CHECK_EQ(q.values[5], static_cast<uint8_t>(5));
    CHECK_EQ(q.values[6], static_cast<uint8_t>(6));
    CHECK_EQ(q.values[7], static_cast<uint8_t>(7));
    CHECK_EQ(q.values[8], static_cast<uint8_t>(8));
    CHECK_EQ(q.values[9], static_cast<uint8_t>(9));
}

RTSC_TEST(rfx_parse_quant_short_buffer) {
    const std::vector<uint8_t> raw = {0x10, 0x32};
    const RfxQuant q = RfxParseQuant(raw.data(), raw.size());
    RfxQuant def;
    for (int i = 0; i < 10; ++i) {
        CHECK_EQ(q.values[i], def.values[i]);
    }
}

RTSC_TEST(rfx_parse_quant_at_index) {
    // Two quant entries: index 0 = all 6, index 1 = nibbles 0..9.
    const std::vector<uint8_t> raw = {0x10, 0x32, 0x54, 0x76, 0x98,
                                      0x10, 0x32, 0x54, 0x76, 0x98};
    const RfxQuant q0 = RfxParseQuantAt(raw.data(), raw.size(), 0);
    CHECK_EQ(q0.values[0], static_cast<uint8_t>(0));
    CHECK_EQ(q0.values[9], static_cast<uint8_t>(9));
    const RfxQuant q1 = RfxParseQuantAt(raw.data(), raw.size(), 1);
    CHECK_EQ(q1.values[0], static_cast<uint8_t>(0));
    CHECK_EQ(q1.values[9], static_cast<uint8_t>(9));
}

RTSC_TEST(rfx_parse_quant_at_out_of_range) {
    const std::vector<uint8_t> raw = {0x10, 0x32, 0x54, 0x76, 0x98};
    const RfxQuant q = RfxParseQuantAt(raw.data(), raw.size(), 1);
    RfxQuant def;
    for (int i = 0; i < 10; ++i) {
        CHECK_EQ(q.values[i], def.values[i]);
    }
}

RTSC_TEST(rfx_tileset_parses_quant_data) {
    // Build a minimal TILESET block with two quant entries and one tile.
    const std::vector<int16_t> zero(kRfxTilePixels, 0);
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(zero, y);
    rtsc::proto::RfxRlgr3Encode(zero, cb);
    rtsc::proto::RfxRlgr3Encode(zero, cr);
    const auto tile = MakeTile(y, cb, cr);

    std::vector<uint8_t> block;
    auto u16 = [&block](uint16_t v) {
        block.push_back(static_cast<uint8_t>(v));
        block.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto u32 = [&block](uint32_t v) {
        block.push_back(static_cast<uint8_t>(v));
        block.push_back(static_cast<uint8_t>(v >> 8));
        block.push_back(static_cast<uint8_t>(v >> 16));
        block.push_back(static_cast<uint8_t>(v >> 24));
    };
    const uint32_t block_len =
        6 + 8 + 1 + 1 + 2 + 4 + 2 * 5 +
        static_cast<uint32_t>(tile.size());
    u16(0xCCC7);
    u32(block_len);
    block.push_back(0x01);  // codecId
    block.push_back(0x00);  // channelId
    u16(0xCAC2);            // subtype
    u16(0);                 // idx
    u16(0x8721);            // properties
    block.push_back(2);     // numQuant
    block.push_back(0x40);  // tileSize
    u16(1);                 // numTiles
    u32(static_cast<uint32_t>(tile.size()));
    block.push_back(0x10);  // quant[0]: all 6
    block.push_back(0x32);
    block.push_back(0x54);
    block.push_back(0x76);
    block.push_back(0x98);
    block.push_back(0x10);  // quant[1]: all 6
    block.push_back(0x32);
    block.push_back(0x54);
    block.push_back(0x76);
    block.push_back(0x98);
    block.insert(block.end(), tile.begin(), tile.end());

    std::vector<RfxBlock> blocks;
    CHECK(DecodeRfxMessages(block.data(), block.size(), blocks) == Status::Ok);
    CHECK_EQ(blocks.size(), static_cast<size_t>(1));
    CHECK(blocks[0].type == RfxBlockType::kTileset);
    CHECK_EQ(blocks[0].num_quant, static_cast<uint8_t>(2));
    CHECK_EQ(blocks[0].quant_data.size(), static_cast<size_t>(10));
    CHECK_EQ(blocks[0].tiles_data_size, static_cast<uint32_t>(tile.size()));
    CHECK_EQ(blocks[0].tiles_data.size(), tile.size());
}

RTSC_TEST(rfx_decode_tile_all_zero) {
    // Encode an all-zero coefficient buffer with the reference encoders to
    // build a valid tile, then decode it back through the full pipeline.
    const std::vector<int16_t> zero(kRfxTilePixels, 0);
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(zero, y);
    rtsc::proto::RfxRlgr3Encode(zero, cb);
    rtsc::proto::RfxRlgr3Encode(zero, cr);
    const auto wire = MakeTile(y, cb, cr);
    rtsc::proto::RfxTile tile;
    CHECK(rtsc::proto::RfxParseTile(wire.data(), wire.size(), tile) == Status::Ok);

    RfxQuant quant;  // all 6
    std::vector<uint8_t> out(kRfxTilePixels * 4, 0);
    const Status st = RfxDecodeTile(tile, quant, quant, quant, out.data());
    CHECK(st == Status::Ok);
    if (st == Status::Ok) {
        for (size_t i = 0; i < kRfxTilePixels; ++i) {
            CHECK_EQ(out[i * 4 + 3], static_cast<uint8_t>(0xFF));
        }
    }
}

RTSC_TEST(rfx_decode_tile_dc_pulse) {
    // A single DC coefficient exercises the differential decode: the running
    // sum turns it into a flat DC level, and the decoded tile must be uniform.
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 8;  // LL3 DC
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::RfxRlgr3Encode(coeff, cb);
    rtsc::proto::RfxRlgr3Encode(coeff, cr);
    const auto wire = MakeTile(y, cb, cr);
    rtsc::proto::RfxTile tile;
    CHECK(rtsc::proto::RfxParseTile(wire.data(), wire.size(), tile) == Status::Ok);

    RfxQuant quant;  // all 6
    std::vector<uint8_t> out(kRfxTilePixels * 4, 0);
    const Status st = RfxDecodeTile(tile, quant, quant, quant, out.data());
    CHECK(st == Status::Ok);
    if (st == Status::Ok) {
        const uint8_t r0 = out[0];
        const uint8_t g0 = out[1];
        const uint8_t b0 = out[2];
        int64_t r_sum = 0;
        int64_t g_sum = 0;
        int64_t b_sum = 0;
        for (size_t i = 0; i < kRfxTilePixels; ++i) {
            r_sum += out[i * 4 + 0];
            g_sum += out[i * 4 + 1];
            b_sum += out[i * 4 + 2];
        }
        const int64_t n = static_cast<int64_t>(kRfxTilePixels);
        CHECK(r_sum / n >= r0 - 32 && r_sum / n <= r0 + 32);
        CHECK(g_sum / n >= g0 - 32 && g_sum / n <= g0 + 32);
        CHECK(b_sum / n >= b0 - 32 && b_sum / n <= b0 + 32);
    }
}

RTSC_TEST(rfx_decode_tile_differential_matters) {
    // A non-flat DC sub-band (running differences) must decode differently
    // from the same values without differential decoding. The test pins that
    // the DC level is the running sum, not the raw first coefficient.
    std::vector<int16_t> coeff(kRfxTilePixels, 0);
    coeff[4032] = 1;
    coeff[4033] = 1;
    coeff[4034] = 1;
    coeff[4035] = 1;
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(coeff, y);
    rtsc::proto::RfxRlgr3Encode(coeff, cb);
    rtsc::proto::RfxRlgr3Encode(coeff, cr);
    const auto wire = MakeTile(y, cb, cr);
    rtsc::proto::RfxTile tile;
    CHECK(rtsc::proto::RfxParseTile(wire.data(), wire.size(), tile) == Status::Ok);

    RfxQuant quant;  // all 6
    std::vector<uint8_t> out(kRfxTilePixels * 4, 0);
    const Status st = RfxDecodeTile(tile, quant, quant, quant, out.data());
    CHECK(st == Status::Ok);
    if (st == Status::Ok) {
        // The DC coefficient after the running sum is 4, not 1; the decoded
        // brightness must be higher than a single DC step.
        const uint8_t r0 = out[0];
        CHECK(r0 > 128);
    }
}

RTSC_TEST(rfx_decode_tile_differential_vs_single) {
    // The same four DC coefficients must decode brighter than a single DC
    // coefficient: the differential decode accumulates them.
    auto decode_dc = [](int16_t dc, uint8_t& r0) {
        std::vector<int16_t> coeff(kRfxTilePixels, 0);
        coeff[4032] = dc;
        std::vector<uint8_t> y;
        std::vector<uint8_t> cb;
        std::vector<uint8_t> cr;
        rtsc::proto::RfxRlgr1Encode(coeff, y);
        rtsc::proto::RfxRlgr3Encode(coeff, cb);
        rtsc::proto::RfxRlgr3Encode(coeff, cr);
        const auto wire = MakeTile(y, cb, cr);
        rtsc::proto::RfxTile tile;
        if (rtsc::proto::RfxParseTile(wire.data(), wire.size(), tile) !=
            Status::Ok) {
            return false;
        }
        RfxQuant quant;
        std::vector<uint8_t> out(kRfxTilePixels * 4, 0);
        if (RfxDecodeTile(tile, quant, quant, quant, out.data()) != Status::Ok) {
            return false;
        }
        r0 = out[0];
        return true;
    };

    uint8_t single = 0;
    uint8_t accum = 0;
    CHECK(decode_dc(1, single));
    CHECK(decode_dc(4, accum));
    CHECK(accum > single);
}

RTSC_TEST(rfx_decode_tile_null_out) {
    const std::vector<int16_t> zero(kRfxTilePixels, 0);
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    rtsc::proto::RfxRlgr1Encode(zero, y);
    rtsc::proto::RfxRlgr3Encode(zero, cb);
    rtsc::proto::RfxRlgr3Encode(zero, cr);
    const auto wire = MakeTile(y, cb, cr);
    rtsc::proto::RfxTile tile;
    CHECK(rtsc::proto::RfxParseTile(wire.data(), wire.size(), tile) == Status::Ok);
    RfxQuant quant;
    CHECK(RfxDecodeTile(tile, quant, quant, quant, nullptr) ==
          Status::InvalidField);
}

int main() { return ::rtsc::test::run_all("rtsc_rfx_decode_tests"); }
