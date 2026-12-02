# 批942 契约 — GUI 撕裂/变形/性能/完善

状态：审计 A 已定案（红证+变异已独立复核），审计 B 待合并。
用户决策（原文确认）：等比适配窗口并留黑边；缩小时区域平均 + 放大时双线性；本轮四项全修。

## 0. 不可协商的行为规格

| 编号 | 给定 | 当 | 则 |
|---|---|---|---|
| R1 | 双缓冲窗口，脏区 D0 已上屏 | 再次对 D1（与 D0 不重叠）PresentRect，随后任意来源（遮挡/拖动/菜单/DPI）触发 WM_PAINT | 屏幕上 D0 与 D1 同时保持正确内容；任何重绘矩形内像素与本帧 Surface 一致 |
| R2 | 视图缩放/偏移改变（zoom 或 fit） | 整源脏区渲染 | 四条 letterbox 边被填黑且纳入 present 矩形，屏幕无旧桌面残留 |
| R3 | D2D presenter 任意时刻失败 | 本帧及此后帧 | 窗口显示本帧内容（GDI 回退整屏重转），不显示从未绘制的空 DIB |
| R4 | 默认启动（未显式 zoom） | 远端桌面尺寸与窗口宽高比不同 | 图像按单一比例等比缩放，宽高比保持，四周黑边；不出现非等比拉伸变形 |
| R5 | 任意缩放 | 放大 | 使用双线性插值；缩小使用区域平均；1:1 使用精确拷贝 |
| R6 | 远端指针移动 1px | 标记脏区 | 仅旧/新光标矩形及其映射范围变脏，不整屏标脏 |
| R7 | 每次 ShowWindow/遮挡暴露/拖动 | WM_ERASEBKGND | 不擦背景（返回非零），无闪白 |
| R8 | 视图几何未变 | 连续局部帧 | GDI 对象数（画笔/位图/DC）不增长 |

## 1. 已定案缺陷（审计 A，红证已独立复核）

- A-1（确认，真实窗口红证 `evidence/batch942-audit-a/gdi-probe-red.txt` P2/P3/P5）：`src/ui/window_win32.cpp:445-452` 只把脏行写入 `back_bits_`，`:458-459` 无条件 swap；新 front 不含旧脏行 → 非 PresentRect 发起的 WM_PAINT 会把旧帧内容搬回屏幕。修复：脏行直接写 front（或写入后同步到 front），移除"局部帧靠 swap 发布"的逻辑；`tests/test_ui.cpp:2588/2599-2602/2607-2609` 三条结构守卫必须同批改写为"发布前 front 已含本帧脏行"。
- A-2（确认，`letterbox-red.txt` L2/L3）：`src/client/graphics.cpp:2296-2312` 的 `clear_if_hit` 把清除钳在图像矩形内，bar 与之按定义不相交，永不执行；`:2367` present 只报图像矩形。修复：整源脏时无条件清 4 条 bar 并并入 present_out。
- A-3（确认，`d2d-fallback-red.txt` P14）：`src/ui/window_win32.cpp:423-433` presenter 成功即 return，GDI DIB 全程不维护；失败后 `:979` blit 空 DIB。修复：回退时强制整屏 GDI 重转。
- A-4（中）：`window_win32.cpp:954-961` Repaint 失败只 reset presenter，该次无效区未绘制。
- A-5（中，W5）：D2D 下 `:959` Repaint 早于 `:985` Compose，overlay 晚一帧；Compose 后不 EndDraw。
- A-6（确认）：`tests/test_d2d_render_path.cpp:312-316/326-331` 颜色不符只 SKIP，是假测试，必须改为 FAIL（仅 GetPixel 不可读时 SKIP）。
- A-7（确认，`cursor-dirty.txt` 1920x1080 全屏脏）：`src/client/graphics.cpp:366-379` 指针移动置 `coarse_dirty=true` → `:547-554` 整屏标脏。修复：仅保留旧/新光标矩形。
- L-1（隐患）：`window_win32.cpp:1390-1391` 依赖 `SelectObject(dc,nullptr)` 去选，实测无效；必须显式去选或延后删除。

## 2. 本轮新增能力（用户决策）

