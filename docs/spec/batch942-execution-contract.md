# 批942 执行契约（定案）

唯一执行依据：本文件 + `evidence/batch942-audit-b/CONSENSUS-final.md` + `docs/spec/batch942-ui-render-contract.md`（冲突时以本文件为准）。

## A. owner 已裁决（不可再议）

| 项 | 裁决 | 依据 |
|---|---|---|
| 默认视图 | **等比适配 + 黑边** | 用户原话确认 |
| 放大采样 | **双线性**；缩小区域平均；1:1 精确拷贝 | 用户原话确认 |
| 高倍缩放 | **必须实现平移**，不得降级为文档说明 | 用户选择"实现平移（推荐）" |
| 远距离脏区 | **必须改多矩形脏区**，不得降级为已知限制 | 用户选择"改多矩形脏区（推荐）" |
| §8#3 A-3 取证 | **变体探针**（产品零修改）；A-3 由 W5 升为已实证 | 双审一致 + 变体已存在 |
| U4 | **改 usage 文本**，默认保持 fit | 双审推荐 + 与默认等比 fit 一致 |

**审计共识中"R5/R12 降级""R15 列为未实现"两条被 owner 否决**，执行必须实现。

## B. 写域互斥（硬约束）

- **E1（窗口层）**：`src/ui/window_win32.cpp`、`src/ui/window_win32_d2d.cpp`、`src/ui/window_win32_d2d.h`、`tests/test_ui.cpp`、`tests/test_d2d_render_path.cpp`
- **E2（客户端渲染层）**：`src/client/view.cpp`、`src/client/resample.cpp`、`src/client/resample.h`、`src/client/graphics.cpp`、`include/rtsc/client/view.h`、`include/rtsc/client/graphics.h`、`tools/rtsc_gui/main.cpp`、`tests/test_view.cpp`、`tests/test_graphics.cpp`、`docs/spec/scaling-evidence.md`
- 双方禁止触碰对方文件；`tests/test_ui.cpp` 只允许改双缓冲结构守卫与连接栏画刷相关，禁止触碰 `gui_usb_count_uses_confirmed_add_device_event`。

## C. E1 任务（窗口层）

1. **A-1 撕裂**：`window_win32.cpp:445-452` 脏行改为直接写 `front_bits_`，删除 `:458-459` 的 `std::swap(front_bitmap_/back_bitmap_)` 与 `std::swap(front_bits_/back_bits_)`，保证任何 WM_PAINT 读到的 front 都是完整帧。
   - 同批改写 `tests/test_ui.cpp` 中 `win32_double_buffer_present_writes_back_then_swaps`：按**符号定位**（`body.find("static_cast<uint8_t*>(back_bits_)")`、`std::swap(front_bitmap_, back_bitmap_);`、`std::swap(front_bits_, back_bits_);`），断言改为"转换直接写 `front_bits_`"且"源码不存在 front/back swap"。禁止用行号定位（该文件中文 locale 行号会被 GBK 解码吞 LF 偏移 7 行）。
   - 验收：新增真实窗口 GetPixel 断言 `win32_front_buffer_is_a_complete_frame`：三帧不重叠区域全部保持、重绘旧矩形不回退。
2. **A-3 D2D 失败回退**：`window_win32.cpp:423-433` 当 presenter 返回 false 时必须整屏 GDI 重转（当前 DIB 从未维护），并保证本帧可见。
3. **A-4/A-5**（中）：WM_PAINT 中 Repaint 失败后同帧走 GDI 分支重绘；D2D 下 Compose 后补一次 DrawFrame，消除 overlay 晚一帧。
4. **A-6 假绿**：`tests/test_d2d_render_path.cpp:312-316/326-331` 颜色不符必须 FAIL，仅当像素回读不可用（CLR_INVALID）才 SKIP。
5. **R16 画刷**：`window_win32.cpp:1326-1329/1338-1340/1494` 每帧 CreateSolidBrush/DeleteObject 改为持久缓存画刷（初始化创建、销毁时删除）。
6. **L-1**：`window_win32.cpp:1390-1391` 显式去选（`SelectObject(mem_dc_, old_stock)` 或等价）后再删除旧位图，不依赖延迟删除。

