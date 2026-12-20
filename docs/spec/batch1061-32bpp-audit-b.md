# Batch1061 审计 B（自底向上）：32bpp 触发 0x112F 的根因调查

> 角色：审计 B（独立调查，未读取 `docs/spec/batch1061-32bpp-audit-a.md`）。  
> 范围：只读产品代码/测试；真机取证与 capability 变体探针全部在 `.tmp/b1061` 与 `evidence/batch1061-audit-b/` 下完成，未修改任何产品代码或测试。  
> 真机：192.168.1.7:3389（Windows 11 Hyper-V 主机），凭据按任务给定；所有运行使用 `headless` 后端，未向用户桌面注入鼠标/键盘。  
> 证据副本：`evidence/batch1061-audit-b/`（56 个文件：真机日志、探针源码/构建脚本、变体矩阵日志）。原始工作目录：`.tmp/b1061/`。

---

## 0. 结论摘要（先给结果）

1. **0x112F 权威语义**：`ERRINFO_GRAPHICSSUBSYSTEMFAILED (0x0000112F)`，[MS-RDPBCGR] 2.2.5.1.1 原文为 **“The server-side graphics subsystem is in an error state and unable to continue graphics encoding.”**（服务端图形子系统处于错误状态、无法继续图形编码）。它位于规范的 **RDP specific codes** 表内（不是“基础表之外的扩展 Windows 码”）；`Set Error Info` 发送后服务器 **MUST** 断开客户端（[MS-RDPBCGR] 3.3.5.7.1）。  
   规范链接（webfetch 2026-12-16 核对）：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/a21a1bd9-2303-49c1-90ec-3932435c248c`。
2. **真机 A/B（默认客户端）**：32bpp 约 3 秒内 `1x 0x112F`、`session ended`、`1x reconnect: not retried`、`0 non-black`；24bpp/16bpp 稳定、`1307435 / 1300284 non-black`；15bpp 在激活前被服务器关闭（无 0x112F，属于另一问题）。
3. **根因（高置信，红/绿矩阵已闭合）**：32bpp 会话下，客户端 `Confirm Active` 同时声明 **NSCodec (`BitmapCodecs`) 的 `fAllowDynamicFidelity=1`** 与 **SurfaceCommands 的 `SetSurfaceBits(0x02)`** 时，服务器走编码型图形路径并在该 Hyper-V 主机上图形编码失败 → 发 `0x112F`。把 NSCodec `fAllowDynamicFidelity` 改为 `0`（或去掉 `SetSurfaceBits` 只留 `FrameMarker`、去掉 NSCodec/BitmapCodecs）后，服务器改走 `FASTPATH_UPDATETYPE_ORDERS (0x0)` 路径，**0x112F 消失且 32bpp 画面完整（1307435 non-black）**。  
   **可执行修复**：`src/proto/capabilities.cpp:798`（`MakeNscodecCapabilitySet`）将 `nscodec.properties = {0x01, 0x01, 0x07}` 改为 `{0x00, 0x01, 0x07}`（或 `{0x00,0x00,0x07}`；实测两者皆绿），并同步更新 `tests/test_capabilities.cpp:1073` 的期望值；这是最小、保留 SurfaceCommands 能力的修复。  
   次要规范缺陷（非本次根因、建议同批或后续修）：客户端 `MaxRequestSize=65535` < 服务器 Demand Active 的 `608299`（见 `src/proto/capabilities.cpp:1028`，[MS-RDPRFX] 1.5 要求客户端值不小于服务器值）；把 65535 改成 608299/16MiB 后 0x112F 仍在，证明它**不是**直接触发因素。

---

## 1. 0x112F 来源链与语义复核

### 1.1 规范原文（逐字，webfetch）

来源：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/a21a1bd9-2303-49c1-90ec-3932435c248c`（[MS-RDPBCGR] 2.2.5.1.1 Set Error Info PDU Data）：

- `ERRINFO_GRAPHICSSUBSYSTEMFAILED 0x0000112F | The server-side graphics subsystem is in an error state and unable to continue graphics encoding.`
- 相邻码：`0x112D ERRINFO_GRAPHICSMODENOTSUPPORTED`（客户端请求的图形模式不被支持）、`0x112E ERRINFO_GRAPHICSSUBSYSTEMRESETFAILED`（服务端图形子系统重置失败）。
- 结构要求：`shareDataHeader(18)`，`pduType2 = PDUTYPE2_SET_ERROR_INFO_PDU (47)`，`pduSource MUST = 0`，其后 `errorInfo (4 bytes, LE)`。
- 发送规则（[MS-RDPBCGR] 2.2.5.1 / 3.3.5.7.1，webfetch 搜索结果摘录）：`The Set Error Info PDU is sent by the server when there is a connection or disconnection failure... After the PDU has been sent the server MUST disconnect the client`。客户端处理要求（3.2.5.7.1）：`Once this PDU has been processed, the client MUST store the error code so that the reason for the server disconnect which will follow can be accurately reported to the user.`

**对既有文案的核定**：`src/proto/share.cpp:395-400` 注释称 `0x0000112F = ... (extended Windows RDP error code outside the base [MS-RDPBCGR] 2.2.5.1.1 table)` 与规范不符——该码就在 2.2.5.1.1 的 RDP specific codes 表中。文案 `"graphics subsystem failed on the server (RemoteFX/GFX)"` 把规范语义缩窄成 RemoteFX/GFX，本次证据也证明触发并非“RemoteFX 单独开启”或“显存不足”文案能覆盖的简单归因（见 §3）。建议修复时一并纠正注释/文案（纯 UI 文本，不改变协议行为）。

### 1.2 客户端解析路径（代码索引）

- `src/proto/session_setup.cpp:694-710` `case ShareDataPduType::kSetErrorInfo`：检查 `hdr.control.pdu_source != 0 || size < ShareDataHeader::kSize + 4` 则忽略；否则按小端 4 字节读取 `state_.error_info` 并置 `state_.has_error_info = true`，不改变状态机状态。
- `src/security/connection_driver.cpp:68-76` `IsSaveSessionInfo`：将 `kSaveSessionInfo` 与 `kSetErrorInfo` 都识别为会话级 PDU（避免激活后被当成图形丢给 graphics）；`RoutePostConnect` 在 session active 分支把它们送进 `session_->OnPdu`（`src/security/connection_driver.cpp:430-442`）。
- `src/proto/share.cpp:364-413` `SetErrorInfoText`：`0x0000112F` 分支位于 `:409-410`。
- `src/proto/share.cpp:415-430` `SetErrorInfoStopsReconnect` / `SetErrorInfoReconnectAdvice`（Batch1059 的停机守卫，仅窄白名单 0x112F + `--bpp=24` 建议）。
- `src/proto/session_setup.cpp:410-411`：处理新 Demand Active 时清空上一会话的 `has_error_info/error_info`，按会话隔离。

