# Batch 942 审计 A：第四轮实证（A-6 与 R15 探针红证）

## 0. 本轮新增可执行证据（自跑，不采信转述）

### 0.1 A-6 假绿：改坏实现后测试仍然全绿（决定性红证）

四个二进制，同一测试源，只改"实现是否交换 R/B 通道"：

| 测试源 | 实现 | EXIT | checks | 判定 |
|---|---|---|---|---|
| 现行 `tests/test_d2d_render_path.cpp` | 正确 | 0 | 69/69 | 绿 |
| 现行 | **交换 R/B** | **0** | **66/69** | **假绿（3 条被 SKIP 吞掉）** |
| 修复后 | 正确 | 0 | 69/69 | 绿 |
| 修复后 | **交换 R/B** | **1** | **2 failed** | 红（正确） |

```
[READ:F:\rtsc\evidence\batch942-audit-a\a6\a6-red-swap.txt]
[ RUN  ] win32_presenters_paint_the_surface_colours_in_the_same_order
  SKIP: GDI readback returned (30,20,10); the window is occluded or off-screen
[  OK  ] win32_presenters_paint_the_surface_colours_in_the_same_order
7 tests, 66 checks, 0 failing tests, 0 failed checks
EXIT=0

[READ:F:\rtsc\evidence\batch942-audit-a\a6\a6-fixmut-red.txt]
  GDI readback is live but wrong: expected (10,20,30), got (30,20,10); control colour read back as (40,90,200)
[ FAIL ] win32_presenters_paint_the_surface_colours_in_the_same_order
7 tests, 69 checks, 1 failing tests, 2 failed checks
EXIT=1
```
C0：[BASH:build-swap.log / build-fix.log / build-fixmut.log → errors=0 warnings=0]

### 0.2 R15：zoom 最高 500% 但无平移路径（产品代码探针）

探针 `view_pan_probe.cpp` 只调产品函数（`ComputeViewTransform` / `MapViewportPoint` /
`ApplyZoomInput`），无重实现：

```
[READ:F:\rtsc\evidence\batch942-audit-a\r15-pan.txt]
P0 synthetic_panned_vt maps (1279,1023)->(1279,1023) probe_detects_pan=1
P1 zoom2x src=1280x1024 viewport=1280x1024 -> vt=(0,0) size=2560x2048 scale=2.0000
P1 origin_pinned_to_top_left=1 (panning needs a carried negative origin)
P2 mousemove_consumed=0 relative_consumed=0 button_consumed=0 zoom_after=2.00 fit_after=0
P3 bottom-right viewport pixel (1279,1023) maps to source (639,511); far_corner_reachable=0 visible_fraction=0.50x0.50
P4 zoom_preset_max consumed=1 zoom=5.00 advertises_zoom_above_1x=1
R15_VERDICT pan_available=0 zoom_above_1x_advertised=1 r15_satisfied=0
R15 FAIL: zoom up to 500% is offered, but at 2x only the top-left 640x512 of a 1280x1024 source is reachable and no input path changes the view origin
EXIT=1
```
P0 是判别性自检：同一个 `MapViewportPoint` 对"带平移的变换"能报出远角可达，
证明 P3 的 0 不是恒定输出。

### 0.3 R15 方案闭环：修复绿 / 变异红 / 交叉矩阵非恒真

```
[READ:F:\rtsc\evidence\batch942-audit-a\r15-pan-fix.txt]
P2 panned vt=(-1280,-1024) 2560x2048
P4 covers_viewport=1 (no bars introduced by pan)
R15_FIX PASS        EXIT=0

[READ:F:\rtsc\evidence\batch942-audit-a\r15-pan-mut.txt]
P2 panned vt=(0,0) 2560x2048
R15_MUT PASS (mutation rejected as required)   EXIT=0

[READ:F:\rtsc\evidence\batch942-audit-a\r15-cross-matrix.txt]
  fix_binary + expect=fix -> 0  (want 0)
  fix_binary + expect=mut -> 1  (want 1, proves probe sees pan)
  mut_binary + expect=mut -> 0  (want 0)
  mut_binary + expect=fix -> 1  (want 1, proves probe sees no-pan)
DISCRIMINATING=1 (1 = not tautological)
```
C0：[BASH:build-panfix.log / build-panmut.log → errors=0 warnings=0]