## D. E2 任务（客户端渲染层）

1. **D1 等比 fit**：`view.cpp:70-76` fit 分支改为 `s = min(dst_w/src_w, dst_h/src_h)`，**直接** `scale_x = scale_y = s`，居中并留黑边；禁止 `lround` 后反算（实测误差 1.95e-4~2.08e-4）。`main.cpp:239` usage 文本同步改为实际默认（fit / smart sizing 开启、等比）。
2. **双线性**：新增 `Resample::kBilinear` 与 `detail::ResampleBilinear`；`ChooseResample` 放大走 bilinear、缩小走 area、1:1 走 exact。**先**在 `docs/spec/scaling-evidence.md` 追加 D-5 偏离条目（E7 写的是放大=最近邻），再改码。
3. **A-2 黑边**：`graphics.cpp:2296-2312` 整源脏时无条件清 4 条 bar（不钳在图像矩形内）；`:2367` `present_out` 并入 bar 区域，保证每帧上屏覆盖所有被绘制像素。
4. **H2 + N4/N5 合并（必须同批）**：删 `graphics.cpp:378` 的 `coarse_dirty = true`；`:373-377` 脏区改为 `(x - hot_x - origin_x, y - hot_y - origin_y, w, h)`，与 `:2744-2745` DrawCursor 口径一致。只删 coarse 不改坐标会真实漏绘。
5. **R14 分带并行**：`RenderTo` 的缩放段按 ≥4 带并行调用 `ScaleSurfaceClipped`（`thread_local` 已确保线程安全，12/12 逐位一致），端到端（缩放 + bar + RgbaToBgra）< 16.7 ms。小脏区回退单线程（避免线程开销）。目标几何：1080p 最大化、1440p 最大化、1920x1200→1080p、1280x1024 windowed。
6. **R5/R12 多矩形脏区**：把 `graphics.h` 的单一 `Rect dirty_region_` 扩展为**多矩形集合**（如最多 N 个 Rect + 合并阈值），`RenderTo`/`PresentRect`/`main.cpp` 消费方同步支持；验收：两个相距 1736px 的 64x64 更新，脏区面积放大 < 3x。
7. **R15 平移**：给 `ViewTransform`/`ZoomState` 增加偏移字段，实现拖动/滚轮平移，zoom > 1 可查看任意区域（不再钉死左上角）。
8. **batch941 C2 残留**：`main.cpp` 补 `usb_provider` + `OnDeviceAdded` + confirmed 事件接线，使 `tests/test_ui.cpp` 的 `gui_usb_count_uses_confirmed_add_device_event` 转绿（该测试不得删除/跳过）。

## E. 验收断言集（15 条独立断言 / 14 个编号；§8 含两个断言，必须全部红→绿→变异）

E1：
1. `win32_front_buffer_is_a_complete_frame`
2. `d2d_fallback_paints_current_frame`
3. `d2d_colour_mismatch_fails_the_test`
4. `gdi_objects_do_not_grow_across_frames`

E2：
5. `view_fit_preserves_aspect_ratio`（含最坏几何 1920x1200、1280x1024，误差 <1e-9）
6. `resample_enlargement_is_bilinear`（2→3 中间值既非两端）
7. `letterbox_bars_cleared_and_presented`
8. `render_draws_inside_present` / `present_rect_covers_every_painted_pixel`
9. `pointer_move_dirty_is_small`（**必须附"脏区 < 全屏"守卫**，否则 coarse 下假绿）
10. `multimon_cursor_dirty_matches_draw_space`
11. `two_far_small_rects_dirty_amplification_below_3x`（基线写死：1-D 分离 d=1736）
12. `fit_frame_under_16_7ms`（端到端，≥4 带，四个几何）
13. `zoom_above_1_can_pan_to_far_corner`
14. `fit_downscale_uses_area_and_1to1_uses_exact`

每个断言必须交付：当前实现红证输出、修复后绿证、改坏修复处后的变异红证。改坏仍绿即假测试，必须重写。

