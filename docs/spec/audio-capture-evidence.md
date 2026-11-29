# 服务器侧音频采集后端（WASAPI loopback）证据（docs/spec/audio-capture-evidence.md）

> 状态：取证 + 设计定案（实现前门）。生成于批797（2026-11-25）。
> 目标：把 `AudioCaptureSource` seam 上"未来的 WASAPI loopback 后端"变成可用实现，
> 使自建 RDP 服务器能像 mstsc 的"在此计算机上播放"一样，把宿主正在播放的系统声音送向客户端。

## 1. 第一性原理起点

- **语义**：服务器把**宿主系统正在渲染的声音**推给远程客户端（等价 mstsc "在本地计算机上播放"）。
  麦克风输入重定向是**反方向**（客户端采集→服务器播放），不在本批次范围（见 §7）。
- **不可再分约束**：
  1. rdpsnd 只允许服务器推 Wave2、客户端回 Confirm（无拉取）→ 采集必须在服务器本机完成，方向唯一。
  2. 端点格式由音频引擎的 mix format 决定（共享模式）→ 服务器广告格式必须取自真实采集流，不能凭空声明。
  3. 采集失败必须 fail-closed：通道静默（不发 SNDC_FORMATS），不得发送自相矛盾的格式（沿用 `RdpsndServer::Start()` 既有契约）。
  4. 隐私默认关门：采集宿主声音是敏感授权，默认 `off`，必须显式 opt-in。

## 2. 规范与权威依据

| 项 | 结论 | 来源 |
|---|---|---|
| loopback 打开方式 | 取渲染端点的 IMMDevice，以 `AUDCLNT_SHAREMODE_SHARED` + `AUDCLNT_STREAMFLAGS_LOOPBACK(0x00020000)` 初始化采集流 | [MS-Learn] Loopback Recording |
| 适用限制 | loopback 仅对共享模式流有效；独占模式禁止；只对渲染设备 | [MS-Learn] AUDCLNT_STREAMFLAGS_XXX |
| 取包 API | `IAudioClient::GetService(IID_IAudioCaptureClient)` → `GetBuffer`/`ReleaseBuffer` 成对，且必须同线程 | [MS-Learn] IAudioCaptureClient |
| GetBuffer 返回码 | S_OK；`AUDCLNT_S_BUFFER_EMPTY`（无数据）；`AUDCLNT_E_DEVICE_INVALIDATED`（设备失效）；`AUDCLNT_E_OUT_OF_ORDER`（上一次未 Release）；`AUDCLNT_E_SERVICE_NOT_RUNNING` | [MS-Learn] GetBuffer |
| 帧大小 | `nBlockAlign = 声道数 × 每样本字节数`（16-bit 立体声 = 4 字节） | [MS-Learn] IAudioCaptureClient Remarks |
| 释放约束 | 每次 GetBuffer 后必须 ReleaseBuffer（帧数为 0 时可省）；数据在下次 Release 前有效 | [MS-Learn] GetBuffer Remarks |

[BASH:websearch "WASAPI loopback capture AUDCLNT_STREAMFLAGS_LOOPBACK"] 命中 learn.microsoft.com 上述四页（检索于 2026-11-25）。

## 3. 现有代码事实（逐条 READ 证据）

| 事实 | 证据 |
|---|---|
| seam 接口 = Start/Stop/Poll/format/ok | `include/rtsc/audio/audio_source.h:24-44` |
| seam 注释预留 WASAPI loopback | `include/rtsc/audio/audio_source.h:4-9` |
| 唯一实现为正弦源（确定性 CI 用） | `src/audio/sine_source.cpp:24-70` |
| `PcmFormat{channels, samples_per_sec, bits_per_sample}` | `include/rtsc/audio/audio_sink.h:17-21` |
| 服务器 Start() 强制 16-bit PCM / 1..2ch | `src/channel/rdpsnd_server.cpp:52-68` |
| 采集失败→静默、不建 handler | `include/rtsc/channel/rdpsnd_server.h:60-66`、`src/server/server.cpp:844-847` |
| 主机仅 `--audio off\|sine` | `tools/rtsc_server/main.cpp:123-125,310-322` |
| `rtsc_audio` 为 Win32 waveOut 输出库，未被 server_host 链接 | `CMakeLists.txt:131-134,1023-1026` |
| Linux gate 断言构建日志零 `windows.h` | `scripts/linux-build-gate.sh:121,130` |