- N1 等比 fit：`ComputeViewTransform` 的 fit 分支改为单一比例 `min(dst_w/src_w, dst_h/src_h)`，居中并留黑边；非 fit 的 zoom 路径保持原语义。
- N2 双线性放大：新增 `Resample::kBilinear` 与 `detail::ResampleBilinear`；`ChooseResample` 由 kNearest 改为 kNearest→kBilinear 的放大路径；`docs/spec/scaling-evidence.md` 需追加该偏差说明。
- N3 性能：R6 生效后，指针移动帧的脏区从整屏降到光标矩形；`window_win32.cpp:1319-1351` 每帧 CreateSolidBrush/DeleteObject 改为缓存的持久画刷。

## 3. 红证准入（严格模式）

每个缺陷必须交付：
1. 当前实现下的可执行失败断言（真实产品代码路径，非模拟；允许真实窗口 GetPixel 或公共 API 探针）；
2. 可复现命令与输出（含退出码）；
3. 变异证据：把修复处改坏后该断言必须变红；
4. 独立验收方从零重跑并对照本契约原文逐条核对。

## 4. 写域互斥

- 审计：只写 `evidence/batch942-audit-*/`；
- 执行：只写 `src/`、`include/`、`tools/`、`tests/`；
- 验收：不写任何文件，只读与执行。

## 5. 已知环境事实

- 构建必须经 vcvars64：`$bat='C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'`，构建目录 `F:\rtsc\build\ui-main`（Ninja Release），已零错误。
- 基线：view 72 tests/7607 checks/0 fail；ui 133 tests/748 checks/1 failing（batch941 C2 残留 `gui_usb_count_uses_confirmed_add_device_event`，`tests/test_ui.cpp:3373-3383`，不得删除，必须由 C2 完成）。
- 真实 RDP 会话下的撕裂现场未取证（W5）：修复后需用 `fps:` 行 `dirty WxH` 与 `present ms` 交叉验证。

## 6. 审计 B 追加（已独立复核）

### 6.1 变形（用户已决策：方案 A 等比 + 黑边）
- D1（确认）：`src/client/view.cpp:70-72` fit 两轴独立；`:82-97` 不产生黑边。`tools/rtsc_gui/main.cpp:1631-1633` 无 rdp 文件时 `fit_arg=true` → **默认启动即非等比拉伸**。
- 实测拉伸比：1280x1024→1920x1080 = 1.422；真实机 1280x1024→1904x1021 = 1.492；16:9→21:9 = 1.333。
- 证据：[BASH:evidence/batch942-audit-b/probe_view2.out.txt T4 五行 DISTORTED]；[BASH:probe_dirty.out.txt R4 x/y=1.422222 ASSERT FAIL]。
- 契约冲突（必须同批改写）：`tests/test_view.cpp:742 view_fit_stretches_both_axes_to_fill_viewport`、`:768 view_fit_uses_independent_axis_ratios`、`:809 view_fit_upscales_to_fill_the_viewport`、`:938 view_fit_fills_odd_sized_viewport_exactly` 等 10 个测试锁定非等比契约。改等比后 `view_tests_aspectfix.exe` 实测 **72 tests/7607 checks/10 failing/168 failed checks**，即契约测试必须同步改。
- 证据：[BASH:evidence/batch942-audit-b/view_tests_aspectfix.out.txt 末三行]。

### 6.2 性能（量级已实测）
- P1（致命）：fit 混合缩放走 `src/client/resample.cpp:497-572` 通用双轴 tap 路径。1080p 最大化 1904x1021 = **21.607 ms/帧（129%）**；1440p 最大化 2544x1381 = **37.909 ms（227%）**；1280x1024→1904x1021 = 6.608 ms。
- 证据：[BASH:probe_fitcost.out.txt 八行]；[BASH:probe_view2.out.txt T1]。测试基准 `tests/test_view.cpp:1731-1764` 只覆盖已优化形状。
- P2（致命）：指针 1px → 整屏脏，`probe_perf.out.txt` P1 dirty=(0,0,1920,1080)=2073600px(100%)；内容帧 0.065 ms → 加指针 5.926 ms（x91.2）。
- P3（高）：单包围盒脏区放大 242x（`probe_dirty.out.txt` R5 dirty=1864x1064 touched=8192）。
- P4（中）：整屏 RgbaToBgra 1904x1021 = 0.197 ms / 7.42 MB。
- 关键交互：等比 fit 后 1280x1024→1904x1021 的 scale = min(1.4875, 0.9971) = 0.9971，退化为**纯缩小**，走 area 快路径；混合缩放场景因此显著减少。但 zoom 放大仍需双线性。

