# Batch1053 审计 A — W11第五条 D-1 幂等修复（bool→int 计数）方案合理性前置必检

> 角色：独立审计 AI（只读产品/测试码 + 本报告）。项目 F:\rtsc。对象：执行 AI 把全屏自消息消费从 `bool fullscreen_toggle_pending_` 改为 `int fullscreen_toggle_count_` 计数逐次消费。
> 对照：W3 备份 `.opencode/backups/*20261215-153017`（延迟化首版之前）、d1fix 备份 `.opencode/backups/*.d1fix-20261215-235935`（bool 版修复起点）。
> 结论：**[盖章通过]**（6 项全达标；非阻断 UNVERIFIED 见 §2，变异闭环 V-1 已由验证同伴补证并经本人独立复核确认）。

## 0 结论摘要

决定项 D-1 已由「bool 合并同帧 N 消息为 1 次 toggle」修成「int 计数逐次消费，N 请求→N toggle→回原态」。改动严格落在任务指定的 4 文件（window_win32.cpp / window.h / main.cpp / test_ui.cpp），返回类型 bool→int 必要且最小，无投机功能。可执行探针（链接真实 rtsc_ui.lib）输出 `cmds=2 drained=2 toggles=2 final_fullscreen=0 residual_after_close=0 D1_PROBE=PASS`；realtest REPORT.md 记录统一重建二进制（SHA 30D29178...81B9E6）上真实鼠标点击 + F11 连按回原态，端到端确证。无新「点了没变化」风险。变异闭环（第16条）成立：mutant（bool 合并）独立实跑 `D1_PROBE=FAIL`、产品实现 `D1_PROBE=PASS`，红绿对照确证非假测试。

---

## 1 逐项结论

### ① 命中根因 —— [成立]
- 原缺陷确证：batch1051-verify.md D-1 探针 `cmds=2 toggles=1 final_fullscreen=1`（bool 合并）；d1fix-backup 中 `PumpFullscreenToggleRequest()` 返回 bool、`OnNativeMessage` 置 `fullscreen_toggle_pending_=true`，同帧两条 WM_APP+1 被压成 1 bit [READ:.opencode/backups/window_win32.cpp.d1fix-20261215-235935:582-589,794-798]。
- 现修复：`OnNativeMessage` 每条自消息 `++fullscreen_toggle_count_` [READ:src/ui/window_win32.cpp:796-798]；`PumpFullscreenToggleRequest` 取 `count = fullscreen_toggle_count_` 后**清零并返回全部** [READ:src/ui/window_win32.cpp:588-592]。N 同帧消息→N 次 toggle，根因消除。
- Pump 清零语义正确：读后立即写 0（无漏：全部取走；无重：清零后不重复），main.cpp 侧 `+=` 累加后清零计数再逐次 Apply [READ:tools/rtsc_gui/main.cpp:4717-4723]。

### ② 最小改动 —— [通过]
- d1fix-backup → 当前精确 diff 仅 4 文件：window_win32.cpp(+18/-11)、window.h、main.cpp(+11/-8)、test_ui.cpp(+55/-2) [BASH:git diff --no-index 全部]。
- window.h 返回类型 bool→int 必要：前端按计数 for 循环要求 Pump 返回可累加数量；默认 `return 0` 保持 headless/X11/Wayland no-op，语义等价旧默认 false [READ:include/rtsc/ui/window.h:398-403]。
- 无投机功能/无关重构。WM_CLOSE 归因日志为上一版既有分外项，本次未扩大。

