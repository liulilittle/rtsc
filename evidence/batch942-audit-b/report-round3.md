# batch942 审计 B 第三轮（回应 AI-1 的 A/B/C + 新增 windowed 最坏情形 + 分歧裁决）

产品代码零修改。探针：`probe_e2e.cpp` / `probe_e2e.out.txt`（本轮重跑，含新增第 4 案例）。
门禁：`run-gate.ps1` / `probe-gate-run.txt`（FAIL=16 PASS=14，其中 2 条为故意做红的变异体对照）。

## 反思（先于结论）

本轮起点的不足与偏差，逐条列出：

| # | 检查项 | 结论 | 偏差 | 纠正措施 | 证据位置 |
|---|---|---|---|---|---|
| 1 | R14 是否只测了缩放段？ | AI-1 指出我此前只测 `ScaleSurfaceClipped`，未含 bar + RgbaToBgra，属真实缺口 | 我原判「R14 已量化」不完整 | 写 probe_e2e 端到端重测 | `probe_e2e.out.txt:1-19` |
| 2 | 「dirty 覆盖 painted」在原版是否可判别？ | 不可判别：coarse 令 dirty==全屏，断言恒真 | 我原先把该断言当有效验收项 | 增加 `full_surface` 守卫，并证明其为假绿 | `probe_e2e.out.txt:21-23` |
| 3 | cursor_hotspot 是否本轮验收？ | 产品版 PASS 是 coarse 掩盖，只有去-coarse 变异体才红 | 我原先把它列为 §8#8 验收 | 降级为 R6 修复后的回归 | `probe-gate-run.txt:56-61` |
| 4 | 等比修复是否性能中性？ | **不是**：1280x1024 窗口化下修复后 1t 14.846ms（原 fit 10.2ms，AI-1 测等比 21.6ms） | 我此前未测该案例，可能低估修复成本 | 新增第 4 案例入 R14 判据 | `probe_e2e.out.txt:14-18`、`fit-budget-5runs.txt` |
| 5 | R12 两种基线谁对？ | 都对，取决于放置方式；契约必须写死基线 | 我此前与 AI-1 各报一数（15.5x vs 237.3x）造成表面冲突 | 同一产品路径实测两种放置 | `probe_e2e.out.txt:25-36` |
| 6 | R11 边界是否与 AI-1 一致？ | 完全一致（247/260、1056/1089、1892/1936、1980/2025、2070/2116、4160/4225） | 无 | 交叉核对两份独立计算 | `r11-r12-boundary-math.txt` vs 本轮算术校验 |

**教训**：①「性能中性」不能靠推理，必须新增最坏几何实测（窗口化 + 双轴同时降采样会掉出快路）；
②任何「覆盖性」断言必须先证明其在原版可判别，否则就是假绿；③跨人数字冲突先查分母/放置方式，再谈对错。

## ① 查问题（探针输出先于缺陷结论）

### A) R14 端到端（分带缩放 + 4 条 bar FillRect + RgbaToBgra）

`[BASH:probe_e2e.exe > probe_e2e.out.txt]`，best-of-3 × (1t:6rep / 多线程:4rep)：

```
1080p maximized  s=0.9454 dest=1815x1021 bars=(44,0)
  1t 22.332 FAIL | 2t 12.489 PASS | 4t  7.174 PASS | 8t 5.415 PASS
1440p maximized  s=0.9590 dest=2455x1381 bars=(44,0)
  1t 38.091 FAIL | 2t 20.509 FAIL | 4t 13.147 PASS | 8t 8.373 PASS
1920x1200 -> 1080p  s=0.8508 dest=1634x1021 bars=(135,0)
  1t 20.600 FAIL | 2t 11.379 PASS | 4t  6.767 PASS | 8t 5.400 PASS
1280x1024 windowed (worst)  s=0.9971 dest=1276x1021 bars=(314,0)
  1t 14.846 PASS | 2t 11.226 PASS | 4t  6.448 PASS | 8t 4.440 PASS
```

结论：
- 1080p/1440p/1920x1200 三例**单线程均不可达**（20.6~38.1ms）→ R14 必须走分带。
- **2 带在 1440p 不够**（20.509 > 16.7）→ 判据必须写 **>=4 带**，不能写「>=2 带」。
- 4 带：7.174 / 13.147 / 6.767 / 6.448，最差 13.147，余量 21%。
- windowed 最坏案例单线程也过（14.846，余量 11%），但**不能因此免除分带**：该案例余量小且机器负载波动可达 ±12%（见下）。
- DrawCursor 12x19 像素 <0.01ms；GDI blit 为 PresentRect 的 BitBlt，headless 不可测 → W5。

### B) 「dirty 覆盖 painted」在产品版是恒真假绿

```
product 1px move: dirty=(0,0,1920,1080) full_surface=1 -> dirty_covers_painted is VACUOUSLY true (guard needed)
ASSERT dirty_covers_painted_is_discriminating: FAIL(fake-green) (product version is a false-green assertion)
```

