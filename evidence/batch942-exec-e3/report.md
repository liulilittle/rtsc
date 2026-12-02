# batch942 执行 E3 报告（渲染管线：黑边 / 脏区 / 性能）

工作树基线：`F:\rtsc`（多代理共享未提交态）。写域：`src/client/graphics.cpp`、
`include/rtsc/client/graphics.h`、`tests/test_graphics.cpp`、
`tests/test_present_path.cpp`。改动前备份在
`.opencode/backups/batch942-exec-e3/`。未做任何 git checkout/reset/restore。

构建口径（C0）：
`vcvars64.bat` + `cmake --build F:\rtsc\build\ui-main --target
rtsc_graphics_tests rtsc_present_path_tests -j 8`，退出码 0，零错误零警告
（/W4 /WX）。

## 最终计数

- `rtsc_graphics_tests`：176 tests / 6552 checks / 0 failing tests / 0 failed checks
- `rtsc_present_path_tests`：5 tests / 22 checks / 0 failing tests / 0 failed checks

影响范围（契约 F）：

| 套件 | 结果 |
|---|---|
| rtsc_graphics_tests | 176/6552/0 fail |
| rtsc_present_path_tests | 5/22/0 fail |
| rtsc_view_tests | 79/7889/0 fail |
| rtsc_surface_tests | 20/945/0 fail |
| rtsc_client_tests | 59/335/0 fail |
| rtsc_d2d_render_path_tests | 7/66/0 fail |
| rtsc_ui_tests | 140/812/**2 fail**：`win32_front_buffer_is_a_complete_frame`（E1 A-1）、`gui_usb_count_uses_confirmed_add_device_event`（E2 C2）——均为 E1/E2 写域未实现项，与本任务改动无关 |

## 1. A-2 黑边（graphics.cpp RenderTo）

缺陷：`clear_if_hit` 把每条 bar 与图像目标矩形 `[cx0,cx1)×[cy0,cy1)` 求交；bar 与
图像按定义不相交，求交恒空，4 条 bar 从不清理。`present_out` 也只报图像矩形。

修复：
- `full_source_frame`（dirty 覆盖整源）时无条件 `FillRect` 清四条 bar
  （`graphics.cpp:2431-2443`）。
- `present_out` 在全源帧报整个视口 `Rect{0,0,dst.width(),dst.height()}`，
  部分帧仍报 `painted`（`graphics.cpp:2531-2540`）。
- `DrawCursor` 新增 `clip` 参数，只写 present 矩形内像素
  （`graphics.cpp:2877+`，声明 `graphics.h:665`），避免在未上屏区域留 cursor 像素。

红证（修复前）：
```
FAIL letterbox_bars_cleared_and_presented: sentinels == 0 (got 192, want 0)
FAIL present_rect_covers_every_painted_pixel: painted > 64
FAIL render_cursor_pixels_are_inside_present: missed == 0 (got 104, want 0)
```
绿证：上述三测试全绿（见 graphics-tests-green.txt）。
变异（把 bar 清空改回 `clear_if_hit` 钳位 + `presented->painted`）：
```
FAIL letterbox_bars_cleared_and_presented: sentinels == 0 (got 192)
FAIL present_rect_covers_every_painted_pixel: painted > 64
```
恢复后全绿。

## 2. H2 + N4/N5 合并（指针脏区）

- 删除 `graphics.cpp:378` 的 `coarse_dirty = true`（`:341/:391/:435/:454/:469/:484/:520`
  七处保留，见 grep：仅 kPtrPosition 分支不再置 coarse）。
- 指针脏区坐标改为 DrawCursor 口径：
  `(pointer_x_ - origin_x_ - hot_x, pointer_y_ - origin_y_ - hot_y, cw, ch)`，
  hot_x/hot_y 取 `cached_pointer_`（无缓存形状时为 0）（`graphics.cpp:387-399`）。

红证（修复前，coarse 下"小脏区"假绿用守卫捕获）：
```
FAIL pointer_move_dirty_is_small: !(d == 全屏)  // coarse 全屏
FAIL multimon_cursor_dirty_matches_draw_space: !(d == 全屏)
```
绿证：pointer_move_dirty_is_small / multimon_cursor_dirty_matches_draw_space /
pointer_dirty_uses_the_pointer_hotspot 全绿。
变异（裸坐标、丢 origin/hotspot）：
```
FAIL multimon_cursor_dirty_matches_draw_space: d.right >= 150+12
FAIL pointer_dirty_uses_the_pointer_hotspot: d.left == 19 (got 20)
```
额外变异（"只删 coarse 不改坐标"，即契约警告的真实漏绘）：把指针坐标改回裸 pointer_x/y 且不置 coarse -> multimon_cursor_dirty_matches_draw_space 与 pointer_dirty_uses_the_pointer_hotspot 均 FAIL（2 failing tests / 7 failed checks），证明该路径会真实漏绘且测试能抓到。恢复后全绿。`r`n`r`n恢复后全绿。断言带"脏区 < 全屏"守卫（`area < 400*400`、
`!(d == 全屏)`），避免 coarse 下假绿。

## 3. R5/R12 多矩形脏区

最终 API 签名（`graphics.h`）：

```cpp
static constexpr size_t kMaxDirtyRegions = 8;
const Rect& dirty_region() const noexcept;                 // 包围盒（兼容）
const std::vector<Rect>& dirty_regions() const noexcept;   // 已合并、已裁剪
bool dirty() const noexcept;
void clear_dirty() noexcept;                               // 清空集合与包围盒
void mark_all_dirty() noexcept;                            // 单矩形全屏
```

标记规则（`MarkDirtyRect`，`graphics.cpp:667+`）：
- 覆盖全屏 -> 单矩形全屏；
- 与已有矩形相交 -> 合并；
- 合并后面积增量 < 25%（`u_area*4 <= (a_area+r_area)*5`) -> 合并，否则追加；
- 超过 `kMaxDirtyRegions` -> 合并代价最小的两个（新旧配对比较取更优）。
- `dirty_region_` 始终由集合重算的包围盒。

验收：两个相距 1736px（1-D）的 64x64 更新：
```
two_far_small_rects_dirty_amplification_below_3x:
  rects.size() >= 2, covered >= 2*64*64, covered < 3*(2*64*64)
dirty_amplification_bound_holds_across_gaps: gaps 200/400/800/1736 全 < 3x
dirty_regions_merge_intersecting_rects: 1 rect, box 100..196
dirty_regions_cap_at_eight_and_collapse_a_full_surface: <=8, mark_all -> 1
```
红证：最初写出这些测试时 `rects.size() >= 2` 失败（单矩形实现）。
变异（`MarkDirtyRect` 改回单包围盒 `dirty_regions_.assign(1,r)`）：
```
FAIL pointer_move_dirty_is_small: rects.size() >= 2
FAIL two_far_small_rects_dirty_amplification_below_3x: rects.size() >= 2, covered >= 2*64*64
FAIL dirty_regions_cap_at_eight_and_collapse_a_full_surface: size >= 2
```
恢复后全绿。

## 4. R14 分带并行

实现（`graphics.cpp:2446-2478`）：
- 缩放段按 destination 行切 band，每带一个 `std::thread` 调
  `ScaleSurfaceClipped(surface_, dst, vt, cx0, y0, cx1, y1)`；
- 线程数 `bands = clamp(hardware_concurrency, 4, 16)`；
- 脏区像素 < `128*128` 回退单线程；
- `set_render_band_count_for_test(1)` 固定串行参考。

逐位一致验证（与单线程逐字节 memcmp，覆盖 bilinear/area/exact/fractional/fit 与
非零起点局部脏区）：
```
banded_scaling_is_bit_identical_to_single_thread: 21 checks, 0 fail
```
（E2 已新增 `ResampleBilinear`，resample.cpp 现有 7 处 thread_local：
:182/:451/:452/:529/:530/:605/:658。）

四几何端到端（缩放 + bar + RgbaToBgra，Release/NDEBUG，median of 11，limit 16.7ms）：
```
1080p 最大化 1904x1021:            5.25 ms
1440p 最大化 2544x1381:            8.50 ms
1920x1200 -> 1904x1021:            5.57 ms
1280x1024 -> 1904x1021:            4.50 ms
```
变异（强制串行 `bands=1`）性能测试变红：
```
1080p: 23.55ms, 1440p: 44.45ms, 1920x1200: 25.74ms, 1280x1024: 8.33ms
FAIL fit_frame_under_16_7ms (3 failed checks)
```
变异（band 少一行）逐位一致测试变红：
```
FAIL banded_scaling_is_bit_identical_to_single_thread: same (17 failed checks)
```
恢复后全绿。

present 结构守卫（`render_scaling_is_banded_and_thread_capped`）变异（去钳制
`bands = hw`）：
```
FAIL render_scaling_is_banded_and_thread_capped: hw < 4u ? 4u : ... not found
```

## 5. pan（H2/R15 传递）

E2 已落地 `ViewTransform.pan_x/pan_y` 与 8 参数 `ComputeViewTransform`，因此已接入：
- `graphics.h`：`set_pan(int,int)` / `pan_x()` / `pan_y()`（`graphics.h:434-440`），
  成员 `pan_x_/pan_y_`；
- `view_transform()` 传 `pan_x_, pan_y_`（`graphics.cpp:2351-2352`）。

`zoom_above_1_can_pan_to_far_corner`：zoom=2、16x16 源、16x16 视口，
centred vt=(-8,-8,32,32)、pan=-1000 钳到 (-16,-16)，far 角落为黄色 BR 象限。
变异（丢 pan 参数）：
```
FAIL zoom_above_1_can_pan_to_far_corner: corner.x == -16 (got -8)
```
恢复后全绿。

## 与 E2 的交互（已处理）

E2 把放大采样改为 bilinear（D-5），使 3 个"缩放后边缘像素必须纯源色"的既有断言
不再成立。graphics.cpp 侧不用改；test_graphics.cpp（本任务写域）改为：
- 内部像素仍断言纯色；
- 外部边缘断言"已绘制"（`> 0x40`）而非纯 0xFF；
- 保留原 bug 的可检出性（旧 rounding 漏绘会让该像素仍为黑/底色）。

涉及：`graphics_dirty_render_maps_source_rect_onto_a_scaled_view`、
`graphics_scaled_mapping_dirty_covers_the_scaled_rectangle`、
`graphics_scaled_mapping_dirty_rounds_the_far_edge_outward`。

## 未验证项（W5）

- 真实 RDP 会话 + 真机窗口的逐帧上屏验证（本机仅有 headless Surface；Win32 前端
  的像素级验证在 E1 写域）。
- 具体线程数在目标机器的实测（`hardware_concurrency` 取值依赖宿主；本机测得
  四几何全 < 16.7ms）。
- D2D 呈现路径下的 bar 清除像素级验证（DXGI 不可回读，见契约 G）。
- `rtsc_ui_tests` 中 2 个失败属 E1/E2 未实现项，本任务未修复（不在写域）。
