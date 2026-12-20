# Batch1052 审计 A — W11 第五条「全屏延迟自消息」方案合理性前置必检

> 角色：独立审计 AI（只读 + 本报告）。项目 F:\rtsc。对象：执行 AI 对「真实鼠标点菜单全屏致进程退出」的修复（延迟自消息）。
> 基线：执行 AI W3 备份 `.opencode/backups/*20261215-153017*`；参照 `docs/spec/batch1051-audit-a.md` / `-b.md`。
> 本报告含 6 项检查项、偏差、证据位置、UNVERIFIED 清单与结论。全程只读源码，未改产品/测试代码，未运行构建（并发构建属他会话，已与验证同伴错峰）。

## 0 结论摘要

**结论：[盖章不通过]。**

理由（决定项）：
1. **检查项 3（幂等）存在代码级可证的行为回归**：快速连点两次全屏（F11/ESC）只产生 **一次** toggle，不能回到原态。旧路径（W3 备份 :4190）是「每条命令一次 toggle」，新路径把多次入队命令合并成一次（`fullscreen_toggle_pending_` 为 bool 而非计数器，消费点每帧仅一次）。任务原文判据「正确=回到原态」，实现不满足。
2. **检查项 1（根因）无法盖章「命中」**：batch1051 双审已判「点全屏退出」为 UNVERIFIED（旧 exe 观测矛盾、二进制态不一致 [READ:docs/spec/batch1051-audit-a.md:16,19-22] [READ:docs/spec/batch1051-audit-b.md:6,16-17]）。且当前源码的旧路径**本来就不在 WM_COMMAND 同步栈内**执行 SetFullscreen（见 §1），修复针对的是「再跨一个消息泵周期」的假设性重入，根因未确证即不能称“真正消除”。

其余检查项（最小改动/分支完备/测试/需求覆盖基本达标，但测试均为**源码契约测试**而非行为测试，挡不住幂等回归）。方案主体机制合理，但上述两项偏差未纠正前禁止盖章通过。

---

## 1 检查项逐项结论

### ① 命中根因 —— [部分成立 / 根因 UNVERIFIED]

**延迟机制接线确证成立**：菜单点击 → `WM_COMMAND` → `HandleCommand(kMenuFullscreen)` → `PushCommand(kCmdToggleFullscreen)` 只入队 [READ:src/ui/window_win32.cpp:1842-1844,1880-1885]；handler 改为 `PostDeferredFullscreenToggle` [READ:tools/rtsc_gui/main.cpp:4218-4222] → `windows.front()->RequestFullscreenToggle()` [READ:tools/rtsc_gui/main.cpp:616-620] → `PostMessageW(hwnd_, kDeferredFullscreenToggle=WM_APP+1, 0, 0)` [READ:src/ui/window_win32.cpp:103,577-580]。消费：`PollEvent` 的 `PeekMessageW`/`DispatchMessageW` 泵 [READ:src/ui/window_win32.cpp:743-751] → `WndProc`/`OnNativeMessage` 置 pending [READ:src/ui/window_win32.cpp:1455-1469,792-794] → 主循环 :4714-4719 消费 [READ:tools/rtsc_gui/main.cpp:4714-4719]。

**消费点确实晚于 popup 派发**：`TrackPopupMenuEx` 为模态调用 [READ:src/ui/window_win32.cpp:933-936]，其 `WM_COMMAND` 在模态泵内入队；自消息须待本窗口后续 `PeekMessageW` 才 Dispatch，时间上晚于菜单模态循环，逻辑成立。

**但「命中根因」不成立/不可证**：
- 关键事实：W3 备份中旧代码已在**主循环**（而非 WM_COMMAND 同步栈）调用 `ToggleFullscreen(windows); menu_state.fullscreen=...; view_dirty=true;` [BASH:git diff --no-index .opencode/backups/main.cpp.20261215-153017 tools/rtsc_gui/main.cpp → 旧 :4190]；且 batch1051-a:4 亦记录「PushCommand 只入队不调用 SetFullscreen，PollEvent 后才 ToggleFullscreen」。故“消除同步栈内 SetMenu(nullptr)+WS_POPUP 重入”的表述对**当前源码基线**不精确——旧路径本就不在 WM_COMMAND 栈内。新增量只是「再多跨一个 Windows 消息泵周期」。
- 根因本身未确证：batch1051 A/B 双审的 F11/注入/真实点击三路均存活、退出观测受陈旧 exe 污染，标 UNVERIFIED [READ:docs/spec/batch1051-audit-a.md:16,19-22] [READ:docs/spec/batch1051-audit-b.md:6,16-17]。因此本修复是「针对假设机制加固」，是否“真正消除”无法用现有证据盖章，亦不能排除“仅掩盖症状”。

