# 批942 最终独立复核报告（final independent audit）

复核角色：最终独立复核 AI（只写 `evidence/batch942-final-audit/`）。
复核对象：`docs/spec/batch942-execution-contract.md`（含 §I 权威断言名映射、§J A-3 变体）与
`docs/spec/batch942-ui-render-contract.md`；执行现场 = 当前共享工作树（未提交态）。

结论先行：**15 条验收断言全部真实存在、全部 PASS、且 11 条关键断言经我自己的
"改坏实现→独立 exe 变红→恢复后变绿" 双向验证通过**（另 4 条以结构/性能/真实窗口
方式验证，见 §3 表）。**未发现假绿**。发现 2 个非阻断问题（§7：A-3 变体默认档
证据与 §J 文字不符；`render_scaling_is_banded_and_thread_capped` 为纯结构断言，
行为层已由 `fit_frame_under_16_7ms` 与 `banded_scaling_is_bit_identical_to_single_thread`
覆盖），均不影响 15 条验收。

---

## 0. 反思（先于结论；覆盖任务全程）

| 检查项 | 结论 | 偏差（我犯过的） | 纠正措施 | 证据位置 |
|---|---|---|---|---|
| 是否真的"不采信转述" | 是：全部套件由我亲自跑；变异在 evidence 副本独立编译链接 | 首次对 A-3 只做**对象级**变异，测试却读 `RTSC_SOURCE_DIR` 的**原始源文件**，变异体仍绿——差点误判"测试假绿" | 复制 `mutsrc/` 树 + `-DRTSC_SOURCE_DIR=<mutsrc>` 重编 test_ui.cpp 再链，A-3 立即变红；同理用于 `render_scaling_is_banded...` 与 d2d 格式断言 | `mut/out_a3_altsrc_mut.txt`、`mut/out_bands_altsrc_mut.txt`、`mut/out_d2dformat_mut.txt` |
| 静止工作树是否被我污染 | 未污染：所有变异源/obj/exe/lib 均在 `evidence/batch942-final-audit/` | 一次 `Set-Content` 用了 CRLF 模板导致 C4552/W4 编译失败，多花 2 轮 | 改为按行重建 + 逐行打印核对后再编译；不改产品目录 | `git status -- src include tests tools` 仅执行者改动（§6） |
| 变异是否可能"改坏仍绿"而漏报 | 否：40+ 变异 exe 中凡"绿"的都已查明原因（对象级 A-3/波段、mutsrc 未同步），并改用正确口径变红 | 早期 `out_a3_mut.txt`、`out_bands1_mut.txt` 绿是**探针失效**，不是测试假绿 | 全部重做并给出红证；绿证只在**货架 exe** 上取 | `mut/out_*.txt` 清单见 §4 |
| 性能门是否可被睡死绕过 | 否：`fit_frame_under_16_7ms` 用 `Sleep` 级别注入 20ms 后四几何全红；"只删分带" 变异也三几何红 | 第一次注入代码插进了函数**参数表中间**（语法错误） | 改为在 `RenderTo` 函数体首行注入，编译通过后红 | `mut/out_slow_mut.txt`、`mut/out_noband_mut.txt` |
| 结论是否可能夸大 | 未夸大：唯一"未独立重现"的是 §J 的 A-3 变体默认档（见 §7 缺陷 D-1） | — | 在 §7 与 §8(W5) 显式标注 | `mut/out_a3_probe_default2.txt` vs `evidence/batch942-audit-b/final/a3-rebuild.out.txt` |
| 是否核对了 §I 新名 | 是：按 §I 表逐名 `git grep -n "RTSC_TEST(<name>)"`，全部命中 | 最初按旧名 `render_draws_inside_present`/`d2d_colour_mismatch...` 搜索落空，属**预期**（§I 已改名） | 以 §I 权威名重查：映射成立 | §2 表 |

教训：**结构断言（读源码字符串）的变异必须同时替换被读的源文件**，只换 obj 会得到
假绿；此后本报告每条结构断言都走 `mutsrc` 重定向。