## F. C0 与影响范围

- 构建：`vcvars64.bat` + `cmake --build F:\rtsc\build\ui-main`，零错误零警告。
- 影响范围：`rtsc_ui_tests`、`rtsc_view_tests`、`rtsc_graphics_tests`、`rtsc_present_path_tests`、`rtsc_d2d_render_path_tests`、`rtsc_surface_tests`、`rtsc_gui_*`。
- 既有基线：view 72 tests/7607 checks/0 fail；ui 133/748/1 fail（batch941 C2 残留，E2 修复后应变绿）。

## G. 未验证项（W5，必须显式声明）

- 真实 RDP 会话拖动现场的逐帧证据（需真机交互桌面）。
- A-5 像素级（DXGI swap chain 不可回读）。
- D2D 设备丢失路径的真实触发。

## H. 跨文件接口定义（并行执行必须严格遵守）

### H1. pan（平移）
`include/rtsc/client/view.h`（E2 拥有）新增：
```cpp
struct ViewTransform {
    ...
    int pan_x = 0;  // <=0，视图内容相对视口的平移偏移
    int pan_y = 0;
};
ViewTransform ComputeViewTransform(int src_w, int src_h, int dst_w, int dst_h,
                                   double zoom, bool fit,
                                   int pan_x = 0, int pan_y = 0);
```
- fit 模式忽略 pan（内容总是完整可见）。
- zoom 模式：`vt.x = (dst_w - vt.width)/2 + pan_x`，`vt.y` 同理；随后把 `vt.x` 钳到 `[min(0, dst_w - vt.width), max(0, (dst_w - vt.width)/2)]`，保证可平移到四角且不露出超过居中位置的空白。
- `struct ZoomState` 增加 `int pan_x = 0; int pan_y = 0;`；`ApplyZoomInput` 在 zoom > 1 时消费鼠标拖动（左键按下+移动）与 Ctrl+滚轮之外的滚轮位移累积到 pan，并在 zoom 变化时把 pan 按比例缩放、钳制。

### H2. GraphicsPipeline 传递 pan（E3 拥有）
`include/rtsc/client/graphics.h` 新增：
```cpp
void set_pan(int x, int y) noexcept { pan_x_ = x; pan_y_ = y; }
int pan_x() const noexcept; int pan_y() const noexcept;
```
`view_transform()` 调用 `ComputeViewTransform(..., zoom_, fit_, pan_x_, pan_y_)`。

### H3. 多矩形脏区（E3 拥有，E4 消费）
```cpp
static constexpr size_t kMaxDirtyRegions = 8;
const std::vector<Rect>& dirty_regions() const noexcept;   // 已合并、已裁剪
const Rect& dirty_region() const noexcept;                 // 包围盒，向后兼容
void clear_dirty() noexcept;                               // 清空集合与包围盒
```
- 标记：新矩形若与集合中任一矩形相交或"合并后面积增量 < 阈值"则合并，否则追加；超 `kMaxDirtyRegions` 时合并代价最小的两个。
- 任一矩形覆盖全屏时直接退化为单矩形全屏。
- `mark_all_dirty()` 置单矩形全屏。

### H4. 消费者（E4 拥有 main.cpp）
- 单窗口：`for (const Rect& r : client.graphics().dirty_regions()) { RenderTo(surface, r, &present); PresentRect(present...); }`；`view_dirty` 仍走整源矩形。
- `set_pan(zs.pan_x, zs.pan_y)` 在 zoom/fit/pan 变化后调用。
- usage 文本改为反映真实默认（等比 fit / smart sizing 开启）。

### H5. 构建与验证
- 统一 `vcvars64` + `F:\rtsc\build\ui-main`。
- 各自完成后必须报告：构建退出码、目标测试计数（tests/checks/fail）、红→绿→变异三段输出。
- 禁止修改他人文件；如接口不足必须回报主代理，禁止擅自改对方文件。

## I. 断言名权威映射（2026-12-02 核对，均以 `git grep -n "RTSC_TEST(<name>)"` 验证存在）