### ② 最小改动 —— [基本通过；含一处轻微分外改动]

对照 W3 备份的精确差异：
- `src/ui/window_win32.cpp`：+42 行（`#include <cstdio>`、`kDeferredFullscreenToggle`、`RequestFullscreenToggle`、`PumpFullscreenToggleRequest`、WndProc case、WM_CLOSE 打印、pending 成员）。[BASH:git diff --no-index window_win32.cpp.20261215-153017 src/ui/window_win32.cpp → 42 insertions]
- `tools/rtsc_gui/main.cpp`：+49/-14（两个 helper、handler 替换、消费块）。[BASH:git diff --no-index main.cpp.20261215-153017 tools/rtsc_gui/main.cpp → 49 insertions,14 deletions]
- `tests/test_ui.cpp`：+90/-3（三条新契约测试 + 旧测试改写）。[BASH:git diff --no-index test_ui.cpp.20261215-153017 tests/test_ui.cpp → 90 insertions,3 deletions]
- `include/rtsc/ui/window.h`：+2 虚方法（`RequestFullscreenToggle`/`PumpFullscreenToggleRequest` 默认 no-op/false）[READ:include/rtsc/ui/window.h:389-401]。

`window.h` 两虚方法**正当**：默认实现 no-op/false，X11/Wayland/headless 无 override（[BASH:grep -rn RequestFullscreenToggle src/ui include → 仅 win32 实现]），语义与旧 `SetFullscreen` 默认 no-op 一致，不影响无窗口后端。未见投机功能或无关重构。

**分外改动**：WM_CLOSE 归因 `printf`（:809-814）不属于「修复」本身，属执行 AI 为无 dump 定位加的诊断；轻度扩大范围，但无副作用（见 ③）。

### ③ 无副作用 —— [发现 1 项行为回归；其余通过]

**(a) 多入口语义一致 —— 通过**：F11 [READ:window_win32.cpp:985-989]、ESC [READ:window_win32.cpp:975-979]、连接栏还原按钮 [READ:window_win32.cpp:1233-1239]、查看菜单 [READ:window_win32.cpp:1842-1844] 全部 `PushCommand(kCmdToggleFullscreen)` → 同一 handler [READ:main.cpp:4218-4222] → 同一延迟路径；无一遗漏。

**(b) 多窗口 / menu_state / view_dirty 等价 —— 通过**：旧路径对所有窗口 toggle 并统一 menu tick [BASH:备份 main.cpp:4190-4199]；新 `ApplyDeferredFullscreenToggle` 调 `ToggleFullscreen(windows)`（对全体窗口统一 flip [READ:src/ui/window.cpp:91-101]），`menu_state.fullscreen=windows[0]->fullscreen()` 并写回所有窗口、`view_dirty=true` [READ:main.cpp:624-632]。语义等价。

**(c) 延迟幂等 —— [偏差/回归，决定项]**：
- `PostDeferredFullscreenToggle` 只 post 到 `windows.front()` [READ:main.cpp:618-619]；`fullscreen_toggle_pending_` 为 `bool` [READ:window_win32.cpp:2372]，WndProc 收到 kDeferredFullscreenToggle 仅置 `true` [READ:window_win32.cpp:792-794]；消费点每帧仅执行一次 [READ:main.cpp:4714-4720]。
- 推演：连按两次 F11 → WndProc 两次 `PushCommand`（无去抖 [READ:window_win32.cpp:985-989]）→ 同一帧 `while(PollEvent)` 内两次 post 自消息 → 后续 `PeekMessageW` 连续 Dispatch，pending 被重复置 true（仍为单 bit）→ 消费块只调一次 `ApplyDeferredFullscreenToggle` → **只 toggle 一次**。
- **实证确证（验证同伴，链接真实 rtsc_ui.lib 的探针）**：新路径模型同帧两次 F11 → [BASH] `initial fullscreen=0 / cmds=2 toggles=1 final_fullscreen=1`；旧路径模型 → [BASH] `cmds=2 toggles=2 final_fullscreen=0`（正确回原态）；纯机制探针两次 Request → [BASH] `dispatched=3 pumps_true=1`。即两条 WM_APP+1 被 bool pending 合并为一次消费。D-1 由静态推演升级为**运行时实证**。
- 对比旧路径：每条 kCmd 立刻 toggle [BASH:备份 :4190]，两次=两次 toggle，回到原态。新路径**丢失一次**。任务判据「正确=回到原态」不满足。
- 可达性：F11/ESC 连按可达；菜单路径因首次点击后菜单关闭、全屏下无菜单栏，二次点击不易达，但键盘路径确凿。
- 修复方向（不在本审计实施）：pending 改为计数（uint）或每条自消息消费一次/每帧至多处理一条并保留余量。

