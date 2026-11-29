// RemoteFX tile parsing + LL3 differential decode ([MS-RDPRFX] 2.2.2.3.4.1).

#include "rtsc/proto/rfx.h"

#include <cstdint>
#include <vector>

#include "test_framework.h"
#include "test_main.h"

using rtsc::proto::kRfxTilePixels;
using rtsc::proto::RfxDifferentialDecode;
using rtsc::proto::RfxParseTile;
using rtsc::proto::RfxTile;
using rtsc::proto::Status;

namespace {

std::vector<uint8_t> MakeTile(uint16_t x_idx, uint16_t y_idx,
                              const std::vector<uint8_t>& y,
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
    u16(0xCAC3);  // CBT_TILE
    u32(19 + static_cast<uint32_t>(y.size() + cb.size() + cr.size()));
    b.push_back(0);  // quantIdxY
    b.push_back(1);  // quantIdxCb
    b.push_back(2);  // quantIdxCr
    u16(x_idx);
    u16(y_idx);
    u16(static_cast<uint16_t>(y.size()));
    u16(static_cast<uint16_t>(cb.size()));
    u16(static_cast<uint16_t>(cr.size()));
    b.insert(b.end(), y.begin(), y.end());
    b.insert(b.end(), cb.begin(), cb.end());
    b.insert(b.end(), cr.begin(), cr.end());
    return b;
}

}  // namespace

RTSC_TEST(rfx_tile_parse_basic) {
    const auto wire = MakeTile(3, 5, {0x01, 0x02}, {0x03}, {0x04, 0x05, 0x06});
    RfxTile tile;
    CHECK(RfxParseTile(wire.data(), wire.size(), tile) == Status::Ok);
    CHECK_EQ(tile.quant_idx_y, static_cast<uint8_t>(0));
    CHECK_EQ(tile.quant_idx_cb, static_cast<uint8_t>(1));
    CHECK_EQ(tile.quant_idx_cr, static_cast<uint8_t>(2));
    CHECK_EQ(tile.x_idx, static_cast<uint16_t>(3));
    CHECK_EQ(tile.y_idx, static_cast<uint16_t>(5));
    CHECK_EQ(tile.y_data.size(), static_cast<size_t>(2));
    CHECK_EQ(tile.cb_data.size(), static_cast<size_t>(1));
    CHECK_EQ(tile.cr_data.size(), static_cast<size_t>(3));
    CHECK_EQ(tile.y_data[0], static_cast<uint8_t>(0x01));
    CHECK_EQ(tile.y_data[1], static_cast<uint8_t>(0x02));
    CHECK_EQ(tile.cb_data[0], static_cast<uint8_t>(0x03));
    CHECK_EQ(tile.cr_data[0], static_cast<uint8_t>(0x04));
    CHECK_EQ(tile.cr_data[2], static_cast<uint8_t>(0x06));
}

RTSC_TEST(rfx_tile_parse_empty_components) {
    const auto wire = MakeTile(0, 0, {}, {}, {});
    RfxTile tile;
    CHECK(RfxParseTile(wire.data(), wire.size(), tile) == Status::Ok);
    CHECK_EQ(tile.x_idx, static_cast<uint16_t>(0));
    CHECK_EQ(tile.y_data.size(), static_cast<size_t>(0));
}

RTSC_TEST(rfx_tile_parse_wrong_block_type) {
    auto wire = MakeTile(0, 0, {1}, {}, {});
    wire[0] = 0x00;  // not CBT_TILE
    RfxTile tile;
    CHECK(RfxParseTile(wire.data(), wire.size(), tile) == Status::InvalidField);
}

RTSC_TEST(rfx_tile_parse_truncated_need_more_data) {
    const std::vector<uint8_t> wire = {0xC3, 0xCA};
    RfxTile tile;
    CHECK(RfxParseTile(wire.data(), wire.size(), tile) == Status::NeedMoreData);
}

RTSC_TEST(rfx_tile_parse_declared_length_exceeds_buffer) {
    auto wire = MakeTile(0, 0, {1, 2, 3}, {}, {});
    wire[2] = 0xFF;  // blockLen claims 255 bytes
    wire[3] = 0x00;
    wire[4] = 0x00;
    wire[5] = 0x00;
    RfxTile tile;
    CHECK(RfxParseTile(wire.data(), wire.size(), tile) == Status::NeedMoreData);
}

RTSC_TEST(rfx_tile_parse_component_lengths_exceed_block) {
    auto wire = MakeTile(0, 0, {1, 2, 3}, {}, {});
    // YLen claims 10 bytes but only 3 follow.
    wire[13] = 0x0A;
    wire[14] = 0x00;
    RfxTile tile;
    CHECK(RfxParseTile(wire.data(), wire.size(), tile) == Status::InvalidField);
}

RTSC_TEST(rfx_differential_decode_running_sum) {
    std::vector<int16_t> dc = {1, 2, 3, -1};
    RfxDifferentialDecode(dc.data(), dc.size());
    CHECK_EQ(dc[0], static_cast<int16_t>(1));
    CHECK_EQ(dc[1], static_cast<int16_t>(3));
    CHECK_EQ(dc[2], static_cast<int16_t>(6));
    CHECK_EQ(dc[3], static_cast<int16_t>(5));
}

RTSC_TEST(rfx_differential_decode_null_is_noop) {
    RfxDifferentialDecode(nullptr, 0);
}

int main() { return ::rtsc::test::run_all("rtsc_rfx_tile_tests"); }