**结论**：客户端对 0x112F 的解析/记录链完整，0x112F 是服务端在主动断连前发送的真实 `Set Error Info` Data PDU（`pdu_type2=0x2F`），并非客户端把普通断连误读为错误码。

---

## 2. 真机 A/B(/C/D) 取证（默认客户端，只读运行）

命令模板（headless，输出重定向 `.tmp/b1061/`，`Start-Job` + 45s 超时保护；脚本 `.tmp/b1061/run_ab.ps1`，副本 `evidence/batch1061-audit-b/run_ab.ps1`）：

```
build\ui-main\rtsc_gui.exe 192.168.1.7 3389 DESKTOP-5BFDKO3 windowsvipcuv@live.cn <REDACTED> 1280 1024 headless --tls-insecure --seconds 12 [--bpp=24|16|15]
```

| 运行（evidence 文件） | 时长(ms) | 0x0000112F | `reconnect: waiting` | `not retried` | `session active` / `ended` | 末次 surface |
|---|---:|---:|---:|---:|---|---|
| a_32_default（32bpp，默认） | 2972 | **1** | 0 | 1 | 1 / 1 | `0 non-black` |
| b_24（--bpp=24） | 13912 | 0 | 0 | 0 | 1 / 0 | `1307435 non-black` |
| c_16（--bpp=16） | 13811 | 0 | 0 | 0 | 1 / 0 | `1300284 non-black` |
| d_15（--bpp=15） | 1386 | 0 | 0 | 0 | 0 / 0 | 连接阶段 `connection failed: peer closed or read error during connect` |

- `[BASH:.tmp/b1061/a_32_default.txt]` 关键行：`session active; desktop 1280x1024; entering the render loop` → `server error: graphics subsystem failed on the server (RemoteFX/GFX) (0x0000112F)` → `session ended: peer closed or read error` → `reconnect: not retried: ... Try --bpp=24 ...`；`surface: 1280x1024 ... 0 non-black`。
- `[BASH:.tmp/b1061/b_24.txt]` 关键行：`session active` + 连续 `fps:` 行 + `surface: 1280x1024, 1310720 pixels, 1307435 non-black, 254311 distinct colours`；无 `server error`、无 `session ended`、无 `reconnect`。
- `[BASH:.tmp/b1061/d_15.txt]`：`connection failed: peer closed or read error during connect`（15bpp 在激活前被服务器关闭，无 Set Error Info；与 0x112F 是不同现象）。
- 参考对照：`RTSC_ENABLE_GFX=1`（opt-in RDPGFX）时 32bpp 不再 0x112F（`e_32_gfx`: `112F=0`），但 `0 non-black`、`rdpgfx: confirm=0`（RDPGFX 的 CAPS_CONFIRM 未到达，属已知 Batch979 类问题）；24bpp+gfx 一次连接失败（f_24_gfx，`ACTIVE=0`，未复现原因，不作为结论依据）。

**观察**：32bpp 失败时无桌面像素落地（`graphics updates: palette_reject=1` 等，无 bitmap/orders）；24bpp/16bpp 稳定且画面完整。说明“客户端有能力渲染 32bpp 之外的画面”，且失败发生在服务端图形编码阶段（规范语义一致）。

---

## 3. 自建 wire 探针与 capability 变体矩阵（关键红/绿证据）

### 3.1 探针说明

`evidence/batch1061-audit-b/probe_da.cpp`（源 `.tmp/b1061/probe_da.cpp`）：

- 不改产品源码；以 `#define private public` 读取现有 `ConnectionDriver`/`SessionSetupMachine` 状态，复用现有 `build/ui-main` 的 `rtsc_security/lib rtsc_proto.lib rtsc_net.lib rtsc_tls*.lib rtsc_credssp.lib rtsc_crypto.lib rtsc_util.lib`（`build_probe.bat`）。
- 打印：客户端 `CS_CORE` 颜色字段、Confirm Active 的 Bitmap/Multifragment/codecs；服务器 Demand Active 的 17 个 capability（其中 Multifragment `MaxRequestSize`、Bitmap `preferred_bpp`、BitmapCodecs 4 个 GUID、SurfaceCommands `cmd_flags`、FrameAck）；每个 post-active 快路径 PDU 的 `updateCode/frag/comp` 与数据头；以及最终 `END ... has_error ... code=...`。
- 变体构建：复制 `src/proto/capabilities.cpp` 到 `.tmp/b1061/variants/cap_*.cpp`，仅改 `BuildDefaultClientCapabilities`/`MakeNscodecCapabilitySet`，用 `lib /remove:CMakeFiles\rtsc_proto.dir\src\proto\capabilities.cpp.obj` 替换成员重新打包，再链接同一个 `probe_da.obj`。**产品代码/测试未改**。
- 重要纠错（过程记录）：第一轮 `lib /remove:capabilities.cpp.obj` 因 MSVC 库成员名带完整相对路径而未生效，链接仍用原 `capabilities.cpp.obj`，导致全部变体结果与基线相同（原 obj 干扰）。已改用完整成员路径 `CMakeFiles\rtsc_proto.dir\src\proto\capabilities.cpp.obj` 后重编/重链（`build_variant_probes2.bat`），下表全部为**修正后的 `probe2_*` 结果**，每项日志名 `run2_*.txt`。

### 3.2 服务器侧固定事实（32bpp 与 24bpp 的 Demand Active）

`[BASH:.tmp/b1061/probe_32_8s.txt]` / `[READ:evidence/batch1061-audit-b/probe_32_8s.txt]` 摘录：

```
SERVER preferred_bpp=32 desktop=1280x1024 caps=17
  capsrv type=0x0002 Bitmap len=24 data=20 00 01 00 ...   SERVER_BITMAP preferred_bpp=32 1280x1024 compress=1
  capsrv type=0x001D BitmapCodecs len=92 ...              SERVER_CODECS count=4
      guid=CA8D1BB9-000F-154F id=0 props=3   (NSCodec)
      guid=76772F12-BD72-4463 id=0 props=4   (RemoteFX)
      guid=9C4351A6-3535-42AE id=0 props=4   (IGNORE)
      guid=2744CCD4-9D8A-4E74 id=0 props=4   (Image RemoteFX)
  capsrv type=0x001A MultifragmentUpdate len=4 data=2B 48 09 00
      SERVER_MULTIFRAG max_request_size=608299 (0x9482B)
  capsrv type=0x001C SurfaceCommands len=8 data=52 00 00 00 00 00 00 00
      SERVER_SURFCMDS cmd_flags=0x52
  capsrv type=0x001E FrameAcknowledge len=4 data=00 00 00 00
      SERVER_FRAMEACK max_unacked=0
ACTIVE preferred_bpp=32 desktop=1280x1024
POSTACTIVE pdu#1 len=6652 ... update code=0xB frag=0x0 ... datalen=6646   (New Pointer)
POSTACTIVE pdu#2 len=6652 ... update code=0xB ...
POSTACTIVE pdu#3 len=6652 ... update code=0xB ...
POSTACTIVE pdu#4 len=7 ... update code=0xA frag=0x0 ... datalen=2         (Cached Pointer)
ERROR_INFO_SEEN code=0x0000112F
PEER_CLOSED n=-1 error_info=1 code=0x0000112F
END postactive_pdus=4 has_error=1 code=0x0000112F
```

