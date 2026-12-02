# AI-2 审计摘要（batch942：变形 / 性能 / UI 缺陷）

完整报告：`F:\rtsc\evidence\batch942-audit-b\report.md`。产品代码零修改；红证探针全部在 `evidence\batch942-audit-b\`（可重跑）。

## 变形：是（已红证），且是默认行为
- `src/client/view.cpp:70-72` fit 时 `scale_x=dst_w/src_w`、`scale_y=dst_h/src_h` 两轴独立；`:82-97` 直接撑满客户区（无黑边）。
- `tools/rtsc_gui/main.cpp:1631-1633`：无 `--rdp-file`（或文件未写 `smart sizing:i:0`）时 `fit_arg=true` → **默认启动即非等比拉伸**。
- 实测拉伸比：1280x1024→1920x1080 = **1.422**；真实机器 1280x1024→1904x1021 = **1.492**；1920x1080→2560x1080 = **1.333**（`probe_view2.out.txt` T4 / `probe_dirty.out.txt` R4，`ASSERT aspect_ratio_kept: FAIL`）。
- 叠加最近邻放大（`resample.cpp:62-67`）→ 用户所说"又丑/各种变形/扭曲"。
- 最小改法：A 等比+黑边（已验证可行使 R4/R2 转绿，但 `tests/test_view.cpp` 10 个 fit 契约测试会红，必须同步改契约）；B 默认不 fit（一行改动、零测试破坏）。需 owner 决策。

## 性能热点（行号 + 量级）
1. **【致命】默认 fit 在常见分辨率超一帧**：`resample.cpp:497-572` 通用双轴 tap 路径。实测（`probe_fitcost.out.txt`，客户区由 `probe_metrics.out.txt` 实测）：1080p 桌面最大化 **20.4–21.6 ms**（122–129% @16.7ms）；1440p 最大化 **35–37.9 ms**（210–227%）；1280x1024 已优化形状仅 6.0–6.6 ms。`tests/test_view.cpp:1731-1764` 基准只覆盖已优化形状，漏掉现代分辨率。
2. **【致命】指针 1px 移动 → 整屏 100% 脏**：`graphics.cpp:366-380` 先标局部矩形，再在分支内 `coarse_dirty=true`（`:378`），尾部 `:547-554` `mark_all_dirty()`。实测 1920x1080 上 dirty=(0,0,1920,1080)，局部内容帧 0.065 ms → 加指针后 5.93 ms（**91x**）；fit 几何下 6.4 ms/帧。
3. **【高】单一并集脏区放大**：`graphics.h:58-67` + `graphics.cpp:659`。两个 64x64 更新（对角）→ dirty 1864x1064，**242x 放大**。
4. **【中】整屏转换**：`window_win32.cpp:445-452` `RgbaToBgra` 1904x1021 **0.197–0.218 ms**，7.42 MB/次；60fps 整屏脏 = 445 MB/s。DIB 并不每帧重建（`RecreateBitmap` 只在 Resize/初始化）。
5. 局部重绘本身有效：32x32 脏区 0.0002 ms（整屏 : 局部 ≈ 900x）；问题是它总被扩成整屏。

## 丑/功能缺陷（可核查）
- U2 **缩放无平移**：zoom>1 只显示左上角（`view.cpp:110-113` 居中后钳 0；全仓无滚动条/pan 逻辑；`probe_view2` T5：zoom2.0 时 2560x2048 只可见 1280x1024）。
- U4 `usage()` 写"zoom 1.0 = 1:1 (the default)"与真实默认 fit 矛盾（`main.cpp:239` vs `:1631-1633`）。
- U5 连接栏每次 WM_PAINT 新建/销毁 2 个 HBRUSH（`window_win32.cpp:1326-1329`、`:1338-1340`）。
- U6 连接栏字形未 DPI 缩放，而栏高/按钮是缩放的（`:1319-1351` 无 CreateFont；对比对话框 `connect_dialog_win32.cpp:481-483` 有 Sx）。

## 新发现的、AI-1 未覆盖的缺陷
- **[新] multimon 指针脏区坐标系错误**：`graphics.cpp:373-377` 用桌面坐标 `pointer_x_` 标脏，`DrawCursor`（`:2744-2745`）减了 `origin_x_`。左/上显示器原点为负（如 -800）时脏区与光标像素错开 800 px。`probe_multimon_cursor.out.txt`：dirty.left=300，光标在 1101（FAIL）。当前被 coarse 全屏掩盖，修 H2 后会显形。
- **[新] 指针热点未参与脏区**：`probe_cursor_mut.out.txt`（去 coarse 变异体）4 个幽灵像素 + 4 个画在 present 外。**必须与 H2 一起改**，否则修掉全屏脏反而引入残影。
- **[新] H1 解释了 A-1 的显形条件**：每帧 20–38 ms 重采样让 PresentRect 频率很低，任何外部 invalidate 更容易落在两次 Present 之间；指针整屏帧又让 front 恰好完整 → 拖动远端窗口时"A-1 + H1 + H2"三者叠加=用户看到的扭曲/撕裂。

## 对 AI-1 的复核
- A-1 独立复现（`probe_realwin.out.txt`：全窗 invalidate 后 frame0 红色带变黑，FAIL）；修复变体 PASS（`probe_realwin_fix.out.txt`）；"写 front 后再 swap"变异体红（`probe_realwin_mut.out.txt`）。**同意**。补充触发面：`window_win32.cpp:985/987` 每次 WM_PAINT 都画连接栏，`InvalidateBar`（`:1314`）本身就是非 PresentRect 的 WM_PAINT → 全屏下鼠标碰顶边/自动隐藏也触发旧帧回退。
- A-2 独立复现（R2/R3/T3），并补充：DrawCursor 画在 bar 上的像素也在 present 外。**同意**。
- A-3 仅源码复核（`:423-431` 成功即 return → DIB 从未写 → `:962-982` blit 空/旧 DIB），**未运行验证，标 W5**。
- A-5 源码复核成立：`window_win32_d2d.cpp:299-333` Compose 不 EndDraw，`DrawFrame`（`:241-265`）才上屏；`window_win32.cpp:954-989` 顺序使连接栏晚一帧。像素级未验（swap chain 不可回读），**W5**。
- D 项同意：`git show HEAD:tests/test_ui.cpp` 无该测试；工作树 `tests/test_ui.cpp:3360` 有；`tools/rtsc_gui/main.cpp:3603` 仍是 `else if (AddDevice)`，全文无 `usb_provider`/`OnDeviceAdded` → batch941 C2 未完成残留，保留红门。

## 测试/变异
- `build/ui-main\rtsc_view_tests.exe`：72 tests / 7607 checks / 0 fail。
- 等比 fit 变异体（`mut_view_fit.cpp`）：`view_tests_aspectfix.exe` 10 tests / 168 checks 红 → 现有测试确实在锁"非等比 fit"契约，改代码必须同步改契约。
- 去 coarse 变异体（`mut_graphics.cpp`）：R1/R2/R3 转绿，光标热点缺陷显形 → 证明断言有判别力，不是假测试。

## 未验证（W5）
D2D 全链路、A-3 运行时、A-5 像素级；`probe_realwin` 需交互桌面（锁屏会 SKIP）。

---

## 终版（第四/五轮，双审一致）

**终版共识文档：`evidence\batch942-audit-b\CONSENSUS-final.md`（执行 AI 以它为准）。**

三项新增红证，双审均已独立复跑并盖章：

| 项 | 结论 | 关键证据 |
|---|---|---|
| A-6 颜色交换假绿 | 已实证 | 原测试+通道交换 EXIT=0（`test_d2d_render_path.cpp:312-316` SKIP 吞错）；修复测试+通道交换 EXIT=1 |
| R15 无平移 | 已实证 | `view.cpp:242-315` 无平移输入、`view.h:23-39` 无偏移字段；四向矩阵 4/4 |
| U4 文档矛盾 | 已实证（撤销 W5） | 产品自写 .rdp：默认 `smart sizing:i:1`；usage(`main.cpp:239`) 称默认 1:1；无凭据则模态阻塞（D 组） |

- R14 终值：端到端 >=4 带（1080p 7.174 / 1440p 13.147 / windowed 6.448），2 带 1440p 20.509 为反证。
- `dirty_covers_painted` 在原版恒真，断言必须加「dirty<全屏」守卫（`probe_e2e.out.txt:22-23`）。
- 待 owner：§8#3 注入钩子 vs 变体探针；U4 改文本 vs 改默认值。
- 教训：复核他人证据先读探针接口（`a6_meta_probe` 用命令行参数、`view_pan_*` 用 `RTSC_EXPECT` 环境变量）。

## 终版（双审闭环，2026-12-01）

**唯一交付物：evidence\batch942-audit-b\CONSENSUS-final.md（12868 bytes，7 节，AI-1 × AI-2 双审一致）。**

盖章缺陷（全部红证 + 变异对照）：
- 必修 9 条：A-1 front 不完整 / D1 非等比变形 / H2+N4+N5（合并，必须同批）/ A-2 bar+present / R14 端到端 >=4 带 / A-6 颜色假绿 / R15 无平移 / U4 文档矛盾 / A-3 回退空 DIB
- 已知限制：R5/R12 单 Rect、R11 水平<=44 对角<=43、A-4/A-5 W5
- 追加断言 4 条：#13 GetGuiResources delta==0、#14 pointer_dirty_not_full_surface、#15 present_rect_covers_every_painted_pixel、#16 fit_downscale_uses_area

待 owner 裁决 2 项（两位审计一致推荐）：
1. §8#3 -> 裁「变体探针」（A-3 探针是编译期变体副本，产品零匹配注入符号，"注入钩子"是伪选项）
2. U4 -> 裁「改 usage 文本」（零行为风险，与 main.cpp:1611-1614 设计意图一致；改默认值会与设计注释冲突）

变异测试（第16条）全齐：A-1 修复 PASS/变异体 FAIL；去 coarse 使 3 断言转绿且缺陷显形；A-6 通道交换在修复测试下必红；R15 四向矩阵 4/4；U4 三向 .rdp 互异；R14 2带 FAIL/4带 PASS。

行号权威值（GBK 伪影修正后）：	ests/test_ui.cpp 三条结构守卫在 **2588/2599/2608**（HEAD 与工作树一致，零位移）。中文 locale 下禁止用 Get-Content 取行号。

双语审计共同教训（8 条，见 CONSENSUS-final.md §6）：其中第 8 条是本轮最贵一课——两位审计都因 GBK 解码伪影误判对方，往返两轮才收敛。