---

## 1. A-6 四步形态

**① 查问题（P 探针红）**
`[BASH:F:\rtsc\evidence\batch942-audit-a\a6\a6_mut_swap_rb.exe → EXIT=0, 66/69 checks]`
—— 实现画出 `(30,20,10)`（R/B 互换），测试仍然 `[ OK ]`。

**② ROOTCAUSE**
`[READ:F:\rtsc\tests\test_d2d_render_path.cpp:312-316]` 颜色不符打印 `SKIP:` 后 `return`；
`[READ:F:\rtsc\tests\test_d2d_render_path.cpp:326-331]` D2D 分支只 `printf("NOTE: ...")`，无 `CHECK`。
⇒ "环境不可用（GetPixel 无效/窗口被遮挡）"与"结果错误"合并成同一跳过分支，任何颜色回归都不会失败。

**③ 方案**
只有 `CLR_INVALID` 与"读回不跟随第二颜色"才 SKIP；能证明读回是活的而颜色仍错，必须 `CHECK` 失败。
变体 `a6/a6_fix_test.cpp`：绿 `a6-fix-green.txt`（EXIT=0, 69/69）；
同一变异 `a6/a6_fix_test_mutswap.cpp`：红 `a6-fixmut-red.txt`（EXIT=1, 2 failed）。

**④ 协商**
AI-2 只读复核 `:312-316/:326-331` 同意无法红（其自述未跑变异，W5）；
我这轮补上了可执行红证与变异闭环，证据等级由 W5 提升为**已实证**。

---

## 2. R15 四步形态

**① 查问题（P 探针红）**
`[BASH:F:\rtsc\evidence\batch942-audit-a\view_pan_probe.exe → EXIT=1]`
`R15 FAIL: zoom up to 500% is offered, but at 2x only the top-left 640x512 of a 1280x1024 source is reachable`

**② ROOTCAUSE**
`[READ:F:\rtsc\src\client\view.cpp:110-113]` 只做居中并 `if (vt.x < 0) vt.x = 0; if (vt.y < 0) vt.y = 0;`
—— 放大后 `vt.width > dst_w` 时原点被钳回 0，左上角固定；
`[READ:F:\rtsc\src\client\view.cpp:242-315]` `ApplyZoomInput` 只处理 wheel/digit/menu，
无平移分支；`[READ:F:\rtsc\include\rtsc\client\view.h:23-39]` `ViewTransform` 无平移字段；
同时 `[BASH:build\ui-main\rtsc_gui.exe --help]` → `zoom: 1.0 = 1:1 (the default)` 与
`Ctrl+1..7 select 100/125/150/200/300/400/500%` 对外宣称支持放大。

**③ 方案**
在 `ViewTransform`/`ZoomState` 增加平移偏移，`ComputeViewTransform` 对 zoom 模式接受并钳制
偏移为 `[dst - size, 0]`（保证不出黑边）。
变体 `variants/view_pan_fix.cpp`：`r15-pan-fix.txt` `R15_FIX PASS`（`vt=(-1280,-1024)`，
远角可达，`covers_viewport=1`）；
变异 `variants/view_pan_mut_no_pan.cpp`（忽略偏移）：`R15_MUT PASS (mutation rejected)`。

**④ 协商**
AI-2 独立用 `view.cpp`/`main.cpp` grep 确认无 pan 实现，与我一致（其结论 E7 段）。
双方一致：**R15 记"未实现"，且必须同批修正过度宣称**（usage 文案默认值）。
本轮新增：我把它从"仅 READ"升级为**有探针红证**。

---

## 3. U4 降级（不上报缺陷）

