# 设计文档：RDPGFX AVC/H.264 解码器（AVC420/AVC444/AVC444v2）

## 1. 意图与为什么

RTSC 是从 mstsc.exe / mstscax.dll 逆向重写的 RDP 客户端。RDPGFX 动态虚拟通道（`Microsoft::Windows::RDS::Graphics`）在能力交换后会通告 `RDPGFX_CAPS_ADVERTISE_PDU`，服务器随后可发 `WIRE_TO_SURFACE_PDU_2`，其 `codecId` 可取 `kAvc420 (0x000B)`、`kAvc444 (0x000E)`、`kAvc444v2 (0x000F)`，即 H.264/AVC 编码的图形流。

当前 `GraphicsPipeline::ApplyRdpGfxWireToSurface`（`src/client/graphics.cpp:1069-1074`）明确只解码 `kCaprogressive`，其余 AVC codec id 直接丢弃并返回 0。服务器若只发 AVC 流，客户端将渲染黑屏。本阶段目标：实现一个面向 RDPGFX 场景的 H.264/AVC 解码器，接入三个 AVC codec id，使 RDPGFX 图形通道在 AVC 模式下可正常渲染。

用户指示：代码库现为轻量纯 C++、零外部依赖；新功能按“照抄微软 MSTSC 做法”原则，即纯 C++ 自行实现 H.264 解码器，参考 [MS-RDPEGFX] 与 [MS-RDPRFX] 规范以及 Ghidra 对 mstscax.dll 的取证；允许新增外部依赖但本阶段不引入（纯 C++ 实现）。

## 2. 目标、非目标、反目标

### 目标
- 在 `rtsc_proto` 库中新增 `src/proto/h264.*` 与 `include/rtsc/proto/h264.h`，实现面向 RDPGFX 的 H.264/AVC 解码器。
- 支持 AVC420 (0x000B)、AVC444 (0x000E)、AVC444v2 (0x000F) 三个 codec id；`ApplyRdpGfxWireToSurface` 对 AVC PDU 解码并 blit 到 surface。
- 仅解码 RDPGFX 实际使用的子集（见下文“约束”）；每帧输出 RGBA8888 像素供 `ui::Surface::Blit`。
- 按项目 TDD 规范（第16条）：先写测试、观察失败（红证）、最小实现、变异测试全红、恢复后全绿、C0 零错误零警告、影响面 ctest 全绿。

### 非目标
- 不实现完整 H.264 标准所有 profile/level；不支持 inter（P/B 帧）预测、不支持 CABAC（若 mstsc 在 RDPGFX 中不用）、不支持多 slice 重叠、不支持符合 NAL 单元以外的容器封装（AVCC/MP4/FLV）。
- 不修改 `rtsc_rdpgfx_tests` 以外的已有测试；不改动 `rfx_progressive`（RemoteFX 非 AVC 流）已有逻辑。
- 不做真实服务端交互验证（需用户单独提供 RDP 服务器凭据，属批 B，并行但独立）。

### 反目标（即使技术可行也不做）
- 引入 FFmpeg/libavcodec、OpenH264 或任意外部 C/C++ 依赖（用户选择纯 C++ 自行实现）。
- 在 `rtsc_client`、`rtsc_ui`、`rtsc_render` 内写 H.264 相关逻辑；解码器保持在 `rtsc_proto`，与现有 `rfx.cpp`/`rfx_tile.cpp`/`rfx_progressive.cpp` 层级一致。
- 支持 RTP/RTSP 传输 H.264；只消费 RDPGFX `WIRE_TO_SURFACE_PDU_2.bitmapData` 原始字节。

## 3. 约束

1. **零外部依赖**：`rtsc_proto` 仅链 `rtsc_crypto`（`CMakeLists.txt:68`），MSVC `/W4 /WX`，C++20，Windows 优先。
2. **与现有 RDPGFX 管线分层一致**：解码器只负责 NAL 层 → 帧级重建；`GraphicsPipeline` 负责把重建帧按 `destRect` blit 到 surface（复用 `ApplyRdpGfxWireToSurface` 的 AVC 分支）。
3. **按 [MS-RDPEGFX] 2.2.1.4 pixelFormat**：只允许 `0x20 XRGB` / `0x21 ARGB`，非法值前置拒绝（现有 `graphics.cpp:486-489` 已实现）。
4. **按 [MS-RDPEGFX] 2.2.2.1 / 2.2.2.2**：`WIRE_TO_SURFACE_PDU_2` 的 `bitmapData` 为 AVC 访问单元序列（RAW NAL，无 AVCC 长度前缀，与 mstsc 一致）；`codecContextId` 用于多编码器上下文隔离（同一 PDU 流内保持状态）。
5. **RDPGFX 场景子集**：mstsc 在 RDPGFX AVC 通道中通常只用 Intra（I 帧）、4:2:0/4:4:4 彩色格式、单 slice、CAVLC 熵编码、Baseline/Main profile。设计以此为默认，遇标准外字节则返回 `Status::InvalidField` 并丢弃该 PDU，不崩溃。
6. **变异测试门禁**：每条关键判定（NAL 类型判别、SPS/PPS 解析、CAVLC 系数、反量化、IDCT、帧间差分）都必须被至少一条单元测试覆盖，且变异后必须全红。

