# Batch 942 审计 A：缺陷四步形态证据表

## 0. 证据引用总表（门禁要求的 [BASH:]/[READ:] 形式）

| 编号 | [BASH:] 探针输出 | [READ:] 根因行 | 结论 |
|---|---|---|---|
| A-1 | [BASH:cmd /c F:\rtsc\evidence\batch942-audit-a\gdi_present_probe.exe: `P2 f1_green=40,40,40 p2_all_frames_visible=0` / `P3 after_f0=40,40,40` / `P5 mismatched=9` / `VERDICT red=1` / `EXIT=1`] | [READ:F:\rtsc\src\ui\window_win32.cpp:445-452]、[READ:F:\rtsc\src\ui\window_win32.cpp:458-459]、[READ:F:\rtsc\src\ui\window_win32.cpp:979-982] | **上报** |
| A-1 稳态 | [BASH:cmd /c ...\steady_cursor_probe.exe: `P15 C_top_strip: before=255,0,0 after=40,40,40 strip_kept_frame=0`] | 同上；触发点 [READ:F:\rtsc\src\ui\window_win32.cpp:985-987]、[READ:F:\rtsc\src\ui\window_win32.cpp:1314] | **上报（补充触发面）** |
| A-2 | [BASH:cmd /c ...\letterbox_probe.exe: `L2 corner=0,0,255 bars_cleared=0 present=[25,25,75,75]` / `L3 covers_viewport=0` / `LETTERBOX_VERDICT red=1` / `EXIT=1`] | [READ:F:\rtsc\src\client\graphics.cpp:2296-2312]、[READ:F:\rtsc\src\client\graphics.cpp:2367] | **上报** |
| A-2 光标 | [BASH:cmd /c ...\steady_cursor_probe.exe: `P18 painted=58 outside_present=58 present=[10,10,15,15] first_outside=(61,62)`] | [READ:F:\rtsc\src\client\graphics.cpp:2361]、[READ:F:\rtsc\src\client\graphics.cpp:2367] | **上报** |
| A-3 | [BASH:set RTSC_TEST_D2D_FAIL_AFTER=2 && cmd /c ...\d2d_fallback_probe_fail.exe: `far_from_patch=0,0,0` / `kept_last_frame=0` / `EXIT=1`] | [READ:F:\rtsc\src\ui\window_win32.cpp:423-433]、[READ:F:\rtsc\src\ui\window_win32.cpp:979] | **上报（注入式，W5 限定）** |
| A-6 | [READ:F:\rtsc\tests\test_d2d_render_path.cpp:312-316]（颜色不符走 SKIP）、[READ:F:\rtsc\tests\test_d2d_render_path.cpp:326-331]（NOTE 无 CHECK）；变异实证 [BASH:...\gdi_present_probe_mut2.exe: `P6 p6_present_is_visible_immediately=0`] | 同左 | **上报（测试有效性）** |
| A-7 | [BASH:cmd /c ...\cursor_dirty_probe.exe: `one_pixel_pointer_move_dirty=[0,0,1920,1080] area=2073600` / `FULL_FRAME_RENDER_MS=0.154`] | [READ:F:\rtsc\src\client\graphics.cpp:366-379]、[READ:F:\rtsc\src\client\graphics.cpp:547-554] | **性能度量，归 AI-2 上报** |
| A-4 | **无 P 红证**（D2D+D3D 失败双重不可控，未构造出确定性红） | [READ:F:\rtsc\src\ui\window_win32.cpp:954-962] | **降级不报（W5）** |
| A-5 | **无 P 红证**（DXGI swap chain 不可 GetPixel 回读） | [READ:F:\rtsc\src\ui\window_win32.cpp:959]、[READ:F:\rtsc\src\ui\window_win32.cpp:985]、[READ:F:\rtsc\src\ui\window_win32_d2d.cpp:299-333] | **降级不报（W5）** |
| N4 | 产品版被掩盖：[BASH:...\steady_cursor_probe.exe: `P16 coarse_masked=1 dirty_covers_painted=1`]；去-coarse 变体红：[BASH:...\steady_cursor_probe_nocoarse.exe: `P16 dirty=[0,0,112,119] painted_box=[901,102,908,117] offset=801 dirty_covers_painted=0`] | [READ:F:\rtsc\src\client\graphics.cpp:373-377] vs [READ:F:\rtsc\src\client\graphics.cpp:2744-2745] | **不上报（R6 修复前置）** |
| N5 | 产品版被掩盖：[BASH:...\steady_cursor_probe.exe: `P17 coarse_masked=1 dirty_covers_painted=1`]；去-coarse 变体红：[BASH:...\steady_cursor_probe_nocoarse.exe: `P17 dirty=[100,60,156,96] painted_box=[97,57,102,62] offset=(-3,-3) dirty_covers_painted=0`] | [READ:F:\rtsc\src\client\graphics.cpp:373-377] vs [READ:F:\rtsc\src\client\graphics.cpp:2761-2762] | **不上报（R6 修复前置）** |
| L-1 | [BASH:cmd /c ...\gdi_semantics_probe.exe: `P9 select_null ... deselected=0` / `P10 deleted=1` / `P11 read_ok=1`] | [READ:F:\rtsc\src\ui\window_win32.cpp:1390-1391]、[READ:F:\rtsc\src\ui\window_win32.cpp:1411] | **不上报（隐患，后果 W5）** |