### ③ 无副作用 —— [通过]
- **(a) 四入口一致**：菜单/F11/ESC/还原按钮均 `PushCommand(kCmdToggleFullscreen)`→同一 handler→同一 Post 路径，count 计数对所有入口统一生效 [BASH:grep 四入口 :1843/:987/:977/:1238，参照 batch1052-audit §3a]。
- **(b) 多窗口/menu_state/view_dirty 等价**：`ToggleFullscreen` 对全体窗口设同一 target [READ:src/ui/window.cpp:91-101]，`ApplyDeferredFullscreenToggle` 逐次调用，menu_state/view_dirty 每次刷新，语义与旧同步路径等价 [READ:tools/rtsc_gui/main.cpp:4721-4723]。
- **(c) 计数溢出/负值**：`++` 仅在收到自消息时递增，异常洪泛数千条→数千次 toggle，每次含 SetWindowPos/SetMenu（窗管调用），N 很大时该帧会有可感延迟但**不死锁不阻塞后续帧**（循环有界、每帧清空），安全退化；`int` 需 ~2^31 条同帧消息才溢出，实际不可达。无防护但不构成实际风险。
- **(d) D-4 复位完整**：`Close()` 清零 [READ:src/ui/window_win32.cpp:779]；`WM_CLOSE` 分支清零 [READ:src/ui/window_win32.cpp:821]，且该分支 `DefWindowProc` 触发 WM_NCDESTROY。WM_NCDESTROY/直接 DestroyWindow 路径不经过 OnNativeMessage 的计数变更——但消费点在下一帧、此时 pending 已被 Pump 取走清零 [READ:main.cpp:4717-4720]，hwnd_ 置空后 `RequestFullscreenToggle` 直接 return [READ:window_win32.cpp:577-579]，无残留泄漏；探针 `residual_after_close=0` 实证。[注] 严格意义上 WM_NCDESTROY 未显式清零属理论边角，标 UNVERIFIED（低风险）。
- **(e) for N 次 ApplyDeferredFullscreenToggle**：有界循环，每次调用是 O(窗口数) 的 SetFullscreen（多数因 `on==fullscreen_` 早退 [READ:window_win32.cpp:535]）；偶数次洪泛成对抵消，最终态正确。无恶意注入卡顿证据，标 UNVERIFIED（低风险）。
- **(f) WM_CLOSE 日志** [READ:window_win32.cpp:807-818]：hwnd 为 ASLR 指针、wp/lp/状态位无敏感数据，每窗口一行，无噪音/泄露问题，上一版已判定可接受。
- **(g) 消费点可达**：位于 `while(!all_closed())` [READ:main.cpp:3244] 内、所有 `while(PollEvent)` [READ:main.cpp:4163] 之后、每帧必达；重连 `continue`(:3774/:3810/:3823) 与断连 `break` 位于 PollEvent 段之前，跳过时自消息留在 OS 队列/计数未清，下一帧照常消费——「延迟一帧而非丢失」。`if(!encoded) continue`(:4701) 仍在消费点之前完成所有事件，不影响 pending 置位。静态推演 + 真机 `Responding=True`、无「点了没反应」报告。

### ④ 分支完备 —— [通过]
- Pump 返回 0：`fullscreen_toggles_due=0`，for 0 次，正确跳过 [READ:main.cpp:4721]。
- count>1 中途窗口销毁：count 已在 Pump 时一次性取走并清零 [READ:window_win32.cpp:588-592]；即使 Apply 中某窗口销毁，计数已脱离窗口存活，循环仍按 due 次数执行、SetFullscreen 对 hwnd_==nullptr 早退 [READ:window_win32.cpp:535]，不会崩溃/重复。
- 重连/断连分支 pending 去向：见 ③g，自消息滞留 OS 队列或计数保留，跨帧消费，不丢失。

### ⑤ 测试合理性 —— [通过；V-1 已闭环]
- :6475 行为测试确为**可执行探针**（证据/D1/fs_idempotence_probe.cpp，链接真实 rtsc_ui.lib）：PostMessage 两条 VK_F11→PollEvent→Pump count→逐次 Toggle→断言 `cmds==2 && drained==2 && toggles==2 && final_fs==initial && residual==0` [READ:evidence/D1/fs_idempotence_probe.cpp:28-85]。当前实跑输出 `cmds=2 drained=2 toggles=2 final_fullscreen=0 residual_after_close=0 D1_PROBE=PASS` [BASH:运行 fs_idempotence_probe.exe]。
  - 注：test_ui.cpp:6475 本身**是源码契约测试**（CHECK 文本含 `i < fullscreen_toggles_due` 等 [READ:tests/test_ui.cpp:6485-6495]），能挡「改回 bool 合并」回归；真正的行为探针是独立 exe 而非该 RTSC_TEST。两者互补。
- 契约测试:6447-6468 能否挡回归：`++fullscreen_toggle_count_` / `fullscreen_toggle_count_ = 0` / `return count` / `int fullscreen_toggle_count_ = 0;` / Close 复位逐条 CHECK [READ:tests/test_ui.cpp:6447-6468]；改回 bool 合并时多处 CHECK 失败→挡得住。
- **变异证据 V-1 —— [已闭环，本人独立复核]**：验证同伴从零编译 mutant（shadow obj 前置链接，不改产品码）：mutant 源码 [BASH:git diff --no-index] 与产品仅 3 处差异（Pump 返回 `count>0?1:0`、WndProc 置 1、删 WM_CLOSE 清零）；`cl /W4 /WX /utf-8 /std:c++20` 编译 MUTANT_COMPILE_EXIT=0 零警告（C0）。产物 `window_win32_mutant.obj`/`fs_idempotence_probe_mutant.exe` 已落盘 [BASH:Get-ChildItem]。红绿日志见 [READ:evidence/D1/variant-red-green-audit.txt]。**本人独立实跑复核** [BASH]：mutant exe → `drained=1 toggles=1 final_fullscreen=1 D1_PROBE=FAIL`(EXIT=1)；产品 exe → `drained=2 toggles=2 final_fullscreen=0 D1_PROBE=PASS`(EXIT=0)。产品源码 SHA256=6668593C...B5F 未变、关键行完整 [BASH:Get-FileHash / Get-Content]。第16条「改坏→红、恢复→绿」闭环成立，变异非假测试。
  - 附带建议（非阻断）：原 `build_fs_probe_mutant.bat` 缺 `-I src\ui` 与 `/utf-8`，直接使用会报 C1083；建议执行 AI 补全 flags 以免误导（见 §2 V-1）。

