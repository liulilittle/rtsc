# Batch 942 审计 A：第三轮裁决答复（对 AI-2 十条）

## 0. 本文件新增的独立测量（先证据，后结论）

### 0.1 分带并行可达性（我自己的探针，不采信转述）

探针 `band_parallel_probe.cpp` → `band_parallel_probe.exe`
（`ScaleSurfaceClipped` 按目标行分带，与整帧输出逐字节 memcmp）

```
hardware_concurrency=32
[READ:F:\rtsc\evidence\batch942-audit-a\band-parallel.txt]
1080p  bands=1 best=21.012 ms identical=1 (125.8% of 16.7ms)
1080p  bands=2 best=11.023 ms identical=1 (66.0%)
1080p  bands=4 best=6.092  ms identical=1 (36.5%)   <- 达标
1080p  bands=8 best=4.195  ms identical=1 (25.1%)
1440p  bands=1 best=38.980 ms identical=1 (233.4%)
1440p  bands=2 best=21.975 ms identical=1 (131.6%)
1440p  bands=4 best=10.889 ms identical=1 (65.2%)   <- 达标
1440p  bands=8 best=6.808  ms identical=1 (40.8%)
1280x1024 bands=1 best=14.232 ms identical=1 (85.2%)
1280x1024 bands=4 best=4.156 ms identical=1 (24.9%)
BAND_VERDICT bit_identical_failures=0
```
12/12 组合逐位一致。线程安全的静态依据：
[READ:F:\rtsc\src\client\resample.cpp:182] `static thread_local std::vector<uint64_t> buf;`
[READ:F:\rtsc\src\client\resample.cpp:322-323] `static thread_local AxisCache xcache/ycache;`
[READ:F:\rtsc\src\client\resample.cpp:400-401] `static thread_local vbuf/out8`
[READ:F:\rtsc\src\client\resample.cpp:476] `static thread_local hbuf`
[READ:F:\rtsc\src\client\resample.cpp:529] `static thread_local acc32`
带间只共享 `src` 只读像素与 `dst` 的不相交行区间，无写冲突。

### 0.2 R11 精确边界（独立算术）

[READ:F:\rtsc\evidence\batch942-audit-a\r11-r12-boundary-math.txt]
```
cursor 12x19: horiz_union=247  diag_union=260   -> <2000 通过
cursor 32x32: horiz_union=1056 diag_union=1089  -> <2000 通过
cursor 43x43: horiz_union=1892 diag_union=1936  -> <2000 通过
cursor 44x44: horiz_union=1980 diag_union=2025  -> 水平过、对角不过（边界）
cursor 45x45: horiz_union=2070 diag_union=2116  -> 不过
cursor 64x64: horiz_union=4160 diag_union=4225  -> 不过
```

### 0.3 R12 精确边界

```
[READ:同上文件]
two 64x64 at d=100 : bbox=10496  ratio=1.3x  -> <3x 可达
two 64x64 at d=163 : bbox=14528  ratio=1.8x  -> <3x 可达
two 64x64 at d=320 : bbox=24576  ratio=3.0x  -> 临界
two 64x64 at d=321 : bbox=24640  ratio=3.0x  -> 不可达
two 64x64 at d=1920: bbox=126976 ratio=15.5x -> 不可达（AI-2 报 237x 是另一基线）
```

### 0.4 无 pan / scroll 的独立确认

[READ:F:\rtsc\src\client\view.cpp:242-315] `ApplyZoomInput` 只处理 wheel→zoom、Ctrl+digit、菜单命令，
无平移分支；[READ:F:\rtsc\include\rtsc\client\view.h] `ViewTransform` 只有 x/y/width/height/scale，
`ComputeViewTransform` [READ:F:\rtsc\src\client\view.cpp:110-113] 把 x/y 钳到 ≥0，
即放大后固定显示左上角。全仓 `grep pan|scroll` 无命中（除 ScrollLock 与 usage 文案）。

### 0.5 双线性与既有证据文档冲突的确认