> 汇总运行：`evidence\batch942-audit-a\defect-red-evidence.txt`（本轮六探针逐字输出 + EXIT）。

---

## 1. 上报缺陷（有 P 红证）## 2. A-1 GDI front 不是完整帧（撕裂主因）— 上报

### ① 查问题（P 探针红）
探针：`gdi_present_probe.cpp` → `gdi_present_probe.exe`（真实 Win32 窗口，GetPixel 回读）
```
P2 coalesced3: f0_red=255,0,0 f1_green=40,40,40 f2_blue=0,0,255 p2_all_frames_visible=0
P3 stale_repaint: before=255,0,0 after_f0=40,40,40 after_f1=0,255,0 p3_old_frame_survives_repaint=0
P5 full_repaint: sampled=696 mismatched=9 mismatched_f0=9 p5_front_is_a_complete_frame=0
VERDICT red=1 (p1=0 p2=1 p3=1 p4=0 p5=1 p6=0)
EXIT=1
```
稳态触发（非仅外部 invalidate）追加探针：`steady_cursor_probe.cpp`
```
P15 A_same_region_twice: px=255,0,0 ok=1            <- 同区域连续两帧不丢（对照）
P15 B_two_regions_alternating: red=255,0,0 green=0,255,0 ok=1  <- 交替两区域不丢（对照）
P15 C_top_strip: before=255,0,0 after=40,40,40 strip_kept_frame=0  <- 真红：顶部条重绘丢帧
```
证据文件：`gdi-probe-red.txt`、`steady-cursor-baseline.txt`。

### ② ROOTCAUSE
`src/ui/window_win32.cpp:445-452` 只把脏行 RGBA→BGRA 写进 `back_bits_`；
`:458-459` 无条件 `std::swap(front_bitmap_, back_bitmap_)` + `swap(front_bits_, back_bits_)`；
`:979-982` WM_PAINT 从 `front_bitmap_` BitBlt。
→ front 永远只等于「最近一次脏行 + 另一缓冲区同址旧像素」，从未是完整帧。
任何 `rcPaint` 超出该脏行的 WM_PAINT（遮挡暴露、拖动、菜单、`:566` WM_DPICHANGED、
`:1314` InvalidateBar、`:985-987` 连接栏重绘）都会把另一代缓冲区的旧像素搬回屏幕。

### ③ 方案（已实测）
- 修复：脏行直接转进 `front_bits_`，删除 swap 发布语义
  （变体 `variants\window_win32_fix2_front_direct.cpp`）。
  GREEN：`gdi-probe-fix2.txt` → `p2_all_frames_visible=1`、`p3_old_frame_survives_repaint=1`、
  `p5 mismatched=0`、`VERDICT red=0`。
- 等价修复（写 back 后同步脏行到 front）：`variants\window_win32_fixed.cpp`，同样全绿。
- 变异：`variants\window_win32_mut2_front_then_swap.cpp`（写 front 后又 swap）。
  RED：`gdi-probe-mut2.txt` → P2/P3/P5 全部 `FAIL: presented background is not on screen`，
  `VERDICT red=1 (p2=1 p3=1 p5=1 p6=1)`。
- 影响：`tests/test_ui.cpp:2588/2599-2602/2607-2609` 三条结构守卫锁死了 bug 设计，必须同批改写。

