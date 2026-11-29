# RDPEAI 客户端通道处理器设计（docs/spec/rdpei-channel-design.md）

> 状态：设计定案（批799）。承接 `rdpei-evidence.md` §4.1 的"后续批次"。
> 目标：让客户端在宿主请求时打开 drdynvc "AUDIO_INPUT" 通道，完成 [MS-RDPEAI]
> 初始化/数据/格式切换序列，并把采集到的 PCM 交给消费方（先为测试假源与空实现）。

## 1. 第一性原理起点

- **方向**：服务器是发起方（Version/Formats/Open），客户端是应答与数据源（Version/Formats/OpenReply/DataIncoming+Data）。客户端不得主动开流：未收到 Open 前发送 Data 违反 3.2.5.1 顺序。
- **不可再分约束**：
  1. 通道必须等 drdynvc caps 完成才能创建（`DrdynvcClient::ready()`），否则 CREATE 会被服务端拒。
  2. 客户端格式列表必须是服务端列表的子集（批798 `IsSubsetOf` 已实现），且 `cbSizeFormatsPacket` 必须按客户端方向计算（批798 encode 已保证）。
  3. Open.initialFormat 是**客户端列表**索引，越界即畸形，必须拒绝回失败 HRESULT。
  4. 无可用采集设备时必须回失败 HRESULT 并保持静默，不得编造数据。
  5. 关闭/断连必须幂等释放：停止采集、丢弃未完成块。

## 2. 组件

```
RdpeiClient : public IDrdynvcListener
  DrdynvcClient* transport      (借入,须长寿)
  IAudioCaptureDevice* device   (借入;nullptr=无设备→Open 回失败)
  IDataSink* sink               (借入;接收 PCM,可 nullptr=计数丢弃)
```

- 通道名常量 `kRdpeiChannelName = "AUDIO_INPUT"`（[MS-RDPEAI] 2.1）。
- 状态机：`kIdle → kAwaitChannelCreated → kReady(可收 Version/Formats/Open) → kStreaming`。
  - 收到 Version：记录版本，回 Version（版本取 min(对端, 本地支持=2)）。
  - 收到 Formats：用批798 `parse(..., validate_cb_size=false)` 解析服务端列表；发送**本地能力子集**（无设备则发空列表——服务端将永不 Open）；回复 Formats。
  - 收到 Open：校验 initialFormat < 本地列表长度；启动采集；回 OpenReply(S_OK/HRESULT 失败)。
  - 收到 FormatChange(v2)：切换当前格式并重置采集。
  - 采样泵：按 `FramesPerPacket × frame_bytes` 组帧后先发 DataIncoming 再发 Data。
  - 关闭：`OnChannelClosed`/`Reset` 停止采集。

## 3. 接口

```cpp
class IAudioCaptureDevice {          // 平台无关采集设备(与 AudioCaptureSource 区分:后者是服务器侧系统混音)
  virtual bool Open(const SndinAudioFormat& fmt) = 0;
  virtual void Close() = 0;
  virtual bool Read(std::vector<uint8_t>& pcm) = 0;  // 返回不足一帧的数据即阻塞/返回 false
  virtual bool ok() const = 0;
};
class IDataSink { virtual void OnAudio(const std::vector<uint8_t>& pcm, const PcmInfo&) = 0; };
```

## 4. TDD 计划（先红后绿）

| # | 用例 | 期望 | 变异 |
|---|---|---|---|
| R1 | 通道创建名/时机 | Start 后 CreateChannel("AUDIO_INPUT") 且仅在 ready 后 | 改通道名 → 红 |
| R2 | Version 往返 | 收到 v1/v2 均回 Version，且回值 ∈{1,2} | 回固定 2 而端只支持 1 → 红 |
| R3 | Formats 子集 | 回的列表 ⊆ 服务端列表且带正确 cbSize | 直接回全量本地能力（含服务端没有的）→ 红 |
| R4 | Open 成功路径 | initialFormat 合法→OpenReply S_OK→开始发 Data | 删 S_OK → 红 |
| R5 | Open 越界 | initialFormat≥len→OpenReply 失败 HRESULT，不发 Data | 接受越界 → 红 |
| R6 | Open 无设备 | device==nullptr→失败 HRESULT，不崩溃 | 假成功 → 红 |
| R7 | 数据时序 | Data 前必有 DataIncoming；长度为 FramesPerPacket×frame | 去 DataIncoming → 红 |
| R8 | FormatChange | v2 下切换后后续 Data 用新格式帧长 | 忽略 → 红 |
| R9 | 关闭幂等 | Close 两次安全且停止采集 | 双Close 崩溃 → 红 |
| R10 | 诊断行 | `rdpei: ...` 含全部车道 | 删字段 → 红 |

## 5. 验收口径

- C0 双配置零错零警；单套件 <30s；影响面 ctest（rdpei/rdpdr/audio_source/diag_format/server_rdpsnd_e2e）+ 全量收尾。
- 未验证：真实 Windows 服务端发起 AUDIO_INPUT（需宿主 RDPEAI 对端）；真实麦克风设备（Win32 采集后端后续批次）。