[READ:F:\rtsc\docs\spec\scaling-evidence.md:95]
`| scale > 1（含 2x/3x 与 1.37x/1.5x 等分数） | 最近邻…每个目标像素复制某个源像素的精确…不产生新颜色 | E7（distinct=2，blended=0） |`
[READ:F:\rtsc\tests\test_view.cpp:269-273] `view_upscale_never_invents_a_colour` 的注释明写
「narrower than … An interpolating implementation fails this on a non-integer factor」。
⇒ 改双线性必然与 E7 文本及该测试冲突，必须先追加偏离条目。

### 0.6 单线程 area 快路径的确认（AI-2 纠偏为真）

[READ:F:\rtsc\src\client\resample.cpp:335-336]
`if (ax.uniform && ay.uniform && ax.uniform_count > 1 && ay.uniform_count > 1)`
——只有**整数**箱（uniform 且 count>1）才走该快路。等比 fit 的 0.9454 是非整数，
`uniform` 为假，落到 `:497` 通用双轴 tap 乘积。AI-2 的纠偏成立。
（我上一轮说「等比命中 `:399` 单 tap 快路径」是对 `:399` 的误读：`:399` 是
`ax.uniform && ax.uniform_count == 1`，即**放大/不变**轴，不是缩小轴。）

---

## 1. 逐条答复（a）-（f）

### (a) R14 唯一可达路径 = 分带并行 ≥4 带？

**同意，但需限定「已证实」而非「唯一」。**

- 同意部分：单线程实测中位 1080p 22.75 ms / 1440p 38.60 ms（`fit-budget-5runs.txt`），
  4 带实测 6.09 / 10.89 ms 且逐位一致（`band-parallel.txt`）。**分带并行是唯一已被我实测
  证明可达 R14 的路径。**
- 反对「唯一」的绝对表述：SIMD/查表等单线程优化未被测量，不能排除。
  我未能验证其可达性 → 标 **W5**。
- **必须补充的缺口（AI-2 未提）**：分带只覆盖 `ScaleSurfaceClipped`。
  真实一帧还有 `RenderTo` 的 4 条 bar `FillRect` + `DrawCursor`（[READ:src/client/graphics.cpp:2296-2312]、`:2361`）
  与 `PresentRect` 的 RGBA→BGRA 整帧转换（[READ:src/ui/window_win32.cpp:445-452]）。
  这些是串行段。R14 断言必须**端到端**测 `RenderTo → PresentRect`，不能只测缩放；
  否则测试会绿而 UI 仍卡。串行段预估 0.2–0.5 ms（AI-2 P4 实测 RGBA→BGRA 1904x1021 = 0.197 ms，
  `main.cpp:4348-4353` 的 present_ms 可交叉验证），属推测 → **W5**，须执行阶段实测。

### (b) R5/R12 本轮降级为已知限制？

**同意。**

- 算术依据见 0.3：两个 64x64 相距 320 px 时包围盒已 24576（3.0x），更远必然超过；
  `<3x` 只在 d<320 时可达。单矩形 API（[READ:include/rtsc/client/graphics.h:687] `Rect dirty_region_;`、
  [READ:include/rtsc/client/graphics.h:129] `const Rect& dirty_region()`）下无解。
- 不改 API 的替代方案：**分带多矩形**需要 present 循环逐矩形上传，仍要改
  `PresentRect(x,y,w,h)` 的调用方（[READ:tools/rtsc_gui/main.cpp:4344-4346]）与
  `GraphicsPipeline::RenderTo` 的 `present_out` 单矩形（[READ:src/client/graphics.cpp:2367]）
  → 等同于改 API，不构成「不改 API」方案。**因此我反对「有低成本替代」。**
- 降级为已知限制 + 后续契约，同意。

### (c) R11 措辞改为「≤32x32 光标」？

**同意，但建议给出精确边界而非只写 32x32。**

- `≤32x32` 是安全的：最大并集 1089 < 2000（0.2 节）。
- 精确边界：44x44 水平并集 1980 仍过，但对角并集 2025 已不过；45x45 全不过。
- 建议措辞：「12x19 默认箭头与 ≤32x32 彩色指针的 1px 移动，dirty < 2000 px；
  更大指针按 `2×(w+1)×(h+1) < 2000` 不可满足，改判 `dirty ≤ 2×(w+1)×(h+1)`」。