**(d) pending 生命周期 —— [UNVERIFIED/低风险]**：pending 由 WndProc 置位、Pump 清零；`Close()` 将 `hwnd_=nullptr` [READ:window_win32.cpp:773-781] 且对象不复用（POST 前检查 hwnd_ [READ:window_win32.cpp:578]）。未见复用导致的残留；但窗口销毁路径未显式复位 pending，标 UNVERIFIED（低风险）。

**(e) WM_CLOSE 日志 —— [轻微，可接受]**：`printf("win32: WM_CLOSE hwnd=%p wp=%llu lp=%lld fullscreen=%d bar_visible=%d")` [READ:window_win32.cpp:809-814]。每窗口关闭一行；hwnd 为 ASLR 指针（非密钥/非用户数据），wp/lp/状态位无敏感信息，无信息泄露；噪音可忽略。保留归因的必要性弱但无害。

### ④ 分支完备 —— [通过]

- 消费点 [READ:main.cpp:4714-4720] 位于 `while(!all_closed())` 主循环内 [READ:main.cpp:3244]、所有 `PollEvent` 循环 [READ:main.cpp:4163] 与输入/剪贴板处理之后，且在主循环底部渲染之前。
- 每帧外层的 `continue`（重连 :3892）/`break`（连接丢失 :3913）**位于 PollEvent 段之前**（:3892/:3913 < :4160），跳过时自消息仍留在 OS 队列、pending 不会被误清；下一帧照常消费，不会「点了没反应」，只是延迟一帧。UNVERIFIED：以上为静态推演，未做运行时逐分支打桩。
- `if (!encoded) continue;` [READ:main.cpp:4701] 在内层 `while(PollEvent)`，仍在 :4714 之前完成所有事件处理；不影响 pending 置位（置位发生在更早的 PollEvent PeekMessageW）。

### ⑤ 测试合理性 —— [通过结构守卫；但均为源码契约测试]

- 三条测试 `main_gui_fullscreen_toggle_is_deferred_off_the_command_dispatch_stack` [READ:tests/test_ui.cpp:6366-6388]、`main_gui_deferred_fullscreen_toggle_applies_the_shared_helper` [READ:tests/test_ui.cpp:6392-6411]、`win32_backend_pumps_deferred_fullscreen_self_message` [READ:tests/test_ui.cpp:6416-6443] **全部是源码契约测试**（`ifstream` 读文件 + 字符串查找），不是行为测试。
- 能否挡「改回同步调用」：**仅 1 条转红（经验证同伴变异实证修正）**。6366 检查 handler 含 `PostDeferredFullscreenToggle` 且不含 `rtsc::ui::ToggleFullscreen(windows)`；把 handler 改回同步调用时**只有 6366 转红**，6392/6416 仍绿（它们分别锁定 helper 函数与 Win32 后端文本，与 handler 调用方式无关）。因此我上一版「改回同步三条全红」的推断**不成立**，已据实证修正。旧测试 `main_gui_fullscreen_toggle_invalidates_the_view` 改写为检查 helper 内的 `view_dirty=true` [READ:tests/test_ui.cpp:6445-6463]，与新结构一致。
- 盲区：这些测试**挡不住③的幂等回归**——它们不检查 pending 是 bool 还是计数、不检查每帧消费次数；并且契约测试对无关文本改动脆弱。验证同伴红绿变异（同步回退→仅 6366 转红→精确恢复→转绿）证明其能挡「同步回归」但不覆盖幂等语义。本人未运行测试（只读角色）；验证同伴基线 185 tests/1110 checks/0 failing、全量构建 exit 0、ctest 117/117，详见 §6。

