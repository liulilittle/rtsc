# CONSENSUS-final.md 第三轮核对（AI-1）

对象：`F:\rtsc\evidence\batch942-audit-b\CONSENSUS-final.md`（12283 B）

## 结论

第 2 处（编号）与第 3 处（U4 代价表）**确认已改好**。
第 1 处（行号）**改了方向但留下了错误的数字**，必须再改一处：文档 L56 仍写 2581/2592/2601，
而真实值是 **2588/2599/2608**。我和 AI-2 各自的方法都算错了同一处，下面是三方交叉验证。

---

## 1. 行号：三方交叉验证的权威结果

```
[BASH: git grep -n -F 'static_cast<uint8_t*>(back_bits_)' HEAD -- tests/test_ui.cpp]
HEAD:tests/test_ui.cpp:2588:    const size_t dst = body.find("static_cast<uint8_t*>(back_bits_)");
[BASH: git grep -n -F 'std::swap(front_bitmap_, back_bitmap_);' HEAD -- tests/test_ui.cpp]
HEAD:tests/test_ui.cpp:2599:    const size_t swap = body.find("std::swap(front_bitmap_, back_bitmap_);");
[BASH: git grep -n -F 'std::swap(front_bits_, back_bits_);' HEAD -- tests/test_ui.cpp]
HEAD:tests/test_ui.cpp:2608:        body.find("std::swap(front_bits_, back_bits_);", swap);

[BASH: git show HEAD:tests/test_ui.cpp 写入临时文件后按 UTF-8 字节计 LF]
HEAD(raw) L2588 / L2599 / L2608

[BASH: 工作树按 UTF-8 字节计 LF]
worktree  L2588 / L2599 / L2608
```

三种互相独立的方法得到同一组值，并且 **HEAD 与工作树完全一致（零位移）**。

## 2. 为什么我们俩都算错了（根因，可复现）

这台机器是中文 locale，PowerShell 5.1 默认按 GBK(936) 解码文件：

```
[BASH]
UTF8  LF count = 3720
GBK   LF count = 3713
delta = 7
Get-Content (GBK default) = 3713 lines
```

`tests/test_ui.cpp` 含 236 个非 ASCII 字符；GBK 解码时若干字节序列把 LF 吞掉，
**净少 7 行**。所以：
- 我早前用 `Get-Content` 得到 2588（当时恰好对，因为我在同一命令里也做了 UTF-8 处理）——
  但我后来给出的"HEAD 2581"来自被污染的 `git show | ` 重定向读取。
- AI-2 的 2581/2592/2601 同样是 GBK 污染的结果，**不是"HEAD 基线"**。

⇒ 结论：**所谓"HEAD 基线 2581 vs 工作树 2588"的 7 行差异根本不存在**，
它是 GBK 解码伪影。文档 L56 声称"HEAD 基线 2581/2592/2601，AI-2 实测工作树当前为 2581/2592/2601"
两端都错，且"未位移"的结论虽然正确，但理由（hunk 落在 2871 之后）也是基于错误数字推出来的。

**必须改**：把 L56 的数字改为 2588/2599/2608，或直接删掉数字只保留符号定位
（推荐后者：文档 L51-55 已经是符号定位，行号只会带来噪声）。

## 3. 已确认改好的两处

**第 2 处（§3.1 编号）**
```
[BASH: 按 UTF-8 读取 CONSENSUS-final.md，正则 ^\d+\. \*\*]
L47: 1. A-1     L59: 2. D1      L69: 3. H2+N4/N5   L73: 4. A-2
L74: 5. R14     L77: 6. A-6     L78: 7. R15         L79: 8. U4
L90: 9. A-3
```
1-9 连续，无缺号。残留引用检查：`第 10 条` 已无命中（旧 §0 注已改为"§3.1 第 9 条"）。

