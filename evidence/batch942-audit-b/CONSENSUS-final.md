# batch942 审计终版共识（AI-1 × AI-2 双审一致）

两份独立审计经五轮相互审计撮合后收敛。本文件为**唯一终版口径**，执行 AI 以此为准。
产品代码零修改（本轮所有工作只写 `evidence/batch942-audit-{a,b}/`）。

## 0. 盖章清单（四项全红证 + 变异对照）

| 编号 | 结论 | 红证 | 变异/对照（判别力） | 状态 |
|---|---|---|---|---|
| A-6 颜色交换假绿 | **已实证** | 原测试+通道交换 EXIT=0、66/69 checks（`test_d2d_render_path.cpp:312-316` SKIP 吞错、`:326-331` 只 NOTE） | 修复测试+通道交换 EXIT=1、2 failed；修复测试+正确实现 EXIT=0 | **双审盖章** |
| R15 无平移 | **已实证** | `view.cpp:242-315` 无平移输入、`view.h:23-39` 无偏移字段、`view.cpp:110-113` 原点钳 0；2x 时仅可见左上 1/4 | 四向矩阵 fix×fix=0 / fix×mut=1 / mut×mut=0 / mut×fix=1 | **双审盖章** |
| U4 文档-行为矛盾 | **已实证**（撤销 W5 降级） | 产品自写 .rdp：默认 `smart sizing:i:1`、fit=0 `:i:0`、zoom=2 fit=1 `:i:0`；usage(`main.cpp:239`) 称默认 1:1 | D 组：无凭据 -> 20s 超时无文件（证明是模态阻塞，非不可取证） | **双审盖章** |
| A-1/A-2/D1/H2/N4/N5/R5/R9-R14 | 沿用第三轮结论 | 见 `report-round3.md`、`probe-gate-run.txt`（FAIL=16/PASS=14） | 见第 3 节 | 双审一致（AI-1 侧 W5 采信，见 §7） |
| A-3 D2D 回退空 DIB | **已实证** | `probe-red-run.txt`：`P14 kept_last_frame=0`、`EXIT=1` | 变体探针（编译期变体 `window_win32_d2d.cpp` + `FAIL_AFTER`），产品零修改 | **已实证；实施路线待 owner（建议变体探针）** |

> A-3 的取证方式已核实为「编译期变体副本」，无需改产品即可复跑——
> 因此 §5 的「注入钩子」选项对 A-3 是多余的，建议直接裁为变体探针（见 §3.1 第 9 条、§5 第 1 项）。

## 1. U4 根因与取证方法（执行 AI 必读）

根因：`tools/rtsc_gui/main.cpp:1483-1504` 在 `missing_credentials && prompt_allowed` 时调
`ShowConnectionDialog`（模态），而 `--save-rdp` 的实现在 `:1734`，位于其后 → 无凭据时永远走不到。

取证命令（**必须补齐 user/password 占位**）：
```
rtsc_gui.exe <host> <port> <domain> <user> <password> [width height backend zoom fit] --save-rdp <path>
```
- 无凭据 -> 模态阻塞，永远不写文件（D 组已复现，`u4-dgroup-control.txt`）
- 补凭据 -> EXIT=0 且写出 .rdp（`u4-save-rdp-evidence.txt`、`u4-default.rdp`/`u4-fit0.rdp`/`u4-zoom2.rdp`）

**注意：`--save-rdp` 不建立连接**，user/password 只是绕过模态框的占位值，不会被验证。

## 2. 探针接口约定（避免执行 AI 再踩）

两个探针的传参方式不一致，这是历史遗留，执行阶段请照此传：

| 探针 | 传参方式 | 用法 |
|---|---|---|
| `a6_meta_probe.exe` | **命令行参数**（3 个） | `a6_meta_probe <binary> <red\|green> <log-path>` |
| `view_pan_variant_probe`（`view_pan_fix.exe`/`view_pan_mut.exe`） | **环境变量** | `RTSC_EXPECT=fix\|mut` |

