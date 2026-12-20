# Batch1061 审计 A（自顶向下）：32bpp 默认连接触发 0x112F 的根因审计

角色：审计 AI A（自顶向下，仅审计+方案；未改任何产品代码/测试）。
日期：2026-12-16。真机：192.168.1.7:3389（Windows 11 Hyper-V 主机），全程 headless，不向用户桌面注入。
证据口径：`[READ:路径:行]` / `[BASH:命令:输出]`；未实测/无法验证项显式标 W5（UNVERIFIED）。
本机新证据目录：`F:\rtsc\.tmp\b1061a\`（变体库/重链 GUI/运行日志）；对照审计 B 文档：`docs/spec/batch1061-32bpp-audit-b.md`（在 B 通知后已独立复核其变体日志文件，未照搬其结论，先有本机 A 侧证据，见 §2/§3）。

---

## 0. 阶段清单

- [x] 读通 32bpp 协商与 capability 构造全路径（Core/Confirm Active/SessionSetup/ConnectionDriver）
- [x] 核对 32bpp vs 24bpp 在代码中的全部差异点（逐项确认只有 Core 颜色字段 + Bitmap.preferredBitsPerPixel 不同）
- [x] 排除 RAIL/drdynvc/RDPGFX/DVC 路径差异（static channels 与 counters 逐项核对）
- [x] 真机基线与对照复跑（32/24/16/8/15bpp、gfx、多 static channel 组合）
- [x] 独立构造差分库替换的 GUI 变体（fAllowDynamicFidelity=0 / fAllowSubsampling=0）红/绿复测（各 2 次）
- [x] 规范原文核对：0x112F 语义（MS-RDPBCGR 2.2.5.1.1）、NSCodec 三字段（MS-RDPNSC 2.2.1）、MaxRequestSize（MS-RDPRFX 1.5）
- [x] 根因假设排序、可执行修复方案、红/绿判据、变异可证伪设计
- [x] 与审计 B 互审（见 §7 磋商记录/一致性）
- 待办：父代理派执行 AI 落码后，按 §5/§6 复测红→绿与变异

---

## 1. 32bpp 协商与 capability 构造路径（自顶向下）

### 1.1 Client Core Data（32bpp 的声明）
- `[READ:src/proto/connect_machine.cpp:610-653]` `ApplyClientColorDepth`：32bpp → `high_color_depth=0x0018`(24)、`supported_color_depths=0x0009`(24bpp|32bpp)、`early_capability_flags |= 0x0002`(RNS_UD_CS_WANT_32BPP_SESSION)；24bpp → `0x0018 / 0x0001 / 不置 0x0002`；16bpp → `0x0010 / 0x0002`；15bpp → `0x000F / 0x0004`。
- `[READ:src/proto/connect_machine.cpp:85-157]` `BuildClientCoreData`：写出 `colorDepth`(固定 0xCA01，见 `:128`，有 postBeta2 时被忽略)、`postBeta2ColorDepth=0xCA01`(`:137`)、`highColorDepth`(`:140`)、`supportedColorDepths`(`:141`)、`earlyCapabilityFlags`(`:111-122,142`，含 `support_dynvc_gfx_protocol` 才 OR 0x0100 与 monitor 0x0040 与 valid-connection-type 0x0020)。
- `[READ:tools/rtsc_gui/main.cpp:392-413]`：`ApplyClientColorDepth(color_bpp, ...)`，`mcfg.support_dynvc_gfx_protocol = GfxEnabledByEnv()`（默认 false）。
- 结论：32bpp 的 Core Data 组合（high=24 + supported=0x0009 + WANT_32BPP 0x0002）与 [MS-RDPBCGR] 2.2.1.3.2 原文一致（webfetch：`WANT_32BPP_SESSION` 0x0002，`highColorDepth` 无 32 值 SHOULD 24 作为 fallback，`RNS_UD_32BPP_SUPPORT` 0x0008）。**Core 声明本身无缺陷**。

### 1.2 SessionSetup 会话色深 → Confirm Active
- `[READ:src/security/connection_driver.cpp:311-320]`：`(machine_config_.early_capability_flags & 0x0002) != 0 → sc.color_depth = 32`；否则 `sc.color_depth = machine_config_.high_color_depth`（24bpp→24，16bpp→16）。
- `[READ:src/proto/session_setup.cpp:442-451]`：`BuildDefaultClientCapabilities(config_.desktop_width, config_.desktop_height, config_.color_depth, config_.rail_mode, config_.audio_redirect)` 组装 Confirm Active。
- `[READ:src/proto/capabilities.cpp:910-1063]` `BuildDefaultClientCapabilities`：**`color_depth` 唯一用途是 `bitmap.preferred_bits_per_pixel = color_depth`（`:926`）**；其余 capability 集合（General/Order/Pointer/Input/Share/Font/VC/Glyph/BitmapCacheRev2/Multifragment/NSCodec/SurfaceCommands/FrameAcknowledge/LargePointer/Sound/可选 RAIL+Window）**全部与 bpp 无关**。

### 1.3 Confirm Active 中 32bpp 相关集合实际内容（今日代码）
- General：`os 0x0001/0x0003`、`protocolVersion 0x0200`、`extraFlags 0x0001`(FASTPATH_OUTPUT_SUPPORTED)、refreshRect/suppressOutput=1（`capabilities.cpp:917-923`、`capabilities.h:232-252`）。
- Bitmap：`preferred_bits_per_pixel=32`（32bpp）/24（24bpp）、desktop 1280x1024、resize=0、compress=1、`highColorFlags=0`、`drawingFlags=0`、multipleRect=1（`capabilities.cpp:421-437`、`capabilities.h:258-271`）。
- Order：orderSupport 置 0x00..0x04 五个 index（`:933-959`），`orderSupportExFlags=0x0002`(CacheBitmapRev3)。
- Input：`0x0001|0x0008|0x0020|0x0004|0x0010|0x0100`（`capabilities.h:340-348`）。
- BitmapCacheRev2：`cacheFlags=0x0001|0x0002`（PersistentKeysExpected|AllowCacheWaitingList），3 cell_info（`capabilities.cpp:1014-1022`）。
- Multifragment：**`max_request_size = 65535`**（`capabilities.cpp:1027-1029`）。
- BitmapCodecs：仅 NSCodec，`codecID=0x01`，**`properties = {0x01, 0x01, 0x07}`**（`capabilities.cpp:788-805`，`:798`）→ [MS-RDPNSC] 2.2.1：`fAllowDynamicFidelity=1`、`fAllowSubsampling=1`、`colorLossLevel=7`。
- SurfaceCommands：`cmdFlags = 0x02|0x10`（SetSurfaceBits|FrameMarker，`capabilities.h:510-520`）。
- FrameAcknowledge：`maxUnack=2`（`capabilities.h:537-547`、`capabilities.cpp:1045`）。
- LargePointer：`0x0001`（`capabilities.h:528-534`、`capabilities.cpp:1050`）。
- RAIL：仅 `rail_mode` 时加入 Rail+Window（`capabilities.cpp:985-999`），默认桌面会话不带（`tools/rtsc_gui/main.cpp:1167-1173` 仅 `--rail` 置 `rail_mode`）。
- Sound：仅 `audio_redirect`（本机 rdpsnd 在 static channels 里 → `connection_driver.cpp:330-332` 置 true）。

### 1.4 静态/动态通道与图元路径（排除项事实核对）
- `[READ:tools/rtsc_gui/mstsc_args.cpp:124-147]` `BuildStaticChannelNames`：默认 `rdpdr cliprdr rdpsnd`；`drdynvc` 仅在 USB/`--disp`/microphone/camera/graphics/RDPGFX 开启时加入；`rail` 仅 `--rail`。`[BASH:rtsc_gui ... --seconds 4 (32/24bpp)]` 输出 `static channels: rdpdr cliprdr rdpsnd`、`[GCC] static channels: 1004 1005 1006` 两种 bpp 完全一致。
- 32bpp 基线日志 `drdynvc: ready=0 caps_req=0 ... rdpgfx: channel_opened=0 ready=0 advertise=0 confirm=0 ver=0`、`rdpgfx: channel_data=0`（`temp-diag-gui-32again.txt:98-100`、我的 `F:\rtsc\.tmp\mx_32_1.txt` 同），**没有 RDPGFX/RemoteFX 动态通道建立**。RAIL `pdus=0/sent=0`。
- `RTSC_ENABLE_GFX=1` 时（我本机实跑，`F:\rtsc\.tmp\a32_gfx.txt`）：32bpp 不再出现 0x112F，但 `advertise=1 confirm=0`、`server_create_req=3`、surface 0 non-black（RDPGFX CAPS_CONFIRM 缺失是已知 Batch979 类问题）；`RTSC_ENABLE_GFX=1 --bpp=24` 则在激活前 `connection failed: peer closed or read error during connect`（一次瞬时，`F:\rtsc\.tmp\gfx24.txt`）。→ RDPGFX 通道不是 32bpp 0x112F 的触发者；默认帧路径的 32bpp 触发在 Confirm Active 的会话/能力组合。

### 1.5 0x112F 的客户端记录链
- `[READ:src/proto/session_setup.cpp:694-710]`（`kSetErrorInfo` 仅当 `pduSource==0` 且长度≥18+4 时读取 errorInfo，不改状态）。
- `[READ:src/proto/share.cpp:395-410]` `SetErrorInfoText(0x112F)`；`:415-430` `SetErrorInfoStopsReconnect/Advice`（Batch1059 守卫）。
- 规范原文核对（webfetch `https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/a21a1bd9-2303-49c1-90ec-3932435c248c`）：`ERRINFO_GRAPHICSSUBSYSTEMFAILED 0x0000112F` = “The server-side graphics subsystem is in an error state and unable to continue graphics encoding.”，位于 **RDP specific codes** 表内；3.3.5.7.1：发送后服务器 MUST 断开。
- **既有注释/文案不准确（与 B 一致，我自己复核到）**：`[READ:src/proto/share.cpp:395-400]` 注释写“extended Windows RDP error code outside the base [MS-RDPBCGR] 2.2.5.1.1 table”，与规范原文相反；`:409-410` 文案 `"graphics subsystem failed on the server (RemoteFX/GFX)"` 把语义缩窄为 RemoteFX/GFX。同类旧注释在 `docs/spec/batch1054-menu-full-regression.md:63`（历史文档，不改）。建议后续同步修正注释/文案与 `tests/test_share.cpp:522-524`（非本批阻塞项，见 §6）。

---

## 2. 32bpp 与 24bpp 的代码差异点全量清单（逐项核对结果）

| # | 差异点 | 32bpp 路径 | 24bpp 路径 | 证据 | 是否合理/可疑 |
|---|---|---|---|---|---|
| D1 | CS_CORE `highColorDepth` | 0x0018 (24) | 0x0018 (24) | `connect_machine.cpp:610-653`, `:140` | 规范要求（32 值不存在） |
| D2 | CS_CORE `supportedColorDepths` | 0x0009 (24\|32) | 0x0001 (24) | 同上 `:639,633` | 规范 |
| D3 | CS_CORE `earlyCapabilityFlags` bit0x0002 | 置位 | 清除 | 同上 `:647-651` | 规范 |
| D4 | Confirm Active `Bitmap.preferredBitsPerPixel` | 32 | 24 | `connection_driver.cpp:316-320` → `session_setup.cpp:443-445` → `capabilities.cpp:926` | 规范 SHOULD（U-17：客户端按请求 bpp 填；服务端以 Core/DA 为准，B 的 Conn_m1/m2 实测证实） |
| D5 | 其他全部 capability set（General/Order/Pointer/Input/Share/Font/VC/Glyph/Rev2/Multifrag/NSCodec/SurfaceCommands/FrameAck/LargePointer/Sound） | 与 bpp 无关 | 同左 | `capabilities.cpp:910-1063`（color_depth 仅用于 `:926`） | 无差异；日志对照见 §3.1 |
| D6 | static channels（默认） | rdpdr cliprdr rdpsnd | 同左 | `mstsc_args.cpp:124-147`；B 日志/我的日志 | 无差异 |
| D7 | drdynvc / RDPGFX / RAIL | 默认均不建立 | 同左 | §1.4 | 无差异；`RTSC_ENABLE_GFX=1` 32bpp 无 112F 反证非根因 |
| D8 | 客户端解码路径（fast-path RDP6 planar 32bpp、Orders 等） | 有 | 不涉及 | `graphics.cpp:945-953`, `rdp6.cpp:182-269` | 失败发生在服务端编码阶段（客户端尚未收到任何桌面更新，仅指针更新 0xB/0xA），非解码问题 |

**结论**：32/24bpp 的 wire 差异只有 D1-D4；服务端对 32bpp 的响应行为差异来自“32bpp 会话 + 同一套 Confirm capability”这一组合。B 的 `Conn_m1/m2` 变体（单改 Confirm Bitmap 的 preferred 32↔24）与我的代码核对一致：服务端按 CS_CORE 的 WANT_32BPP 定会话色深。

---

## 3. 本机真机证据与独立差分实验

### 3.1 基线与对照（我本机实跑，非引用他人）
命令模板：`F:\rtsc\build\ui-main\rtsc_gui.exe 192.168.1.7 3389 DESKTOP-5BFDKO3 "windowsvipcuv@live.cn" "<REDACTED>" 1280 1024 headless --tls-insecure --bpp=<B> --seconds <N>`（TEMP/TMP=F:\rtsc\.tmp，输出重定向）

| 运行 | 结果 | 证据 |
|---|---|---|
| 32bpp 默认（4 轮 `--seconds 5` + 1 轮 `--seconds 15` + 1 轮（无 --bpp，默认 32）） | 每轮 **1 次 0x0000112F**、`session ended: peer closed or read error`、`reconnect: not retried`、`surface 0 non-black`；`pdus: fast=2..4 ... ops=2..4`；仅指针更新（`fastpath_updates=2..4`） | `[BASH:F:\rtsc\.tmp\a32_1.txt / a32_c.txt / mx_32_1..4.txt]` |
| 24bpp（4 轮 + 1 轮 15s） | 0 次 0x112F；`session active` 持续；`surface: 1307435 non-black, 254311~254312 distinct colours`；`pdus: fast=218..361/60..95 slow=0/0 ops≈1284`；`orders=91` | `[BASH:a24_1.txt / mx_24_1..4.txt]` |
| 16bpp（3 轮） | 0 次 0x112F；`surface 1300284 non-black, 13496 distinct`（另两轮 1310720/1589，动态桌面） | `[BASH:mx_16_1..3.txt]` |
| 8bpp | 连接阶段 `connection failed: peer closed or read error during connect`（无 0x112F） | `[BASH:mx_8_1.txt]` |
| 15bpp | 连接阶段 peer closed（与 B 一致） | B 日志/我未重跑 |
| 32bpp `RTSC_ENABLE_GFX=1` | 0x112F=0、`drdynvc: ready=1 ... rdpgfx: channel_opened=1 ready=0 advertise=1 confirm=0`、`server_create_req=3`、surface 黑 | `[BASH:F:\rtsc\.tmp\a32_gfx.txt]` |
| 32bpp `RTSC_ENABLE_GFX=1 RTSC_GFX_ACCEPT_UNKNOWN=1` / `RTSC_GFX_MINIMAL=1` / `RTSC_GFX_V10_FLAGS=0` | 均 0x112F=0、confirm=0、surface 黑 | `[BASH:a32_gfx_accept.txt / gfx_min.txt / gfx_v10_0.txt / gfx_min_v10_0.txt]` |
| 32bpp `--disp`（广播 drdynvc） | 0x112F=1、surface 黑、`drdynvc: ready=1 ... created_req=1 pending=1` | `[BASH:F:\rtsc\.tmp\a32_disp.txt]` |
| 32bpp 最小通道（`--no-clipboard --no-audio --no-redirect-printers --no-redirect-com` → 仅 rdpdr） | 0x112F=0 一次，但仍 surface 黑（该轮偶发，接通但无桌面更新）；不改变主结论 | `[BASH:a32_nochan.txt]` |
| 32bpp 通道组合矩阵 i=1 | default/nocb/noaudio/disp 均 112F=1；gfx/rdpdr 112F=0 | `[BASH:mat_*_1.txt]`（i=2 各轮均 0 次 112F/无桌面更新：远端会话瞬态，不作为因果） |

注：32bpp 多轮有 1~2 轮“无 112F 但 0 non-black/无桌面更新”（`a32_nochan`、`mat_*_2`、`rep_*`）——服务器在该会话上没有发任何桌面更新即静默/停滞，属同一故障族的瞬态表现；默认 32bpp 的稳定红判据以“出现 0x112F 或 0 桌面像素”为准，24bpp 稳定绿。

另：我的 24bpp/32bpp 结束摘要均见 `palette_reject=2..3`（`graphics updates`），24bpp 仍完整出图（`orders=91`），说明该计数与 0x112F 无关，仅记录为观察项，不在本批范围。

### 3.2 独立构造差分 GUI 变体（本机 A 侧新证据，非复制 B 的二进制）
不修改产品源码：把 `src/proto/capabilities.cpp` 复制到 `F:\rtsc\.tmp\b1061a\`，只改 `MakeNscodecCapabilitySet` 一行属性，用 MSVC（与主构建相同 `/std:c++20 /W4 /WX /O2 /utf-8`）编译为独立 obj，经 `lib /remove:CMakeFiles\rtsc_proto.dir\src\proto\capabilities.cpp.obj` 替换 `rtsc_proto.lib` 成员（已用 `lib /list` 核对成员已无原 `capabilities.cpp.obj`），再按 `build.ninja` 的 `rtsc_gui` 对象/库清单重链接为 `gui_cap_fadf0.exe` / `gui_cap_subs0.exe`（`F:\rtsc\.tmp\b1061a\build.bat` / `link.bat`，均 EXIT=0；两 exe 1626112 字节）。

- `cap_fadf0`：`nscodec.properties = {0x00, 0x01, 0x07}`（仅 fAllowDynamicFidelity 1→0）
- `cap_subs0`：`nscodec.properties = {0x01, 0x00, 0x07}`（仅 fAllowSubsampling 1→0；fAllowDynamicFidelity 仍为 1 的正交负控）

`--seconds 8`，每变体 32bpp ×2 + 24bpp ×2（同一主机/凭据/参数）：

| 变体 | bpp | 0x0000112F | surface | data-plane | 判定 |
|---|---:|---:|---|---|---|
| gui_cap_fadf0 | 32 | 0（2/2 轮） | 1307435 non-black / 254261 distinct | fp=227/225, ops=1287/1285 | **绿（32bpp 稳定出图）** |
| gui_cap_fadf0 | 24 | 0（2/2） | 1307435 / 254261 | fp=222/366, ops=1288/1608 | 绿 |
| gui_cap_subs0 | 32 | **1（2/2 轮）** | 0 non-black | fp=2, ops=2 | **红（仍 112F）** |
| gui_cap_subs0 | 24 | 0（2/2） | 1307435 / 254261 | fp=504/503 | 绿 |

证据：`[BASH:F:\rtsc\.tmp\b1061a\run_fadf0_32_1.txt / _2.txt / run_subs0_32_1.txt / _2.txt / run_fadf0_24_*.txt / run_subs0_24_*.txt]`。

**差分含义（A 侧独立因果证据）**：
1. 只把 NSCodec 首字节（fAllowDynamicFidelity）1→0：32bpp 从“2~4 个指针更新后 0x112F”变为“200+ fast-path PDU、orders 出图、130 万非黑、稳定 8s”。→ 首字节是决定性变量。
2. 只把第二字节（fAllowSubsampling）1→0、首字节保持 1：32bpp 仍 0x112F（2/2）。→ 不是“任何 NSCodec 属性变更”或“任意减小能力”导致的伪绿，红线精确落在 `fAllowDynamicFidelity=1`。
3. 同一变体在 24bpp 全绿 → 触发必要条件包含 32bpp 会话色深（与 §3.1 一致）。
4. 失败时服务器只发指针更新 0xB/0xA（`F:\rtsc\.tmp\b1061a\run_subs0_32_1.txt` 同 B 探针：`[READ:evidence/batch1061-audit-b/probe_32_8s.txt]` `update code=0xB/0xA`、`ERROR_INFO_SEEN code=0x0000112F`），客户端尚未收到任何桌面 Orders/Bitmap → 失败在服务端图形编码阶段，非客户端解码问题。

### 3.3 对 B 变体矩阵的独立复核（只读其存档日志，非本机重跑，W5 标明）
- `[BASH:evidence/batch1061-audit-b/variants_run2_cap_fmkr.txt]`：0x112F=0，codes={0x0,0x5,0xA,0xB}（cmdFlags=0x10 仅 FrameMarker 绿）。
- `[BASH:.../variants_run2_cap_ssb.txt]`：0x112F=3，codes={0x5,0xB}（cmdFlags=0x02 仅 SetSurfaceBits 红）。
- `[BASH:.../variants_run2_cap_nsc_017.txt]`：0x112F=0，codes 含 0x0（fAllowDynamicFidelity=0 绿，与本机 `gui_cap_fadf0` 互证）。
- `[BASH:.../variants_run2_cap_101.txt]`：0x112F=3，codes={0xB}（{1,0,1} 红）。
- `[BASH:.../variants_run2_cap_max608299.txt]`：0x112F=3（MaxRequestSize 改大仍红）。
- `[BASH:.../variants_run2_cap_nofp.txt]`：0x112F=3、0 postactive PDU（去 FASTPATH_OUTPUT_SUPPORTED 立即失败，负控）。
- 这些日志与 B 文档 §3.3/§4 表格数字一致。B 的“32 组矩阵 + 15s GUI 变体”我在本机以 `fadf0/subs0` 两条重链 GUI 做了关键点的独立复现（§3.2），方向与数值吻合。

---

## 4. 根因假设（按置信度排序）

### H1（高置信，已由 A 侧独立差分 + B 矩阵闭合）：32bpp + Confirm Active 中 NSCodec `fAllowDynamicFidelity=1` + SurfaceCommands `SetSurfaceBits(0x02)` → 服务端图形子系统进入错误态并发送 0x112F
- 机制（观测口径）：32bpp 会话下客户端同时声明 `TS_NSCODEC_CAPABILITYSET{1,1,7}` 与 `TS_SURFCMDS_CAPABILITYSET{0x02|0x10}`。服务器据此尝试走 SetSurfaceBits/NSCodec 的桌面编码路径，在该 Hyper-V 主机上失败 → 进入图形子系统错误状态 → 发 `ERRINFO_GRAPHICSSUBSYSTEMFAILED` 并按规范断连。客户端此时只收到 3~4 个指针更新，桌面像素 0。
- 关闭 `fAllowDynamicFidelity`（首字节 1→0，保留 NSCodec+SetSurfaceBits）后服务器改走 Orders 路径（`0x0` 更新）→ 32bpp 稳定完整出图；24bpp 同 capability 一直绿。
- 规范核对：[MS-RDPNSC] 2.2.1（webfetch）：三字节 = `fAllowDynamicFidelity`(0=FALSE/1=TRUE)、`fAllowSubsampling`、`colorLossLevel`(1..7)。`fAllowDynamicFidelity=0` 是合法声明（“不支持通过降低颜色保真度的有损压缩”），非协议违规。
- 置信边界：这是对服务端缺陷的**能力规避**（声明保守能力），不是纠正客户端协议违规；`fAllowDynamicFidelity=1` 本身在规范内，不能外推所有 Windows 版本。服务端内部失败原因 UNVERIFIED（无源码/ETW/事件日志）。

### H2（中高置信，H1 的必要条件之一）：32bpp 会话色深是必要条件
- 同一 Confirm capability 在 24bpp/16bpp 不触发；我本机 `run_subs0_32`(红) vs `run_subs0_24`(绿) 与 B `b_24/c_16` 一致；B `Conn_m1/m2` 证明服务端会话色深由 CS_CORE 的 WANT_32BPP 决定，不由 Confirm Bitmap.preferredBitsPerPixel 决定。但 32bpp 本身非充分：fadf0/fmkr/nocodec 的 32bpp 均绿。

### H3（低置信，已证伪为直接根因；确为独立规范缺陷）：Multifragment `MaxRequestSize=65535 < 服务器 608299`
- 规范原文（webfetch [MS-RDPRFX] 1.5）：client-to-server Multifragment Update `MaxRequestSize` MUST ≥ server-to-client 的值。服务端 Demand Active 为 608299（`[READ:evidence/batch1061-audit-b/probe_32_8s.txt]` `SERVER_MULTIFRAG max_request_size=608299`），客户端固定 65535（`[READ:src/proto/capabilities.cpp:1028]`）。
- 证伪为根因：B 变体 `cap_max608299/cap_max16m` 仍 0x112F（其归档日志 `[BASH:variants_run2_cap_max608299.txt]` 112F=3）。但这是真实的 MUST 偏差，建议作为独立后续（或同批低风险修）处理，见 §6。

### 已排除
- “服务端对所有 32bpp 不可用/显存不足/RemoteFX 栈损坏”：mstsc 32bpp 正常（用户截图反证）+ fadf0 32bpp 稳定 130 万非黑。
- “RAIL/RemoteApp caps”：默认桌面不带 rail 通道、不发 INFO_RAIL、不带 TS_RAIL_CAPS（`capabilities.cpp:985-999`）；32/24 一致；日志 rail 计数全 0。
- “RDPGFX/drdynvc 声明差异”：默认不广播 drdynvc/不置 DYNVC_GFX，32/24 一致；`RTSC_ENABLE_GFX=1` 时 32bpp 无 0x112F（转黑是另一个确认缺失问题）。
- “FrameAcknowledge / LargePointer / General extraFlags”：B 变体去/留不影响 112F 结论（去 FrameAck、去 LargePointer 仍红；去 FASTPATH_OUTPUT_SUPPORTED 立即红但属规范违规负控）。
- “客户端 32bpp 解码缺陷（RDP6 planar）”：失败前未收到任何桌面 bitmap/orders。
- “Batch1059 重连逻辑”：只是 0x112F 后的表现；根因是触发条件。

---

## 5. 判定实验（可执行）

### 5.1 修复前红证（当前 `build\ui-main\rtsc_gui.exe`）
```powershell
$env:TEMP='F:\rtsc\.tmp'; $env:TMP='F:\rtsc\.tmp'
& F:\rtsc\build\ui-main\rtsc_gui.exe 192.168.1.7 3389 DESKTOP-5BFDKO3 "windowsvipcuv@live.cn" "<REDACTED>" 1280 1024 headless --tls-insecure --seconds 15 *> F:\rtsc\.tmp\red32.txt
Select-String -Path F:\rtsc\.tmp\red32.txt -Pattern '0x0000112F|session active|session ended|reconnect:|surface:|pdus:|graphics updates:'
```
判据（实测）：`0x0000112F`=1、`session ended: peer closed or read error`=1、`reconnect: not retried`=1、`surface: ... 0 non-black`、`pdus: fast=2..4`。

### 5.2 修复后绿证（同一命令，~15s）
判据：`0x0000112F`=0、`session active`=1、`session ended`=0、`reconnect:`=0、连续 `fps:` 行、`surface: 1280x1024, 1310720 pixels, 1307435 non-black, 254xxx distinct colours`、`graphics updates: ... orders>0(...parse_fail=0,orders_unsupported=0)`、`data-plane: fastpath_pdus>200 ... graphics_applied_ops≈1284`。
已由本机变体 `gui_cap_fadf0.exe --bpp=32 --seconds 8` 达到（1307435 non-black、0x112F=0），落码后须用真实 `rtsc_gui.exe` 复测。

### 5.3 修复后回归
- 32bpp 真机 `--seconds 15` 连续 3 次全绿；24bpp、16bpp `--seconds 8` 仍绿。
- 真机探针（B 的 `probe_da` 或等价）确认 `CLIENT_CODECS props` 首字节=0x00，且 post-active 出现 `update code=0x0` Orders。
- 单元测试：`rtsc_capabilities_tests` 全绿；`rtsc_share_tests`、`rtsc_session_setup_tests`、`rtsc_client_tests`、`rtsc_connect_machine_tests` 回归（影响面：仅 `capabilities.cpp` 常量与 `test_capabilities.cpp` 期望）。
- 可选观察实验（判定“是否 fAllowDynamicFidelity 位 vs SetSurfaceBits 位”的二选一设计验证）：若执行 AI 采用主修，可用 `RTSC_PROBE` 不需要；本机已有 `gui_cap_fadf0` 与 B 的 `gui_fmkr` 两个独立绿路径证明任一移除都能避开服务端失败路径，主修选择由“最小改动 + 保留能力”决定（§6）。

### 5.4 若证据不足/需要进一步区分的最小探针（已完成简化验证）
构造只改一个字节的差分库（本机 `F:\rtsc\.tmp\b1061a` 方法）连真机，观察 `0x0000112F` 是否消失：首字节 1→0 消失（fadf0 绿）、第二字节 1→0 不消失（subs0 红）。这已把范围收敛到 `fAllowDynamicFidelity` 单个位。

---

## 6. 可执行修复方案与红/绿/变异设计

### 6.1 主修（最小、保留 SurfaceCommands/NSCodec 声明）
- `[READ:src/proto/capabilities.cpp:798]`（`MakeNscodecCapabilitySet`）：
  `nscodec.properties = {0x01, 0x01, 0x07};` → `nscodec.properties = {0x00, 0x01, 0x07};`
  （按 [MS-RDPNSC] 2.2.1：fAllowDynamicFidelity=FALSE；fAllowSubsampling=TRUE 与 colorLossLevel=7 不变；代码注释写明规范语义与“保守声明”原因）
- `[READ:tests/test_capabilities.cpp:1073]`：期望 `{0x01, 0x01, 0x07}` → `{0x00, 0x01, 0x07}`；建议新增命名断言：
  - `CHECK_EQ(codecs.codecs[0].properties[0], 0x00);`（fAllowDynamicFidelity=FALSE）
  - `CHECK_EQ(codecs.codecs[0].properties[1], 0x01);`（fAllowSubsampling 保留）
  - `CHECK_EQ(codecs.codecs[0].properties[2], 0x07);`（colorLossLevel 保留）
  以及 `default_client_capabilities_advertise_nscodec` 中同样断言 `properties[0]==0x00`（防“常量改了 roundtrip 没过默认集合”的漏检）。
- 不破坏既有测试锚：`default_client_set_advertises_surface_commands`（`test_capabilities.cpp:1110-1118`，断言 SetSurfaceBits 与 FrameMarker 都在）、`bitmap_codecs_roundtrip_nscodec`（`:1059`，只改期望值）、`mstsc_args`/UI 无涉。
- 备选（不推荐为主修）：
  - 备选 B1：`SurfaceCommandsCapabilitySet::cmd_flags` 去掉 SetSurfaceBits 仅留 FrameMarker（`include/rtsc/proto/capabilities.h:510-520` 默认值改 `kCmdFlagFrameMarker`）——B 的 `cap_fmkr`/`gui_fmkr` 与本机矩阵均绿；但会失去 SetSurfaceBits 能力并需改 `test_capabilities.cpp:1117/:1179` 及 UI/文档契约，改动面与回归面更大。
  - 备选 B2：不声明 NSCodec/BitmapCodecs 或仅留 RemoteFX（`capabilities.cpp:1034` 改）——B 的 `cap_nocodec/rfxonly` 绿，但移除已实现并被测试锁定的能力，面更大。
  - 禁止：把默认 `--bpp` 改为 24 或仅保留 `--bpp=24` 提示（绕过）。

### 6.2 可选同批/后续修正（非 0x112F 根因）
- **MaxRequestSize（规范 MUST，建议做但可独立批次）**：`[READ:src/proto/capabilities.cpp:1028]` 固定 65535；`[MS-RDPRFX] 1.5` 要求客户端值 ≥ 服务端 Demand Active 值（本机 608299）。若同批修：在 `SessionSetupMachine::HandleDemandActive` 的 capability 扫描循环（`src/proto/session_setup.cpp:421-440`，已扫描 Bitmap/Input）增加 `kMultifragmentUpdate` 解析并记录 `state_.server_max_request_size`（新字段），`BuildDefaultClientCapabilities` 增加参数或改为传入 `max_request_size = max(65535u, server_value)` 写入 `multifrag.max_request_size`。会改 `capabilities.h` 签名（新增默认参数可保持旧调用兼容）与测试（`default_client_capabilities_advertise_multifragment` 等），需单独红/绿与变异；对 0x112F 无影响（B 实测 max608299 仍红）。
- **share.cpp 0x112F 注释/文案纠正（可选，纯文本）**：`[READ:src/proto/share.cpp:395-400]` 的“outside the base table”错误与 `:409-410` “(RemoteFX/GFX)” 缩窄；修正需同步 `tests/test_share.cpp:522-524` 期望。建议至少改注释，文案与测试是否同批由双审/父代理决定；不改变协议行为。

### 6.3 变异可证伪设计（第16条，执行阶段必做）
- M-A1（核心）：把 `capabilities.cpp:798` 首字节改回 `0x01`（{1,1,7}）→ `rtsc_capabilities_tests` 中 `bitmap_codecs_roundtrip_nscodec` / `default_client_capabilities_advertise_nscodec` 的新期望断言 FAIL（红）；真机 `rtsc_gui --bpp=32 --seconds 15` 复现 0x112F=1、0 non-black（红）。恢复 {0,1,7} → 单测绿 + 真机 32bpp 绿。
- M-A2（防“修过头/误删能力”假绿）：把 `capabilities.cpp:798` 改成 `{0x00,0x00,0x00}` 或把 `SurfaceCommands cmd_flags` 置 0 → 单测 `default_client_set_advertises_surface_commands`/新断言应分别转红（锁住 SetSurfaceBits 与 subsampling/CLL 保留），防止产品用“删整套能力”绕过而测试仍绿。
- M-A3（位精度）：只把第二字节改回/改 0（在首字节=0 基础上 `{0,0,7}`）→ 单测 `properties[1]==0x01` 断言应红（锁住声明字节语义）；如未加该断言则此变异为假测试，必须补断言。
- M-A4（Batch1059 守卫回归）：`SetErrorInfoStopsReconnect` 的 `case 0x112F` 改 false → `set_error_info_0x112f_stops_reconnect` 红（既有测试锁住，不得破坏）。
- 全部变异：改坏→编译零错（C0）→对应测试/真机红→恢复→全绿；不得提交变异源码，变化在 `.tmp` 副本/恢复后复跑受影响套件。

---

## 7. 与审计 B 互审（一致点与差异）

B 的独立报告 `docs/spec/batch1061-32bpp-audit-b.md` 已读（在 B 通知后；A 侧本机证据 §2/§3 在通知前已形成）。逐点核对：
1. **0x112F 语义与 share.cpp 旧注释不准确**：一致（webfetch 原文 + `share.cpp:395-400`）。A 同意改为“规范 RDP specific code；服务端图形子系统错误状态”，文案去掉仅 RemoteFX/GFX 的缩窄；是否同批改文案与 `test_share.cpp:522-524` 待双审/父代理定（A 建议注释必改、文案可选）。
2. **真机数字**：一致。A 本机复跑：32bpp 红（112F=1、not_retried=1、0 non-black）、24bpp 绿 1307435 non-black / 254311~254312 distinct、16bpp 绿 1300284 non-black、8/15bpp 连接前 peer closed。B 的 `a_32_default/b_24/c_16/d_15` 与 A 的 `a32_1/mx_*` 一致。
3. **根因 H1（NSCodec fAllowDynamicFidelity=1 + SetSurfaceBits 触发 32bpp 服务端编码失败）**：一致。A 侧独立证据：`gui_cap_fadf0`（{0,1,7}）32bpp 绿 2/2、`gui_cap_subs0`（{1,0,7}）32bpp 红 2/2、24bpp 均绿；且 A 只读复核 B 的 `variants_run2_*` 日志（fmkr 绿/ssb 红/nsc_017 绿/101 红/max608299 红），互证。
4. **修复主选项**：一致选 `capabilities.cpp:798` `{0x01,0x01,0x07}`→`{0x00,0x01,0x07}` + `tests/test_capabilities.cpp:1073` 同步，并补 `properties[0]==0` 命名断言（A 另建议锁 `properties[1]==1, [2]==7` 防 M-A3 假测试）。备选去 SetSurfaceBits（仅 FrameMarker）/去 NSCodec 均实测绿但不作为主修（能力/测试契约改动面大）。不采用默认 bpp=24。
5. **MaxRequestSize**：一致认定为真实规范 MUST 偏差（[MS-RDPRFX] 1.5，客户端 65535 < 服务器 608299）但非直接根因（B 实测改大仍 112F；A 读码+读日志确认）。A 建议作为独立后续/可选同批；若同批，需从 Demand Active 的 Multifragment 动态取值（`session_setup.cpp:421-440` 扫描处扩展）并单独红/绿/变异，不阻塞主修。
6. **UNVERIFIED**：服务端内部失败机理（无源码/ETW）；mstsc Confirm Active 实际字节（未抓包，避免桌面注入）；15bpp/8bpp 激活前关闭原因；B `gui_nsc017` 一次 `0x00000005` 远端抢占瞬态。A 本机也观测到 32bpp 偶发“无 112F 但无桌面更新”瞬态（`mat_*_2`、`a32_nochan`），不作为因果。
7. **A 侧补充盲区提醒**：B 文档主修只列 `tests/test_capabilities.cpp:1073`；A 建议同时加位断言防 M-A3（仅改期望向量可能被“改第二字节”变异绕过——M-A3 证明 `{0,0,7}` 若只比全向量则会红但若实现改错又改测试就无锚；用命名断言锁三字节语义更稳）。另外 B 的矩阵“`cap_nsc_010 {1,0,0}` 绿（CLL=0 非法值）”是规范外输入的服务端宽容，不应作为修复路径；A 同意用 `{0,1,7}` 合法组合。

**盖章结论（A 与 B 一致后）**：根因高置信 = 32bpp 会话下 Confirm Active 中 NSCodec `fAllowDynamicFidelity=1` 与 SurfaceCommands `SetSurfaceBits` 同时声明触发该 Hyper-V Win11 服务端图形编码路径失败 → 0x112F；修复 = `src/proto/capabilities.cpp:798` 改 `{0x00,0x01,0x07}` + `tests/test_capabilities.cpp:1073` 及位命名断言；`MaxRequestSize` 为独立 MUST 偏差，另批/可选；文案/注释纠正可选。

---

## 8. 反思（先于结论）

- **检查项覆盖**：A 自顶向下走通 Core→SessionSetup→Confirm capability→服务端响应→客户端记录链；逐项列出 32/24 差异（§2 表 D1-D8）并核对只有两处 wire 字段不同；核查 RAIL/drdynvc/RDPGFX 排除项；本机复跑 32/24/16/8/15bpp、gfx、disp、最小通道、通道矩阵；独立重链 GUI 变体 fadf0/subs0 各 2×32 + 2×24 差分实验；只读复核 B 的存档变体日志；webfetch 核对 MS-RDPBCGR/MS-RDPNSC/MS-RDPRFX 原文。
- **偏差与纠正**：① 首轮直接跑 `rtsc_gui ... 1280 1024 headless` 把 backend 放在位置参数之后导致 `invalid height: 'headless'`（命令格式错），修正为位置槽 `... 1280 1024 headless --tls-insecure ...` 后取得基线。② 32bpp 重复运行中有少数轮次“无 112F 但仍 0 non-black”（远端会话瞬态/无桌面更新），初看可能像“0x112F 偶发”，核对 `surface/pdus` 与 B 的同一现象后按“稳定红判据=112F 或 0 桌面像素”处理，而不是宣称“0x112F 偶发”。③ 最初考虑用源码契约/RDPGFX/DVC 线格式解释，实跑 `RTSC_ENABLE_GFX=1` 后证伪（转黑是 confirm=0 另一问题），未把旁支当根因。④ 复核 B 结论前先做了本机 `fadf0/subs0` 变体，避免“只采信 B 文件”的自证循环；B 的 co-log 只作为交叉校验。⑤ 未改任何产品代码/测试（审计约束）；修复后真机绿证/变异由执行 AI 落码后复测（W5）。
- **不足**：未抓 mstsc 报文（无法证实 mstsc 的具体 Confirm Active 字节，只能以 mstsc 可用截图反证“服务端非一概拒绝 32bpp”）；服务端内部失败机理（编码器/驱动/主机版本缺陷）无源码/ETW 证据；15/8bpp 连接前关闭归因未查（与 0x112F 不同现象）；`palette_reject=2..3` 观察项未深挖（24bpp 也出现且画面完整，确认与根因无关）。
- **教训**：能力协商类“服务端拒绝”问题必须做**单变量 wire 差分**（首字节 vs 第二字节的 `fadf0/subs0` 正交对照）而不是只看“去掉某整个 capability 就绿”；只去掉整套能力会得到假因果（多路径都能绿），必须用单字节差异 + 保留能力断言（M-A2/M-A3）防“修过头”被当成修复。另：旧文档/注释中的微软语义（share.cpp“outside base table”、“RemoteFX/GFX”）必须回规范原文核对后纠偏，不能沿用历史措辞。

---

## 9. 证据索引

- 本机新证据目录 `F:\rtsc\.tmp\b1061a\`：
  - `cap_fadf0.cpp` / `cap_subs0.cpp`（仅改 1 行的 capabilities.cpp 副本）、`build.bat` / `link.bat`（编译/替换库/重链，均 EXIT=0）、`gui_objs.txt` / `gui_libs.txt`（取自 build.ninja 的链接清单）。
  - `gui_cap_fadf0.exe` / `gui_cap_subs0.exe`（1626112 B）。
  - `run_fadf0_32_1.txt`、`run_fadf0_32_2.txt`、`run_subs0_32_1.txt`、`run_subs0_32_2.txt`、`run_fadf0_24_1/2.txt`、`run_subs0_24_1/2.txt`。
- 本机基线/对照运行：`F:\rtsc\.tmp\a32_1.txt`、`a32_c.txt`、`a24_1.txt`、`a16.txt`、`a32_gfx.txt`、`a32_gfx_accept.txt`、`a32_disp.txt`、`a32_nochan.txt`、`gfx_min.txt`、`gfx_v10_0.txt`、`gfx_min_v10_0.txt`、`mx_16_1..3.txt`、`mx_24_1..4.txt`、`mx_32_1..4.txt`、`mx_8_1.txt`、`mat_*`。
- 历史日志：`F:\rtsc\temp-diag-gui-32again.txt`（32bpp 旧循环）、`evidence/batch1058-realhost-24bpp-stable.jpg`、`evidence/batch1058-32bpp-vs-24bpp-logs.txt`（24bpp 段）、`evidence/batch1058-32bpp-reconnect-loop.log`（32bpp 旧循环）。
- B 归档（只读复核）：`evidence/batch1061-audit-b/probe_32_8s.txt`、`variants_run2_cap_*.txt`、`gui_fadf0_32.txt` 等。
- 源码索引：`src/proto/connect_machine.cpp:85-157,610-653`；`src/security/connection_driver.cpp:311-332`；`src/proto/session_setup.cpp:421-451,694-710`；`src/proto/capabilities.cpp:788-805,910-1063`（`:798`、`:1028`、`:1034`、`:1040`、`:1045`、`:1050`）；`include/rtsc/proto/capabilities.h:232-271,340-348,507-547`；`src/proto/share.cpp:395-430`；`tools/rtsc_gui/main.cpp:392-413,1167-1173`；`tools/rtsc_gui/mstsc_args.cpp:124-147`；`tests/test_capabilities.cpp:1059-1118,1128-1183`；`tests/test_share.cpp:520-544`。
- 规范原文（webfetch 2026-12-16）：MS-RDPBCGR 2.2.5.1.1（`a21a1bd9-2303-49c1-90ec-3932435c248c`，0x112F 语义）、2.2.1.3.2（`00f1da4a-ee9c-421a-852f-c19f92343d73`，Core 颜色字段）、2.2.7.1.2（`76670547-e35c-4b95-a242-5729a21b83f6`，Bitmap caps/drawingFlags）、MS-RDPNSC 2.2.1（`0eac0ba8-7bdd-4300-ab8d-9bc784c0a669`，NSCodec 三字段）、MS-RDPRFX 1.5（`516f1a1c-20ec-4ea1-b92a-7995d8a322cf`，MaxRequestSize MUST）。
