# Batch1055 审计 B — 独立自底向上审计（运行时/映射证据）

角色：独立审计 AI（只读产品码 + 本报告）。exe SHA 30D29178...81B9E6。结论：**「100% 映射错位到退出命令」证伪**；退出只能来自 WM_CLOSE，根因待失败 stdout 归因。

## 1. 命令 ID→kCmd 映射（逐条，确证无误）
菜单 ID 定义 [READ:src/ui/window_win32.cpp:107-118]；kCmd 常量 [READ:include/rtsc/ui/window.h:93-127]；缩放弹出构建 :1478-1486；HandleCommand :1839-1845。缩放预设 kCmd 值 = kCmdZoomPresetFirst(1)+(id-1001)：

| ID | label | kCmd | handler 语义 |
|----|-------|------|--------------|
|1001|50%|1|zoom=0.50|
|1002|75%|2|zoom=0.75|
|**1003**|**100%**|**3**|**zoom=1.00**|
|1004|125%|4|zoom=1.25|
|1005|150%|5|…|
|1006|175%|6|…|
|1007|200%|7|…|
|1008|250%|8|…|
|1009|300%|9|…|
|1010|350%|10|…|
|1011|400%|11|…|
|1012|450%|12|…|
|1013|500%|13|zoom=5.00|

对比 50%(1001→kCmd1) 与 100%(1003→kCmd3) 同公式同分支，无错位。kCmd=3∈[1,13] [READ:view.cpp:57-62]→ZoomPresetZoom(2)=1.00 [READ:window.h:40-43,51-54]。**无 kCmdQuit**（全仓 kCmd 止于 26=kCmdDisconnect [READ:window.h:127]）；退出值远离 3。`static_assert(UiCommandIdsAreUnique)` [READ:window.h:154-157] 挡重号。id=1005→kCmd5（150%），非退出非越界。

## 2. 优雅退出的唯一触发条件
PostQuitMessage 全仓仅一处 [READ:window_win32.cpp:828]，在 WM_CLOSE :807-829（日志 :813-818→closed_=true→PostQuitMessage(0)→DefWindowProc）。触发 WM_CLOSE 入口：①连接栏「关闭」[READ:connection_bar.cpp:78-79]→PostMessageW [READ:window_win32.cpp:1248-1250]；②SC_CLOSE 经 WM_SYSCOMMAND 未命中→DefWindowProc [READ:window_win32.cpp:944-951,1786]；③前端 Close()（断开 kCmdDisconnect=26 :4202-4205 / 输入写失败 :4193，与缩放无关）；④WM_QUIT :749-751。**kCmd3 在 kUiCommand 分支 [READ:view.cpp:466-476] 仅 set zoom=1.0/fit=false，main.cpp :4593-4613 仅 set_zoom/set_fit/set_pan，无 Close/PostQuitMessage**——缩放不可能直接退出。

## 3. 结论/候选（按可信度；经 A/B 交叉核验修订）
- **确证**：非命令链缺陷。ID→kCmd 错位、kCmd 落在退出分支、kCmdQuit 撞号、id 越界全部证伪；唯一 PostQuitMessage 在 WM_CLOSE(:828)，缩放 handler 不调用退出。
- **连接栏主候选——已证伪（A 的决定性反驳，B 独立复核采纳）**：点「查看→缩放」必在窗口态（全屏 `SetMenu(nullptr)` [READ:window_win32.cpp:540] 隐藏菜单栏）；窗口态 `bar_.visible()` 恒 false——`SetFullscreen(false)` 无条件 `visible_=false` [READ:src/ui/connection_bar.cpp:17-26]，`OnMouseMove` :37 与 `Tick` :54 在非全屏/不可见时不置可见，`Show()` 仅在 fullscreen 相关路径调用 [READ:connection_bar.cpp:25,31,39 / window_win32.cpp:861,1098,1230]。命中测试要求 `bar_.visible()` [READ:window_win32.cpp:1208]，故 kClose(:1248-1250) 与「1:1 WM_SIZE 重建 bar 后幽灵释放」均不可能；失败日志应打印 bar_visible=0。
- **剩余候选（未确证）**：①SC_CLOSE / 系统菜单「关闭」被误命中 [READ:window_win32.cpp:944-951,1786]；②owner-draw 弹层派发栈重入 [READ:window_win32.cpp:1725-1794,944-951]。50% 与 100% 仅 zoom 值不同、同分支，差异更可能在菜单几何/点击穿透而非映射。
- **UNVERIFIED 门**：无失败 stdout 前根因未定案。归因日志已内置 [READ:window_win32.cpp:813-818]：`win32: WM_CLOSE ... wp/lp/fullscreen bar_visible`；bar_visible=0 排除连接栏，结合 wp/lp 判 SC_CLOSE 还是重入。

## 4. 最小修复建议
不改映射（无缺陷）。依归因日志定位：若证实弹层重入→仿延迟化把视口重建/命令应用延后一帧或吞掉弹层关闭后首个残留 button（思路 :98-103/:575-579）；若 SC_CLOSE 误命中→修 owner-draw 命中几何。先有日志再定最小改动，避免盲改。

## 5. 真实鼠标红/绿复测
- 复现脚本：同一 exe、端口 3441、无 --ui-debug-port，Start-Process -RedirectStandardOutput 到文件；窗口截图定位「查看→缩放→100%」真实点击；绿判据：PID 存活、stdout 无 WM_CLOSE、标题「RTSC - zoom 100%」。
- 红证据：失败 stdout 的 `win32: WM_CLOSE ... bar_visible=0` 行 + Get-Process 确认退出；绿：修复后同点击存活且标题变更。禁 WM_COMMAND 注入。变异法（第16条，待执行 AI 定点）：改坏待测判定应稳定复现红，恢复为绿；改坏仍绿即假测试须重写。

## 6. 反思（覆盖全程）
方法：自底向上读 ID 定义→kCmd→HandleCommand→handler→退出路径→连接栏状态机，逐环附证据；对最高嫌疑（映射错位）用 static_assert 与全链值排除，再与 A 交叉核验。
不足与纠正：初稿把「连接栏残留命中」列为主候选，仅据命中测试 :1208-1258，未核其前置 `bar_.visible()` 在窗口态恒 false。A 指出点缩放必在窗口态（全屏菜单栏隐藏）、bar 窗口态恒隐藏；我独立复读 connection_bar.cpp:17-39 与 window_win32.cpp:540/1208 确认反驳成立，已证伪并降级 UNVERIFIED。教训：命中路径须先验证 gating 状态在所有入口可达；交叉核验拦下一处未自证误判。未亲自跑真机（只读角色），运行期结论依归因日志设计推断，已标 UNVERIFIED。红绿变异由执行 AI 定点执行（第16条）。
## 证据索引
ID/kCmd [READ:window_win32.cpp:107-118,1478-1486,1839-1845 / window.h:40-43,51-54,93-127,154-157]；退出 [READ:window_win32.cpp:749-751,807-829,1248-1250,944-951 / connection_bar.cpp:78-119]；缩放 handler [READ:view.cpp:57-62,466-476 / main.cpp:4593-4613]；无 PostQuitMessage 他处 [READ:window_win32.cpp:828 唯一]。
