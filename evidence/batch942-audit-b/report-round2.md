# batch942 审计 B 第二轮（R9-R16 / §8 复核 + 量化 + 裁决）

四步形态：①查问题 ②根因 ③方案 ④协商盖章。产品代码零修改。
本轮新增探针：`probe_ratio.cpp`、`probe_eqfit.cpp`、`probe_parallel.cpp`、`probe_bandeq.cpp`、`probe_r12_r14.cpp`（已修正）、`probe_bilinear.cpp`。

## 反思（先于结论）

| 检查项 | 结论 | 偏差 | 纠正 | 证据 |
|---|---|---|---|---|
| 上轮"等比 fit 大幅减少混合缩放" | **错**：只对 1280x1024 成立；1080p s=0.9454 仍走通用路径 | 把"退化为纯缩小"等同于"走快路径" | 实测三场景 19.4/35.1/20.9 ms，全部 R14 FAIL | probe_eqfit.out.txt |
| 上轮 probe_r12_r14 的 0.50x | **度量错误**（同位置两矩形按 2×touched 除） | 采样含重叠位置 | 只采非重叠，按 8192 除；结果 3.00x@320px、237x@1736px | probe_r12_r14.out.txt |
| 分带并行是否安全 | 逐位一致（四几何 × 2/4/8 带） | — | 可直接作为 R14 修复方案 | probe_bandeq.out.txt |
| 双线性断言判别力 | 2x2→4x4 有 15/16 像素不同；2→3 中值 128 | — | §8.5 可执行 | probe_bilinear.out.txt |

## Q2 量化：等比 fit 三场景

| 场景 | s | dest | 单线程 | 2 线程 | 4 线程 | 8 线程 |
|---|---|---|---|---|---|---|
| 1080p → 1904x1021 | 0.9454 | 1815x1021 | 20.27 FAIL | 10.36 PASS | 5.63 PASS | 3.93 PASS |
| 1440p → 2544x1381 | 0.9590 | 2455x1381 | 36.86 FAIL | 19.74 FAIL | 10.23 PASS | 6.36 PASS |
| 1920x1200 → 1904x1021 | 0.8508 | 1633x1021 | 19.87 FAIL | 10.27 PASS | 5.75 PASS | 3.57 PASS |

（hardware_concurrency=32；probe_parallel.out.txt）
两遍分离原型无改善：19.98/36.88/19.58（probe_eqfit.out.txt）→ 瓶颈是单线程吞吐，不是融合写法。
**结论：R14 唯一实测可达路径 = 分带并行（≥4 带）；分带与单线程逐位一致；小脏区回退单线程。**

## Q3 裁决：R5 与 R12
- 同一根因（单包围盒），`graphics.h:129-131` 只返回一个 Rect。
- 几何下界 (64+d)/128：<3x 只在 d<320px 可达（probe_r12_r14.out.txt）。
- **本轮不做 multi-Rect API**，R12 降级为"已知限制"或改代理指标。

## Q1 逐条可执行性
（见对话正文表格；关键：R9 反算陷阱 1.95e-4；R11 大指针 384x384 上限；R13 会被 coarse 掩盖成假绿；R14 需分带；R15 需撤"可缩放"宣称；R16 改 GetGuiResources delta。）

## Q4 test_view.cpp 处置
- 等比 fit 10 个：`:742` 改写、`:768` 删除+新增反向、`:839/:938/:1286/:1351/:1376/:1402` 改期望、`:1308` 删除、`:1623` 改写（`:1782-1785` 断言失效）。
- 双线性另破 6 个：`:598/:628/:718/:1554/:1586`（及 `:653/:671` 单调/复制类）需同批改写；须先更新 `docs/spec/scaling-evidence.md`。
- 保留：`smartsizing_off_*`（`:1444/:1474/:1501`）。

## Q5 与 AI-1
A-1/A-2 已独立复现并闭环；D 项一致；A-3/A-5 仅源码复核（W5）。无实质分歧。补充 A-1 触发面：`window_win32.cpp:985/987` 每次 WM_PAINT 都画连接栏。

## 待 AI-1 回执
(a) R14 分带并行写进契约；(b) R12/R5 降级；(c) R10 先更新证据文件。

## 追加：本轮两条断言的探针实证（修正"未实证不报缺陷"）

### R11 上限（probe_gate.out.txt，链接 mut_graphics.obj 去 coarse 以露出光标矩形）
`
cursor 12x19 + 1px move: area=247   <2000? YES  -> PASS
cursor 32x32 + 1px move: area=1056  <2000? YES  -> PASS
cursor 64x64 + 1px move: area=4160  <2000? NO   -> FAIL
cursor 128x128 + 1px move: area=16512 <2000? NO -> FAIL
`
结论：R11 的 "<2000 px" 只对 <=32x32 光标成立；64x64 起不可达。措辞须限定光标尺寸。

### R9 反算陷阱（probe_gate.out.txt Part 2）
`
1280x1024 -> 1904x1021  s=0.997070312 size=1276x1021 |sx-sy|=1.953e-04 FAIL(>1e-9)
1080p     -> 1904x1021  s=0.945370370 size=1815x1021 |sx-sy|=5.787e-05 FAIL(>1e-9)
1440p     -> 2544x1381  s=0.959027778 size=2455x1381 |sx-sy|=4.340e-05 FAIL(>1e-9)
1920x1200 -> 1904x1021  s=0.850833333 size=1634x1021 |sx-sy|=2.083e-04 FAIL(>1e-9)
ASSERT recomputed_equal_fit_meets_1e-9: FAIL (4/4 fail)
`
当前 fit 分支在反算前 return（view.cpp:82-97），所以这是**修复实现的隐患**，不是现存缺陷——报告须如此标注。