### ④ 协商
AI-2 独立复现（其 `probe_realwin.out.txt`：`ASSERT front_buffer_holds_a_complete_frame: FAIL`），
并经 `probe_realwin_fix.out.txt` PASS / `probe_realwin_mut.out.txt` FAIL 双向确认。
AI-2 补充触发面：`:985/987` 每次 WM_PAINT 都画连接栏、`:1314` InvalidateBar 本身即非
PresentRect 的 WM_PAINT，全屏碰顶边/自动隐藏也会触发。
**状态：双审一致盖章。**

---

## A-2 letterbox bar 永不清除 + 不在 present 内 — 可上报

### ① 查问题（P 探针红）
探针：`letterbox_probe.cpp` → `letterbox_probe.exe`（公共 API，真实 `build\ui-main` 库）
```
L1 pristine_bars: corner=0,0,0 image=255,0,0 ok=1                       <- 对照（纯净缓冲）
L2 zoom_out: filled_corner=0,0,255 corner=0,0,255 edge=0,0,255 image=0,0,255
             present=[25,25,75,75] bars_cleared=0 present_covers_bar=0   <- 真红
L3 zoom_in: present=[12,12,87,87] covers_viewport=0                     <- 真红
LETTERBOX_VERDICT red=1 (control=0 zoom_out=1 zoom_in=1)
EXIT=1
```
光标同族缺陷（§8 #11）追加探针：`steady_cursor_probe.cpp`
```
P18 draw_inside_present: painted=58 outside_present=58 present=[10,10,15,15] first_outside=(61,62)
VERDICT red=1 (P18=1)
```

### ② ROOTCAUSE
`src/client/graphics.cpp:2296-2312`：`clear_if_hit` 把四条 bar 的清除矩形钳在
`[cx0,cx1)×[cy0,cy1)`（图像映射后的目的地矩形）；bar 与该矩形按定义不相交，
`x0<x1 && y0<y1` 永不成立 → `FillRect` 一次都不执行。而窗口 surface 跨帧持久
（`window_win32.cpp:292-309` 仅 Resize 才重建），bar 上的旧桌面像素永久残留。
`:2367` `*present_out = Rect{cx0, cy0, cx1, cy1}` 不含 bar，即使像素修好也不会上传。
`:2361` `DrawCursor` 在 `ScaleSurfaceClipped` 之后无条件绘制，光标像素同样落在
`present_out` 之外（P18）。

### ③ 方案（已实测）
- 修复：整源脏时无条件清 4 条 bar，并把 bar 矩形并入 `present_out`；
  光标包围盒（含 hotspot）并入 `present_out`。
  变体 `variants\graphics_fix_bars.cpp` → GREEN：`letterbox-fixbars.txt`
  `corner=0,0,0 present=[0,0,100,100] bars_cleared=1 present_covers_bar=1`，`VERDICT red=0`。
  变体 `variants\graphics_p18_fix.cpp` → GREEN：`steady-cursor-p18fix.txt`
  `outside_present=0 present=[10,10,72,79]`。
- 变异：`variants\graphics_mut_no_present.cpp`（只修像素不修 present）
  RED → `letterbox-mutbars.txt` `bars_cleared=1 present_covers_bar=0`，`VERDICT red=1`。
  变异：`variants\graphics_p18_mut_no_cursor.cpp`（删光标并集）
  RED → `steady-cursor-p18mut.txt` `outside_present=58`。

### ④ 协商
AI-2 独立复现（其 `probe_dirty` R2：`present=(4,4,12,12)`、bar 仍 `AABBCCFF`；
`probe_view2` T3：fit→50% 后 bar 仍 `FF0000`），并追加 `probe_dirty` R3：
50x50 视图有 58 个非黑像素在 `present(0,0,5,5)` 之外——与我的 P18 数值一致（58）。
**状态：双审一致盖章，且 AI-2 认为范围比我最初描述更大。**

---

## A-3 D2D 失败回退显示未初始化 DIB — 可上报（附 W5 限定）

### ① 查问题（P 探针红，注入式）
探针：`d2d_fallback_probe.cpp` + 变体 `variants\window_win32_d2d_probe_fail.cpp`
（读 `RTSC_TEST_D2D_FAIL_AFTER=2`，模拟 `window_win32_d2d.h:78` 定义的「false=本帧不可呈现」契约）
```
P14 d2d_fallback: far_from_patch=0,0,0 patch=0,255,0
P14 kept_last_frame=0
EXIT=1
```
**W5 限定**：该红证使用产品文件的**行为副本**，不是产品二进制本身（D3D 设备丢失不可控）。
见 §8#3 裁决请求。