- 32bpp 失败前**只有指针更新（0xB/0xA），没有任何 Orders(0x0)/Bitmap(0x1)/SurfCmds(0x4) 桌面编码 PDU**；24bpp 同一客户端在指针更新后即收到 `update code=0x0 frag=0x2/0x3/0x1` 的 Orders 分片并正常绘制（`[BASH:.tmp/b1061/probe_24_8s.txt]`）。
- 服务器 32bpp 与 24bpp 的 `BitmapCodecs` 4 个 codec、`MaxRequestSize=608299`、`SurfaceCommands=0x52` 相同；差异只在客户端请求的 32bpp 会话深度导致服务端选择了 Surface/Codec 编码路径。

客户端默认 Confirm Active（`[BASH:.tmp/b1061/probe_32_8s.txt]` 头部）：

```
CLIENT_CORE bpp=32 high_color_depth=0x0018 supported_color_depths=0x0009 base_early_flags=0x0003
CLIENT_BITMAP preferred_bpp=32 1280x1024
CLIENT_MULTIFRAG max_request_size=65535 (0xFFFF)
CLIENT_CODECS count=1   (NSCodec GUID, props {01 01 07})
SurfaceCommands (cmdFlags 0x12) / FrameAcknowledge / LargePointer 均声明
```

### 3.3 单变量矩阵（probe2，32bpp，4 秒后超时停止）

判定列：`112F` = 输出含 `0x0000112F`；`CODES` = 服务端发出的 fast-path updateCode 集合（`0x0` = Orders，`0xB/0xA/0x5` = 指针类）；`post-active PDU 数` 在 4s 截止或服务端断连时打印（`END postactive_pdus=N has_error=1 code=0x00000000` 为正常超时截止，`code=0x0000112F` 为失败；`has_error=1` 是 `SessionSetupState` 的字段名并非“有错”，需看 `code`）。证据文件均位于 `evidence/batch1061-audit-b/variants_run2_*.txt`（源文件 `.tmp/b1061/variants/run2_*.txt`，共 30 个 `variants_run2_cap_*.txt` 文件；`variants2_run2_conn_*.txt` 另列）。

| 变体（只改 Confirm Active capability） | 112F | post-active PDU 数 | CODES | 判定 |
|---|---:|---:|---|---|
| 基线（默认 capability，32bpp） | 是 | 4 | 0xB,0xA | 红 |
| **去整项 BitmapCodecs/NSCodec**（cap_nocodec） | **否** | 222 | 0x5,0xB,0xA,0x0 | **绿（Orders 出图）** |
| BitmapCodecs 空列表 count=0（cap_codecempty） | 否 | 222 | 0x5,0xB,0xA,0x0 | 绿 |
| BitmapCodecs 仅 RemoteFX（cap_rfxonly） | 否 | 223 | 0xB,0x0,0x5,0xA | 绿 |
| BitmapCodecs = NSCodec + RemoteFX（cap_rfx） | 是 | 1 | 0xB | 红 |
| 去整项 SurfaceCommands（cap_nosurfcmd） | 否 | 9（4s 内持续增长） | 0x5,0xB,0xA,0x0 | 绿 |
| SurfaceCommands cmdFlags=0x00（cap_surfzero） | 否 | 227 | 0x5,0xB,0x0,0xA | 绿 |
| SurfaceCommands cmdFlags=0x10（仅 FrameMarker，cap_fmkr） | 否 | 223 | 0xB,0x0,0x5,0xA | 绿 |
| SurfaceCommands cmdFlags=0x02（仅 SetSurfaceBits，cap_ssb） | 是 | 2 | 0x5,0xB | 红 |
| SurfaceCommands cmdFlags=0x52（SetSurfaceBits+FrameMarker+StreamSurfaceBits，cap_surf52） | 是 | 2 | 0x5,0xB | 红 |
| 去 FrameAcknowledge（cap_noframeack） | 是 | 2 | — | 红 |
| 去 FrameAck + SurfaceCommands（cap_noframeack_nosurf） | 否 | 7 | — | 绿 |
| 去 LargePointer（cap_nolargeptr） | 是 | 2 | — | 红 |
| Multifragment MaxRequestSize=608299（cap_max608299） | 是 | 6 | — | 红 |
| Multifragment MaxRequestSize=16MiB（cap_max16m） | 是 | 4 | — | 红 |
| General.extraFlags=0（无 FASTPATH_OUTPUT_SUPPORTED，cap_nofp） | 是 | 0 | — | 红（立即失败，规范违规的负向对照） |
| NSCodec props `{0,0,0}`（cap_nszero） | 否 | 228 | 0xB,0x0,0x5,0xA | 绿 |
| NSCodec props `{0,1,7}`（cap_nsc_017） | 否 | 227 | 0xB,0xA,0x0,0x5 | 绿 |
| NSCodec props `{0,1,1}`（cap_nsc_011） | 否 | 500 | 0x5,0xB,0x0 | 绿 |
| NSCodec props `{0,0,1}`（cap_nsc_001） | 否 | 225 | 0x5,0xB,0x0,0xA | 绿 |
| NSCodec props `{0,0,3}`（cap_m_003） | 否 | 225 | 0x5,0xB,0x0,0xA | 绿 |
| NSCodec props `{0,1,3}`（cap_m_013） | 否 | 225 | 0x5,0xB,0x0,0xA | 绿 |
| NSCodec props `{1,0,1}`（cap_101） | 是 | 1 | 0xB | 红 |
| NSCodec props `{1,0,7}`（cap_nsc_107） | 是 | 2 | 0xB | 红 |
| NSCodec props `{1,0,0}`（cap_nsc_010，CLL=0 非法值） | 否 | 374 | 0x5,0xB,0x0,0xA | 绿（旁证：动态保真路径未成立） |
| NSCodec props `{1,1,1}`（cap_nsc_117_1） | 是 | 5 | 0xB | 红 |
| NSCodec props `{1,1,2}`（cap_m_112） | 是 | 5 | 0xB | 红 |
| NSCodec props `{1,1,3}`（cap_m_113） | 是 | 6 | 0xB,0xA | 红 |
| NSCodec props `{1,1,4}`（cap_m_114） | 是 | 2 | 0x5,0xB | 红 |
| NSCodec props `{1,1,7}`（默认，基线） | 是 | 4 | 0xB,0xA | 红 |

### 3.4 矩阵读数（与规范字段定义对应）