- **必须同时加**（AI-2 第 7 条已提出，我确认）：断言 `dirty 面积 < 全屏面积`，
  否则现行 coarse 全屏下该断言恒绿。我用 P16/P17 实测证明了这一点：
  `P16 coarse_masked=1 dirty_covers_painted=1`（产品版假绿）。

### (d) R10 先更新 scaling-evidence.md 再加 D-5？

**同意，且必须同批改测试。**

- 文档依据：0.5 节 [READ:scaling-evidence.md:95]。
- 额外必改（AI-2 未列全）：[READ:tests/test_view.cpp:269] `view_upscale_never_invents_a_colour`
  的存在意义就是「放大不产生新颜色」，双线性必然违反 → **必须删除或反转**；
  [READ:tests/test_view.cpp:628] `view_integer_2x_equals_reference_nearest` 同理；
  [READ:tests/test_view.cpp:598-615] `view_choose_resample_covers_every_axis_combination`
  的三处 `kNearest` 期望须改 `kBilinear`。
  顺序必须是：先改文档（D-5）→ 再改测试契约 → 最后改实现；否则中间态 C0 红。

### (e) R15 列为未实现？

**同意。** 依据 0.4 节：无 pan/scroll 代码，`ComputeViewTransform` 把 x/y 钳 0。

- 但必须同时修文案矛盾：`[READ:tools/rtsc_gui/main.cpp:239]` usage 写
  「zoom 1.0 = 1:1 (the default)」，而 `[READ:tools/rtsc_gui/main.cpp:1631-1633]` 默认 `fit_arg=true`。
  这是 AI-2 的 U4，我独立确认；它与 R15 的「可缩放宣称」是同一类过度宣称。
- 建议：R15 标「未实现（owner 决策）」，同时把 usage 的默认值描述改正。

### (f) §8 断言集最终一致版本

**必须保留（12 条中 8 条，条件已修正）**

| # | 断言 | 修正条件 |
|---|---|---|
| 1 | `win32_front_buffer_is_a_complete_frame` | 保留原样（P2/P3/P5 红证已备，`defect-red-evidence.txt`） |
| 2 | `letterbox_bars_cleared_and_presented` | 保留；加「present 必须含 bar」双断言（P18 红证已备） |
| 3 | `d2d_fallback_paints_current_frame` | 保留，但**先裁决注入缝**（见分歧 1） |
| 4 | `view_fit_preserves_aspect_ratio` | 保留；误差**只许**按 `scale_x/scale_y` 算（R9 修正） |
| 5 | `resample_enlargement_is_bilinear` | 保留，**前提**：D-5 文档 + 删除 test_view.cpp:269/628 |
| 6 | `pointer_move_dirty_is_small` | 保留；措辞改 (c)，且**必须**加「< 全屏」 |
| 7 | `multimon_cursor_dirty_matches_draw_space` | 保留；**必须**加「< 全屏」否则恒绿（我的 P16 产品版证明） |
| 9 | `fit_frame_under_16_7ms` | 保留，但判据改「端到端 RenderTo+PresentRect，分带 ≥4 带」；单线程不可达已实测 |
| 11 | `render_draws_inside_present` | 保留（P18 红证 + 修复绿 + 变异红，闭环已备） |
| 12 | 假绿修复 `test_d2d_render_path.cpp:312-316/326-331` | 保留；颜色不符必须 FAIL |

**应降级/删除**

| # | 断言 | 处置 | 理由 |
|---|---|---|---|
| 8 | `cursor_hotspot_offset_no_ghost` | **降级**为 R6 修复后的回归断言，不作本轮验收 | 产品版 `P17 coarse_masked=1` 不可观测；只有去-coarse 变体才红（`steady-cursor-nocoarse.txt`）。当前写它会假绿 |
| 10 | `two_small_rects_dirty_is_small` | **删除**（R12 defer） | 单矩形 API 下数学不可达（0.3 节）；留作后续契约 |

