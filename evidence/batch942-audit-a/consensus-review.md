# CONSENSUS-final.md 核对结果（AI-1）

核对对象：`F:\rtsc\evidence\batch942-audit-b\CONSENSUS-final.md`（84 行，6551 B）
结论：**总体可接受，但有 5 处必须修正，其中 2 处会导致执行期 C0 红或断言歧义。**
不宣称"无偏差"；以下每条都有我自己的 [READ:]/[BASH:] 依据。

---

## 偏差 1（必须改）：A-1 漏了测试前置，直接做会 C0 红

CONSENSUS §3.1 第 1 条只写"脏行直写 `front_bits_`，删局部帧 swap"。

```
[READ:F:\rtsc\tests\test_ui.cpp:2562] RTSC_TEST(win32_double_buffer_present_writes_back_then_swaps)
[READ:F:\rtsc\tests\test_ui.cpp:2588] const size_t dst = body.find("static_cast<uint8_t*>(back_bits_)");
[READ:F:\rtsc\tests\test_ui.cpp:2599] const size_t swap = body.find("std::swap(front_bitmap_, back_bitmap_);");
[READ:F:\rtsc\tests\test_ui.cpp:2607-2608] body.find("std::swap(front_bits_, back_bits_);", swap);
```
这三条结构守卫**断言 bug 的设计**（必须先写 back 再 swap）。A-1 修复后它们必然失败。
⇒ 必须写入：**A-1 与 `test_ui.cpp:2562-2611` 同批改写**，否则 C0 红。
（我上一轮 report.md 已列此条，CONSENSUS 未收录。）

## 偏差 2（必须改）：D1 的偏差数值只给了区间端点，会误导实现者

CONSENSUS §3.1 第 2 条写"破坏等比性 1.95e-4~2.08e-4"。

```
[BASH: 四几何 round-off 实测]
1080p maximized  s=0.945370370 painted=1815x1021 |sx-sy|=5.787E-005
1440p maximized  s=0.959027778 painted=2455x1381 |sx-sy|=4.340E-005
1920x1200        s=0.850833333 painted=1634x1021 |sx-sy|=2.083E-004
1280x1024 win    s=0.996875000 painted=1276x1021 |sx-sy|=1.953E-004
```
数值本身对，但 1.95e-4/2.08e-4 是 **1920x1200 与 1280x1024 两例**的值；
契约主场景 1080p/1440p 只有 4.3e-5~5.8e-5（更小）。
⇒ 应写成"反算误差随几何变化，实测 4.34e-5（1440p）~2.08e-4（1920x1200），
最坏出现在 1920x1200/1280x1024"，否则实现者可能以为 1080p 不受影响而漏测。

## 偏差 3（必须改）：R11 的"≤44x44 过"缺口径，44x44 是自相矛盾点

CONSENSUS §3.2 写"`(w+1)*h`；<=44x44 过、>=45x45 不过"。

```
[BASH: 独立算术]
12x19 horiz=247  diag=260     pass/pass
32x32 horiz=1056 diag=1089    pass/pass
43x43 horiz=1892 diag=1936    pass/pass
44x44 horiz=1980 diag=2025    PASS/FAIL   <- 分水岭
45x45 horiz=2070 diag=2116    fail/fail
64x64 horiz=4160 diag=4225    fail/fail
```
44x44 **只在水平并集口径下通过**，对角并集已 2025 > 2000。
⇒ 必须写明口径："水平并集 `(w+1)*h < 2000` 时 ≤44x44 过；
对角并集 `(w+1)*(h+1) < 2000` 时 ≤43x43 过"。否则 44x44 这句自相矛盾。

## 偏差 4（必须改）：A-3 的下落没有交代

CONSENSUS §3.1 九条必修里**没有 A-3**，§3.2 已知限制只列 A-4/A-5。
但 A-3（D2D 回退显示空 DIB）我有 `EXIT=1` 的完整红证：
```
[READ:F:\rtsc\evidence\batch942-audit-a\probe-red-run.txt]
===== A-3 D2D fallback paints an empty DIB (P14) =====
P14 d2d_fallback: far_from_patch=0,0,0 patch=0,255,0
P14 kept_last_frame=0
EXIT=1
```
它挂在 §5.1 注入钩子的裁决上，但文档没写"未裁决前 A-3 处于待定"。
⇒ 必须补一句：A-3 有红证但因取证需注入（改动产品）而**待 owner §8#3 裁决后执行**，
不进本轮九条必修；若 owner 选变体探针，则 A-3 按变体探针实施。

## 偏差 5（建议改）：H2/N4/N5 的"删一行"不够，会与 R13 冲突

CONSENSUS §3.1 第 3 条"删 `graphics.cpp:378` 的 `coarse_dirty=true`"。
我核对了 `coarse_dirty` 的全部 8 个赋值点：

```
[READ:F:\rtsc\src\client\graphics.cpp:341,378,391,435,454,469,484,520] coarse_dirty = true;
[READ:F:\rtsc\src\client\graphics.cpp:547] if (coarse_dirty) {
```
删 `:378` 只能让**指针移动**这一路退出 coarse；其余 7 路仍在。这本身是对的（目标就是指针），
但必须同时说明：删掉后 `N4/N5` 的坐标/hotspot 修正（第 4 条）**才成为可观测缺陷**，
两条必须同批做，否则删了 `:378` 而没改 `:373-377`，PointerX 脏区会真实漏绘（红）。
⇒ 第 3、4 条应合并为一条，明确"同批"。

---

## 我确认无误的部分（逐项核对过）

- §0 三行盖章结论与我证据一致；A-6/R15/U4 的红证与变异对照均能对上。
- §1 U4 根因 `[READ:main.cpp:1483-1504]`、`[READ:main.cpp:1734]` 正确；
  "`--save-rdp` 不建立连接、凭据只是占位"与我的 A/B/C/D 四组实测一致。
- §2 探针接口表正确：`a6_meta_probe` 三参数、`view_pan_variant_probe` 用 `RTSC_EXPECT`。
- §3.1 第 5 条 A-2 行号 `graphics.cpp:2296-2312`、`:2367` 与我 `letterbox-red.txt` 一致。
- §3.1 第 6 条 R14 实测数字与 `probe_e2e.out.txt` 一致；"windowed 单线程 14.3–23.7ms"与
  我 `fit-budget-5runs.txt` 的 14.267–23.677 一致。
- §3.2 的 R12 基线口径"1-D 分离 d，包围盒/理想脏区并集"与我 `r11-r12-boundary-math.txt` 一致。
- §3.3 守卫两条（§8#6/#7 需"dirty < 全屏"、§8#8 降级）与我 P16/P17 实测一致。
- §3.4 四条追加断言（#13–#16）是我提的原样。
- §4 测试改写清单的 `test_view.cpp` 行号与我核对的一致。
- §5 两项待 owner 与我上轮上报相同。

## 关于探针接口不统一（AI-2 建议不改）

**同意不改**，理由与 AI-2 相同：已实证二进制再动会破坏现有 EXIT 对照，
文档已把差异写死成表。我撤回"要不要统一"的提议。

## 关于 U4 的 W5 备注

**同意加**，建议措辞：
"U4 结论不依赖用户主观感受：`--save-rdp` 写出的是产品自身的配置快照，
'usage 文本 vs 实际默认'的不一致是客观缺陷；用户是否因此误判属影响面评估，可另立项（W5）。"