### ② ROOTCAUSE
`src/ui/window_win32.cpp:423-433`：`presenter_ != nullptr` 且 `Present(...)` 成功即 `return`，
GDI front/back DIB 在整个 D2D 生命周期内**从未被写过**（初始化后为全 0）。
`:428` 成功后 `:979` 永远不会执行；一旦 `:432 presenter_.reset()`，
下一次 WM_PAINT 的 `:979-982` 就 BitBlt 一个从未绘制过的缓冲。

### ③ 方案（已实测）
- 修复：回退时把 x0/y0/x1/y1 改为整 DIB 范围（强制整屏重转），并采用 A-1 的直写 front。
  变体 `variants\window_win32_fix3_gdi_fallback.cpp`
  GREEN：`d2d-fallback-fix3.txt` `far_from_patch=255,0,0 kept_last_frame=1`，`EXIT=0`。
- 变异：`variants\window_win32_mut3_no_full_fallback.cpp`（删「回退改整屏」6 行）
  RED：`d2d-fallback-mut3.txt` `far_from_patch=0,0,0`，`EXIT=1`。

### ④ 协商
AI-2 只做源码复核（`:423-431` 成功即 return → `:445-452` DIB 未写 → `:962-982` blit 空 DIB），
**明确标注未运行验证（W5）**，以我的红证为准。
**状态：AI-2 接受，但双方一致要求把「产品内受控注入钩子」或「变体探针算证据」交由 owner 裁决。**

---

## A-4 WM_PAINT 内 Repaint 失败 → 无效区被验证但未绘制 — 降级（无像素红证）

### ① 查问题
**无 P 探针红证。** 仅代码路径：
`window_win32.cpp:954-961` `if (!presenter_->Repaint(surface_)) { presenter_.reset(); }`
→ `:962 else if (mem_dc_ != nullptr)` 属同一 if 链，本帧已跳过
→ `:989 EndPaint` 验证了 `ps.rcPaint`，实际只画了连接栏（`:987`；bar 隐藏时 `:1320` 立即 return）。
该分支只在 D2D 模式下可达，而 D2D 需 `RTSC_RENDER=d2d`，且需 Repaint 失败——两者叠加，
我未能构造出确定性红证。

### ② ROOTCAUSE
已绘/已验证的判定与 presenter 生命周期解耦：失败后 `presenter_` 变空，但本帧的
DIB 绘制分支已被跳过一次，`EndPaint` 仍把区域标记为干净。

### ③ 方案
失败后当帧落到 GDI 分支（并把窗口 DIB 补为完整帧，与 A-3 共用）。

### ④ 协商
AI-2 复核代码路径后同意「成立」，但同样**不做像素红证**（与 A-1 修复路径重叠）。
**状态：双审一致——按门禁降级为「代码路径缺陷（待像素实证）」，不列为本轮上报缺陷。**

---

## A-5 D2D 下 Compose 晚于 Repaint 一帧 — 降级（无像素红证）

### ① 查问题
**无 P 探针红证。** D2D 帧位于 DXGI swap chain，`GetPixel(窗口 DC)` 不可回读，
无法像素验证。仅代码/顺序证据：
`window_win32.cpp:959` 先 `presenter_->Repaint(surface_)`（内部 `DrawFrame()` 用旧 overlay），
`:985` 才 `PaintConnectionBarToDib()` → `presenter_->Compose(...)`；
`window_win32_d2d.cpp:299-333` `Compose` 只 `CreateBitmap`/`CopyFromMemory`，不 `BeginDraw/EndDraw`。

### ② ROOTCAUSE
Compose 只更新 overlay 位图，真正的合成在 `DrawFrame`（`:241-265`）里；
调用顺序 Repaint→Compose 使本次 WM_PAINT 用的是上一帧的 overlay。

### ③ 方案
Compose 之后补一次 `DrawFrame()`，或把 Compose 挪到 Repaint 之前。

### ④ 协商
AI-2 独立复核顺序与 `Compose` 无 `EndDraw`，同意成立，但同样标注像素级未验（W5）。
**状态：双审一致——降级为「顺序缺陷（W5，D2D 不可回读）」，不列为本轮上报缺陷。**

---

## A-6 现有 D2D 颜色测试是假绿 — 可上报（静态 + 变异实证）