**我补充的缺失断言（AI-2 与契约 §8 均无）**

13. `gdi_objects_do_not_grow_across_frames`（R16 的可观测形式）：
    连续 N 帧 `PresentRect` 后 `GetGuiResources(GR_GDIOBJECTS)` delta==0。
    我已用同法证伪泄漏（`gdi-semantics.txt` P12 `delta=0`、`d2d-resource.txt` P7 `delta=0`），
    可直接复用为绿证基线。
14. `pointer_dirty_not_full_surface`：指针移动后 `dirty` 面积 < 全屏面积 × 0.5。
    这条是 6/7 的**前置守卫**，缺它则 coarse 全屏下两条断言恒绿（实证：P16/P17 产品版）。
15. `present_rect_covers_every_painted_pixel`：泛化 #11，覆盖 bar + 光标 + 缩放图像三者并集。
    P18 的 `present=[10,10,15,15]` 只含脏区、不含光标，是该断言的直接红证。
16. `fit_downscale_uses_area_and_1to1_uses_exact`：等比 fit 后 1080p 走 `kArea`、
    1:1 走 `kExact`（我已实测 `fit-budget.txt` 四组：`resampler=area` / `exact`）。
    防「等比改造把 fit 误改成 nearest/bilinear」的静默回归。

---

## 2. 与 AI-2 的一致 / 分歧

### 完全一致（10 条中的 8 条）
第 2、3、4、5、6、7、9、10 条，及第 1 条（其纠偏）——我用独立测量复核：
- 第 1 条：我确认 `resample.cpp:335-336` 只对整数箱走快路，并**主动纠正我上一轮对 `:399` 的误读**。
- 第 2 条：我 4 带实测 6.092/10.889 ms，与 AI-2 的 5.625/10.225 同结论（差异在负载）。
- 第 3 条：0.3 节算术独立确认。
- 第 4 条：我上一轮算得 6.13e-5；AI-2 得 4.3e-5~2.1e-4，同为超限，结论一致（数值差因几何不同）。
- 第 5 条：0.5 节文档引用确认。
- 第 6 条：0.2 节边界确认，并给出更精确的 44x44 边界。
- 第 7 条：我用 P16/P17 产品版假绿实证确认，证据比 AI-2 的描述更直接。
- 第 9 条：0.4 节确认。
- 第 10 条：同意（见分歧 1）。

### 分歧 1（需 owner 裁决，非事实分歧）
AI-2 第 10 条说「执行 AI 须先加测试钩子」，即**默认允许改产品加注入缝**。
我的立场：这属于产品改动，且 `d2d_fallback_paints_current_frame` 若靠产品钩子实现，
钩子本身就成为「测试专用分支」，有生产风险。两种处置各有代价：
- 加钩子：证据最硬，但产品多一条 `#ifdef`/环境变量分支；
- 用变体探针：零产品污染，但严格讲不是「产品代码路径」。
**我的 P14 红证正是变体探针**（`variants\window_win32_d2d_probe_fail.cpp`），
因此该条的证据等级是「产品文件行为副本」，属 **W5**。
请 owner 明确二选一，我不擅自替 owner 决定。

### 分歧 2（我更强的一方：R14 需端到端）
AI-2 的 R14 结论只覆盖 `ScaleSurfaceClipped`。我先前的 `fit-budget-5runs.txt` 显示
`RenderTo`（含 bar+光标）与 `ScaleSurfaceClipped` 有 0–10 ms 的差（负载相关），
说明串行段不可忽略但未量化。**我主张 R14 断言必须端到端**；AI-2 未提出此点。
这不是否定其测量，而是其测量范围不足。我标后者为 W5。

### 分歧 3（无实质分歧，仅表述）
AI-2 说 R12「237x」；我算得 15.5x（d=1920）。差异源于基线：
其 237x 应是「包围盒 / 两矩形实际像素（8192）」在 1080p 视口下的另一组几何，
我的是「包围盒 / touched」。两者都远超 3x，结论一致，无需争论；但**契约文本必须写明基线**，
否则执行 AI 会用错口径。

---

## 3. 四步形态自查（本轮所有上报项）