| 契约编号 | 契约名 | 实际测试名（权威） | 位置 |
|---|---|---|---|
| 1 | win32_front_buffer_is_a_complete_frame | 同契约名 | tests/test_ui.cpp:2724 |
| 2 | d2d_fallback_paints_current_frame | **win32_d2d_failure_repaints_the_whole_dib** | tests/test_ui.cpp:2867 |
| 3 | d2d_colour_mismatch_fails_the_test | **win32_presenters_paint_the_surface_colours_in_the_same_order** | tests/test_d2d_render_path.cpp:366 |
| 4 | gdi_objects_do_not_grow_across_frames | 同契约名 | tests/test_ui.cpp:2813 |
| 5 | view_fit_preserves_aspect_ratio | 同契约名 | tests/test_view.cpp:1488 |
| 6 | resample_enlargement_is_bilinear | 同契约名 | tests/test_view.cpp:1594 |
| 7 | letterbox_bars_cleared_and_presented | 同契约名 | tests/test_graphics.cpp:1275 |
| 8a | render_draws_inside_present | **present_rect_covers_every_painted_pixel** | tests/test_graphics.cpp:1313 |
| 8b | present_rect_covers_every_painted_pixel | 同契约名（另配 render_cursor_pixels_are_inside_present） | tests/test_graphics.cpp:1313 |
| 9 | pointer_move_dirty_is_small | 同契约名 | tests/test_graphics.cpp:1413 |
| 10 | multimon_cursor_dirty_matches_draw_space | 同契约名 | tests/test_graphics.cpp:1611 |
| 11 | two_far_small_rects_dirty_amplification_below_3x | 同契约名（配 dirty_amplification_bound_holds_across_gaps:1513） | tests/test_graphics.cpp:1475 |
| 12 | fit_frame_under_16_7ms | 同契约名 | tests/test_graphics.cpp:7305 |
| 13 | zoom_above_1_can_pan_to_far_corner | 同契约名（graphics 层） | tests/test_graphics.cpp:7150 |
| 14 | fit_downscale_uses_area_and_1to1_uses_exact | **view_choose_resample_covers_every_axis_combination** | tests/test_view.cpp:646 |
| 15 | zoom_above_1_can_pan_to_far_corner（view 层对应） | 同契约名 | tests/test_view.cpp:1639 |

说明：编号 8 在契约中列为两个独立断言，实际由 `present_rect_covers_every_painted_pixel`（含 cursor 覆盖）承担；编号 15 在契约 §E 原为 `fit_downscale_uses_area_and_1to1_uses_exact`，实际实现为 `view_choose_resample_covers_every_axis_combination`，其覆盖 kExact/kArea/kBilinear 三条选择规则，语义等价且更完整。

## J. A-3 可重建变体（解除 W5）

- 变体源：`evidence/batch942-audit-b/mut/window_win32_d2d_probe_fail_rebuildable.cpp`（含 `bool D2dPresenter::Draw()` L349 与 `RTSC_TEST_D2D_FAIL_AFTER` 注入 L272-278）。
- 重建产物：`a3_probe_rebuild.exe`，构建日志零 error / 零 warning。
- 运行证据：`evidence/batch942-audit-b/final/a3-rebuild.out.txt`。**2026-12-02 复核更正**：该探针在当前主机上无论是否注入 `RTSC_TEST_D2D_FAIL_AFTER` 均输出 `kept_last_frame=1 EXIT=0`（我亲自运行两次确认），所以"不注入=红"的说法**不成立**，此处更正。
- A-3 的真实红证不依赖该探针，而依赖**行为级结构断言**：`win32_d2d_failure_repaints_the_whole_dib`（tests/test_ui.cpp:2867）。终审已做独立变异：删除 `ConvertWholeSurfaceToDib` 后该断言变红（FAIL test_ui.cpp:2888 `convert_whole != npos`），恢复后变绿（11 checks 0 fail）。
- 结论：A-3 的实施验证以结构断言 + 变异为准，探针输出仅作辅助参考，不宣称像素级等价。
## K. 终审结论与两项标注（2026-12-02）