## 4. 设计定案

### 4.1 平台隔离（B1/B8）
- 新文件 `src/audio/wasapi_loopback.cpp`，整体 `#if defined(_WIN32)` 包裹（与 `audio_win32.cpp` 同惯例）；
  平台无该文件时库为空编译单元。非 Windows 目标（Linux gate）不得包含任何 Windows 头。
- CMake：把 `src/audio/wasapi_loopback.cpp` 加入 `rtsc_audio`（已是 WIN32-only），并把 `rtsc_audio` 链入
  `rtsc_server_host`。

### 4.2 接口契约（严格镜像 sink 的 fail-closed 语义）
```cpp
std::unique_ptr<AudioCaptureSource> CreateWasapiLoopbackSource();
```
- 返回 nullptr 的条件：非 Windows / COM 初始化失败 / 无渲染端点 / 端点枚举失败 / Initialize 失败 /
  GetService 失败。调用方（主机）据此**不安装工厂**并保持默认静默——绝不装一个"永远静音"的源冒充可用。
- 成功路径：`format()` 取自 `GetMixFormat()`（16-bit PCM；若引擎给出 float32，则本机转换策略见 §4.4）。
- `Start()`：Initialize 已在构造期完成，这里仅 `IAudioClient::Start()`；失败 → `ok()==false`。
- `Stop()`：`IAudioClient::Stop()`，幂等。
- `Poll()`：循环 GetBuffer/ReleaseBuffer 直到 `AUDCLNT_S_BUFFER_EMPTY`；把字节追加到 `pcm`；
  返回 true 当且仅当产出了新样本。单次 Poll 设字节上限（≤1 MiB）防失控。
- **线程模型**：COM 单元在创建线程初始化（`COINIT_APARTMENTTHREADED`）；全部 WASAPI 调用（Start/Stop/Poll）
  只在会话线程发生（`RdpsndServer` 契约：handler 仅会话线程使用），满足"GetBuffer/ReleaseBuffer 同线程"。
  析构在同一线程（会话线程）执行 → 满足"Release 必须与 GetService 同线程"。

### 4.3 设备失效与重试（D12/D19 同型）
- `GetBuffer` 返回 `*_E_DEVICE_INVALIDATED` / `*_E_RESOURCES_INVALIDATED` / `*_E_SERVICE_NOT_RUNNING`：
  置 `ok_=false` 并计数，**不**在本类内自动重建（避免忙循环与隐式重新授权）；
  由既有 `RdpsndServer` 契约处理（源停止→通道静默）。理由：重建需重新获取端点与用户可见的采集行为，
  属策略决策，不在采集源内静默进行。
- `GetBuffer` 返回 `*_E_OUT_OF_ORDER`：属实现错误（同一线程成对调用被破坏）→ 计数并按设备失效处理。
- `Poll()` 的 ReleaseBuffer 失败：计数并继续；不得泄漏未释放包。

### 4.4 格式策略（16-bit 契约）
- `RdpsndServer::Start()` 只接受 `bits==16 && channels∈{1,2} && rate!=0`，否则**静默**。
- 引擎 mix format 常见为 32-bit float（`WAVE_FORMAT_IEEE_FLOAT`）或 16-bit PCM。
  - PCM16：原样透传。
  - IEEE float：转换为 int16（×32767，clamp），并在转换处计数（诊断）。
  - 其它（如 24-bit、>2ch）：`format()` 返回 16-bit 下混结果不可行 → 判为不支持，
    `CreateWasapiLoopbackSource()` 返回 nullptr（fail-closed），避免发送错误格式。