`rtsc_gui.exe --save-rdp` 在本环境无法在 25s 内退出（`[BASH:u4-save-rdp-run.txt → KILLED_AFTER_TIMEOUT]`），
且它疑似进入连接路径，不能作为可信证据。因此 U4（usage 文案"默认 1:1"与代码默认 fit 矛盾）
**只有 `[READ:tools/rtsc_gui/main.cpp:239]` vs `[READ::1631-1633]` 的代码索引，没有 P 探针红证**
→ 按门禁 **不报缺陷，标 W5（未验证的可观测影响）**。
附带事实（不影响定性）：`usage` 的 `--help` 输出可达（`[BASH:u4-usage-help.txt]` 成功），
矛盾文本确实存在；只是"用户会因此误判默认行为"这一步未实证。

---

## 4. 回答 AI-2 第三轮的两个问题

**(1) windowed 分歧口径：接受。**
我的 5 次 windowed 等比实测 `21.614 / 23.627 / 22.926 / 23.677 / 14.267 ms`
（`fit-budget-5runs.txt`），min 14.267 与其 14.846 相差 1.04x，属同一噪声带；
median 22.926 为 16.7ms 的 137%。
结论一致：**windowed 单线程不稳定（14.3–23.7 ms），不得依赖 fast-path 分支**；
R14 判据写"≥4 带且端到端 < 16.7 ms"。
其 1440p 2 带 20.509 FAIL 是硬反证，我采纳"≥4 带"而非"≥2 带"。

**(2) 可否盖章：可以，但附三条限定（与上轮一致，本轮有新增证据）**
- §8#3 注入缝仍待 owner 二选一（我与 AI-2 都倾向变体探针）；
- A-6 现已实证（本轮 Done），不再是 W5；
- R15 现已实证（本轮 Done），必须写入"未实现 + 禁止宣称"。

---

## 5. 反思（第 3 条，覆盖全程，先于结论）

| # | 检查项 | 结论 | 偏差 | 纠正 | 证据 |
|---|---|---|---|---|---|
| 1 | 前几轮把 A-6 作为"静态可判定"上报 | 静态可判定 ≠ 已实证。门禁要求 P 红证 | 我用 `[READ:]` + 他人转述的变异结果代替自己的可执行证据 | 本轮自建四二进制矩阵，取得 `EXIT=0 / 66 checks` 的假绿红证与修复后 `EXIT=1` 的对比 | `a6-red-swap.txt`、`a6-fixmut-red.txt` |
| 2 | 上一轮把 U4 列入"必改项" | U4 只有代码索引，无探针证据 | 把"文档矛盾"当作"已确认缺陷"上报 | 本轮尝试 `--save-rdp` 取证失败（25s 超时被 kill），按门禁**降级 W5，不报缺陷** | `u4-save-rdp-run.txt` |
| 3 | 我一度用 `RTSC_EXPECT` 让同一二进制自证 | 自证不构成判别性 | 若只看 fix+expect=fix 的 EXIT=0，无法排除探针恒真 | 补交叉矩阵：fix×mut 期望必须红、mut×fix 期望必须红，4/4 符合才判 `DISCRIMINATING=1` | `r15-cross-matrix.txt` |
| 4 | 我曾在前轮误读 `resample.cpp:399` | 已在第三轮纠正 | — | 本轮不再复用该论据；R14 只用分带实测与 AI-2 的 e2e 实测 | `round3-verdict.md` §5 |
| 5 | C0 是否满足 | 三次构建均零错误零警告 | 首次含 `getenv` C4996 警告 | 加范围受限的 `#pragma warning(disable:4996)` 后重建，warnings=0 | `build-panfix.log`、`build-panmut.log` |
| 6 | 是否所有上报项都有四步 | A-6、R15 均齐四步 | — | — | 本文件 §1、§2 |

**教训**：
1. "静态可读"不能代替"可执行实证"；即使代码一目了然，也必须构造能让它失败的运行。
2. 自证式探针（一个二进制按环境变量选择期望）不构成判别性证据，必须做交叉矩阵。
3. 拿不到探针证据就如实降级，不能把"文档矛盾"包装成缺陷——降级本身也是有效结论。