### 6.3 UI/功能缺陷
- U2（确认）：zoom>1 无平移，只显示左上角（`view.cpp:110-113` 居中后钳 0；全仓无滚动/pan）。`probe_view2.out.txt` T5：zoom2.0 时 2560x2048 仅可见 1280x1024。
- U4（确认）：`main.cpp:239` usage 写 "zoom 1.0 = 1:1 (the default)"，与 `:1631-1633` 真实默认 fit 矛盾。
- U5（确认）：连接栏每次 WM_PAINT 新建/销毁 2 个 HBRUSH（`window_win32.cpp:1326-1329`、`:1338-1340`）。
- U6（确认）：连接栏字形未 DPI 缩放（`:1319-1351` 无 CreateFont），对比 `connect_dialog_win32.cpp:481-483` 有 Sx。

### 6.4 新发现（AI-1 未覆盖，已复核）
- N4（确认）：multimon 指针脏区坐标系错误。`probe_multimon_cursor.out.txt` origin=(-800,0) 时 dirty.left=0 但光标画在 x≈1101。修 P2 时必须同时修坐标系，否则引入残影（`probe_cursor_mut.out.txt` 4 幽灵 + 4 越界为证）。
- N5（确认）：指针热点偏移未参与脏区；去 coarse 后 `probe_cursor_mut.out.txt` 出现 4 个幽灵像素。
- R5 独立于 R1/R2/R3：`probe_dirty_fixed.out.txt` 显示 R1/R2/R3 已 PASS 而 R5 仍 FAIL(242.1x)。

## 7. 最终行为规格（合并后，执行判据）

除 §0 的 R1-R8 外，追加：

| 编号 | 给定 | 当 | 则 |
|---|---|---|---|
| R9 | 默认启动 | 远端与窗口宽高比不同 | scale = min(dst_w/src_w, dst_h/src_h)，居中黑边，宽高比误差 < 1e-9 |
| R10 | 任意放大 | 渲染 | 走双线性；缩小走区域平均；1:1 走精确拷贝 |
| R11 | 指针移动 1px | 标记脏区 | 脏区面积 < 2000 px（1920x1080 视口），且含旧+新光标含热点偏移 |
| R12 | 两个相距很远的 64x64 更新 | 标记脏区 | 脏区放大倍数 < 3x（多矩形或分带，禁止单包围盒） |
| R13 | multimon 原点为负 | 指针移动 | 脏区坐标落在 surface 空间（与 DrawCursor 实际绘制位置一致） |
| R14 | 1080p 桌面在 1920x1080 最大化 | 整帧渲染+上屏 | 单帧 < 16.7 ms |
| R15 | zoom > 1 | 渲染 | 可平移到任意区域（或明确记为未实现并禁止宣称支持） |
| R16 | 连接栏可见 | 连续 WM_PAINT | GDI 画刷创建次数为 0（使用缓存对象） |

## 8. 验收断言集（双审必须一致确认）

必须新增/改写为可执行断言（真实产品代码路径）：
1. `win32_front_buffer_is_a_complete_frame`（真实窗口 GetPixel，3 帧不重叠 + 重绘旧矩形）
2. `letterbox_bars_cleared_and_presented`（GraphicsPipeline，present 含 bar）
3. `d2d_fallback_paints_current_frame`（注入 Present=false）
4. `view_fit_preserves_aspect_ratio`（等比，误差 <1e-9）
5. `resample_enlargement_is_bilinear`（构造 2x2→4x4 断言中间值既非原值也非最近邻）
6. `pointer_move_dirty_is_small`（<2000px）
7. `two_small_rects_dirty_is_small`（放大 <3x）
8. `multimon_cursor_dirty_matches_draw_space`
9. `fit_frame_under_16_7ms`（1080p 最大化）
10. `cursor_hotspot_offset_no_ghost`
11. `render_draws_inside_present`
12. 假绿修复：`test_d2d_render_path.cpp:312-316/326-331` 颜色不符必须 FAIL

每个断言必须交付：红证输出（当前实现）、修复后绿证、变异红证（改坏修复处必须变红）。