两位审计都曾因传错而得到误导性 EXIT，记录在此防止复发。

## 3. 方案（执行 AI 按序实施）

### 3.1 必修缺陷（有红证）
1. **A-1 front 不完整**：脏行直写 `front_bits_`，删局部帧 swap。
   验收：`front_buffer_holds_a_complete_frame`——修复版 PASS / 故意做红变异体 FAIL。
   **必须同批改写 `tests/test_ui.cpp` 的 `win32_double_buffer_present_writes_back_then_swaps` 测试体**：
   该测试的三条结构守卫生硬断言了 bug 的设计，修复后必然失败（C0 红）。
   **按符号定位，不要按行号**（该文件正被其他代理修改，行号会漂移）：
   - `body.find("static_cast<uint8_t*>(back_bits_)")`
   - `body.find("std::swap(front_bitmap_, back_bitmap_);")`
   - `body.find("std::swap(front_bits_, back_bits_);", swap)`
   - 校验用：`body.find("static_cast<uint8_t*>(front_bits_)")`
   改法：改为断言「转换直接写 `front_bits_`」且「不存在 front/back swap」。
   （**不要用行号定位**：`tests/test_ui.cpp` 含 236 个非 ASCII 字符，
   在中文 locale 下 PowerShell 5.1 默认以 GBK 解码会吞掉 7 个 LF，导致行号偏移 7。
   权威行号为 2588/2599/2608，且 HEAD 与工作树一致、零位移；
   行号证据只能用 `git grep -n` 或 UTF-8 字节 LF 计数获取。）
2. **D1 非等比变形**：`view.cpp:70-72` 两轴独立 -> 改 `scale=min(sx,sy)` 居中黑边；**禁止反算**（`view.cpp:82-97` 提前 return，若复用 `:101-108` 反算会破坏等比性）。
   反算偏差实测（等比 fit + lround 后 `|sx-sy|`）：
   ```
   1080p maximized   5.787e-5   <- 契约主场景
   1440p maximized   4.340e-5   <- 契约主场景
   1920x1200->1080p  2.083e-4   <- 最坏
   1280x1024 windowed 1.953e-4  <- 最坏
   ```
   **注意：1080p/1440p 只有 4.3e-5~5.8e-5，最坏出现在 1920x1200 与 1280x1024**；
   测试不要只按主场景断言而漏掉最坏几何。
3. **H2 指针 1px→整屏 + N4/N5 坐标/热点（合并为一条，必须同批）**
   - 删 `graphics.cpp:378` 的 `coarse_dirty=true`（`coarse_dirty` 共 8 处赋值：`:341/:378/:391/:435/:454/:469/:484/:520`，消费者在 `:547`）
   - 同时把 `:373-377` 的脏区改成 `(x-hot_x-origin_x, y-hot_y-origin_y, w, h)`，与 `:2744-2745` DrawCursor 口径一致
   - **不同批会红**：只删 `:378` 而保留 `:373-377` 的桌面坐标标脏，PointerX 脏区会真实漏绘（coarse 掩盖消失后缺陷显形）。
4. **A-2 bar 不清/present 漏报**：`graphics.cpp:2296-2312` 整源脏时无条件清 4 条 bar；`:2367` present 并入 bar 区域。
5. **R14 性能**：端到端 `RenderTo -> PresentRect`，**>=4 带**，<16.7ms。
   实测：1080p 4t=7.174 / 1440p 4t=13.147 / 1920x1200 4t=6.767 / windowed 4t=6.448；
   反证：1440p 2 带 20.509 FAIL。备注：windowed 单线程 14.3–23.7ms 不稳，不得依赖 fast-path。