**仍缺（不掩盖）**：A-4/A-5/N4/N5/L-1 仍无产品红证（W5）；
U4 无可执行证据（W5）；R15 修复变体未接入产品（仅证明形状可行，接入需头文件改动，属执行阶段）。

---

## 6. 本轮上报清单（仅计有 P 红证者）

| 编号 | 红证 | 修复绿 | 变异红 | 状态 |
|---|---|---|---|---|
| A-1 | `gdi-probe-red.txt` EXIT=1 | `gdi-probe-fix2.txt` | `gdi-probe-mut2.txt` | 已有，AI-2 复现 |
| A-2 | `letterbox-red.txt` EXIT=1 | `letterbox-fixbars.txt` | `letterbox-mutbars.txt` | 已有 |
| A-2b | `steady-cursor-baseline.txt` P18 | `steady-cursor-p18fix.txt` | `-p18mut.txt` | 已有 |
| A-3 | `d2d-fallback-red.txt` EXIT=1 | `d2d-fallback-fix3.txt` | `-mut3.txt` | 已有（注入式，W5 限定） |
| A-6 | `a6-red-swap.txt` EXIT=0(假绿) | `a6-fix-green.txt` | `a6-fixmut-red.txt` EXIT=1 | **本轮完成** |
| R15 | `r15-pan.txt` EXIT=1 | `r15-pan-fix.txt` | `r15-pan-mut.txt` + 交叉矩阵 | **本轮完成** |

**降级不报**：A-4、A-5、N4、N5、L-1、U4（全部 W5，理由见 §3 与 `defects-four-step.md`）。

---

## 7. 统一重跑：六探针全部 EXIT=1（本条不可分割）

`[READ:F:\rtsc\evidence\batch942-audit-a\probe-red-run.txt]`
```
===== A-1 GDI front buffer is not a complete frame (P2/P3/P5) =====
VERDICT red=1 (p1=0 p2=1 p3=1 p4=0 p5=1 p6=0)
EXIT=1
===== A-2 letterbox bars never cleared nor presented (L2/L3) =====
LETTERBOX_VERDICT red=1 (control=0 zoom_out=1 zoom_in=1)
EXIT=1
===== A-1 steady trigger + A-2b cursor outside present (P15/P18) =====
VERDICT red=1 (P15=1 P16=0 P17=0 P18=1)
EXIT=1
===== A-3 D2D fallback paints an empty DIB (P14) =====
P14 d2d_fallback: far_from_patch=0,0,0 patch=0,255,0
P14 kept_last_frame=0
EXIT=1
===== A-7 pointer 1px marks the whole surface (R11) =====
ASSERT pointer_move_dirty_is_small: dirty_area=2073600 limit=2000 -> FAIL
EXIT=1
===== R15 zoom>1 has no pan path =====
R15_VERDICT pan_available=0 zoom_above_1x_advertised=1 r15_satisfied=0
R15 FAIL: zoom up to 500% is offered, but at 2x only the top-left 640x512 of a 1280x1024 source is reachable and no input path changes the view origin
EXIT=1
```

## 8. A-6 形式化 `[FAIL]` 红证（元探针三例交叉对照）

探针 `a6/a6_meta_probe.cpp`（用 `CreateProcess` 读取子进程退出码，`expect=red|green`
做双向断言，非恒真）：

`[READ:F:\rtsc\evidence\batch942-audit-a\a6-meta.txt]`
```
===== DEFECT: original test + channel-swap presenter (must be red) =====
A6_META child_exit=0
ASSERT colour_regression_fails_the_test: FAIL -> the binary exited 0 although the
presenter painted the wrong colour (false green: test_d2d_render_path.cpp:312-316
SKIPs a wrong colour, :326-331 only NOTEs the D2D half)
META_EXIT=1
===== CONTROL: fixed test + channel-swap presenter (must be red) =====
A6_META child_exit=1
ASSERT colour_regression_fails_the_test: PASS
META_EXIT=0
===== CONTROL: fixed test + correct presenter (must be green) =====
A6_META child_exit=0
ASSERT control_stays_green: PASS
META_EXIT=0
```
三例全部符合预期 ⇒ 仪器有判别力：同一探针在修复后能报红、在正确实现上能保持绿。
C0：[BASH:build-meta.log → errors=0 warnings=0]