- 注：多声道→立体声下混为可选项，v1 仅支持 ≤2ch 的引擎格式；>2ch 直接拒绝并留档（§7）。

### 4.5 主机接线（最小改动）
- `tools/rtsc_server/main.cpp`：`enum class AudioSource { kOff, kSine, kWasapi }`；
  `--audio wasapi`（仅 Windows 暴露；非 Windows 解析为无效并提示）；
  工厂装配：`CreateWasapiLoopbackSource()` 返回 nullptr 时**打印明确原因并保持 off**
  （不静默降级为 sine，避免操作者误以为在采集系统声音）。
- 启动日志新增一行 `audio: wasapi-loopback (mix 48000Hz/2ch/16bit)` 或
  `audio: wasapi-loopback unavailable (<原因>)`。
- 隐私：默认仍 `off`；`--audio wasapi` 即显式授权（与 `--allow-input` 同级）。

### 4.6 诊断（沿用既有 lane）
- 复用 `SessionDiagSample.rdpsnd` 已有字段；新增**采集源自身**的可观察量经 `RdpsndCounters` 暴露：
  - `capture_start_failed`（Start() 失败次数）
  - `capture_device_lost`（设备失效次数）
  - `capture_convert`（float→int16 转换字节数，仅 wasapi 路径可能非零）
  三者由 `RdpsndServer` 从源读取（新增源接口 getter）或经工厂注入回调。**判定**：采用源接口扩展
  （`CaptureStats`），保持 `RdpsndServer` 为唯一读侧。

## 5. TDD 计划（红证先行）

| # | 用例 | 期望 | 变异反证 |
|---|---|---|---|
| R1 | `wasapi_loopback_factory_is_fail_closed_when_unavailable` | 无可用的注入后端时 `CreateWasapiLoopbackSource()` 返回 nullptr（Windows 上真机验证"存在渲染端点"路径） | 让工厂无条件返回非空 → 测试红 |
| R2 | `rdpsnd_counters_expose_capture_health`（纯格式化，仿 batch751/754） | 新三字段在诊断行出现且为零值可区分 | 删映射 → 红 |
| R3 | `rdpsnd_maps_capture_health_from_source` | 映射读取真实源统计（用 FakeSource 携带非零值） | 读邻居字段 → 红 |
| R4 | 结构守卫：`tools/rtsc_server/main.cpp` 的 `--audio` 解析必须含 `wasapi` 且工厂装配必须检查 nullptr | 源码存在该分支 | 删分支 → 红 |
| R5 | Linux gate 契约：`src/audio/wasapi_loopback.cpp` 必须整文件 `#if defined(_WIN32)` 自包含 | 结构守卫断言 `#if defined(_WIN32)` 出现在首个非注释 token | 去 guard → 红 |

## 6. 验收口径

- C0 双配置零错零警；单套件 <30s；全量 ctest 收尾。
- 真机：Windows 有渲染端点时 `--audio wasapi` 启动日志出现 mix 格式；无端点/服务关闭时打印不可用原因且
  会话仍正常（fail-closed 不打断连接）。
- 未验证项必须标注：真实远端客户端接收系统声音的端到端（需要有声卡活动与客户端 sink）、多声道引擎格式。

## 7. 明确不做（范围外）

- **麦克风/摄像头重定向**：属客户端→服务器方向（rdpdr 音频输入设备 DTYP 0x10 / RDPEAI），
  需要采集后端 + IOCTL + 设备宣告，另立批次（plan 遗留待续①）。
- 多声道下混、格式协商回退表：v1 只做 ≤2ch。
- 自动重连采集设备（设备失效后的重建策略）：见 §4.3，交由上层策略。