6. **A-6**：`test_d2d_render_path.cpp:312-316` 颜色不符必须 `CHECK_EQ` FAIL，SKIP 仅限 `PaintAndReadCentre` 返回 false。
7. **R15**：标「未实现」，禁止宣称 500% 可用；修复需加 `ViewTransform`/`ZoomState` 偏移字段 + 平移输入（AI-1 的 `view_pan_fix.cpp` 已证形状可行）。
8. **U4**：usage 文本与默认值二选一对齐（**两位审计均推荐改 usage 文本**，属产品行为决策需 owner 确认）。
   口径备注：U4 结论不依赖用户主观感受——`--save-rdp` 写出的是产品自身的配置快照，
   「usage 文本 vs 实际默认」的不一致是客观缺陷；用户是否因此误判属影响面评估，可另立项（W5）。
   **两种修复方案的代价对比（供 owner 裁决）**：

   | 方案 | 改动 | 风险 | 与代码设计意图的一致性 |
   |---|---|---|---|
   | **A. 改 usage 文本**（两位审计推荐） | 只改 `main.cpp:239` 的字符串 | 零行为风险，只影响 `--help` 输出 | 一致：`main.cpp:1611-1614` 注释明写「The default is FIT ... what mstsc calls smart sizing」 |
   | B. 改默认值为 1:1 | 改 `main.cpp:1631-1633` 的 `fit_arg` 默认 | 改变产品行为；所有用户默认视图从「整幅可见」变为「1:1 可能裁切」 | **矛盾**：与 `:1611-1614` 的设计注释直接冲突，且用户看到的内容会变 |

   → 选 B 需同时改写 `:1611-1614` 的设计说明并承认「默认裁切」，代价远大于 A。
9. **A-3 已有红证，实施路线随 §8#3 裁决**：A-3（D2D 回退画空 DIB）红证
   （`probe-red-run.txt`：`P14 kept_last_frame=0`、`EXIT=1`）。
   **补充事实**：A-3 的探针实现方式是「编译期变体副本
   `window_win32_d2d.cpp`，令 `Present()` 在 FAIL_AFTER 帧后返回 false」，
   即**不改产品代码也能取证**——所以「注入钩子」这一选项对 A-3 是多余的，
   建议按变体探针路线直接实施（证据已存，可复跑）。

### 3.2 已知限制（不修，写进契约）
- **R5/R12**：`graphics.h:129` 单 Rect 表示，1-D 分离 d=320 时面积放大 3.00x（下界）；2-D 对角 237.30x。契约写死基线「1-D 分离 d，包围盒 / 理想脏区并集」。
- **R11**（口径必须分水平/对角，否则自相矛盾）：
  - 水平 1px 移动：面积 `(w+1)*h < 2000` -> **w<=44 过**（44x44=1980 过，45x45=2070 不过）
  - 对角 1px 移动：面积 `(w+1)*(h+1) < 2000` -> **w<=43 过**（43x43=1936 过，44x44=2025 不过）
  - 契约须写死采用哪一种口径；默认以水平为准（与 `probe-gate-run.txt:25-28` 实测 32x32=1056=(33)*32 一致）。
- **A-4/A-5**：D2D 设备丢失与 DXGI 回读，W5。

### 3.3 断言前置守卫（否则假绿）
- §8#6/#7 必须先断言「dirty 面积 < 全屏面积」。产品版 coarse 令 dirty==全屏，`dirty_covers_painted` 恒真（`probe_e2e.out.txt:22-23`）。
- §8#8 `cursor_hotspot` 降级为 R6 修复后的回归断言（产品版 PASS 是 coarse 掩盖，`probe-gate-run.txt:56-61`）。

### 3.4 追加断言（AI-1 提出，已采纳）
- #13 `gdi_objects_do_not_grow_across_frames`（`GetGuiResources(GR_GDIOBJECTS)` delta==0）
- #14 `pointer_dirty_not_full_surface`
- #15 `present_rect_covers_every_painted_pixel`
- #16 `fit_downscale_uses_area_and_1to1_uses_exact`