### ⑥ 需求覆盖 —— [单点生效达标；连点语义有偏差]

- 「点全屏真实生效」：单次点击 → 一帧后 `ToggleFullscreen(windows)` → `SetFullscreen(true)` 置 `fullscreen_`、WS_POPUP、全屏矩形 [READ:window_win32.cpp:534-569]，并 `view_dirty=true` 重绘 [READ:main.cpp:631]，生效路径完整达标。
- D1 字形/对话框修复完好：`menu_tick_glyph.h` 仍为 U+221A（实测有字形）[READ:src/ui/menu_tick_glyph.h:12-19]，被 window_win32.cpp include 并用于绘制对勾 [READ:window_win32.cpp:25,1760]；`connection_info_dialog_win32.cpp` 仍为 FIXED 版（23864 字节，14:43:52）[BASH:Get-Item 上列文件 mtime]。本次改动未触及二者。
- 新「点了没变化」风险：单次点击无此风险；连点两次因③合并为一次，表现为「按两次只切一次」，属状态偏差而非“无变化”。

---

## 2 偏差汇总

| # | 偏差 | 严重度 | 证据 | 处置建议 |
|---|------|--------|------|----------|
| D-1 | 快速连点两次全屏只 toggle 一次，不能回原态（pending 为 bool、每帧消费一次） | 高（决定项） | [READ:window_win32.cpp:792-794,2372] [READ:main.cpp:4714-4720] 对比 [BASH:备份 main.cpp:4190] | pending 改计数或逐消息消费；补行为测试（连点两次回原态） |
| D-2 | 「命中根因」不可证：根因 batch1051 标 UNVERIFIED，且旧路径本就不在 WM_COMMAND 同步栈 | 中（决定项） | [READ:docs/spec/batch1051-audit-a.md:16,19-22] [BASH:git diff 备份 :4190] | 在新二进制上按 batch1051 §6 红/绿真实点击复现后再定论 |
| D-3 | WM_CLOSE 归因日志属分外改动 | 低 | [READ:window_win32.cpp:809-814] | 可接受；若严控范围可抽出为独立诊断提交 |
| D-4 | pending 在窗口销毁未显式复位 | 低/UNVERIFIED | [READ:window_win32.cpp:773-781,578] | Close() 中 `fullscreen_toggle_pending_=false` |

## 3 UNVERIFIED 清单

- 根因是否真为「popup 栈内重入 WM_CLOSE」：batch1051 双审 UNVERIFIED，陈旧 exe 混淆，未在新二进制复现真实鼠标点击。
- 本审计（甲）未运行任何构建/测试（只读角色）；基线/测试红绿以验证同伴（乙）实证为准，见 §6。
- ④ 各分支消费的「延迟一帧而非丢失」仍为静态推演，未逐分支运行时打桩（乙的红绿/变异未覆盖此点）。
- D-4 pending 销毁复位的实际影响未运行时验证（判低风险）。
- 单一运行的真实 GUI「点全屏退出」未在统一重建的新二进制上由本人复现（乙亦未报告该项）。

## 4 反思（按任务第 9 条，覆盖全程）

全程方法：先读 batch1051 A/B 双审建立背景（发现根因 UNVERIFIED）→ 用 `git diff --no-index` 对 W3 备份做精确差异，锁定改动边界 → 逐条读 handler/消费点/WndProc/pending/多入口/测试 → 识别幂等 bool 合并缺陷 → 与验证同伴（乙）多轮磋商：先 relay 初判与疑点，乙以真实库链接探针实证 D-1、并以红绿变异修正我对「三测试全红」的推断 → 据实证修订本报告（§5、§6）。

不足：① 只读角色，所有运行时结论（幂等可达性、分支延迟）本人均为静态推演，依赖同伴实证；② 我一度推断「三测试改回同步全红」，被同伴变异实证纠正为「仅 6366 一条红」，说明契约测试锁定范围需逐条读 CHECK 而非按名字概括——已修正并记录；③ D-1 的「二次点击菜单不可达」削弱该缺陷在菜单路径的严重性，但键盘路径确凿且已被探针证实；④ 根因「点全屏退出」始终未在统一二进制上复现。