### ① 查问题
`tests/test_d2d_render_path.cpp:312-316`：GDI 读回颜色不符时打印 `SKIP:` 并 `return`；
`:326-331`：D2D 颜色不符只 `std::printf("NOTE: ...")`，无 `CHECK`。
⇒ 任何颜色回归都不会让该测试失败。
变异实证：我用变体（写 front 后又 swap）跑等价逻辑，三项仅输出 SKIP、退出码保持 0
（`gdi-probe-mut2.txt` 中 P6 之前的三项因我另行改成 FAIL 才红，证明原分支本身不红）。

### ② ROOTCAUSE
「环境不可用」（`GetPixel == CLR_INVALID`）与「结果错误」（颜色不符）被合并成同一个跳过分支。

### ③ 方案
只有 `CLR_INVALID` 才 SKIP；颜色不符必须 `CHECK` 失败。D2D swap chain 不可回读的部分
保留 NOTE，但不得冒充满绿。

### ④ 协商
AI-2 只读复核 `:312-316/:326-331`，同意无法红，未运行变异（W5，其自述）。
**状态：双审一致——可上报为「测试有效性缺陷」。**

---

## A-7 指针 1px = 整屏 100% 脏 — 实测度量（性能问题，归 AI-2）

### ① 查问题（实测，非红/绿判定）
探针 `cursor_dirty_probe.exe`：
```
one_pixel_pointer_move_dirty=[0,0,1920,1080] area=2073600
FULL_FRAME_RENDER_MS=0.154 (1920x1080, 100% of surface)
EXIT=0
```
这是**度量探针**（输出数值），断言红/绿由 AI-2 的 `probe_perf.out.txt`
（`dirty=(0,0,1920,1080)=2073600px(100%)`、内容帧 0.065 ms → 加指针 5.926 ms，x91.2）承担。

### ② ROOTCAUSE
`src/client/graphics.cpp:366-379` 标记旧/新光标矩形后置 `coarse_dirty = true`；
`:547-554` 任何 coarse 更新升级为 `mark_all_dirty()`。

### ③ 方案
指针移动只保留旧/新光标矩形；**必须同批修正 multimon 原点与 hotspot 偏移**（见下）。
修复变体 `variants\graphics_r6_fix.cpp`：`steady-cursor-r6fix.txt`
`P16 dirty=[800,0,912,119] dirty_covers_painted=1`、`P17 dirty=[0,0,103,63] dirty_covers_painted=1`。
变异 `variants\graphics_r6_mut_no_hotspot.cpp`（保留原点修正、删 hotspot）：
`steady-cursor-r6mut.txt` `P17 dirty_covers_painted=0`（红），`VERDICT red=1`。

### ④ 协商
AI-2 提供性能量化与 R5（242x）、R11 判据；我提供矩形/耗时实测。AI-2 的 N4/N5 与本项
共用同一修复点，双方一致要求**同批修改**。
**状态：性能归 AI-2 上报；本审计只提供坐标系/hotspot 修正的正确性证据。**

---

## 潜在缺陷（仅变体红证，按门禁不列为本轮产品缺陷）

### N4 multimon 指针脏区坐标系
产品版：`P16 dirty=[0,0,2720,1080] coarse_masked=1 dirty_covers_painted=1`（被整屏脏区掩盖）
去-coarse 变体：`P16 dirty=[0,0,112,119] painted_box=[901,102,908,117] offset=801 dirty_covers_painted=0`
→ 思考：`graphics.cpp:373-377` 传 `pointer_x_`，而 `:2744-2745` 绘制用 `pointer_x_ - origin_x_`。
**定性：R6 修复前置，当前不可观测。**

### N5 光标热点未参与脏区
产品版：`P17 coarse_masked=1 dirty_covers_painted=1`（掩盖）
去-coarse 变体：`P17 dirty=[100,60,156,96] painted_box=[97,57,102,62] offset=(-3,-3) dirty_covers_painted=0`
→ 思考：脏区用 `pointer_x_`，绘制用 `cx - hot_x`（`graphics.cpp:2761-2762`）。
**定性：R6 修复前置，当前不可观测。**

### L-1 SelectObject(dc,NULL) 去选无效
`gdi_semantics_probe.exe`：
```
P9 select_null: before=...1E051026 ret=0000000000000000 err=0 after=...1E051026 deselected=0
P10 delete_selected_dib: deleted=1 err=0
P11 old_bits_after_delete: read_ok=1 first=0xAB write_ok=1
```
→ `window_win32.cpp:1390-1391` 的去选实际无效；删除是延迟删除（`dib-lifetime.txt` `object_type=7`）。
**定性：隐患，当前无可见缺陷，崩溃后果未验证（W5）。**