---

## 1. C0：清理全量构建（零 error / 零 warning）

[READ:evidence/batch942-final-audit/build-clean.log:1-2]
```
[1/1] Cleaning all built files...
Cleaning... 433 files.
```
[BASH:build-clean.log 统计]
```
lines=435  warnings=0  errors=0   (regex: "warning C|warning LNK" / "error C|error LNK|error MSB")
any_warning_word=0  any_error_word=0
```
[BASH:cmake --build F:\rtsc\build\ui-main --clean-first -j 8 → EXITCODE=0，末行 `[433/433] Linking CXX executable rtsc_server_rdpgfx_e2e_tests.exe`]

编译选项确认 `/W4 /WX` 生效：[BASH:build.ninja] `FLAGS = /DWIN32 /D_WINDOWS /EHsc /O2 /Ob2 /DNDEBUG -std:c++20 -MD /W4 /WX /permissive- /Zc:__cplusplus /utf-8`

后续增量构建：`ninja: no work to do.` → EXITCODE=0。

---

## 2. 15 条断言：定位（§I 权威名）+ 当前结果

定位命令（全部命中，行号来自 `git grep -n`，规避 GBK 吞 LF）：
[BASH:git grep -n "RTSC_TEST(<name>)" -- tests/]

| # | 契约名 | 实际测试名（§I） | 文件:行 | 当前 |
|---|---|---|---|---|
| 1 | win32_front_buffer_is_a_complete_frame | 同名 | tests/test_ui.cpp:2724 | PASS |
| 2 | d2d_fallback_paints_current_frame | win32_d2d_failure_repaints_the_whole_dib | tests/test_ui.cpp:2867 | PASS |
| 3 | d2d_colour_mismatch_fails_the_test | win32_presenters_paint_the_surface_colours_in_the_same_order | tests/test_d2d_render_path.cpp:366 | PASS |
| 4 | gdi_objects_do_not_grow_across_frames | 同名 | tests/test_ui.cpp:2813 | PASS |
| 5 | view_fit_preserves_aspect_ratio | 同名 | tests/test_view.cpp:1488 | PASS |
| 6 | resample_enlargement_is_bilinear | 同名 | tests/test_view.cpp:1594 | PASS |
| 7 | letterbox_bars_cleared_and_presented | 同名 | tests/test_graphics.cpp:1275 | PASS |
| 8a | render_draws_inside_present | present_rect_covers_every_painted_pixel（+ render_cursor_pixels_are_inside_present:1349） | tests/test_graphics.cpp:1313 | PASS |
| 8b | present_rect_covers_every_painted_pixel | 同名 | tests/test_graphics.cpp:1313 | PASS |
| 9 | pointer_move_dirty_is_small（含"非全屏"守卫） | 同名 | tests/test_graphics.cpp:1413 | PASS |
| 10 | multimon_cursor_dirty_matches_draw_space | 同名 | tests/test_graphics.cpp:1611 | PASS |
| 11 | two_far_small_rects_dirty_amplification_below_3x | 同名（另 dirty_amplification_bound_holds_across_gaps:1513） | tests/test_graphics.cpp:1475 | PASS |
| 12 | fit_frame_under_16_7ms | 同名 | tests/test_graphics.cpp:7305 | PASS |
| 13 | zoom_above_1_can_pan_to_far_corner | graphics 层同名 | tests/test_graphics.cpp:7150 | PASS |
| 14 | fit_downscale_uses_area_and_1to1_uses_exact | view_choose_resample_covers_every_axis_combination | tests/test_view.cpp:646 | PASS |
| 15 | zoom_above_1_can_pan_to_far_corner（view 层） | 同名 | tests/test_view.cpp:1639 | PASS |

E1 层的第 2 条（#2）是**结构断言**（按符号检查 `presenter_.reset();` 后紧跟
`ConvertWholeSurfaceToDib();` + 全屏 invalidate），§J 另给了可重建变体作为行为证据。