## 4. 测试改写清单
- `tests/test_view.cpp`：等比 8 处改写；`:768/:1308` 删除并新增反向断言；双线性另 5 个同批改；`smartsizing_off_*` 保留。
- `view_upscale_never_invents_a_colour`（`:269`）与 `view_integer_2x_equals_reference_nearest`（`:628`）删除或转双线性。
- **`tests/test_ui.cpp` 的 `win32_double_buffer_present_writes_back_then_swaps`：A-1 同批改写**（按符号定位，勿按行号）。
  该测试在测试体内三条 CHECK 断言了「转换写 back_bits_ + swap front/back」的旧设计，
  A-1 修复后必红。改法：断言「转换直接写 `front_bits_`」且「源码中不存在 `std::swap(front_bitmap_, back_bitmap_)` / `std::swap(front_bits_, back_bits_)`」。
  精确符号见 §3.1 第 1 条。
- 先改 `docs/spec/scaling-evidence.md` D-5（其 E7 写「放大=最近邻」，与双线性冲突），再改契约，最后实现，避免中间态 C0 红。

## 5. 待 owner 裁决（2 项，两位审计共识）
1. **§8#3** `d2d_fallback_paints_current_frame`：注入钩子（需改产品）vs 变体探针（W5）。两位审计均倾向**变体探针**。
   **补充事实（AI-2 核出）**：A-3 现有红证就是用变体探针取得的（编译期变体 `window_win32_d2d.cpp` + `FAIL_AFTER`），
   产品零修改即可复跑；因此建议裁为「变体探针」，并把它从 W5 升为已实证。
2. **U4 修复方向**：改 usage 文本（说明默认 smart sizing 开启）vs 改默认值为 1:1。两位审计均推荐**改文本**。

## 6. 反思（双审共同教训）
1. 复核他人证据必须先读探针接口契约（参数 vs 环境变量），否则会把"我用错接口"当成"对方证据有假"。
2. 证据为空时先做能证伪自己归因的对照；队友给出可执行反证时先复跑再表态，证实就改判不辩护。
3. 进程不退出先查模态对话框，不要直接判不可取证。
4. 性能结论必须覆盖最坏几何；覆盖性断言先证可判别再写。
5. **写「已知限制」的阈值必须分情况列全（如 R11 水平/对角），只写单一口径的自相矛盾会让执行 AI 无法判断验收标准。**
6. **修复一条缺陷前先搜测试源码里是否锁定了该缺陷的设计**（A-1 就是被 `test_ui.cpp` 的三条结构守卫锁死），
   否则修完必 C0 红，返工成本翻倍。
7. **合并相关缺陷时要标注"必须同批"**（H2 删 coarse 与 N4/N5 改坐标，只做一个会让另一个显形为漏绘）。
8. **中文 locale 下 PowerShell 5.1 的文本读取不可作行号依据**：`Get-Content` 默认按 GBK(936) 解码，
   文件含非 ASCII 字符时会吞掉 LF（实测 `test_ui.cpp`：UTF-8 3721 行 vs GBK 3714 行，差 7 行），
   行号证据必须用 `git grep -n` / UTF-8 字节 LF 计数获取，或干脆改用符号定位。
   **两位审计都踩了这个坑且都误判成"对方前提有误"**，往返两轮才收敛——这是本轮最贵的一课。

## 7. 采信与局限声明
- 本文件 §0 第 4 行「A-1/A-2/D1/H2/N4/N5/R5/R9-R14 沿用第三轮结论」：
  AI-2 是这些红证的作者；AI-1 **未独立复跑** `probe-gate-run.txt` / `probe_e2e.out.txt`，
  按 AI-2 报告的 FAIL=16/PASS=14 采信 -> **AI-1 侧标 W5 采信**。
- U4 用户可见影响（用户是否真会误判默认缩放）未做用户研究 -> **W5**；
  但「usage 文本 vs 实际默认」不一致已由产品自写 .rdp 实证。
- A-4/A-5 像素级未验 -> **W5**。