**本条修好了一个会污染证据的仪器缺陷（见 §9 第 7 项）**：第一版元探针用
`std::system()`，对三个子进程都返回 1，导致已知假绿的 `a6_mut_swap_rb.exe` 也被判
`PASS`。若采信该输出就是伪造证据，已废弃并改用 `CreateProcess` 重测。

## 9. 反思补充（第 3 条，本轮新增）

| # | 检查项 | 结论 | 偏差 | 纠正 | 证据 |
|---|---|---|---|---|---|
| 7 | 自建探针本身是否可信 | **不可默认可信**。第一版 `a6_meta_probe` 用 `std::system()` 得到全部 =1 的退出码，把"实现已知被改坏"的用例判成 PASS | 若直接引用，就是用坏仪器"证明"缺陷不存在/存在，属伪造 | 发现同一探针在已知红例上报 PASS 即判定仪器失效；改 `CreateProcess` + `GetExitCodeProcess`，并加 `expect=red/green` 双向对照 | `a6-meta.txt`（三例 child_exit=0/1/0 正确区分） |
| 8 | 红证是否带 EXIT | 前几轮只有 `VERDICT red=1`，没记退出码，不符合门禁"`[FAIL]`/`EXIT=1`" | 证据形态不完整 | 统一重跑六探针，`probe-red-run.txt` 每条都带 `EXIT=1` | `probe-red-run.txt` |
| 9 | R15 修复变体是否接入产品 | 未接入 | 只证"形状可行"，未证"产品已修" | 明确标未实现待执行阶段；不宣称 R15 已修复 | §2 ③ |

**新增教训**：
4. 探针是仪器，仪器本身必须先做对照校准；"未知红例报绿"就是仪器坏了，
   必须先修仪器再谈结论，否则后续所有数据都不可信。
5. 证据形态要匹配门禁要求（`[FAIL]` + `EXIT=1`），只有 `VERDICT red=1` 不够。

## 10. 本轮最终上报清单（仅计有 `EXIT=1` 形式红证者）

| 编号 | 红证（含 EXIT） | 修复绿 | 变异红 | 状态 |
|---|---|---|---|---|
| A-1 | `probe-red-run.txt` VERDICT red=1 EXIT=1 | `gdi-probe-fix2.txt` | `gdi-probe-mut2.txt` | 双审已复现 |
| A-2 | 同上 LETTERBOX_VERDICT red=1 EXIT=1 | `letterbox-fixbars.txt` | `letterbox-mutbars.txt` | 双审已复现 |
| A-2b | 同上 VERDICT red=1(P18=1) EXIT=1 | `steady-cursor-p18fix.txt` | `-p18mut.txt` | 双审已复现 |
| A-3 | 同上 kept_last_frame=0 EXIT=1 | `d2d-fallback-fix3.txt` | `-mut3.txt` | 注入式，W5 限定 |
| A-6 | `a6-meta.txt` ASSERT FAIL META_EXIT=1 | `a6-fix-green.txt` EXIT=0 | `a6-fixmut-red.txt` EXIT=1 | **本轮形式化完成** |
| A-7 | 同上 ASSERT pointer_move_dirty_is_small FAIL EXIT=1 | `steady-cursor-r6fix.txt` | `-r6mut.txt` | 性能归 AI-2，坐标系归我 |
| R15 | `r15-pan.txt` R15 FAIL EXIT=1 | `r15-pan-fix.txt` PASS | `r15-pan-mut.txt` + 交叉矩阵 | **本轮完成（产品未接入）** |

**降级不报（W5）**：A-4、A-5、N4、N5、L-1、U4。
