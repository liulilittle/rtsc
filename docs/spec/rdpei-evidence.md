# RDPEAI 音频输入重定向证据（docs/spec/rdpei-evidence.md）

> 状态：取证 + 设计定案（批798）。生成于 2026-11-25。
> 目标：让服务器能把**客户端的麦克风**采集为宿主侧可录音的数据流，即"在远程会话中使用本地音频设备"。

## 1. 第一性原理起点

- **方向**：音频输出重定向（rdpsnd，批797 已做）是**服务器→客户端**；本特性是**客户端→服务器**，协议栈不同（rdpdr 设备宣告 + drdynvc 动态通道 "AUDIO_INPUT" + [MS-RDPEAI] SNDIN_* PDU），不可复用。
- **不可再分约束**：
  1. 客户端必须显式宣告音频输入设备，宿主才会打开通道；未宣告=不存在该设备。
  2. RDPEAI 只跑在 drdynvc 之上，drdynvc 未建则无载体。
  3. 格式必须双向协商出**交集**（客户端回送的列表必须是服务器列表的子集），否则索引无效。
  4. 隐私默认关门：客户端共享麦克风同 `--allow-input` 级授权。

## 2. 权威依据

| 项 | 结论 | 来源 |
|---|---|---|
| 传输承载 | 动态虚拟通道，名称 `AUDIO_INPUT`（客户端侧 Listener） | [MS-RDPEAI] 2.1 |
| SNDIN_PDU MessageId | VERSION=0x01 / FORMATS=0x02 / OPEN=0x03 / OPEN_REPLY=0x04 / DATA_INCOMING=0x05 / DATA=0x06 / FORMATCHANGE=0x07 | [MS-RDPEAI] 2.2.1 |
| Version PDU | header(1) + Version(4, LE)；取值 {1,2}；1B 头 + 4B 版本 | [MS-RDPEAI] 2.2.2.1 |
| Sound Formats PDU | header + NumFormats(4) + cbSizeFormatsPacket(4) + AUDIO_FORMAT[NumFormats]（每项 16B，[MS-RDPEA] 2.2.2.1.1）；服务端→客户端时 cbSize 任意且须忽略；客户端→服务端时必须为"整包减 ExtraData" | [MS-RDPEAI] 2.2.2.2 |
| Open PDU | header + FramesPerPacket(4) + initialFormat(4) + WAVEFORMATEX(wFormatTag..cbSize) + ExtraFormatData | [MS-RDPEAI] 2.2.2.3 |
| 客户端格式列表语义 | 必须为服务端列表的**子集**；索引 I 指该列表第 I 项 | [MS-RDPEAI] 3.2.5.1.5 |
| 设备类型常量 | rdpdr 侧音频输入 DTYP；本项目既有的 DeviceType 枚举缺此项 | 项目代码 `include/rtsc/channel/rdpdr_client.h:56` |

[BASH:websearch "[MS-RDPEAI] audio input device DTYP_AUDIO rdpdr"] 命中 [MS-RDPEAI] PDF v20240423 rev17 与 learn.microsoft.com 概览页（检索于 2026-11-25）。
FreeRDP 实现 `channels/audin/server/audin.c` 使用同名 MessageId 枚举（第三方交叉印证，非权威）。

## 3. 现有代码事实（READ 证据）

| 事实 | 证据 |
|---|---|
| 客户端 DeviceType 只有 drive/serial/printer | `include/rtsc/channel/rdpdr_client.h:56` |
| proto RdpdrDeviceType 只有 serial/parallel/print/fs/smartcard，**缺音频输入** | `include/rtsc/proto/rdpdr.h:46-52` |
| 能力类型枚举只有 general/printer/port/drive/smartcard | `include/rtsc/proto/rdpdr.h:111-116` |
| 设备宣告按 type 选择 DTYP，缺音频分支 | `src/channel/rdpdr_client.cpp:1999-2003` |
| 能力集数量按 serial/printer/scard 计数 | `src/channel/rdpdr_client.cpp:1926-1931` |
| drdynvc 已有 server 与 client 两侧 handler（承载已具备） | `include/rtsc/channel/drdynvc_server.h`、`tests/test_drdynvc.cpp` |