## 4. 已考虑的实现方案（并已被用户裁定）

| 方案 | 内容 | 优点 | 代价 | 结果 |
|------|------|------|------|------|
| 1 | 纯 C++ 自行实现 Baseline/Main 解码器（照抄 mstsc） | 零新增依赖，与现有 `rtsc_proto` 风格一致，可完全受控 | 工作量大（NAL、熵、反量化、IDCT、预测、去块、YUV→RGB） | **用户已选中（本方案）** |
| 2 | 引入 OpenH264（Cisco，纯 C，MIT） | 成熟轻量，Baseline/Constrained Baseline/Main | 新增外部 C 依赖，CMake 需查找/编译 | 用户允许外部依赖但选方案 1，暂不采用 |
| 3 | 引入 FFmpeg/libavcodec | 最成熟，全 profile | 依赖最重，与既有工程风格冲突最大 | 用户允许外部依赖但选方案 1，暂不采用 |

结论：采用方案 1，纯 C++ 自行实现。若后续发现 mstsc 实际使用 CABAC/inter，视为新需求重新开设任务，不在此设计内强行支持。

## 5. 如何构建（ builder 可据此规划）

### 5.1 新增文件
- `include/rtsc/proto/h264.h`：公共 API（`H264Decoder` 类、`DecodeH264Frame`、`H264Sps`/`H264Pps`、`H264SliceHeader`、`H264Frame`）。
- `src/proto/h264.cpp`：实现（NAL 分割、SPS/PPS 解析、CAVLC、反量化、IDCT/IDWT、Intra 4x4/16x16 预测、去块滤波简化版、YUV420/444 → RGBA）。
- `src/proto/h264_nal.cpp/.h`（可选，若 NAL 逻辑较多则拆分）。
- `tests/test_h264.cpp`：单元测试（SPS/PPS 解析、NAL 类型判别、CAVLC 系数、小 I 帧重建、RGBA 输出、畸形 NAL 拒绝）。
- `CMakeLists.txt`：把 `src/proto/h264.cpp` 加入 `rtsc_proto` 库列表（与 `rfx.cpp` 同位置），把 `tests/test_h264.cpp` 加入 `rtsc_h264_tests` 目标并 `add_test`。

### 5.2 接入点（最小改动）
- `src/client/graphics.cpp:1069-1074` `ApplyRdpGfxWireToSurface(const RdpGfxWireToSurface2&)`：把 `codec_id == kCaprogressive` 的早期返回改为 `switch`：`kCaprogressive` 走现有 progressive 路径；`kAvc420/kAvc444/kAvc444v2` 走新增 `ApplyH264WireToSurface`；其余返回 0。
- `include/rtsc/client/graphics.h`：新增 `int ApplyRdpGfxWireToSurface2AVC(...)` 或在现有 `ApplyRdpGfxWireToSurface(const RdpGfxWireToSurface2&)` 内部分支，保持签名不变（更小改动）。
- `GraphicsPipeline` 持 `std::map<uint32_t, H264Decoder> avc_decoders_`，按 `codecContextId` 保留跨 PDU 解码器状态（参考 `progressive_tiles_` 模式，`graphics.h:342-351`）。