教训：多代理共享工作树中 exe/obj/src mtime 不一致会让「点全屏退出」得出相反结论（batch1051 教训），方案合理性判断必须绑定统一二进制指纹；延迟化把「队列语义」降级为「bool 标志位」时，须显式核对「同一帧多次请求是否被合并」——这是本次决定性发现；红绿/变异的结论必须落到具体测试 CHECK 行，不能凭测试名批量推断。

## 5 证据位置索引

- window.h 两虚方法：`include/rtsc/ui/window.h:389-401`
- 自消息常量/请求/泵/消费：`src/ui/window_win32.cpp:98-103,577-589,792-794,1455-1469`
- WM_CLOSE 日志：`src/ui/window_win32.cpp:803-824`
- 多入口：`src/ui/window_win32.cpp:975-989,1233-1239,1842-1844,1880-1885`
- PollEvent/Close/pending：`src/ui/window_win32.cpp:743-771,773-781,2370-2372`
- 主循环 handler/消费/分支：`tools/rtsc_gui/main.cpp:4218-4222,4714-4720,3892,3913,4160-4163`
- 两个 helper：`tools/rtsc_gui/main.cpp:616-632`
- ToggleFullscreen：`src/ui/window.cpp:91-101`
- 测试：`tests/test_ui.cpp:6366-6411,6416-6463`
- D1：`src/ui/menu_tick_glyph.h:12-19`、`src/ui/window_win32.cpp:25,1760`、`tools/rtsc_gui/connection_info_dialog_win32.cpp`（FIXED, 14:43:52）
- W3 备份：`.opencode/backups/{main.cpp,window_win32.cpp,test_ui.cpp}.20261215-153017`
- 前序双审：`docs/spec/batch1051-audit-a.md:16,19-22`、`docs/spec/batch1051-audit-b.md:6,16-17`

## 6 与验证同伴（乙 ses_d873eae42ffewg8xdUMWQHqVR4）交叉验证结果

双审独立得出同一结论 **[盖章不通过]**，且乙以可执行证据补强/修正如下：

- **基线（绿）**：从零 clean + 重建 `rtsc_ui_tests`（vcvars64 + Ninja，[BASH] `BUILD_EXIT=0`）→ 185 tests / 1110 checks / 0 failing；全量 `cmake --build` exit 0；`ctest 117/117` 100% passed（[BASH] `CTEST_EXIT=0`）。
- **变异（红/绿）**：将 main.cpp:4220 的 `PostDeferredFullscreenToggle(windows)` 改回 `rtsc::ui::ToggleFullscreen(windows)`（可编译）。因三测试为源码契约测试、运行时读源码，无需重建。结果：**仅** `main_gui_fullscreen_toggle_is_deferred_off_the_command_dispatch_stack` 转红（[BASH] `FAIL test_ui.cpp:6386/6387`，2 failed checks，1 failing test）；6392/6416 仍绿。以 SHA `B950F4A5...ED74B6B` 精确恢复后复读 4220 = PostDeferredFullscreenToggle，恢复后 185/1110/0 绿。**修正**：我原先「三测试全红」的推断不成立，实际是「一条针对性红」。
- **D-1 幂等探针（链接真实 rtsc_ui.lib）**：
  - 新路径模型（复刻 main.cpp:4160-4706 + 4714-4720）：同帧两次 F11 → [BASH] `initial fullscreen=0 / cmds=2 toggles=1 final_fullscreen=1`（卡在全屏，未回原态）。
  - 旧路径模型（复刻备份 main.cpp:4189-4200 内联 toggle）→ [BASH] `cmds=2 toggles=2 final_fullscreen=0`（正确回原态）。
  - 纯机制探针（两次 Request → PeekMessageW/DispatchMessageW → 4 帧 Pump）→ [BASH] `dispatched=3 pumps_true=1`（两条 WM_APP+1 被 bool pending 合并）。
  - 四入口同命令复核：菜单 :1843 / F11 :987 / ESC :977 / 还原 :1238。
- D-2/D-3/D-4 双方一致（见 ①②）。乙的运行时实证消除了我对 D-1「静态推演、未打桩」的 UNVERIFIED 保留项。

> 结论重申：**[盖章不通过]**。D-1（幂等回归，已实证）与 D-2（根因未确证）未纠正前，方案不成立；即使测试全绿也不盖章。需补「每帧多次请求不合并」的正确语义 + 行为测试，并在统一重建的新二进制上复现真实鼠标点击后再复审。
