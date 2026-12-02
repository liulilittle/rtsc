# CONSENSUS-final.md 第二轮核对（AI-1）

对象：`F:\rtsc\evidence\batch942-audit-b\CONSENSUS-final.md`（11087 B / 133 行，已更新）

## 结论

上一轮 5 条**已全部正确修正**（我逐条核对，见 §1）。
本轮新发现 **3 处仍需修正**，其中 1 处（行号基线）会让执行 AI 打开错误行。

---

## 1. 上轮 5 条已修正（核对通过）

| # | 我的要求 | 文档现状 | 核对 |
|---|---|---|---|
| 1 | A-1 必须同批改 `test_ui.cpp` | §3.1 第 1 条 + §4 均写入，改法明确 | ✓ |
| 2 | R11 分水平/对角口径 | §3.2 已分列：水平 w≤44、对角 w≤43，并给 1980/2025/2070 数值 | ✓ |
| 3 | D1 数值需说明最坏几何 | §3.1 第 2 条已列四几何 + "最坏出现在 1920x1200 与 1280x1024" | ✓ |
| 4 | A-3 下落必须交代 | §0 新增行 + §3.1 第 10 条 + §5 补充事实 | ✓ |
| 5 | H2 与 N4/N5 标"必须同批" | §3.1 第 3 条已合并，并说明不同批会漏绘 | ✓ |

**AI-2 额外核出的 A-3 事实，我已独立验证为真**：
```
[READ:F:\rtsc\evidence\batch942-audit-a\d2d_fallback_probe.cpp:10-13]
// The probe simulates a device loss by building a variant of
// window_win32_d2d.cpp whose Present() reports failure after `FAIL_AFTER`
// successful frames

[BASH: 全仓搜 RTSC_TEST_D2D_FAIL_AFTER in src/include/tests/tools -> NO MATCH]
[BASH: 搜索 *.cpp/*.bat/*.ps1 in evidence -> 唯一命中是 variants\window_win32_d2d_probe_fail.cpp:278]

[BASH: diff product window_win32_d2d.cpp (338 行) vs variants\window_win32_d2d_probe_fail.cpp (355 行) -> 17 差异行，全部标 "PROBE ONLY (not the product)"]
```
⇒ A-3 确实是**编译期变体副本**，产品零修改即可取证。
「注入钩子」对 A-3 是伪选项。我同意 §8#3 直接裁「变体探针」，A-3 从 W5 升为已实证。

---

## 2. 新发现 1（必须改）：`test_ui.cpp` 行号用的是 HEAD 基线，工作树已偏移 7 行

文档 §3.1 第 1 条与 §4 引用：`test_ui.cpp:2581 / :2592 / :2600-2602`。

```
[BASH: git show HEAD:tests/test_ui.cpp -> 字节级计数]
HEAD L2581 : static_cast<uint8_t*>(back_bits_)
HEAD L2592 : std::swap(front_bitmap_, back_bitmap_);
HEAD L2601 : std::swap(front_bits_, back_bits_);

[BASH: 工作树当前文件 -> 字节级计数]
L2588 : static_cast<uint8_t*>(back_bits_)
L2599 : std::swap(front_bitmap_, back_bitmap_);
L2608 : std::swap(front_bits_, back_bits_);

[BASH: git status --porcelain -- tests/test_ui.cpp -> " M tests/test_ui.cpp"]
[BASH: git diff --stat -> 127 insertions(+)]
[BASH: 文件 LastWriteTime = 2026/11/30 12:41:44]
```
⇒ AI-2 引的 **2581/2592/2601 是 HEAD 基线**，本身没错；
但**工作树已被另一代理加了 127 行**（batch941-B/A 的两个 `gui_reconnect_*` 测试），
实际位置右移 7 行。执行 AI 若按文档行号打开工作树文件，会落在错误行。

**建议改法**（任选其一，我推荐第一种）：
- 改为**按符号定位**而非行号：`win32_double_buffer_present_writes_back_then_swaps` 测试体内的
  `body.find("static_cast<uint8_t*>(back_bits_)")` / `body.find("std::swap(front_bitmap_, back_bitmap_);")` /
  `body.find("std::swap(front_bits_, back_bits_);", swap)` 三条 `CHECK`；
- 或写成"HEAD 基线 2581/2592/2601；工作树当前 2588/2599/2608（+127 行 batch941 改动）"。

## 3. 新发现 2（必须改）：§3.1 编号缺第 5 条

```
[BASH: Select-String '^\d+\. \*\*' on CONSENSUS-final.md]
L47: 1. A-1
L55: 2. D1
L65: 3. H2+N4/N5
L69: 4. A-2
L70: 6. R14      <- 跳到 6，没有 5
L73: 7. A-6
L74: 8. R15
L75: 9. U4
L78: 10. A-3
```
⇒ 上轮合并 H2/N4/N5 时删掉了原第 5 条（A-2 原本是 5），编号未重排。
执行 AI 按条号汇报进度时会漏一条或对错号。必须重排为 1-9 连续。

## 4. 新发现 3（建议改）：§3.1 第 9 条 U4 的"二选一"未写明推荐的影响面差异

文档写"两位审计均推荐改 usage 文本"，但没写两种方案的代价对比，owner 难以裁决。
```
[READ:tools/rtsc_gui/main.cpp:1611-1620] 注释明确设计意图是"default is FIT"
[READ:tools/rtsc_gui/main.cpp:1631-1633] fit_arg 默认为 true
[READ:tools/rtsc_gui/main.cpp:239] usage 仍写 "zoom: 1.0 = 1:1 (the default)"
```
⇒ 改 usage = 只改字符串，零行为风险，与 `:1611-1620` 的设计意图一致；
改默认 = 恢复旧行为，但与 `:1611-1620` 注释矛盾，且改变产品行为。
建议补一句代价对比，让 owner 有据可依。

---

## 5. 我的核对局限（不掩盖）

- §0 第 4 行的 `probe-gate-run.txt` / `probe_e2e.out.txt` 是 AI-2 产出，我未独立复跑，
  按 W5 采信（文档 §7 已正确声明这一点，我确认措辞准确）。
- 我核出的行号差异基于**当前工作树瞬时状态**；若其他代理继续修改 `test_ui.cpp`，
  行号还会变。这正是建议改用符号定位的理由。

---

**结论：修正上述 3 处后，我确认双审闭环。**
前 5 条已达标，本轮 3 条中第 1 条（行号基线）是执行期会踩的坑，建议必改。
