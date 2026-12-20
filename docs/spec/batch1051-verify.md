# Batch1051 独立验收报告（严格模式 W11）

角色：独立验证 AI（只读产品码，临时区/证据文件可写）。所有操作未改产品码；main.cpp 变异后 SHA256 精确恢复。

## 1 基线（从零重跑）
- vcvars64 + `cmake -S F:\rtsc -B build\ui-main -G Ninja -DCMAKE_BUILD_TYPE=Release`：Configuring/Generating done，CONFIG_EXIT=0。
- `cmake --build --target clean` 因 rtsc_gui.exe/rtsc_server_host.exe 被其它会话占用而部分失败（非本会话进程，未强杀）；已清理 436 个 obj，随后 `cmake --build --target rtsc_ui_tests` 全量重编 70/70，BUILD_EXIT=0。
- `rtsc_ui_tests.exe`：`185 tests, 1110 checks, 0 failing tests, 0 failed checks`，UITEST_EXIT=0。
- 全量 `cmake --build build\ui-main`：140/140，FULL_BUILD_EXIT=0（0 error）。
- `ctest --test-dir build\ui-main --output-on-failure`：`100% tests passed out of 117`，CTEST_EXIT=0。

## 2 变异验证（改回同步→红；精确恢复→绿）
- 变异：main.cpp:4220 `PostDeferredFullscreenToggle(windows);` → `rtsc::ui::ToggleFullscreen(windows);`（可编译，无需改 include）。SHA256_BEFORE=B950F4A5...ED74B6B。
- 三条契约测试是源码契约测试（运行时读 main.cpp / window_win32.cpp 文本），无需重建。
- 结果：`main_gui_fullscreen_toggle_is_deferred_off_the_command_dispatch_stack` 转红（FAIL test_ui.cpp:6386 `PostDeferredFullscreenToggle` not found、:6387 `ToggleFullscreen(windows)` 出现；1 failing test / 2 failed checks）。另两条（deferred helper / win32 pump）锁定不同源码位置，保持绿。
  - 偏差说明：任务预期"3 条新测试全红"不成立；实际只有锁定 handler 的 1 条转红。三条测试判据互不重叠，这是测试设计的正常结果，非假测试。
- 恢复：从字节备份复制回 main.cpp，SHA256_AFTER_RESTORE=B950F4A5...ED74B6B（与 BEFORE 完全一致）。[READ] 复读 :4220=`PostDeferredFullscreenToggle(windows);`；residue 扫描仅剩 :628/:1903 两处合法 ToggleFullscreen 调用，无 MUTATION-PROBE/else-if(false) 残留。
- 恢复后 `rtsc_ui_tests.exe`：185/1110/0，RESTORE_TEST_EXIT=0。

## 3 需求语义核对
- 四入口统一走 kCmdToggleFullscreen：菜单 window_win32.cpp:1843、F11 :987、ESC :977、连接栏还原按钮 :1238。
- ApplyDeferredFullscreenToggle(main.cpp:624-632) 与旧同步块（W3 备份 main.cpp:4189-4200）等价：ToggleFullscreen(windows)→menu_state.fullscreen=windows[0]->fullscreen()→遍历 SetViewMenuState→view_dirty=true。多窗口由 ToggleFullscreen(window.cpp:91-101) 对所有窗口设同一 target，语义一致。
- 非 Win32 后端：window.h:396/401 默认 no-op，旧头即 SetFullscreen 默认 no-op；语义等价无回归。

## 4 副作用 / 幂等（决定性）
- D-1 幂等回归【成立】: 用真实 rtsc_ui.lib 链接可执行探针（临时区，COMPILE_EXIT=0/LINK_EXIT=0）：
  - 新延迟路径模型（复刻 main.cpp:4160-4706 + 4714-4720）：同帧两次 F11 → `initial fullscreen=0 / cmds=2 toggles=1 final_fullscreen=1`（只 toggle 一次，停在全屏，未回原态）。
  - 旧同步路径模型（复刻备份 main.cpp:4189-4200）：同输入 → `cmds=2 toggles=2 final_fullscreen=0`（正确回原态）。
  - 机制探针（两次 Request → PeekMessageW/DispatchMessageW → 4 帧 Pump）：`dispatched=3 pumps_true=1`。
  - 根因：fullscreen_toggle_pending_ 是 bool（window_win32.cpp:2372），WndProc 置 true（:792-794），消费点每帧仅一次（main.cpp:4714-4720 位于 while(!all_closed()) :3244 内、while(PollEvent) :4163 之外）；两条 WM_APP+1 被合并为一次 toggle。注释 window_win32.cpp:582-584 称 "Returns true once for each posted request"，与 bool 实现的合并行为矛盾。
  - 结论：相对旧路径是真实行为回归，违反"逐项生效/连点回原态"。
- D-2 根因不可证【成立】：batch1051 双审记录"点全屏退出"在旧 exe 上 UNVERIFIED（注入/F11/真实点击均存活）；旧代码本就在主循环（备份 :4190）toggle，并非在 WM_COMMAND 同步栈，修复只是再跨一个消息泵周期。标 UNVERIFIED。
- D-3 WM_CLOSE 归因日志（:809-814）：输出 hwnd 指针/wp/lp/fullscreen/bar_visible，无敏感数据，每窗口一行，无害。
- D-4 pending 销毁未复位：Close() 置 hwnd_=nullptr（:773-781），对象生命周期内无复用，风险低。

## 5 反思
- 全程覆盖：基线重建→测试→变异→恢复→语义核对→可执行幂等探针→副作用。未伪造任何输出。
- 不足：clean 因他会话占用 exe 未完全成功，改为删 obj 全量重编达成"从零编译"；探针是忠实复刻主循环控制流的可执行模型而非对 rtsc_gui.exe 端到端点击（本环境交互桌面禁用、且有他会话占用进程，未强杀），但三条探针数字互相印证，机制根因有源码行佐证。
- 教训：源码契约测试只能挡"文本级改回同步"，挡不住"bool 合并导致的语义回归"；验收必须以可执行行为探针验证幂等这类状态机性质，不能只看契约文本。变异"3 条全红"的预期需用实际判据校对。
- 偏差纠正：无产品码改动，变异后已字节级恢复并复读确认。

## 6 结论
[不通过]。决定性理由：D-1 同帧连点幂等回归经可执行探针确证（旧路径 2 次 toggle 回原态，新路径 1 次 toggle 卡全屏），是相对旧实现的行为退化，违反需求"逐项生效"；且 D-2 修复针对的退出根因在双审中 UNVERIFIED。基线测试/ctest 全绿、变异能挡同步回退、恢复无残留，均不足以抵消 D-1。

证据位置：docs/spec/batch1051-verify.md（本文件）；探针源码与输出在 %TEMP%\fs_probe\{probe.cpp,probe2.cpp,probe_old.cpp,*.exe}。