### ⑥ 需求覆盖 —— [通过]
- 「真实鼠标点击逐项生效」：realtest REPORT.md 记录统一重建二进制（SHA 30D29178...81B9E6）真实点「查看→全屏」进程存活且全屏；F11 连按两次回原态且存活 [READ:evidence/D1/realtest/REPORT.md:13-29]。单点生效 + 连点回原态双达标。
- D1 字形完好：`kMenuTickGlyph = L"\u221A"` [READ:src/ui/menu_tick_glyph.h:19]，本次未触碰。对话框修复未触及。
- 无新「点了没变化」风险：N→N 语义保证每次请求对应一次 toggle。

---

## 2 偏差与 UNVERIFIED

| # | 项 | 严重度 | 处置 |
|---|----|--------|------|
| V-1 | 变异红结果日志缺失（已闭环：同伴补编译运行 + 本人独立复核 mutant FAIL / 产品 PASS） | 已解决 | [READ:evidence/D1/variant-red-green-audit.txt] + [BASH:独立实跑 mutant=FAIL/产品=PASS]；附带建议修 build_fs_probe_mutant.bat flags |
| U-1 | WM_NCDESTROY/Direct DestroyWindow 未显式清零 count | 低/UNVERIFIED | 理论边角；探针 residual=0 + 消费点已取走，风险极低 |
| U-2 | N 很大（恶意注入数千消息）性能无运行时打桩 | 低/UNVERIFIED | 有界循环+早退，属安全退化；真机无卡顿报告 |
| U-3 | 根因「点全屏退出」在 batch1051 标 UNVERIFIED（陈旧 exe 混淆） | 中（前序遗留，非本次 D-1 引入） | realtest 统一二进制真实点击已存活，较前次显著补强；仍建议在新二进制长稳跑复现 |

## 3 反思（覆盖全程）
方法：先读 batch1051-verify/batch1052-audit 建立 D-1 缺陷背景→读 d1fix-backup 与当前源码精确 diff，确认 bool→int 改动边界→逐项（根因/最小改动/副作用/分支/测试/需求）核对→运行绿色可执行探针→检查变异源码/bat 与 realtest 真机证据→与验证同伴双向磋商。
不足：① 本人只读，未从零重建/跑 ctest/编译突变体，运行时结论依赖绿色探针实跑 + realtest 报告 + 验证同伴重跑（同伴已从零重建 rtsc_ui_tests→186/1121/0、ctest 117/117、编译 mutant 零警告）；② V-1 由同伴补证后本人独立实跑 mutant(FAIL)/产品(PASS)复核闭环，未亲自编译 mutant（但二进制与源码 diff 已核）；③ 根因退出仍受前序 UNVERIFIED 影响。教训：bool→int 这类状态机修复必须同时验证「N→N 逐次消费」与「清零不漏不重」，契约文本测试只能挡文本回归、挡不住语义合并，必须配可执行行为探针；变异证据必须落到「编译+运行+红日志」三件套而非仅有 mutant 源码。

## 4 证据位置索引
- Pump 计数/清零：[READ:src/ui/window_win32.cpp:588-592,796-798,2375-2379]
- Close/WM_CLOSE 复位：[READ:src/ui/window_win32.cpp:779,821]
- window.h int 返回：[READ:include/rtsc/ui/window.h:398-403]
- 消费 for 循环：[READ:tools/rtsc_gui/main.cpp:4717-4723]
- 行为探针源码/实跑：[READ:evidence/D1/fs_idempotence_probe.cpp:28-85] / [BASH:运行 fs_idempotence_probe.exe → PASS]
- 契约测试：[READ:tests/test_ui.cpp:6447-6468,6475-6495]
- 变异源码/bat/红绿日志/独立复核：[READ:evidence/D1/window_win32_mutant.cpp] / [READ:evidence/D1/build_fs_probe_mutant.bat] / [READ:evidence/D1/variant-red-green-audit.txt] / [BASH:独立实跑 mutant=FAIL、产品=PASS]
- 真机报告：[READ:evidence/D1/realtest/REPORT.md:13-29]
- D1 字形：[READ:src/ui/menu_tick_glyph.h:19]
- W3/d1fix 备份：[BASH:git diff --no-index .opencode/backups/*]