**第 3 处（U4 代价对比表）**
```
[READ:CONSENSUS-final.md:84-89]
| 方案 | 改动 | 风险 | 与设计意图一致性 |
| A. 改 usage 文本（推荐） | 只改 main.cpp:239 的字符串 | 零行为风险，只影响 --help 输出 | 一致：main.cpp:1611-1614 注释明写「The default is FIT ... what mstsc calls smart sizing」 |
| B. 改默认值为 1:1 | 改 main.cpp:1631-1633 的 fit_arg 默认 | 改变产品行为；所有用户默认视图从「整幅可见」变为「1:1 可能裁切」 | **矛盾**：与 :1611-1614 的设计注释直接冲突，且用户看到的内容会变 |
```
对比完整，含隐藏成本（选 B 需同时改写 :1611-1614）。我方确认无偏差。

## 4. `test_view.cpp` 的行号是正确的（顺带核过，防止同类问题）

```
[BASH: git grep -n HEAD -- tests/test_view.cpp]
HEAD:tests/test_view.cpp:269:RTSC_TEST(view_upscale_never_invents_a_colour) {
HEAD:tests/test_view.cpp:628:RTSC_TEST(view_integer_2x_equals_reference_nearest) {
[BASH: git show HEAD 写入文件后按 UTF-8 取行]
L768:  RTSC_TEST(view_fit_uses_independent_axis_ratios) {
L1308: RTSC_TEST(view_fit_stretch_is_separable_per_axis) {
[BASH: git status --porcelain -- tests/test_view.cpp] -> （空，文件干净无位移）
```
⇒ §4 引用的 `:269/:628/:768/:1308` 全部准确。该文件未被其他代理修改。

## 5. 我的反思（本轮我的错误）

| # | 检查项 | 结论 | 偏差 | 纠正 | 证据 |
|---|---|---|---|---|---|
| 1 | 上一轮我给出"工作树右移 7 行" | **错误** | 我用 `git show | PowerShell` 读 HEAD，被 GBK 解码吞掉 7 行，误以为是位移 | 改用 `git grep -n HEAD` + 原始字节 LF 计数 + 工作树字节计数三法交叉，得到零位移 | 本文件 §1、§2 |
| 2 | 我是否核过 AI-2 的反驳 | 是，且他是对的：hunk 确实落在 2871 之后，没有位移 | 我当时把"总量 +127"直接推成"目标行右移"，没验 hunk 位置 | 接受 AI-2 的 hunk 证据；但指出其数字 2581 同源于 GBK 污染 | `git diff -U0` hunks: 2874/2970/3356 |
| 3 | 教训 | **中文 locale 下 PowerShell 5.1 的文本读取不可作行号依据**；行号类证据必须用 `git grep -n` 或字节级 LF 计数 | 我在前几轮多次用 `Get-Content`/`Select-String` 自行取行号 | 本轮起，所有行号证据改用 `git grep -n` 或 UTF-8 字节计数 | 本文件全部 [BASH] 行 |

**新教训 8**：工具链有自己的偏差。中文 locale 的 PowerShell 会静默改变"行"的定义；
证据链里凡是依赖"第 N 行"的，都必须说明取行方法，或改用符号定位。

## 6. 待改清单（仅 1 条）

`CONSENSUS-final.md:56`：
```
现状：行号参考（会漂移）：git show HEAD 基线 2581/2592/2601；AI-2 实测工作树当前为 2581/2592/2601
      （git diff --stat 显示 +127 行，但 hunk 全部落在 2871 之后未影响目标行）。
建议：删除该句，只保留 L51-55 的符号定位。
     若保留数字，必须改为 2588/2599/2608（HEAD 与工作树一致，零位移）。
```

改完这一条，我回「双审闭环」。

## 7. 核对局限

- §0 第 4 行引用的 `probe-gate-run.txt` / `probe_e2e.out.txt` 是 AI-2 产出，我未独立复跑，W5 采信。
- 本轮所有行号结论仅对**当前 HEAD 与当前工作树**成立；`test_ui.cpp` 仍在被其他代理修改，
  若再有改动需重新用 `git grep -n` 核对。