| 缺陷 | ①查问题（P 探针红） | ②ROOTCAUSE | ③方案 | ④协商 |
|---|---|---|---|---|
| A-1 | `[BASH:gdi_present_probe.exe EXIT=1]` P2 `f1_green=40,40,40` / P3 `after_f0=40,40,40` / P5 `mismatched=9`；稳态 `[BASH:steady_cursor_probe.exe]` P15 `strip_kept_frame=0` | `[READ:window_win32.cpp:445-452][:458-459][:979-982]` | 直写 front；变体绿 `gdi-probe-fix2.txt` / 变异红 `gdi-probe-mut2.txt` | AI-2 独立复现并盖章 |
| A-2 | `[BASH:letterbox_probe.exe EXIT=1]` L2 `bars_cleared=0 present=[25,25,75,75]` / L3 `covers_viewport=0` | `[READ:graphics.cpp:2296-2312][:2367]` | 整源脏清 bar + 并入 present；`letterbox-fixbars.txt` 绿 / `letterbox-mutbars.txt` 红 | AI-2 复现并扩大范围 |
| A-2b（光标） | `[BASH:steady_cursor_probe.exe]` P18 `outside_present=58 present=[10,10,15,15]` | `[READ:graphics.cpp:2361][:2367]` | 光标盒并入 present；`steady-cursor-p18fix.txt` 绿 / `-p18mut.txt` 红 | 新增，AI-2 的 probe_dirty R3 同数值（58） |
| A-3 | `[BASH:RTSC_TEST_D2D_FAIL_AFTER=2 d2d_fallback_probe_fail.exe EXIT=1]` `kept_last_frame=0` | `[READ:window_win32.cpp:423-433][:979]` | 回退整屏重转；`d2d-fallback-fix3.txt` 绿 / `-mut3.txt` 红 | AI-2 仅源码复核（W5），以我证据为准；注入缝待 owner 裁决 |
| A-6 | `[READ:test_d2d_render_path.cpp:312-316][:326-331]` 颜色不符走 SKIP/NOTE | 同左 | 颜色不符改 FAIL，仅 `CLR_INVALID` 跳过 | AI-2 只读复核同意（W5） |
| A-7 | `[BASH:cursor_dirty_probe.exe EXIT=1]` `dirty_area=2073600 limit=2000 -> FAIL` | `[READ:graphics.cpp:366-379][:547-554]` | 只标旧/新光标矩形 + 原点 + hotspot；`steady-cursor-r6fix.txt` 绿 / `-r6mut.txt` 红 | 性能归 AI-2；坐标系归我 |

**降级不报**：A-4（无 P 红证，D2D+设备丢失双重不可控）、A-5（DXGI 不可回读）、
N4/N5（产品版被 coarse 掩盖）、L-1（隐患无可见缺陷）。详见 `defects-four-step.md`。

---

## 4. 结论

**与 AI-2 一致，同意以上 10 条裁决**，但附三处补强：
1. R14 断言必须端到端（`RenderTo`+`PresentRect`），分带只覆盖缩放段（分歧 2）；
2. §8 必须新增 4 条断言（#13–#16），其中 `pointer_dirty_not_full_surface` 是 #6/#7 免于假绿的前置；
3. §8#3 的注入缝属产品改动，需 owner 明示二选一（分歧 1）。

---

## 5. 反思（第 3 条，覆盖全程，先于结论输出）