结论：§8#6/#7 必须先加「dirty 面积 < 全屏面积」前置守卫，否则断言恒真。
去-coarse 控制组（`probe-gate-run.txt:18-22,56-61`）证明加守卫后断言可判别：
产品版 hotspot PASS（coarse 掩盖）→ 去 coarse 后 FAIL（4 幽灵 + 4 越界）。

### C) cursor_hotspot 的真实性

`probe-gate-run.txt:56-57` 去-coarse 变异体 `hotspot_offset_no_ghost: FAIL` / `cursor_inside_dirty: FAIL`；
`:60-61` 产品版因 coarse 全屏 PASS。→ 断言本身有效，但原版不可判别，降级为 R6 修复后的回归。

### R12) 两种基线的实测对照

```
baseline A (1-D 分离 d, 水平): d=100 1.28x | d=163 1.77x | d=320 3.00x | d=1920 15.50x
baseline B (2-D 对角): dx=320,dy=0 -> 3.00x | dx=1736,dy=1016 -> 237.30x
measured (dx=320,dy=0):      dirty=384x64    amp=3.00x
measured (dx=1736,dy=1016):  dirty=1800x1080 amp=237.30x
```

结论：两基线各自正确，差异全部来自放置方式 → 契约必须写死基线措辞。

### R11) 边界交叉核对（与 AI-1 独立计算一致）

```
44x44: 水平 (44+1)*44=1980 过 | 对角 45*45=2025 不过
45x45: 2070 不过 | 64x64: 4160 不过 | 128x128: 16512
实测 probe_gate: 32x32=1056 (=(33)*32，与水平口径一致)
```

### 与 AI-1 的新分歧：windowed 单线程 14.846 vs 21.614

- 我的 e2e：`1280x1024 windowed 1t 14.846 ms`（best-of-3）。
- AI-1 `fit-budget-5runs.txt`：同一几何 equal-ratio `cost=21.614 ms`（其各 run 波动 21.6/22.8/23.6/52.2）。
- 差异原因（W5，两者皆有效实测）：(a) 探针口径不同——我的是 ScaleSurfaceClipped+Bars+RgbaToBgra 端到端，AI-1 的 cost 含其自身测量壳层；(b) 机器负载波动可达 ±12%~±100%。
- 裁决：**不改结论**。两者都表明 windowed 案例余量只有 11%~负值，必须靠分带（4t 6.448 稳定）；R14 判据写「>=4 带 + 端到端 <16.7ms」，并在契约备注「合成负载下单线程实测 14.8~23.6ms 不稳定，不得依赖」。

### 非缺陷对照（不计入缺陷数）

- `probe-gate-run.txt:5` front_buffer PASS（修复变体）/ `:8` FAIL（写 front 再 swap 的故意做红变异体）
- `:18/19/21/22` 去-coarse 控制组 PASS
- `:29` `recomputed_equal_fit_meets_1e-9: FAIL(4/4)` → R9 修复隐患（当前 fit 在反算前 return，只存在于未来修复）
- `:32-34` `aspect_error_below_1e-9 PASS x3`（不反算写法）
- `:41` `band_parallel_is_bit_identical PASS`
- `:47` `2to3_discriminates_nearest_from_bilinear PASS`

### 未实证 → 不报缺陷（W5）

A-3 运行时注入（`fail_next_|RTSC_D2D_FAIL` 全仓 0 匹配）、A-5 像素级回读（swap chain 不可回读）、
R16（`brush_count|GetGuiResources` 全仓 0 匹配）、§8.3 注入缝（无）。

## ② 根因 / ROOTCAUSE

| 缺陷 | 根因（[READ]） |
|---|---|
| A-1 front 不完整 | `window_win32.cpp:445-452` 只把脏行转进 back_bits；`:458-459` 无条件 swap；`:979` 从 front_bitmap_ blit |
| D1 非等比变形 | `view.cpp:70-72` 两轴独立算 scale；`tools/rtsc_gui/main.cpp:1631-1633` 默认 fit_arg=true |
| H2 指针 1px→整屏 | `graphics.cpp:378` 分支内置 `coarse_dirty=true` → `:547-554` mark_all_dirty() |
| N4/N5 坐标+热点 | `graphics.cpp:373-377` 用桌面坐标 pointer_x_ 标脏（未减 origin_x_、未减热点）；`:2744-2745` DrawCursor 减了二者 → 两处口径不一致 |
| A-2 bar 不清/present 漏报 | `graphics.cpp:2296-2312` clear_if_hit 以图像矩形 cx0..cx1 为界（bar 与图像不相交→永不清理）；`:2367` present 只报图像矩形，而 `:2361` DrawCursor 已画到 bar 上 |
| R5/R12 单包围盒 | `graphics.h:129` 只返回一个 Rect；`Rect dirty_region_`（`graphics.h:687`）→ 单轴向对齐下界 (64+d)·64 |
| R14 单线程不可达 | `resample.cpp:335-336` 仅双轴 uniform 且 count>1 走快路；0.9454 等比落 `:497` 通用 tap；`:399` 是 `uniform_count==1`（放大/整数）分支——等比 fit 不走它 |
| R11 面积随尺寸膨胀 | `graphics.cpp:367-372` 按光标尺寸标脏，1px 移动面积 ≈ (w+1)·h |
| R9 反算隐患 | `view.cpp:82-97` fit 提前 return；若未来复用 `:101-108` 取整后反算，等比性破坏（1.95e-4~2.08e-4） |
| windowed 退化 | 等比修复后 1276x1021 双轴 <1 且非整数均匀 → 落 `:497` 通用 tap，比原 fit 的水平放大快路（`:399` near）慢约 2x |