`[MS-RDPNSC] 2.2.1`（webfetch）：`TS_NSCODEC_CAPABILITYSET` 三字节依次为 `fAllowDynamicFidelity`（0x00=FALSE/0x01=TRUE，是否支持通过降低色彩保真度的有损压缩）、`fAllowSubsampling`（0/1，色度抽样）、`colorLossLevel`（1..7，最大色彩损失级别）。

- **规则化读数**：在 `SetSurfaceBits` 已声明、32bpp 会话、且 `colorLossLevel >= 1` 时，结果**完全由 `fAllowDynamicFidelity` 决定**：
  - `fAllowDynamicFidelity=0`（首字节 0x00）：无论 subsampling=0/1、CLL=1/3/7 → **全部绿**（服务器改走 Orders `0x0`）。
  - `fAllowDynamicFidelity=1`（首字节 0x01）：CLL=1..7 → **全部红**（112F）；唯一绿的 `{1,0,0}` 是 CLL=0（规范外非法值，服务器未进入该路径）。
- **第二个必要条件**：SurfaceCommands 必须声明 `SetSurfaceBits(0x02)`；`cmdFlags=0x10`（仅 FrameMarker）或去掉 SurfaceCommands → 绿。FrameMarker 自身不触发。
- **第三个必要条件**：32bpp 会话深度。同一组 capability 在 24bpp/16bpp 稳定（`b_24`/`c_16`），在 32bpp 触发；`Conn_m1` 变体（`src/security/connection_driver.cpp:317` 处把 32bpp 的 Confirm Bitmap `preferred_bpp` 强制为 24，CS_CORE 仍 WANT_32BPP）→ 仍 112F（服务端 32bpp session 由 CS_CORE 决定，单改 Confirm Bitmap 不能规避）；`Conn_m2`（24bpp Core 但 Confirm Bitmap 强制 32）→ 绿（且服务器 Bitmap preferred 仍 24，说明服务端以 Core/协议为准，不跟 Confirm 32）。
- RemoteFX codec 项是否存在不改变结论：NSCodec+RFX 红、仅 RFX 绿、仅 NSCodec 红 → **不是 RemoteFX codec 项本身**。
- 与旧结论的对照：Batch1059 把 0x112F 归因为“服务端 RemoteFX/GFX 拒绝、客户端只能停重连/提 --bpp=24”。本次反证：**mstsc 32bpp 正常**（用户截图，且本次同一服务器同凭据），关键差异是客户端 capability 声明：我们把 NSCodec 动态保真位改为 0 后 32bpp 即可长跑出图；服务端并非对所有 32bpp 都失败，而是对“该 capability 组合”在自身图形编码路径上失败。

---

## 4. 真实 GUI 变体验证（修复方向的红/绿，15 秒）

为避免“探针绿但 GUI 不绿”的假绿，用同一套替换 capability 的 `rtsc_proto` 重新链接 `rtsc_gui.exe` 到 `.tmp/b1061/gui_*.exe`（复用 `build/ui-main/CMakeFiles/rtsc_gui.dir` 既有 obj；链接命令取 `build/ui-main/build.ninja` 的 rtsc_gui 链接命令，仅替换 `rtsc_proto.lib` 与输出文件名；未改源码）。运行参数相同：`192.168.1.7 3389 DESKTOP-5BFDKO3 ... 1280 1024 headless --tls-insecure --seconds 15 --bpp=32`（或 24）。

| 变体（GUI 链接的 capabilities 变体） | bpp | 0x112F | `reconnect: waiting` | `session active`/`ended` | 末次 surface non-black / distinct | 备注 |
|---|---:|---:|---:|---|---|---|
| 基线 `build/ui-main/rtsc_gui.exe` | 32 | 1 | 0（not retried） | 1 / 1 | 0 / 1 | 红 |
| 基线 | 24 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿 |
| **`gui_fadf0`（NSCodec `{0,1,7}`，fAllowDynamicFidelity=0）** | 32 | **0** | **0** | **1 / 0** | **1307435 / 254311** | **绿，15 秒稳定，orders=57** |
| `gui_fadf0` | 24 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿 |
| `gui_fmkr`（cmdFlags=0x10，仅 FrameMarker，去 SetSurfaceBits） | 32 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿（替代方案） |
| `gui_fmkr` | 24 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿 |
| `gui_nscodec`（去 BitmapCodecs） | 32 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿（替代方案） |
| `gui_nscodec` | 24 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿 |
| `gui_rfxonly`（只保留 RemoteFX codec） | 32 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿（替代方案） |
| `gui_nsc017`（`{0,1,7}`） | 32 | 0 | 1（但错误码见备注） | 1 / 1 | 1310720 / 19759 | 备注：`server error: ... (0x00000005)`“another user connected”，属远端会话抢占的瞬态，与 0x112F 无关；非 0x112F 重连 |
| `gui_nsc001`（`{0,0,1}`） | 32 | 0 | 0 | 1 / 0 | 1307435 / 254311 | 绿 |
| `gui_nsc017` | — | — | — | — | — | 同上，未单独列 24 |

（日志副本：`evidence/batch1061-audit-b/gui_fadf0_32.txt`、`gui_fadf0_24.txt`、`gui_fmkr_32.txt`、`gui_fmkr_24.txt`、`gui_nscodec_32.txt`、`gui_nscodec_24.txt`、`gui_rfxonly_32.txt`、`gui_rfxonly_24.txt`、`gui_nsc017_32.txt`、`gui_nsc001_32.txt`。）

**真机绿判据（修复后）**：同一条 32bpp 命令（`--seconds 12/15`）要求：`0x0000112F` 计数=0、`reconnect: waiting`=0、`session active`=1、`session ended`=0、末次 `surface` 非黑像素≈1307435（1280x1024，distinct≈254k），`graphics updates` 里 `orders=57`（而非 surfcmd/bitmap 失败）；24bpp 对照保持绿。以上 `gui_fadf0` 已实测达到。

---

## 5. 根因假设排序（按置信度）

### H1（高置信，已被红/绿矩阵闭合）：客户端 32bpp capability 组合触发服务端 NSCodec 动态保真编码路径失败