## 4. 设计定案（本批切片）

### 4.1 范围切分
- **批798（本批）**：rdpdr 音频输入设备**宣告** + RDPEAI **proto 编解码**（Version/Formats/Open/OpenReply/DataIncoming/Data/FormatChange 全部 PDU 的 encode+parse，含格式子集校验、索引边界、长度一致性）。这是可单测、可变异的最小完整内核。
- **后续批次**：drdynvc "AUDIO_INPUT" 通道接线 + 客户端 WASAPI 采集设备 + 服务端录音汇（IOCTL 语义、Open 失败 HRESULT、格式切换），另立 plan 条目。

### 4.2 新增 proto（`include/rtsc/proto/rdpei.h` + `src/proto/rdpei.cpp`）
- `enum class SndinMsg : uint8_t { kVersion=1, kFormats=2, kOpen=3, kOpenReply=4, kDataIncoming=5, kData=6, kFormatChange=7 }`
- `struct SndinVersion { uint32_t version; }` — encode/parse（拒绝 version∉{1,2}）
- `struct SndinAudioFormat` 复用 [MS-RDPEA] AUDIO_FORMAT 16B 布局（wFormatTag/nChannels/nSamplesPerSec/nAvgBytesPerSec/nBlockAlign/wBitsPerSample/cbSize+扩展）
- `struct SndinFormats { uint32_t num_formats; std::vector<SndinAudioFormat> formats; }`
  - encode（客户端方向）：cbSizeFormatsPacket = 全包减 ExtraData
  - parse：拒绝 NumFormats 与实际长度不一致（fail-closed）
  - `IsSubsetOf(server_list)` 纯函数（服务端列表比较）
- `struct SndinOpen { uint32_t frames_per_packet; uint32_t initial_format; SndinAudioFormat capture_format; }`
- `struct SndinOpenReply { uint32_t result_hresult; }`
- `struct SndinDataIncoming {}`、`struct SndinData { std::vector<uint8_t> pcm; }`
- `struct SndinFormatChange { uint32_t new_format; }`

### 4.3 rdpdr 设备面
- `DeviceType` 增 `kAudioInput = 3`（客户端枚举层，与既有 0/1/2 不冲突）
- proto `RdpdrDeviceType` 增 `kRdpdrDtypAudioInput = 0x00000010`
- `BuildDeviceListAnnounce()`：音频输入分支 DTYP=0x10，DeviceData 长度 0，PreferredDosName 取设备名
- 能力集：**本批不新增 capability set**（避免无对应实现却宣告能力）；仅设备宣告，使宿主可见并可请求 RDPEAI。

## 5. TDD 计划

| # | 用例 | 期望 | 变异 |
|---|---|---|---|
| R1 | version round-trip + 拒绝未知版本 | 1/2 通过，3 拒绝 | 删版本白名单 → 红 |
| R2 | formats round-trip；NumFormats 与长度不符被拒 | 一致 | 去掉长度校验 → 红 |
| R3 | cbSizeFormatsPacket（客户端方向）= 全包减 ExtraData | 精确值 | 写 0 → 红 |
| R4 | IsSubsetOf 子集判定 | 真子集 true，含外部格式 false | 改全等比较 → 红 |
| R5 | open/openreply/data/formatchange round-trip | 逐字段相等 | 逐字节比对 |
| R6 | rdpdr 设备宣告含 DTYP=0x10 的音频输入设备 | 解析回 type==kAudioInput | 删分支 → 红 |

## 6. 验收口径

- C0 双配置零错零警；单套件 <30s；影响面 ctest（rdpdr/rdpdr_server/rdpsnd/audio_source/server_diag_format）+ 全量收尾。
- 未验证：真实宿主对 AUDIO_INPUT 通道的请求（需 Windows 客户端/宿主的 RDPEAI 对端）、麦克风采集真实数据通路。