### 5.3 解码器架构（纯 C++）
1. **NAL 分割**：按 `0x00000001` start code 或字节对齐 NAL 分割；每个 NAL 取 `nal_unit_type`（低 5 位）。只处理类型 1（非 IDR 切片）、5（IDR 切片）、7（SPS）、8（PPS）；其余忽略。
2. **SPS/PPS 解析**：Exp-Golomb 解码 `profile_idc`、`constraint_flags`、`level_idc`、`seq_parameter_set_id`、`chroma_format_idc`（决定 420/444）、`log2_max_frame_num`、`pic_order_cnt_type`、`num_ref_frames`、`gaps_in_frame_num_value_allowed_flag`、`pic_width_in_mbs_minus1`、`pic_height_in_map_units_minus1`、`frame_mbs_only_flag`、`direct_8x8_inference_flag`、`frame_cropping_flag`、`vui_parameters_present_flag` 等；PPS 解析 `pic_parameter_set_id`、`seq_parameter_set_id`、`entropy_coding_mode_flag`（0=CAVLC，1=CABAC——若为 1 则返回 InvalidField，本阶段不支持 CABAC）、`bottom_field_pic_order_in_frame_present_flag`、`num_slice_groups`、`num_ref_idx_l0_default_active_minus1`、`weighted_pred_flag`、`deblocking_filter_control_present_flag`、`redundant_pic_cnt_present_flag` 等。
3. **Slice header**：解析 `first_mb_in_slice`、`slice_type`（只接受 2/7=P、7=I、2/7 对应；简化只处理 I/P，P 暂按 I 处理或返回 InvalidField，按 mstsc 实际行为）、`pic_parameter_set_id`、`frame_num`、`field_pic_flag`、`idr_pic_id`、`pic_order_cnt_lsb`、`delta_pic_order_cnt_bottom`、`delta_pic_order_cnt[0/1]`、`redundant_pic_cnt`、`dec_ref_pic_marking`、`cabac_init_idc`、`slice_qp_delta`、`disable_deblocking_filter_idc`、`slice_alpha_c0_offset_div2`、`slice_beta_offset_div2`。
4. **宏块/熵**：CAVLC 解码 `mb_type`、`coded_block_pattern`、`coeff_token`（total_zeros + trailing_ones）、`level`、`run`；解出各块量化系数。
5. **反量化**：`coeff_level = coeff_level * dequant_coeff / (1 << (6 - QP%6))`，按 [MS-RDPRFX] 2.2.2.3.2 的量化表顺序（与 RemoteFX 共用 `RfxDequantize`，`src/proto/rfx_quant.cpp`）。
6. **反变换**：4x4 IDCT（或 H.264 4x4 逆变换）+ Intra 4x4/16x16 预测（重建残差 + 预测 = 样本）。
7. **去块滤波**：按 `disable_deblocking_filter_idc` 决定是否做简化版去块（RDPGFX 场景可先不做，标记为“未实现，视 mstsc 取证而定”）。
8. **YUV → RGB**：420 做 4:2:0 上采样；444 直接用；输出 RGBA8888（ARGB/XRGB 按 pixelFormat，`graphics.cpp:486-489` 已校验）。
9. **帧缓存**：保留最近一帧用于 P 帧预测（本阶段 P 帧先返回 InvalidField，仅 I 帧/IDR 解码）。

### 5.4 与现有 RemoteFX 代码的复用
- `RfxDequantize`、`RfxDwtDecode`、`RfxYcbcrToRgba`（`src/proto/rfx_quant.cpp`、`src/proto/rfx_tile.cpp`）可复用于量化/反量化/YCbCr 转换；H.264 用 4x4 块而非 RemoteFX 的 64x64 DWT，变换部分自行实现。
- `RfxRlgr1Decode` 与 H.264 CAVLC 不同，不复用。

### 5.5 验收与变异
- 单元测试：`tests/test_h264.cpp`（目标 ≥ 15 用例），覆盖 SPS/PPS 解析、NAL 类型判别、CAVLC、小 I 帧端到端、RGBA 输出、畸形/截断 NAL 拒绝、CABAC 拒绝、P 帧拒绝（本阶段）。
- 变异测试（第16条）：对每条关键判定做变异（如 `nal_unit_type` 掩码、`slice_type == I`、`entropy_coding_mode_flag == 0`、`frame_mbs_only_flag == 1`），必须全红；恢复后全绿；变异体未被测试覆盖的不得留存。
- C0：Debug/Release 各 0 error 0 warning（`/W4 /WX`）。
- 影响面 ctest：`rtsc_h264_tests` + `rtsc_graphics_tests` + `rtsc_rdpgfx_tests` 全绿（两配置）。
- 四文件 W8：`process.md`/`plan.md`/`memory.md`/`discover.md` 追加本阶段条目并回读校验。

## 6. 留给 builder 的事项（本设计不决定）
- 具体 Exp-Golomb/CAVLC 的位操作细节（builder 按 H.264 标准 ITU-T H.264 7.3/9.1 实现）。
- Intra 4x4/16x16 预测模式表（8x8 模式、16x16 模式）的查表实现。
- 简化版去块滤波是否做（mstsc 取证后决定）。
- P 帧/帧间预测是否在本阶段后续追加（当前返回 InvalidField）。
- `codecContextId` 对应多解码器实例时的上限与清理策略。

---

**以上是设计文档初稿。** 按 brainstorming HARD-GATE，在用户批准此设计前，不写任何产品代码（`h264.cpp`/`h264.h`/`tests/test_h264.cpp`/`CMakeLists.txt`/`graphics.cpp` 的改动均不得先行）。请审阅设计：意图、约束、方案选择、架构、验收门禁是否符合你预期？有需要改动的地方？批准后我再进入 TDD 实现。