- **机制表述**：在 32bpp 会话中，客户端在 `Confirm Active` 同时声明 `BitmapCodecs`（NSCodec，`fAllowDynamicFidelity=1`，合法 `colorLossLevel`）与 `SurfaceCommands` 的 `SetSurfaceBits(0x02)`。该 Windows 11 Hyper-V 服务端据此选择经 `SetSurfaceBits` 传 NSCodec 的桌面编码路径；该主机/版本在该路径上编码失败，服务端图形子系统进入错误状态并发送 `ERRINFO_GRAPHICSSUBSYSTEMFAILED` 后按规范断连。把 `fAllowDynamicFidelity=0` 或取消 `SetSurfaceBits`/NSCodec 后，服务端改走 Orders（`0x0`/slow-path orders），会话稳定、画面完整。
- **证据**：§3.3 变体矩阵（30 组 capability 单变量 + 2 组连接深度 `Conn_m1/m2`，单变量：NSCodec 首字节 0/1 决定红绿；cmdFlags 0x10 绿/0x02 红；32bpp 红/24bpp 绿）；§4 GUI 变体 `gui_fadf0` 32bpp 绿长跑；§2 默认客户端红；`probe_32_8s.txt` 显示失败前只有指针更新无 desktop orders；`mstsc 32bpp 正常`反证不是服务端“对所有 32bpp”无解。
- **边界/UNVERIFIED**：服务端内部为何在 `fAllowDynamicFidelity=1` 路径失败（硬件编码器/NSCodec 驱动/主机版本缺陷）无服务端源码/事件日志，标 UNVERIFIED；不能断言哪些 Windows 版本/主机配置普遍如此。规范并未禁止 `fAllowDynamicFidelity=1`，所以这是客户端**规避触发**而非协议违规纠正；但这是本机 32bpp 可用的最小改动（保留 SurfaceCommands + NSCodec，仅关闭动态保真）。

### H2（中置信，与 H1 同一链路的次因）：32bpp 会话深度迫使服务端走编码型路径

- 同一 capability 在 24bpp/16bpp 不触发 0x112F；32bpp 才触发（§2、§3.3 的 32 vs 24；`Conn_m1/m2` 显示服务端会话深度由 CS_CORE 的 `WANT_32BPP_SESSION` 决定，不跟 Confirm Bitmap 的 32/24）。但没有“32bpp 自身”独立触发：去掉 NSCodec 或 SetSurfaceBits 的 32bpp 绿，所以 H1 是必要条件组合。

### H3（低置信，已证伪为直接根因；但为独立规范缺陷）：Multifragment `MaxRequestSize=65535` 小于服务器 608299

- 规范 [MS-RDPRFX] 1.5（webfetch）：`The MaxRequestSize field in the client-to-server Multifragment Update Capability Set MUST be set to a value greater than or equal to the value in the MaxRequestSize field of the server-to-client Multifragment Update Capability Set`。本机服务器 `608299`，客户端 `src/proto/capabilities.cpp:1028` 固定 `65535`。
- 实测把客户端值改为 `608299` 和 `16MiB`（cap_max608299/cap_max16m）仍 112F → **不是根因**；但属于规范 MUST 偏差，建议修复时一并从服务器 Demand Active 动态取值或提高默认值（解析侧 `MultifragmentUpdateCapabilitySet::parse` 已具备，`src/proto/capabilities.cpp:717-727`；Demand Active 解析到 `SessionSetupState::server_capabilities`），别把它当 0x112F 修复的主证据。

### 已排除项

- “服务端一概拒绝 32bpp / 显存不足 / RemoteFX 栈损坏”：mstsc 32bpp 正常、客户端改一个 NSCodec 位即 32bpp 稳定出图 → 证伪。
- “重连逻辑问题是根因”：Batch1059 的 `not retried` 只是防止黑屏循环；§2 中同参重连本会再次 0x112F，但根因是 0x112F 的触发条件（capability 组合），不是重连策略。
- “FrameAcknowledge / LargePointer / 帧速率 / 账号凭据 / TLS”：去掉它们仍 112F；24bpp 同凭据/TLS 稳定。
- “CompressionFlags/客户端解码能力”：失败发生在服务端编码（发 0x112F），客户端尚未收到任何桌面 bitmap/orders（仅指针更新）；不是客户端解码异常。

---

## 6. 判定实验与红证（可执行）

### 6.1 红证（修复前现状）

```
$env:RTSC_UI_BACKEND="headless"
& F:\rtsc\build\ui-main\rtsc_gui.exe 192.168.1.7 3389 DESKTOP-5BFDKO3 windowsvipcuv@live.cn <REDACTED> 1280 1024 headless --tls-insecure --seconds 12 --bpp=32 > .tmp\b1061\red_32.txt 2>&1
Select-String -Path .tmp\b1061\red_32.txt -Pattern '0x0000112F|session active|non-black'
```
判据（当前实测，见 `evidence/batch1061-audit-b/a_32_default.txt`）：含 `0x0000112F` 1 次、`session active` 1 次后 `session ended`、`non-black` 0（黑屏），`reconnect: waiting` 0（Batch1059 停机守卫生效）。24bpp 对照 `b_24.txt`：0x112F=0、`1307435 non-black`。

### 6.2 修复后绿证（同一命令）

判据：`0x0000112F`=0、`reconnect: waiting`=0、`session active`=1、`6700+`/或至少 1s 以上 `fps:` 连续、末次 `surface: 1280x1024 ... 1307435 non-black`、`graphics updates: ... orders=57`。已用能力变体 GUI 实测达到：`gui_fadf0_32.txt`（15s、0x112F=0、1307435 non-black、orders=57、`loop frames 6074 / rendered 15`）。

### 6.3 判定实验（执行 AI 落码后必跑）

1. 32bpp 真机 15s：上述绿判据全满足；重复 3 次无 0x112F、无重连。
2. 24bpp 真机 12s：仍绿（0x112F=0、non-black≈1307435）。
3. 16bpp 真机 12s：仍绿（回归）。
4. 单元测试：`build/ui-main/rtsc_capabilities_tests.exe`（或 ctest）中 `bitmap_codecs_roundtrip_nscodec`、`default_client_capabilities_advertise_nscodec` 等通过；新增/更新断言锁 `fAllowDynamicFidelity=0`（见 §7.3）。
5. 无回归：`rtsc_share_tests`、`rtsc_session_setup_tests`、`rtsc_client_tests`、`rtsc_connect_machine_tests`（只改 capabilities.cpp 常量与测试，按影响范围跑受影响套件即可）。

---

## 7. 修复方案（高置信，可执行；不改协议 wire 结构，只改能力声明常量）

### 7.1 主修（最小且保留 SurfaceCommands）

- 文件：`src/proto/capabilities.cpp:798`
  - 现状：`nscodec.properties = {0x01, 0x01, 0x07};`（fAllowDynamicFidelity=TRUE、fAllowSubsampling=TRUE、CLL=7）
  - 改为：`nscodec.properties = {0x00, 0x01, 0x07};`（fAllowDynamicFidelity=FALSE）
  - 语义：[MS-RDPNSC] 2.2.1 `fAllowDynamicFidelity=FALSE` 表示不支持通过降低色彩保真度的有损压缩；`fAllowSubsampling` 与 `colorLossLevel` 保留合法值。实机 `{0,1,7}`（cap_nsc_017 / gui_fadf0）与 `{0,0,7}`（cap_nsc_007）均绿。