### R16 无可观测口径（源码事实）
src/ui、include/rtsc/ui 搜 rush_count|gdi_object_count|GetGuiResources|created_brush = 0 匹配。
画刷创建点：window_win32.cpp:1093（缓存，仅一次）、:1326、:1338（每次 PaintConnectionBar）、:1494（每次 PaintConnectionBarToDib）。
结论：R16 的"创建次数==0"当前不可测；应改为 GetGuiResources(GR_GDIOBJECTS) 连续 N 帧 delta==0。

### §8.3 需注入缝（源码事实）
window_win32_d2d.*、window_win32.cpp 搜 ail_next_|InjectFailure|ForceFail|test_fail|RTSC_D2D_FAIL = 0 匹配。
结论：d2d_fallback_paints_current_frame 当前无法在不改产品的情况下注入失败，执行 AI 需先加测试钩子。

## 门禁实证（run-gate.ps1 -> probe-gate-run.txt）
[BASH:powershell -File evidence/batch942-audit-b/run-gate.ps1 -> FAIL=16 PASS=14]

产物缺陷红证（每条都对应一个 [FAIL] 行）：
- A-1 front_buffer_holds_a_complete_frame [FAIL]（probe_realwin：frame0 red=1, after full invalidate still red=0）
- D1 aspect_ratio_kept [FAIL]（probe_dirty R4：sx/sy=1.422）
- H2 pointer_move_dirty_is_small [FAIL]（probe_dirty R1：100%）
- R5/R12 two_small_rects_dirty_is_small [FAIL]（两版探针都红；dist=1736 -> 237.30x）
- A-2 bars_cleared_and_presented [FAIL]（probe_dirty R2）
- A-2 扩展 draw_stays_inside_present [FAIL]（probe_dirty R3：58px 越界）
- R11 pointer_move_dirty_below_2000 [FAIL]（64x64=4160、128x128=16512）
- R9 recomputed_equal_fit_meets_1e-9 [FAIL]（4/4，1.95e-4~2.08e-4；修复隐患，非现存缺陷）
- R12 single_rect_meets_3x_for_far_updates [FAIL]（几何不可达）
- N4 multimon_cursor_dirty_is_in_surface_space [FAIL]（产品版 dirty.left=0；变异体=300，光标 1101）
- N5 hotspot_offset_no_ghost / cursor_inside_dirty [FAIL]（probe_cursor_mut：4 幽灵+4 越界）

判别力控制组（必须 PASS 才算可信）：
- A-1 fix variant [PASS]；band_parallel_is_bit_identical [PASS]；aspect_error_below_1e-9 [PASS]；
  2to3_discriminates_nearest_from_bilinear [PASS]；probe_dirty_fixed R1/R2/R3 [PASS]

假绿警示：
- probe_cursor 产品版 [PASS] 是 coarse 全屏掩盖；去掉 coarse 的 probe_cursor_mut [FAIL]。
  因此 cursor_hotspot_offset_no_ghost 断言必须附带 "脏区 < 全屏" 才能当验收门。

## 缺陷断言 -> 探针红证 映射（最终，可逐条核查）
门禁：[BASH:powershell -File evidence/batch942-audit-b/run-gate.ps1] -> probe-gate-run.txt（bytes=3019, mtime=19:18:21），FAIL=16 PASS=14。

产品路径缺陷（10 项）：
1 A-1 front_buffer_holds_a_complete_frame FAIL (frame0 red=1, after full invalidate still red=0)
2 D1  aspect_ratio_kept FAIL
3 H2  pointer_move_dirty_is_small FAIL
4 R5  two_small_rects_dirty_is_small FAIL（产品 + 去 coarse 控制组均红）
5 A-2 bars_cleared_and_presented FAIL (cleared=0, presented=0)
6 A-2 draw_stays_inside_present FAIL
7 R11 pointer_move_dirty_below_2000 FAIL x2（64x64=4160,128x128=16512；32x32=1056 PASS）
8 R12 single_rect_meets_3x_for_far_updates FAIL（dist=1736 -> 237.30x）
9 N4  multimon_cursor_dirty_is_in_surface_space FAIL (dirty.left=0)
10 N5 hotspot_offset_no_ghost / cursor_inside_dirty FAIL（去 coarse）

非缺陷（对照/隐患，不计入）：
- A-1 mutant FAIL（故意）；A-1 fix PASS；probe_dirty_fixed 四条 PASS（控制组）
- multimon mutant FAIL（故意）；cursor 产品版 PASS（coarse 假绿）
- R9 recomputed_equal_fit_meets_1e-9 FAIL(4/4) = 修复隐患，非现存缺陷（当前 fit 在反算前 return，view.cpp:82-97）
- R9 aspect_error_below_1e-9 PASS x3（不反算的写法）

未实证不报（W5）：A-3（无 fail_next_/RTSC_D2D_FAIL 注入缝）、A-5（swap chain 不可回读）、R16（brush_count|GetGuiResources 全仓 0 匹配）、§8.3（无注入缝）。