## ③ 方案 / plan

1. **A-1**：脏行直写 `front_bits_`，删局部帧 swap（修复变体 `:5 PASS` / 故意做红变异体 `:8 FAIL`）。
2. **H2+N4+N5 三合一**：删 `graphics.cpp:378`；脏区改 `(x-hot_x-origin_x, y-hot_y-origin_y, w, h)`；断言前加「dirty < 全屏」守卫。
3. **等比 fit**：`scale=min(sx,sy)` 居中黑边，**禁止反算**（`:29 FAIL(4/4)` vs `:32-34 PASS x3`）。
4. **R14**：端到端 `RenderTo → PresentRect`，**>=4 带**，<16.7ms；实测 7.174/13.147/6.767/6.448；2 带 1440p 20.509 为反证；分带逐位一致（`:41 PASS`）；脏区 <1/4 屏回退单线程。**新增第 4 案例 1280x1024 windowed**，契约备注「不得依赖 fast-path 分支，按双轴通用路径预算；单线程合成负载 14.8~23.6ms 不稳定」。
5. **R12/R5**：本轮不做 multi-Rect API，降级为已知限制；契约写死基线「1-D 分离 d，包围盒 / 理想脏区并集」；2-D 对角（237.3x）单列已知限制。
6. **A-2**：整源脏时无条件清 4 条 bar 并并入 `present_out`（`:14/:15` → 去 coarse 后 `:21/:22` PASS）。
7. **R10**：先追加 `docs/spec/scaling-evidence.md` D-5 偏离条目（其 E7 写「放大=最近邻」，与双线性冲突；`:47` 证明断言可判别），再改参数化契约，最后实现，避免中间态 C0 红。
8. **R11**：措辞「水平 1px 移动，面积 (w+1)·h；≤44x44 过、≥45x45 不过」。
9. **test_view.cpp**：等比 8 改写、`:768/:1308` 删除并新增反向断言（`view_tests_aspectfix.out.txt`：10 tests/168 checks 红）；双线性另 5 个同批改；`smartsizing_off_*` 保留；`view_upscale_never_invents_a_colour`（`test_view.cpp:269`）与 `view_integer_2x_equals_reference_nearest`（`:628`）删除或转双线性。
10. **采纳 AI-1 追加 4 条断言**：#13 `gdi_objects_do_not_grow_across_frames`（GetGuiResources delta==0）、#14 `pointer_dirty_not_full_surface`、#15 `present_rect_covers_every_painted_pixel`、#16 `fit_downscale_uses_area_and_1to1_uses_exact`。

## ④ 协商盖章

**与 AI-1 一致**：A（R14 端到端 >=4 带）、B（#6/#7 加「dirty<全屏」守卫）、C（#8 降级为 R6 后回归）三点全部同意。

**证据差异裁决**：
- R12：15.5x vs 237.3x 非冲突，放置方式不同；契约写死基线。
- R11：边界完全一致，无差异。
- windowed：14.846 vs 21.614 为探针口径 + 负载差异，不改结论，契约加备注。

**变异测试（第 16 条）**：
- A-1：修复变体 PASS（`:5`）/ 故意做红变异体 FAIL（`:8`）→ 断言可判别。
- 去 coarse：R1/R2/R3 转绿且 hotspot 缺陷显形（`:18-22`、`:56-61`）→ 证明 3 条断言不是假测试。
- 等比 fit：`view_tests_aspectfix` 10 tests/168 checks 红 → 现有测试确实锁定了非等比行为（须同批改写）。
- R14：2 带 20.509 FAIL vs 4 带 13.147 PASS → 本轮新增强制判别对。
- 假绿对照：`dirty_covers_painted` 原版恒真（`:22-23`）→ 已加守卫，否则该断言是假测试。

**唯一待 owner 裁决**：§8#3 `d2d_fallback_paints_current_frame` 采用注入钩子（改产品，违背「零修改」）还是变体探针（W5）。AI-1 倾向变体探针，我同意其优先级，等 owner 定。