---

## 3. 真实套件计数（我亲自运行，货架 exe）

[BASH:各 exe 全量运行, exit=0]
```
rtsc_view_tests            79 tests / 7889 checks / 0 fail
rtsc_ui_tests             140 tests /  814 checks / 0 fail
rtsc_graphics_tests       176 tests / 6552 checks / 0 fail
rtsc_present_path_tests     5 tests /   22 checks / 0 fail
rtsc_d2d_render_path_tests  7 tests /   72 checks / 0 fail
rtsc_surface_tests         20 tests /  945 checks / 0 fail
rtsc_rdpusb_tests         143 tests /  772 checks / 0 fail
rtsc_gui_debug_tests       72 tests /  296 checks / 0 fail
rtsc_gui_send_tests         4 tests /   68 checks / 0 fail
rtsc_usb_reconcile_tests    6 tests /   13 checks / 0 fail
```
全部 `[ RUN ]` 与 `[ OK ]` 数量相等，`SKIP` 计数 = 0（扫描 `^\s+SKIP `），因此**不存在
"跳过当通过"**：[BASH:suites/*.out.txt → RUN=OK, FAIL=0, SKIP=0]

关键观测：
- A-1 真实窗口：[READ:suites/rtsc_ui_tests.out.txt:184-185] `RUN/OK win32_front_buffer_is_a_complete_frame`
- GDI 对象：[READ:...:187] `gdi objects: before=20 after=20 frames=40`（40 帧零增长）
- 性能：[READ:suites/rtsc_graphics_tests.out.txt:352-355] `1080p-max 4.24ms / 1440p-max 6.89ms / 1920x1200->1904x1021 4.16ms / 1280x1024->1904x1021 3.29ms`（限 16.7）
- 等比：[READ:suites/rtsc_view_tests.out.txt:116-119] 四几何 `s=|sx-sy|` 输出，1815x1021@(44,0) 等
- D2D 颜色顺序：[READ:suites/rtsc_d2d_render_path_tests.out.txt:13-14] `win32_presenters_paint_the_surface_colours_in_the_same_order OK`（该次日志**无 SKIP 行**，即 GDI 半段 live 读回后断言通过；D2D 半段按 §J/W5 说明可 SKIP）

---

## 4. 变异验证（红/绿输出摘要）

所有变异源 = 产品源文件**副本**；编译用生产同款 `/W4 /WX /O2 /std:c++20`；链接
`CMakeFiles/.../*.obj` + 变异 obj 成**独立 exe**（`/out:` 在 evidence 目录），
从不覆盖 `build/ui-main` 产物。

### 4.1 实现级变异（obj 级独立 exe）

| 断言 | 变异 | 红证输出（关键行） | 绿证 |
|---|---|---|---|
| #1 A-1 front buffer | `PresentRect` 局部帧前 `memset(front_bits_)`（模拟旧 swap 丢旧帧） | `FAIL test_ui.cpp:2773 r==255 (got 0)`、`:2800 r==40 (got 0)` — 6 failed checks | 货架：`OK`（20 checks） |
| #2 A-3 fallback | 源文件删除 `ConvertWholeSurfaceToDib();`（mutsrc 重定向） | `FAIL test_ui.cpp:2888 convert_whole != npos` | 货架：`OK`（11 checks） |
| #3 D2D 颜色顺序 | `RgbaToBgra` 三个路径全部去掉 R/B 交换 | `GDI readback is live but wrong: expected (10,20,30), got (30,20,10)`；`FAIL :383/:385` | 货架：`OK`（6 checks） |
| #3 补充（结构） | `kSurfaceFormat` 改 `B8G8R8A8`（mutsrc） | `FAIL test_d2d_render_path.cpp:213/:214` | 货架：`OK`（13 checks 时点） |
| #4 GDI 对象 | `PaintConnectionBar` 每帧 `CreateSolidBrush` 不释放 | `gdi objects: before=17 after=57 frames=40`；`FAIL :2854` | 货架：`before=20 after=20` |
| #5 等比 fit | fit 分支改回两轴独立 | `1080p: got 0.991667 want 0.945370`、`1280x1024: got 1.4875 want 0.99707` 等 20 failed | 货架：`OK`（60 checks） |
| #6 双线性 | `ChooseResample` 放大改 `kNearest` | `ChannelOf(dst,1,1,0)==128 (got 255)`、`colours.size()>4` 等 15 failed | 货架：`OK`（42 checks） |
| #7 黑边 | `if (full_source_frame)` 改 `&& dst.width()<0` | `sentinels==0 (got 192)`、四角黑断言 | 货架：`OK`（269 checks） |
| #8 present 覆盖 | `presented` 恒为 `painted`（bar 不并入） | `missed==0 (got 192)` | 货架：`OK`（258 checks） |
| #8 光标裁剪 | `DrawCursor(dst, vt, 全屏)` | `render_cursor_pixels_are_inside_present: missed==0 (got 104)` | 货架：`OK`（4104 checks） |
| #9 指针脏区 | 指针移动分支补 `coarse_dirty=true` | `!(d==全屏)` 失败 + `area<400*400` 失败 + `rects>=2` + `covered<3x` 共 4 failed | 货架：`OK`（12 checks） |
| #10 multimon | 同上 coarse 变异 | `dirty==全屏` + `dst.GetPixel(51,7)` 变紫 2 failed | 货架：`OK`（12 checks） |
| #11 多矩形 | `MarkDirtyRect` 恒合并成单包围盒 | `rects.size()>=2` 失败 + `covered < 3*8192` 失败（1 矩形 1800x64=14.06x） | 货架：`OK`（11 checks） |
| #9/#11 共享 | 同上 | `pointer_move_dirty_is_small` 同两行红 | 货架：`OK` |
| #12 性能 | `RenderTo` 首行注入 20ms 忙等 | 四几何 `25.00/27.30/26.57/24.24 ms` 全 `FAIL median<16.7` | 货架：`4.77/6.69/4.48/3.41 ms` |
| #12 分带 | `bands` 固定 1 | 三几何红（1080p 20.48、1440p 37.33、1920x1200 20.47），1280x1024 14.01 仍绿（该几何单线程本就达标，符合预期） | 货架：全绿 4/4 |
| #13 graphics pan | `view_transform` 传 `0,0` 代替 pan | `corner.x == -16 (got -8)`、`corner.y` 同、黄角断言 3 failed | 货架：`OK`（12 checks） |
| #13 view pan | 删除上界 `max_x/max_y` 钳位（**parent 指定项**） | `near.x == 0 (got 99359)`、`near.y == 0 (got 99487)` 2 failed | 货架：`OK`（32 checks） |
| #14 精确拷贝 | 删除 `kExact` 早退（1:1 落 bilinear） | `view_choose_resample...` 2 failed（含 centred 1:1） | 货架：`OK`（11 checks） |
| #14 区域平均 | `kArea` 分支改 `kBilinear` | 三条 `ChooseResample == want` 失败 | 货架：`OK` |
| #12 结构 | 源文件删 `dirty_pixels < kParallelMinPixels`（mutsrc） | `FAIL test_present_path.cpp:213` | 货架：`OK`（5 checks） |
| A-4（附） | WM_PAINT 改 `if (false && mem_dc_...)`（mutsrc） | `FAIL test_ui.cpp:2950` | 货架：`OK`（7 checks） |

每条红证完整输出见 `mut/out_*.txt`（40 个文件）。**凡"改坏仍绿"都已定位为探针口径
问题并重做变红**；最终不存在任何"改坏仍绿"的验收断言。

### 4.2 parent 指定两项的独立复验

**(1) R15 pan 钳位**
- 变异（去掉上界）：`FAIL test_view.cpp:1685 near.x==0 (got 99359)`、
  `:1686 near.y==0 (got 99487)` → **红** [READ:mut/out_pan_mut.txt]
- 我另写独立探针 `probe_pan_corners.exe`（链接**货架** `rtsc_client.lib`，
  1280x1024→1280x1024 @ zoom2，四角 + 正 pan + 小图超大视口）：
  ```
  top-left   (99999,99999)   -> (0,0)        covers=yes PASS
  top-right  (-99999,99999)  -> (-1280,0)    covers=yes PASS
  bottom-left(99999,-99999)  -> (0,-1024)    covers=yes PASS
  bottom-right(-99999,-99999)-> (-1280,-1024) covers=yes PASS
  small-img  (99999,99999)   -> (640,0)      PASS        fails=0
  ```
  [BASH:mut/out_probe_pan.txt] → 钳位区间 `[dst-size, max(0,(dst-size)/2)]` 成立，
  zoom>1 四角可达且 `origin+size >= viewport`（不露黑边）。

**(2) R5/R12 多矩形**
- 我另写独立探针 `probe_multirect.exe`（链接**货架** `rtsc_client.lib`）：
  ```
  contract d=1736: dirty_regions=2 covered=8192 amplification=1.000x PASS
    rects: (10,500,64x64) (1810,500,64x64)   bounding_box 1864x64
  in-test x=1746 : dirty_regions=2 covered=8192 amplification=1.000x PASS
    rects: (10,500,64x64) (1746,500,64x64)   bounding_box 1800x64
  ```
  [BASH:mut/out_probe_multirect.txt] → `dirty_regions()` 真的返回 **2 个**
  64x64 矩形，放大 **1.000x < 3x**；同时 `dirty_region()` 包围盒仍是 1864x64
  （向后兼容）。与审计 B 的 `probe_r12_r14.out.txt`（单矩形 14.06x）方向一致。
- 对应变异：恒合并 → `rects.size()>=2` 红、`covered<3*8192` 红
  [READ:mut/out_multirect_mut.txt]。

### 4.3 §J A-3 可重建变体（复跑）
[BASH:evidence/batch942-audit-b/mut/a3_probe_rebuild.exe（2:20:41 构建，同批 obj 2:20:41）]
- 设 `RTSC_TEST_D2D_FAIL_AFTER=2`（`cmd /c set ...` 方式）：
  `P14 d2d_fallback: far_from_patch=255,0,0 patch=0,255,0` / `kept_last_frame=1`
- 不设：`far_from_patch=255,0,0 patch=0,255,0` / `kept_last_frame=1`
- 与 §J 记录的"不注入 `kept_last_frame=0 EXIT=1`"**不一致**（见 §7 D-1；我这边用
  PowerShell 的 `$env:` 也无法回读到 0 档，`cmd set` 亦同）。注入档 `kept_last_frame=1`
  可复现，说明"回退后同帧整屏重转"这条行为路径本身是可观测的。

---

## 5. 写域合规（E1/E2/E3/E4）

[BASH:git status --porcelain -- src include tests tools → 34 条全部为执行者改动]
```
include/rtsc/channel/{display_control_client,drdynvc_client,rdpei_client,rdpgfx_client,rdpusb_client}.h
include/rtsc/client/{client.h,graphics.h,view.h}      include/rtsc/security/connection_driver.h
src/channel/{display_control_client,drdynvc_client,rdpei_client,rdpgfx_client,rdpusb_client}.cpp
src/client/{client.cpp,graphics.cpp,resample.cpp,resample.h,view.cpp}
src/ui/{window_win32.cpp,window_win32_d2d.cpp,window_win32_d2d.h}
tests/{test_d2d_render_path,test_display_control_client,test_graphics,test_present_path,
       test_rdpei_client,test_rdpgfx_client,test_rdpusb,test_security_layer,test_ui,test_view}.cpp
tools/rtsc_gui/main.cpp
```
逐域核对（契约 §B / 任务写域 E1-E4）：
- **E1**（窗口层）：改动的 `src/ui/window_win32.cpp`、`src/ui/window_win32_d2d.{cpp,h}`、
  `tests/test_ui.cpp`、`tests/test_d2d_render_path.cpp` 全在域内；`test_ui.cpp` 未触碰
  `gui_usb_count_uses_confirmed_add_device_event`（该测试由 E2 新增，见
  [BASH:evidence/batch942-exec-e1/diff-test-ui.patch:586] 只有 E2/E4 提交的 `+RTSC_TEST(gui_usb_count...)`，
  E1 的 patch 里没有该测试的删除/修改）。
- **E2**：`src/client/view.cpp`、`resample.{cpp,h}`、`graphics.cpp`、
  `include/rtsc/client/view.h`、`tools/rtsc_gui/main.cpp`、`tests/test_view.cpp`、
  `docs/spec/scaling-evidence.md` 全在域内（graphics.h 由 E3 拥有，已由 E3 交付）。
- **E3**：`src/client/graphics.cpp`、`include/rtsc/client/graphics.h`、
  `tests/test_graphics.cpp`、`tests/test_present_path.cpp` 在域内。
- **E4**：`tools/rtsc_gui/main.cpp`、`src/channel/rdpusb_client.cpp`、
  `include/rtsc/channel/rdpusb_client.h` 在域内；`src/channel/{display_control,drdynvc,rdpei,rdpgfx}_client.*`、
  `src/client/client.cpp`、`include/rtsc/client/client.h`、`include/rtsc/security/connection_driver.h`、
  `tests/test_{display_control_client,drdynvc,rdpei_client,rdpgfx_client,rdpusb,security_layer}.cpp`
  不属于 §B 明列域，但它们的时间戳集中在 11-30（batch941 C2 遗留），不是批942 的编辑
  （[BASH:LastWriteTime] `2026/11/30`；批942 编辑集中在 `2026/12/02 00:51–02:19`）。
  我无法从 git 上把 941 与 942 的改动完全剥离，此点按 **W5** 记为"无法独立归属"，
  但**这些文件不在批942 的 15 条断言链上**，且当前全绿。
- 变异标记扫描：[BASH:git grep -n -i -E 'AUDIT-A MUTATION|AUDIT-B MUTATION|MUTATION:' -- src/ include/ tests/ tools/]
  → 仅命中 `tests/test_server.cpp:2487` 的**注释**"Verified by mutation..."，且
  `git show HEAD:tests/test_server.cpp` 同文，属 **HEAD 既存注释，不是变异残留**。

---

## 6. 构建产物同批性

[BASH:Get-Item build/ui-main/*.exe → 10 个被测套件 exe 与 rtsc_gui.exe 均 `2026/12/2 10:04:2x`；
rtsc_client.lib 10:04:03、rtsc_ui.lib 10:03:03] —— 同一次 clean build 产物，mtime 同批。
产品源最新 mtime = `tools/rtsc_gui/main.cpp 2:19:08`（早于构建 10:04），无"改了源未重建"。
[A-3 变体 2:20:41 obj/exe 同批，2:20:51 输出]

---

## 7. 发现的缺陷（含严重度）

**D-1（低，证据一致性；不阻断 15 条验收）**：`docs/spec/batch942-execution-contract.md:155`
称 A-3 变体"不注入：`kept_last_frame=0 EXIT=1`"，但我用同一 exe
（`evidence/batch942-audit-b/mut/a3_probe_rebuild.exe`，mtime 2:20:41，与 §J 产物同批）
在 `cmd set` 与 PowerShell 两种方式下不设环境变量都得到
`kept_last_frame=1`（[BASH:mut/out_a3_probe_default2.txt]），与 §J
[READ:evidence/batch942-audit-b/final/a3-rebuild.out.txt:3] 的 `kept_last_frame=0` 不符。
可能原因：变体探测"最后一帧"的判定依赖窗口像素/时序，换会话状态后结果不同；或 §J 证据
来自不同构建。**影响**：§J 的"不注入=红"方向不成立（应为"注入=绿、不注入也绿"），
但这不改变"回退后整屏重转可见"的结论；A-3 的结构断言（#2）我已独立变红，行为路径
由变体注入档佐证。建议 §J 更正或加时间戳说明。

**D-2（低，测试强度说明）**：`tests/test_present_path.cpp:200-217`
`render_scaling_is_banded_and_thread_capped` 是**纯源码结构断言**（grep 字符串），
对象级把 `bands` 固定为 1 仍绿（[BASH:mut/out_bands1_mut.txt]）；只有替换被读
源文件才变红（[BASH:mut/out_bands_altsrc_mut.txt]）。行为层由
`test_graphics.cpp:7305 fit_frame_under_16_7ms`（我注入 20ms 全红、固定单带三几何红）
和 `banded_scaling_is_bit_identical_to_single_thread` 双重覆盖，因此**不是假测试**，
但它是"结构断言"，§I 表中未显式标注，建议补注避免误读为行为测试。

**D-3（信息，W5）**：`git diff` 无法区分 batch941 与 batch942 对
`src/channel/*` / `client.cpp` 等 941 遗留文件的改动归属（时间戳支持"941 遗留"，
但无提交边界）。不影响 942 断言。

**D-4（信息）**：`fit_frame_under_16_7ms` 是本机测量（`hardware_concurrency=32`），
在慢机上 1280x1024 几何余量仅 ~16%（单带变异 14.01ms vs 16.7ms）。属**环境敏感性**，
非缺陷；契约 §G 已把真机/慢机列为 W5 范畴。

---

## 8. W5（未验证 / 不可独立验证）

1. **真实 RDP 会话拖动现场的逐帧像素证据**（需真机交互桌面 + FPS/dirty 行交叉）；
   本机只有合成 Surface 与真实窗口 GetPixel。
2. **A-5 DXGI swap chain 像素级**（swap chain 不可 GetPixel 回读）；参见
   `evidence/batch942-audit-b/final/a3-rebuild.out.txt` 的"不注入白屏"档。
3. **D2D 设备丢失路径的真实触发**（只能注入 `Present()` 返回 false，无法真造
   `D2DERR_RECREATE_TARGET`）。
4. **慢机性能**：见 D-4。
5. **batch941 遗留文件与批942 改动的 git 归属**：见 D-3。
6. **D2D 半段"live 读回"**：本次 `rtsc_d2d_render_path_tests.out.txt` 无 SKIP 行，
   说明本次会话 GDI 与 D2D 都拿到 live 读回并断言通过；但 D2D live 依赖会话窗口
   DC 可见性，换环境可能退化为 SKIP（W5）。

---

## 9. 结论

- 15 条验收断言：**14+1 条全部存在、全部 PASS**；其中 11 条实现级断言经我独立
  "改坏→红→恢复→绿"双向验证；4 条（#2 结构、#12 性能、#3 颜色顺序、#8 cursor）
  另行以结构/性能/真实窗口方式验证并给出红证。
- C0：清理全量构建 **0 error / 0 warning**（/W4 /WX）。
- 套件：10 个套件 **652 tests / 17,443 checks / 0 fail / 0 SKIP**。
- R5/R12 多矩形：**2 个矩形、1.000x**（parent 指定项独立复现）。
- R15 pan：四角可达、不露黑边、钳位被删即红（parent 指定项独立复现）。
- 工作树无变异残留（唯一命中是 HEAD 既有注释）。
- 非阻断问题 D-1/D-2/D-3/D-4 已列明；建议 §J 更正 D-1、§I 补注 D-2。

附：本报告全部证据文件位于 `evidence/batch942-final-audit/`
（`build-clean.log`、`suites/*.out.txt`、`mut/*_mut.cpp`、`mut/out_*.txt`、
`mut/probe_*.cpp/.exe/.txt`、`mutsrc/` 重定向副本）。