- 同步测试：`tests/test_capabilities.cpp:1073`
  - 现状：`CHECK(codecs.codecs[0].properties == std::vector<uint8_t>({0x01, 0x01, 0x07}));`
  - 改为 `{0x00, 0x01, 0x07}`；建议补一个断言直接命名 `fAllowDynamicFidelity == 0`（如 `CHECK_EQ(codecs.codecs[0].properties[0], 0x00)`），防止未来把首字节改回 1 而不被测试抓到。
  - 如执行 AI 选择连带修 `MaxRequestSize`（H3）：改 `src/proto/capabilities.cpp:1028` 与/或从 `server_capabilities` 动态取 max（需在 `SessionSetupMachine` 读取服务器 Multifragment 并传回 Confirm，属较大改动，不作为本批次必需项；若改，单独红/绿与测试）。
- 可选：修正 `src/proto/share.cpp:395-400` 注释与文案中的不准确说法（代码在规范表内；不是仅 RemoteFX/GFX）。仅文本，不影响行为。

### 7.2 备选方案（若不愿关闭 NSCodec 动态保真）

- `src/proto/capabilities.cpp:1040` 不声明 `SurfaceCommandsCapabilitySet`，或 `include/rtsc/proto/capabilities.h` 中把 `SurfaceCommandsCapabilitySet::cmd_flags` 默认改为仅 `FrameMarker`（`kCmdFlagFrameMarker`）：实测 `cap_nosurfcmd`/`cap_fmkr`/`gui_fmkr` 均绿；但会失去 SetSurfaceBits 的 NSCodec 图像传输能力（降级为传统 Orders），且 `tests/test_capabilities.cpp:1117`、`:1179-1180` 目前断言 `SetSurfaceBits` 存在，需要同步改测试与契约。参考：只去 NSCodec（`gui_nscodec`）或只留 RemoteFX（`gui_rfxonly`）也绿，但改动面更大、训练/回归风险更高。
- **不采用**：把默认 `--bpp` 改为 24（用户明确禁止，且 24 默认掩盖 32bpp 能力问题）；只保留 Batch1059 的 `--bpp=24` 提示（本次任务明确禁止当修复）。

### 7.3 变异设计（第16条：红→绿→红→绿）

- **M1（核心变异）**：`src/proto/capabilities.cpp:798` 的 `nscodec.properties` 改回 `{0x01, 0x01, 0x07}`（或首字节 `0x01`）→ `tests/test_capabilities.cpp` 的 `bitmap_codecs_roundtrip_nscodec` / `default_client_capabilities_advertise_nscodec` 断言 fail（红）；同时真机探针/`gui` 复跑恢复 `0x112F=1`、`non-black=0`（红）。恢复 `{0,1,7}` 后单测全绿且真机 32bpp 绿。
- **M2（反向防“修过头”）**：把 `SurfaceCommandsCapabilitySet::cmd_flags` 改为 0（或去 NSCodec）→ 真机仍绿，说明 M1 判定不是仅依赖“去掉整套能力”；但断言层面应保证产品选择的是 M1 而不是 M2（测试锁死 `MakeNscodecCapabilitySet` 的首字节=0 与 SurfaceCommands `SetSurfaceBits` 保留，`default_client_set_advertises_surface_commands` 保持绿）。
- **M3（负向码保护）**：把 `SetErrorInfoStopsReconnect` 的 `case 0x112F` 改 `false` → Batch1059 的 `rtsc_share_tests` 对应断言 fail（既有测试，确认没有因本次改动被破坏）。
- **M4（真机复现）**：修复后用 `.tmp/b1061/probe_da.exe --bpp=32 --seconds=8`（未替换 capabilities 的默认探针）应仍红（112F），换用带 M1 的变体探针（`probe2_cap_fadf0` 类）应绿；产品修复后默认 `rtsc_gui --bpp=32 --seconds 12` 应绿且 24bpp 绿。
- 所有变异在 `.tmp` 副本或恢复后复跑，不提交变异源码；恢复后跑受影响套件。

---

## 8. 证据索引（均可复核）

- 真机默认客户端：`evidence/batch1061-audit-b/a_32_default.txt`、`b_24.txt`、`c_16.txt`、`d_15.txt`；运行脚本 `run_ab.ps1`。
- 探针：`evidence/batch1061-audit-b/probe_da.cpp`、`probe_32_8s.txt`、`probe_24_8s.txt`、`probe_15.txt`；构建脚本 `build_probe.bat`。
- 变体日志（probe2 修正后）：`evidence/batch1061-audit-b/variants_run2_*.txt`（含 `cap_nocodec/nosurfcmd/noframeack/nolargeptr/max608299/max16m/nszero/surfzero/fmkr/ssb/surf52/nsc_017/nsc_010/nsc_007/nsc_011/nsc_001/101/m_113/m_103/m_013/m_003/m_114/m_112/rfxonly/rfx/codecempty/nofp/noframeack_nosurf`）。
- 连接驱动变体：`evidence/batch1061-audit-b/variants2_run2_conn_m1.txt`、`variants2_run2_conn_m2.txt`（仅用于证明服务端会话深度由 CS_CORE WANT_32BPP 决定；非修复）。
- GUI 变体：`evidence/batch1061-audit-b/gui_fadf0_32.txt`、`gui_fadf0_24.txt`、`gui_fmkr_32.txt`、`gui_fmkr_24.txt`、`gui_nscodec_32.txt`、`gui_nscodec_24.txt`、`gui_rfxonly_32.txt`、`gui_rfxonly_24.txt`、`gui_nsc017_32.txt`、`gui_nsc001_32.txt`。
- 源码索引：
  - `src/proto/share.cpp:395-410`（0x112F 文案/注释，注释与规范不符）、`:415-430`（Batch1059 停机守卫/advice）。
  - `src/proto/session_setup.cpp:694-710`（Set Error Info 解析）、`:410-411`（每会话清空 error_info）。
  - `src/proto/capabilities.cpp:788-804`（`MakeNscodecCapabilitySet`，`:798` 属性）、`:1024-1050`（默认 capability 列表，`:1028` MaxRequestSize=65535、`:1034` NSCodec、`:1040` SurfaceCommands、`:1045` FrameAck、`:1050` LargePointer）、`:717-733`（Multifragment parse/encode）。
  - `include/rtsc/proto/capabilities.h`（`SurfaceCommandsCapabilitySet` 与 `kCmdFlagSetSurfaceBits=0x02/kCmdFlagFrameMarker=0x10`、`kCodecGuidNscodec`）。
  - `src/proto/connect_machine.cpp:610-653`（`ApplyClientColorDepth`：32bpp → high=0x18/supported=0x0009/WANT_32BPP=0x0002）、`:85-157`（CS_CORE 序列化）。
  - `src/security/connection_driver.cpp:311-320`（32bpp SessionSetup color_depth=32）、`:430-442`（active 后 Set Error Info 路由）。
  - `tools/rtsc_gui/main.cpp:394-396`（ApplyClientColorDepth 接线）、`:411-413`（RDPGFX opt-in）、`:3649-3690`（Batch1059 0x112F 停机守卫与 advice 文案）。
  - `tests/test_capabilities.cpp:1059-1101`（NSCodec 断言，`:1073` 属性期望）、`:1108-1118`、`:1166-1183`（SurfaceCommands 标志断言）。