终审（独立会话 ses_dcb8924d0ffezSPsYWBEcW0PXj）经 --clean-first 全量重建与 40+ 独立变异复核，结论：15 条断言全部真实存在且 PASS，11 条实现级断言经独立"改坏→红→恢复→绿"双向验证，无假绿。C0 零 error 零 warning；10 套件 652 tests / 17443 checks / 0 fail / 0 SKIP。

- **D-1（已更正）**：§J 关于 A-3 探针"不注入=红"的表述错误，实测两种模式均为 kept_last_frame=1。A-3 的红证以结构断言 `win32_d2d_failure_repaints_the_whole_dib` 的变异为准，已更正见 §J。
- **D-2（标注）**：`render_scaling_is_banded_and_thread_capped`（tests/test_present_path.cpp:200-217）是**源码字符串结构断言**，不是行为断言；obj 级固定 bands=1 时它仍绿。其行为覆盖由 `fit_frame_under_16_7ms`（注入 20ms 全红）+ `banded_scaling_is_bit_identical` 承担，故非假测试，但复核时必须按"结构断言"对待。
- **D-3（W5）**：batch941 遗留文件（src/channel/*、client.cpp 等，时间戳 11-30）与 942 改动在 git 中无提交边界，归属不可独立切分。
- **D-4（信息）**：性能门在本机 hardware_concurrency=32 下测得四几何 4.24/6.89/4.16/3.29 ms；1280x1024 单带变异 14.01 ms 余量仅 16%，属环境敏感项，慢机上需复测。

## L. 仍未验证（W5）

- 真实 RDP 会话拖动现场的逐帧像素证据。
- A-5 D2D overlay 像素级（DXGI swap chain 不可回读）。
- D2D 设备丢失的真实触发。
- 慢机 / 不同核数下的性能门。
- D2D live 读回依赖会话可见性，换环境可能退化为 SKIP。

## M. U6 连接栏字形 DPI 缩放（2026-11-08 追加，E1 写域）

- **缺陷**：`PaintConnectionBar` 用 `DrawTextW` 但从未选入字体，字形取系统默认；而 bar 高、按钮矩形、边距全部经 `DpiScaledBarConfig` 缩放。150%/200% 下按钮变大、字形不变，表现为错位与模糊。
- **修复**：`window_win32.cpp` 新增持久 `HFONT bar_font_` 与 `CreateBarFont()`，字高取 `bar_.button_size() * 3 / 5`（`include/rtsc/ui/connection_bar.h` 新增 `button_size()` 访问器）；`Start()` 创建、`WM_DPICHANGED` 重建、`Destroy()` 删除；`PaintConnectionBar` 内 `SelectObject(dc, bar_font_)` 并在返回前还原。D2D 路径 `PaintConnectionBarToDib` 复用同一函数，故两条绘制路径同时受控。
- **断言**：`window_bar_glyphs_use_a_dpi_scaled_font`（tests/test_ui.cpp）。红证：改码前 3 checks FAIL。绿证：141 tests / 827 checks / 0 fail。变异（5 处，各自转红后恢复全绿）：字形替换为 `DEFAULT_GUI_FONT`、字高改字面量 16、Start 接线删除、DPI 重建删除、Destroy 释放删除。
- **C0**：`build/ui-main` 全量 26 目标 0 error / 0 warning。
- **C10**：ui 141、graphics 176、view 79、present_path 5、surface 20、d2d_render_path 7、ui_debug 17、gui_debug 72，合计 517 tests，0 fail。
- **U6 断言性质（D-5，按 D-2 同口径标注）**：window_bar_glyphs_use_a_dpi_scaled_font 是**源码字符串结构断言**，不是像素断言；字形由 GDI 字体选入 DC，无无头回读路径。其行为覆盖只能靠真机 150%/200% 目视，属 W5。复核时必须按"结构断言"对待，不得当作像素级证明。
## N. 真实 GUI 会话目视证据（2026-11-08 追加，部分解除 §L 第 1 项）

- 环境：本机回环。服务器 tsc_server_host --allow-any-credentials --test-pattern --no-enhanced；客户端 tsc_gui --rdp（必须带 --rdp：--no-enhanced 下服务器选 PROTOCOL_RDP，不带则客户端报 "server selected a security protocol the client did not request"）。
- 证据目录：evidence/batch942-live/（5 帧 + README.md）。
- 已验证的视觉事实：
  1. live-1to1.jpg：1280x1024 会话 zoom 100% fit=0，测试图案横向 5 格、无滚动条、无静态撕裂伪影。
  2. live-fit-bars.jpg：窗口缩到 886x593 后 fit，图案保持宽高比、左右对称黑边、无拉伸变形。
  3. live-zoom200.jpg：zoom 200%，渐变色块边缘平滑（双线性），无最近邻方块。
  4. dialog-*.jpg：两种校验方式的对话框布局、DPI 字体、麦克风/摄像头/驱动器/串口/打印机开关全部就位。
- 仍未验证（保持 §L 其余项）：会话内拖动远端窗口的逐帧时序（测试图案服务器无窗口管理器，无法复现该手势）；zoom>1 的拖动平移未目视确认（合成拖动帧无变化且窗口在两次截图间失焦），平移正确性仍以 zoom_above_1_can_pan_to_far_corner + 钳位变异为准。
- 本轮同时修复 U4：usage 文本曾声称默认视图 1:1，与实现（默认 fit）矛盾；断言 gui_usage_documents_every_parsed_option 增加 3 个 check，红证 1 FAIL → 修复 → 绿 → 变异复原错误声明后再次 FAIL。
## O. V1 D2D 垂直同步缺陷（2026-11-20 追加，E1 写域）

- **缺陷**：D2dPresenter::CreateDeviceResources（src/ui/window_win32_d2d.cpp）以 D2D1_PRESENT_OPTIONS_IMMEDIATELY 创建 ID2D1HwndRenderTarget。Microsoft Learn《D2D1_PRESENT_OPTIONS》原文：D2D1_PRESENT_OPTIONS_IMMEDIATELY = "The render target does not wait until the display refreshes to present"；默认 D2D1_PRESENT_OPTIONS_NONE = "waits until the display refreshes to present"。ID2D1HwndRenderTarget 的呈现发生在 EndDraw 内，因此该标志使每次 EndDraw 都可能在扫描中途换帧——这正是用户描述的"游戏没有垂直同步那种画面撕裂"。
- **为何 GDI 路径没有此问题**：GDI 路径只 InvalidateRect，由 DWM 调度 WM_PAINT，本身不做呈现同步；缺陷仅存在于 opt-in 的 RTSC_RENDER=d2d 路径。
- **影响面**：拖动远端窗口时窗口内容每帧大幅变化，撕裂最明显；静态画面下不可见。所以此前 5 帧静态截图（evidence/batch942-live/）无法发现它，属时序缺陷，必须靠代码契约与官方语义判定。
- **修复**：改为 D2D1_PRESENT_OPTIONS_NONE（src/ui/window_win32_d2d.cpp:133-136），让 EndDraw 等待垂直刷新；渲染循环已有 ~60 FPS 上限（tools/rtsc_gui/main.cpp:3097 kMinFrameInterval = 16ms），不会因等待刷新而拖慢输入。
- **断言**：win32_d2d_presenter_uses_r8g8b8a8_and_dirty_uploads（tests/test_d2d_render_path.cpp:208）改为断言源码**不含** D2D1_PRESENT_OPTIONS_IMMEDIATELY 且不含 RETAIN_CONTENTS。红证：改码前 1 FAIL（源码仍含该标志）。绿证：7 tests / 73 checks / 0 fail。变异：把 D2D1_PRESENT_OPTIONS_NONE 换回 IMMEDIATELY 后再次 1 FAIL，恢复后 0 fail。
- **C0/C10**：全量 26 目标 0 error 0 warning；8 套件 517 tests / 16658 checks / 0 fail。
- **仍未验证（W5）**：D2D 路径的真实视觉撕裂消除需要肉眼观察拖动场景；本机无真实远程 Windows 桌面，静态截图无法证明时序缺陷已消失。
## P. V2 D2D 每帧一次呈现（2026-11-20 追加，E1 写域）

- **缺陷（V1 引入）**：V1 把呈现选项从 IMMEDIATELY 改为 NONE 后，EndDraw 每次都要等垂直刷新。而 PresentRect 是**按脏区**调用的（kMaxDirtyRegions = 8），原实现在 Present 内调 DrawFrame→EndDraw，于是多个脏区会在**同一帧内等多次刷新**，表现为拖动时的卡顿停顿（每帧最多 8 次 16.7ms 等待）。
- **修复**：把"上传"与"呈现"分离。
  - D2dPresenter::Present 只做 Upload（src/ui/window_win32_d2d.cpp），不再 DrawFrame。
  - 新增虚函数 Window::EndFrame()（include/rtsc/ui/window.h，默认空实现），Win32Window::EndFrame 调 presenter_->Draw() 恰好一次。
  - Win32Window::Present() 内部改为 PresentRect(...) + EndFrame()；GUI 渲染循环在**所有脏区 PresentRect 之后**调一次 windows[i]->EndFrame()（tools/rtsc_gui/main.cpp 单窗口与多窗口两条路径都加了）。
  - GDI 路径不变（它只 InvalidateRect，由 DWM 调度，无刷新等待），EndFrame 对其为 no-op。
- **断言**：win32_d2d_presents_once_per_frame_not_once_per_dirty_region（tests/test_d2d_render_path.cpp）。红证：改码前 2 checks FAIL。绿证：8 tests / 79 checks / 0 fail。变异：把 DrawFrame 放回 Present 后 2 checks FAIL，恢复后 0 fail。
- **C0**：全量 0 error / 0 warning。**C10**：10 套件 581 tests / 17067 checks / 0 fail。
## Q. V3 WM_PAINT 单次呈现（2026-11-20 追加，E1 写域）

- **缺陷（V1/V2 遗留）**：WM_PAINT 分支先 presenter_->Repaint(surface_)（内部一次 EndDraw），再 PaintConnectionBarToDib()（内部又一次 presenter_->Draw()）。V1 让每次 EndDraw 等垂直刷新后，**一次 WM_PAINT 就要等两次刷新**；连接栏有 auto-hide/hover/pin 动画，会持续触发 WM_PAINT，拖动时卡顿叠加。
- **修复**：PaintConnectionBarToDib 只做 Compose（上传 overlay），不再自行 Draw；WM_PAINT 分支在栏合成之后**统一调用一次** presenter_->Draw()，失败则回退 GDI 并重建完整 DIB。
- **断言**：win32_d2d_paint_presents_once_per_message（tests/test_ui.cpp）。红证：改码前 2 checks FAIL。绿证：142 tests / 834 checks / 0 fail。
- **变异**：MUT-A 把 presenter_->Draw() 放回栏合成 → 2 tests / 3 checks FAIL；MUT-B 在 WM_PAINT 里加第二次 Draw → 1 test / 1 check FAIL；恢复后全绿。
- **同步更新**：win32_d2d_paint_composes_bar_in_the_same_frame 原断言要求栏合成内有 Draw（即 A-5 的旧形态），改为断言**没有** Draw，并注明同帧保证由 WM_PAINT 分支的"单次呈现"承担。
- **C0**：全量 0 error / 0 warning。**C10**：10 套件 582 tests / 17071 checks / 0 fail。
## R. V4 Repaint 内部仍呈现（V3 假绿的更正，2026-11-20，E1 写域）

- **V3 的假绿**：V3 断言只统计 WM_PAINT 分支里 presenter_->Draw() 的字面出现次数，得出"每次消息只呈现一次"。但 D2dPresenter::Repaint 内部先 Upload 再 DrawFrame——它自己就呈现。于是 Repaint(...) + 末尾 Draw() 仍是**两次刷新等待**。断言通过，缺陷仍在。
- **修复**：拆出 D2dPresenter::RepaintStaged（只 Upload，不 DrawFrame）；Repaint 保留为 RepaintStaged + DrawFrame 供自持整帧的调用方使用；WM_PAINT 分支改用 RepaintStaged。
- **强化的断言**：win32_d2d_paint_presents_once_per_message（tests/test_ui.cpp）现在同时断言：
  1. 分支内必须出现 presenter_->RepaintStaged( 且**不得**出现 presenter_->Repaint(；
  2. 分支内 presenter_->Draw() 恰好 1 次；
  3. 栏合成函数内无 presenter_->Draw()；
  4. RepaintStaged 函数体内无 DrawFrame。
- **红证**：改码前 3 checks FAIL（含 RepaintStaged 缺失与 Repaint 仍在）。**绿证**：142 tests / 840 checks；d2d 套件 80 checks，合计 582 tests / 17078 checks / 0 fail。
- **变异**：MUT-V4 把分支改回 presenter_->Repaint(surface_) → 2 tests / 3 checks FAIL；恢复后全绿。
- **已知覆盖空白（诚实标注）**：MUT-V4b 删除 RepaintStaged 里 has_frame_ && !needs_full_upload_ 的短路后测试仍绿——该短路只影响"是否重复上传整帧"，属于性能冗余而非正确性，当前断言不覆盖它。若要覆盖需引入上传计数探针，本轮未做。
- **C0**：全量 0 error / 0 warning。**C10**：10 套件 582 tests / 17078 checks / 0 fail（含同步更新的 win32_present_path_routes_through_the_d2d_presenter 与 win32_paint_falls_back_to_gdi_in_the_same_message）。

## S. 反省：三轮 V1/V2/V3 修复的共同盲区

- V1（谁等刷新）、V2（每帧等几次）、V3（每条消息等几次）是同一根因的三层，逐轮发现而非一次枚举，代价是三轮返工。
- **V3 是假绿**：断言只数了直接调用点，没进入被调函数内部。教训：断言"某函数只被调用 N 次"时，必须先确认被调用函数自身不产生该副作用。
- 正确做法（本批已固化为记忆）：给阻塞型操作引入契约后，画一张"所有可达该操作的调用路径图"，逐路径核验，而非只修触发问题的那一条。
## T. batch928 失败上报：自动化不阻塞 + 深色主题框（2026-11-20，E4 写域 tools/rtsc_gui）

- **缺陷（用户实测指出）**：所有失败路径直接 MessageBoxW 弹原生模态框。两个问题：
  1. --ui-debug-port 自动化运行时无人点"确定"，进程被永久阻塞，表现为挂死；
  2. 原生 MessageBox 用系统主题，在深色会话里弹出刺眼白框，与连接对话框深色风格割裂。
- **修复**：
  - 新增 	ools/rtsc_gui/error_dialog_win32.{h,cpp}：ShowThemedMessage 自绘深色框（复用连接对话框调色板 kRgbBackground/kRgbCard/kRgbPrimary + 错误红/警告琥珀色强调条、DWM 圆角、DPI 缩放），ReportFailure 为唯一上报入口（总是写 stdout，按开关决定是否弹框），SetModalReportsAllowed(bool) 全局开关注入。
  - main.cpp 启动时 SetModalReportsAllowed(ui_debug_port == 0)：debug 端口开启即禁止模态框；17 处 MessageBoxW 全部替换为 tsc::gui::ReportFailure(...)，源码已无 MessageBoxW(。
- **断言**：gui_error_report_does_not_block_automation（tests/test_ui.cpp）+ 更新 gui_connection_failure_shows_a_message_box；	ests/test_connection_dialog.cpp 12 处旧断言由"必须有 MessageBoxW"改为"必须走 ReportFailure/ReportError"。
- **红证**：改码前 5 checks FAIL。**绿证**：ui 143 tests / 847 checks / 0 fail；connection_dialog 85/482/0。
- **变异**：把开关实参改为字面 	rue → 2 checks FAIL（断言检查实参必须含 ui_debug_port 且不含 	rue）；恢复后全绿。
- **实测**：--ui-debug-port 8766 下用错误密码连接，进程退出且**零模态窗口**（Get-Process 无 "RTSC: connection failed"）。
- **C0**：0 error / 0 warning。**C10**：全量 ctest 116/116 通过。