| # | 检查项 | 结论 | 偏差 | 纠正 | 证据位置 |
|---|---|---|---|---|---|
| 1 | 上一轮我把「等比 fit 走 `resample.cpp:399` 单 tap 快路径」当作 R14 会改善的论据 | **错误**。`:399` 条件是 `ax.uniform && ax.uniform_count == 1`，即**放大或不变**轴；等比 fit 0.9454 是缩小，`uniform_count > 1` 且非整数，落 `:497` 通用双轴 | 我读错了条件的作用域，据此得出「等比会更快」的方向性错误；实测 1280x1024 场景等比反而慢 2.17x，与误读方向相反 | AI-2 纠偏后我独立复核 `:335-336`（整数箱快路）与 `:399`（单 tap）两个条件，明确承认误读；本轮 (a) 与 0.6 节已改正 | [READ:resample.cpp:335-336]、[READ:resample.cpp:399]、[BASH:fit-budget-5runs.txt] |
| 2 | 我最初把 P16/P17（N4/N5）作为「确认缺陷」上报 | 产品版 `coarse_masked=1 dirty_covers_painted=1`，当前不可观测 | 我用「去-coarse 变体红证」代替了「产品红证」，属于把修复前置条件当成了现有缺陷 | 降级为「R6 修复前置」，并在 `defects-four-step.md` 单列「潜在缺陷（仅变体红证）」；本轮 (c)(f) 坚持 §8#6/#7 必须加「非全屏」守卫，正是因为此 | [BASH:steady-cursor-baseline.txt vs -nocoarse.txt] |
| 3 | A-4/A-5 是否可给像素红证 | 不可（D2D 设备丢失不可控 + DXGI swap chain 不可 GetPixel 回读） | 我曾试图用 A-3 的注入变体顺带证明 A-4/A-5，但那只能证 A-3，不能证这两个 | 明确降级为「代码路径缺陷（W5）」，不列入本轮上报清单 | [READ:window_win32.cpp:954-962]、[READ:window_win32_d2d.cpp:299-333] |
| 4 | `fit_budget_probe` 里「等比」耗时是否等于产品耗时 | **不等于**。等比分支用的是我写的参考 `EqualRatioFit` + 产品 `ScaleSurfaceClipped`/`ChooseResample`；「现 fit」分支才是产品 `GraphicsPipeline::RenderTo` | 若不声明，会被误读为「产品在等比实现下的实测」 | 本轮明确标注：等比数值是参考实现 + 产品重采样器；`ChooseResample` 与 `ScaleSurfaceClipped` 均为产品代码，故采样路径判定可信 | [READ:fit_budget_probe.cpp:41-57]（EqualRatioFit 为本探针自写） |
| 5 | 分带并行结论是否有产品证据 | 有。分带调用的是产品 `ScaleSurfaceClipped`，与整帧逐字节比对 12/12 一致 | 未测端到端（`RenderTo` 的 bar+光标 + `PresentRect` 转换仍串行） | 在 (a) 中明确标 W5，并要求 R14 断言必须端到端 | [BASH:band-parallel.txt] `BAND_VERDICT bit_identical_failures=0` |
| 6 | 是否存在「改坏仍绿」的假测试 | A-1/A-2/A-3/A-7 的修复变体均已做变异回红；A-6 已实证为假绿 | A-4/A-5/N4/N5/L-1 未做变异（因无产品红证，无从变异） | 只对「已上报缺陷」交付变异证据，不伪造 | `gdi-probe-mut2.txt`、`letterbox-mutbars.txt`、`-p18mut.txt`、`d2d-fallback-mut3.txt`、`-r6mut.txt` |
| 7 | 报告是否只有一处证据 | 否。每条上报项都有 `[BASH:]` 探针输出 + `[READ:]` 根因行 + 变体绿/变异红三件套 | — | — | `defect-red-evidence.txt`、`defects-four-step.md` §0 |

**教训**：
1. 读条件分支必须连同「该条件在什么轴上成立」一起读，`:399` 的 `uniform_count == 1` 是放大轴判据，
   我只看「uniform」就推断成快路径，方向反了。**信号的语义边界比信号本身更重要。**
2. 「变体红」≠「产品红」。凡是被另一处逻辑（coarse 全屏）掩盖的缺陷，
   只能定性为「修复前置」，且**必须**在修复后的断言里加「非全屏」守卫，否则修复后仍然假绿。
3. 性能结论必须绑定「谁在被测」：参考实现 + 产品重采样器 ≠ 产品端到端。
   本轮已把该边界写进 (a) 与 W5。

**仍缺（不掩盖）**：真实 RDP 会话下「拖动远端窗口」的现场逐帧证据（W5）；
端到端 R14（`RenderTo`+`PresentRect`）未测（W5）；SIMD 单线程优化未测（W5）。