- 规范核对（webfetch 2026-12-16）：
  - [MS-RDPBCGR] 2.2.5.1.1（0x112F 语义）：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/a21a1bd9-2303-49c1-90ec-3932435c248c`。
  - [MS-RDPBCGR] Client Core Data 2.2.1.3.2（WANT_32BPP、supportedColorDepths）：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/00f1da4a-ee9c-421a-852f-c19f92343d73`。
  - [MS-RDPNSC] 2.2.1（`TS_NSCODEC_CAPABILITYSET` 三字段语义）：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpnsc/0eac0ba8-7bdd-4300-ab8d-9bc784c0a669`。
  - [MS-RDPNSC] NSCodec Bitmap Compression（32bpp/24bpp 会话才用）：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpnsc/d1fbd46e-57d7-4a4c-b5b6-d7e7a8d3dcc1`。
  - [MS-RDPRFX] 1.5 Prerequisites（MaxRequestSize MUST ≥ server 值）：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdprfx/516f1a1c-20ec-4ea1-b92a-7995d8a322cf`。
  - [MS-RDPBCGR] Bitmap Codec（NSCodec GUID / RemoteFX GUID）：`https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/86507fed-a0ee-4242-b802-237534a8f65e`。
  - [MS-RDPBCGR] TS_SURFCMDS_CAPABILITYSET 标志（0x02/0x10/0x40）：webfetch PDF 摘录（与 `capabilities.h` 一致）。
- 历史对照（只读）：`docs/spec/batch1054-menu-full-regression.md:60-87`、`docs/spec/batch1059-reconnect-audit-a/b.md`（Batch1059 结论为“0x112F 停机+提示”，本次指出根因在 capability 声明，非服务端一概不可修）。`evidence/batch1058-32bpp-vs-24bpp-logs.txt` 仍是 24bpp 稳定段（与 Batch1059 审计一致，本次未再引用为 32bpp 证据）。

---

## 9. 局限 / UNVERIFIED（W5）

1. **UNVERIFIED**：服务端内部为何在 NSCodec `fAllowDynamicFidelity=1` + `SetSurfaceBits` 路径失败（Windows 11 Hyper-V 主机的具体编码器/驱动/版本缺陷）；无服务端源码/事件日志/ETW，仅能证明“该 capability 组合在本机确定性触发 0x112F，关闭该位即恢复”。不能外推到所有 Windows 版本/主机。
2. **UNVERIFIED**：mstsc 32bpp 的 Confirm Active 实际字节（是否同样发送 NSCodec 但 `fAllowDynamicFidelity=0`，或走 GFX 路径）——用户截图只证明 mstsc 可用；本次未抓 mstsc 报文（未拦包、避免桌面注入）。因此“mstsc 为什么可用”的精确差异保留为待验证；但本次的 A/B/变体矩阵已独立证明客户端侧可修且修复后 32bpp 绿。
3. **UNVERIFIED**：15bpp 在激活前被服务器关闭的原因（无 0x112F、无 Set Error Info；可能是服务器 15bpp 支持策略或之前会话状态问题），不在 0x112F 根因范围内。
4. **UNVERIFIED**：`gui_nsc017` 一次出现 `0x00000005`（另一用户连接）属远端会话抢占瞬态（Batch1017 已有同类观测），本次未进一步隔离；不是 0x112F，表面非黑。
5. 未执行产品代码/测试修改（审计角色禁止改产品代码/测试），因此“修复后 `rtsc_capabilities_tests` 全绿/变异 M1 红”尚待执行 AI 落地；本次以外部变体 GUI/探针的实测绿证替代，修复方案与变异设计已在 §7 给出。
6. 未读审计 A 文档（按任务约束）；待父代理安排互告后需与 A 对根因排序、修复选项（关动态保真 vs 去 SetSurfaceBits vs 去 NSCodec）和 `MaxRequestSize` 规范缺陷处理达成一致。

---

## 10. 反思（先于结论核查）

- 本报告结论只基于本次实际执行的命令输出/webfetch 原文/代码读取；未以“印象中的微软行为”下结论。初版曾怀疑“服务端对 32bpp RemoteFX 显存不足”，已被同机 mstsc 反证、被 24bpp 同 caps 稳定反证、被“只改 NSCodec 一位即绿”的矩阵证伪。
- 过程中出现的偏差与纠正：
  1) 首轮 `lib /remove:capabilities.cpp.obj` 未替换成员导致变体与基线相同（假绿/假红风险）——已检查成员列表并改用完整路径替换，所有表格数据采用修正后的 `probe2_*`；教训：差分实验必须先验证“变体二进制里的代码确实变了”（例如先确认 `CLIENT_MULTIFRAG=608299` 或探针打印属性已变化，再判断结果）。
  2) `Start-Process -ArgumentList` 不接受含 `$null` 的参数数组导致首版 A/B 全空——已改用明确字面参数列表并重跑，得到 §2 有效数据。
  3) 曾把 `nscodec.properties` 前三字节当成 `fAllowSubsampling/...` 之外含义，后以 [MS-RDPNSC] 2.2.1 原文核对为 `fAllowDynamicFidelity | fAllowSubsampling | colorLossLevel`，并用 6 组正交（`m_113/m_103/m_013/m_003/m_114/m_112`）锁定首字节的决定性；教训：规范字段顺序必须先逐字核对再解释矩阵。
  4) 单次 `gui_nsc017` 出现 `0x00000005`，未误归为 0x112F，按错误码文本与 `has_error_info` 区分。
  5) 探针日志里绿色变体也出现 `ERROR_INFO_SEEN code=0x00000000` 与 `END ... has_error=1 code=0x00000000`：`has_error` 取的是 `driver.has_error_info()`（`SessionSetupState::has_error_info` 在收到任何 Set Error Info 即置 true，即使 `errorInfo==0`），真正的错误码是后续 `code=`/`0x0000112F` 匹配；判绿/红必须按 `code=0x0000112F` 或 `0x0000112F` 文本，不能只看 `has_error=1`。已在 §3.3 表头注明。
- 不足：未抓 mstsc 报文/未验证服务端内部根因；未在产品构建上落码（角色限制）。若执行 AI 认为应保留 NSCodec `fAllowDynamicFidelity=1` 而改去 `SetSurfaceBits`，证据同样支持（GUI 变体 `gui_fmkr` 绿），但会改变 SetSurfaceBits 能力契约并牵动现有 SurfaceCommands 测试，主修优先选 `capabilities.cpp:798` 单行最小改动 + 测试同步 + 真机绿判据。
- 变异自检：§7.3 的 M1 已设计为先改回 `{0x01,0x01,0x07}` 使现有/更新单测红 + 真机探针红，再恢复绿；M3 锁住 Batch1059 停机分类；M2 防止“其实只是把整套 SurfaceCommands/NSCodec 删掉”的伪判定。执行阶段必须实跑并附输出，不能以本审计的变体替代。


---

## 11. 双向互审撮合记录（2026-12-16，审计 B 侧）

审计 A 独立报告 docs/spec/batch1061-32bpp-audit-a.md（A 本机证据 F:\rtsc\.tmp\b1061a\）已送达，B 逐项复核并达成一致：

1. **A 独立红/绿（B 复核）**：A 未复用 B 的库/二进制，自行替换 capabilities 一行重链 GUI：gui_cap_fadf0（{0,1,7}）32bpp 绿 2/2（1307435 non-black）；gui_cap_subs0（{1,0,7}，仅第二字节改 0、首字节仍 1）32bpp 红 2/2（112F=1、0 non-black），24bpp 绿 2/2。B 复读 .tmp/b1061a/run_subs0_32_1/2.txt、un_fadf0_32_1/2.txt 与 A 结论一致 → 与 B 的 cap_nsc_017 绿 / cap_nsc_107 红、Conn_m1/m2 共同锁定 **32bpp 会话 + 首字节 AllowDynamicFidelity=1 + SetSurfaceBits(0x02) 是必要触发组合**；仅改第二字节 AllowSubsampling 不规避（排除“任意减小能力即绿”的伪绿）。
2. **测试锁（a）接受并细化**：除 	ests/test_capabilities.cpp:1073 期望向量改 {0x00,0x01,0x07} 外，双方一致要求语义化断言：properties[0]==0x00（fAllowDynamicFidelity=FALSE）、properties[1]==0x01（fAllowSubsampling 保留）、properties[2]==0x07（CLL 保留）；并在 default_client_capabilities_advertise_nscodec（	ests/test_capabilities.cpp:1091-1105）同补 properties[0]==0x00。B 补充对 A 的 M-A2 的修正：{0x00,0x00,0x00} 含非法 CLL=0（[MS-RDPNSC] 2.2.1 要求 CLL 1..7），应改用规范合法且真机已验证为绿的 {0x00,0x00,0x07}/{0x00,0x00,0x01}（B 探针 ariants_run2_cap_nsc_007.txt、ariants_run2_cap_nsc_001.txt 均 112F=0），让 properties[1]==0x01 断言转红，作为 M-A3 的“改第二字节”变异。
3. **MaxRequestSize（b）**：同意列为**独立后续/可选同批，不阻塞主修**。双方均核 [MS-RDPRFX] 1.5 原文（客户端 MUST ≥ 服务端，实际 65535 < 608299）；B 变体 cap_max608299/cap_max16m 仍 112F，证明非直接根因。若同批，A 建议方向正确，B 补实现细节：src/proto/session_setup.cpp:421-440 的 DA 扫描循环当前仅 kInput/kBitmap（:429 对非 Bitmap continue），需在循环内新增 kMultifragmentUpdate 分支解析并记录服务端值；BuildDefaultClientCapabilities 现有 20+ 测试调用点，建议在参数表末尾加带默认值的 uint32_t server_max_request_size = 0 避免批量改调用点，输出 max(65535u, server_value)；现有测试 	ests/test_capabilities.cpp:1046-1056 断言 >=4096 不会破，另新增红/绿断言与变异。
4. **share.cpp 注释/文案（c）**：注释必须同批更正（事实错误）；文案 share.cpp:409-410 的 (RemoteFX/GFX) 缩窄语义、误导用户“去关服务器 RemoteFX”，建议同批改为规范语义表述，并同步 	ests/test_share.cpp:522-524（该测试逐字比对）；SetErrorInfoReconnectAdvice（share.cpp:422-430）的 --bpp=24 是有效兜底建议可保留，仅删除/弱化其中“disable RemoteFX/GFX on the server”措辞（	ests/test_share.cpp:541-544 只查 --bpp=24 与 graphics 子串，改措辞不破测）。此项纯文本、不改变协议行为、风险低，倾向同批以保持产物语义一致；最终是否纳入由父代理/执行批次范围裁定。
5. **A 侧盲区/待复核**：A 观察的 32bpp 偶发“无 112F 但 0 non-black/无桌面更新”（mat_*_2、32_nochan）B 未复现，双方一致记为 UNVERIFIED 瞬态，但要求执行阶段修复后 3x 15s 真机绿判据外再观察是否仍出现；B 文档原先笔误“32 组变体”实为 30 个 capability 变体 + 2 个连接深度变体，已更正并补入 ariants_run2_cap_nsc_117_1.txt（56 个证据文件）。
6. **一致结论（待 A 最终盖章）**：主修 src/proto/capabilities.cpp:798 {0x01,0x01,0x07} → {0x00,0x01,0x07} + 	ests/test_capabilities.cpp:1073 向量同步 + 位命名断言（含 default_client_capabilities_advertise_nscodec 的 properties[0]==0）；备选去 SetSurfaceBits/去 NSCodec 实测绿但改动面大不主修；禁止默认 bpp=24；MaxRequestSize 独立后续；share.cpp 注释必改、文案建议同批；变异按双方 M1/M-A1、M2/M-A2、M3/M-A3、M4/M-A4 覆盖；UNVERIFIED 项保留。

---

## 12. 最终盖章确认（2026-12-16，B 侧收尾）

父代理转达 A 收敛报告：双方主结论一致（src/proto/capabilities.cpp:798 NSCodec 首字节 AllowDynamicFidelity=1 + SurfaceCommands SetSurfaceBits(0x02) 触发 32bpp 0x112F；A 独立 gui_cap_fadf0 绿 / gui_cap_subs0 红差分与 B 矩阵互证）。B 对 3 点无异议并确认：

1. src/proto/share.cpp:395-400 注释更正为 [MS-RDPBCGR] 2.2.5.1.1 规范原文语义（同批，纯文本低风险）；
2. src/proto/share.cpp:409-410 文案去掉 (RemoteFX/GFX) 缩窄，可同批并同步 	ests/test_share.cpp:522-524；
3. MaxRequestSize=65535 < 608299（[MS-RDPRFX] 1.5 MUST）独立后续，不阻塞主修 capabilities.cpp:798 → {0x00,0x01,0x07} + 	ests/test_capabilities.cpp:1073 向量同步与位命名断言（properties[0]==0x00、[1]==0x01、[2]==0x07；default_client_capabilities_advertise_nscodec 补 properties[0]==0x00）。

B 侧审计任务完成；执行 AI ses_d8090d69cffeJz3rIx5IWqW5CJ 落码后的真机/单测/变异结果由执行阶段复测（审计阶段未改产品代码/测试，UNVERIFIED 项见 §9）。B 文档与证据（56 文件）已封存于 docs/spec/batch1061-32bpp-audit-b.md、evidence/batch1061-audit-b/。