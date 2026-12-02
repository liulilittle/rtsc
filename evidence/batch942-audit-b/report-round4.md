# batch942 审计 B 第四轮：复核 AI-1 的 A-6 / R15，并把 U4 从 W5 升为可执行实证

产品代码零修改。本轮新增证据全部在 `F:\rtsc\evidence\batch942-audit-b\`（另有 U4 的 .rdp 产物在临时目录，见下）。

## 反思（先于结论）

| # | 检查项 | 结论 | 偏差 | 纠正措施 | 证据位置 |
|---|---|---|---|---|---|
| 1 | 复核 A-6 是否只看对方文本？ | 我先独立复跑 4 个二进制取真实 EXIT，再读源码坐实 SKIP 吞错 | 若只读文本就等于复述而非审计 | 已独立复跑（见 §1） | `AUDIT_B_RERUN` 输出、`test_d2d_render_path.cpp:312-316` |
| 2 | 我第一遍复跑 `a6_meta_probe` 得 EXIT=2，是否证据缺陷？ | **不是**，是我漏传参数；探针 usage 要求 `<binary> <red\|green> <log>` | 险些把"我没传参"误判成"证据无效" | 传参重跑三向全对 | `a6_meta_probe.exe` usage 输出 |
| 3 | 我第一遍复跑 `view_pan_fix` 得 EXIT=1，是否证据缺陷？ | **不是**，探针用环境变量 `RTSC_EXPECT=fix\|mut`，不是命令行参数 | 同上 | 用 env 重跑四向矩阵全对 | `view_pan_variant_probe.cpp` 的 `std::getenv("RTSC_EXPECT")` |
| 4 | U4 是否只能降级 W5？ | **不**：`--save-rdp` 可产出可执行证据，我拿到了 | AI-1 的 25s 卡死是**缺凭据触发模态对话框**；补齐 user/password 即通 | 三向对照已跑通 | `main.cpp:1484-1501`、下方 .rdp 内容 |
| 5 | windowed 口径分歧是否解决？ | AI-1 已接受「>=4 带 + 端到端 <16.7ms」，其 5 次 min 14.267 与我 14.846 差 1.04x | 无 | 已写进契约备注 | `report-round3.md`、AI-1 第四轮回执 |

**教训**：①复核他人证据必须自己跑二进制，但**跑法要先读探针的接口**（参数/环境变量），否则会把"我用错接口"当成"对方证据有假"——本次两次误判都是这个原因；②"进程不退出"要先查模态对话框，不要直接判不可取证；③同一产品行为，`--save-rdp` 的输出文件比退出码更强——它是产品自己写出的状态，不依赖探针外壳。

## ① 查问题（独立复跑，非转述）

### A-6 假绿：四二进制矩阵（我独立复跑，EXIT 为真实值）

```
[BASH] a6_mut_swap_rb.exe        EXIT=0   ← 原测试 + 通道交换实现：仍绿（假绿）
[BASH] a6_fix_test.exe           EXIT=0   ← 修复测试 + 正确实现：绿（对照）
[BASH] a6_fix_test_mutswap.exe   EXIT=1   ← 修复测试 + 通道交换：红（正确）
```

三向元探针（带参数 `expect=red|green` 重跑）：

```
DEFECT   orig+swap    expect=red   -> child_exit=0, ASSERT FAIL, META_EXIT=1
CONTROL  fix+swap     expect=red   -> child_exit=1, ASSERT PASS, META_EXIT=0
CONTROL  fix+correct  expect=green -> child_exit=0, ASSERT PASS, META_EXIT=0
```

源码坐实（不是只看输出）：
- `tests/test_d2d_render_path.cpp:312-316` —— 颜色读回不等于 (10,20,30) 时走 `SKIP` 分支 `return`，`CHECK_EQ` 永不执行。
- `tests/test_d2d_render_path.cpp:326-331` —— D2D 半边只 `NOTE`，不 assert。

因此：通道交换（R/B 互换）时，GDI 读回 `(30,20,10)` 被当成"窗口被遮挡"跳过 → 测试全绿。**假绿成立，A-6 由 W5 升为已实证。**

### R15 无平移：四向交叉矩阵（我独立复跑，用 `RTSC_EXPECT`）

```
fix_binary + expect=fix -> EXIT=0  R15_FIX PASS
fix_binary + expect=mut -> EXIT=1  R15_MUT FAIL   (probe sees pan)
mut_binary + expect=mut -> EXIT=0  R15_MUT PASS
mut_binary + expect=fix -> EXIT=1  R15_FIX FAIL   (probe sees no-pan)
```

判别力成立（非恒真）。产品路径静态坐实：
- `src/client/view.cpp:242-315` —— `ApplyZoomInput` 只有 `kMouseWheel` / `kKey` / `kUiCommand` 三个分支，无任何平移输入。
- `include/rtsc/client/view.h:23-39` —— `ViewTransform` 只有 x/y/width/height/scale/scale_x/scale_y，无可见区域偏移字段。
- `src/client/view.cpp:110-113` —— zoom 模式下 `vt.x/y` 由居中算出后**钳到 >=0**，2x 时 `x=(1280-2560)/2=-640 -> 0`，故原点恒钉左上。

→ 500% 缩放对外提供（`view.cpp:37,285-286`），但只有左上 1/(zoom^2) 可见，平移不可达。**R15 已实证，结论写「未实现 + 禁止宣称可用」。**

### U4：从 W5 升为可执行实证（我拿到了 AI-1 拿不到的证据）

AI-1 的 `--save-rdp` 25s 卡死，根因是**缺凭据触发模态连接对话框**：
`main.cpp:1483-1501` —— `missing_credentials && prompt_allowed` 时调 `ShowConnectionDialog`（模态）。补上 user/password 即绕过。

三向可执行对照（产品自己写出的 .rdp，不是我构造的）：

```
(a) 不传 fit（默认）      -> smart sizing:i:1   (fit 开启)
(b) 显式 fit=0            -> smart sizing:i:0   (fit 关闭)
(c) zoom=2.0 fit=1        -> smart sizing:i:0   (fit 被 zoom 覆盖，印证 main.cpp:1634-1638)
```

冲突点：`main.cpp:239` 的 usage 写 `zoom: 1.0 = 1:1 (the default)`，而默认行为是 `smart sizing:i:1`（fit）。**文档与默认行为矛盾，且已在产品输出中可复现。**
（另：`main.cpp:1631-1633` 的 `fit_arg` 默认值取 `!(have_rdp_file && rdp_file.smart_sizing == 0)`，无 .rdp 时为 true。）

→ **U4 判定：已实证为文档-行为不一致缺陷（低危），不降级 W5。** 修复方向：usage 文本改为说明默认 smart sizing 开启，或把默认改为 1:1；需 owner 定夺哪个是预期。

## ② 根因

| 事项 | 根因 |
|---|---|
| A-6 假绿 | `test_d2d_render_path.cpp:312-316` 把错误颜色当"被遮挡"SKIP；`:326-331` D2D 半边只 NOTE |
| R15 无平移 | `view.cpp:242-315` 无平移输入；`view.h:23-39` 无偏移字段；`view.cpp:110-113` 原点钳 0 |
| U4 文档矛盾 | `main.cpp:239` usage 称默认 1:1；`main.cpp:1631-1633` 实际默认 `fit_arg=true` |

## ③ 方案

1. **A-6**：修复测试——颜色不符必须 `CHECK_EQ` FAIL，不得 SKIP；SKIP 仅限真正读不到（`PaintAndReadCentre` 返回 false）。已由 AI-1 的 `a6_fix_test.cpp` 验证：修复后通道交换 EXIT=1、正确实现 EXIT=0。本轮验收加「通道交换必须红」。
2. **R15**：标「未实现」，禁止宣称 500% 可用；修复需给 `ViewTransform`/`ZoomState` 加偏移字段并加平移输入（拖动/相对移动），AI-1 的 `view_pan_fix.cpp` 已证形状可行（`vt=(-1280,-1024)`、`covers_viewport=1`），但未接产品。
3. **U4**：usage 与默认值二选一对齐；建议同时修 usage 文本与 `--save-rdp` 的 `smart sizing` 语义说明。
4. 其余（A-1/A-2/D1/H2/N4/N5/R5/R9-R14）沿用 `report-round3.md` 的 10 条方案，无变化。

## ④ 盖章

| 事项 | 结论 |
|---|---|
| A-6 | **可盖章**（我独立复跑四二进制 + 三向元探针 + 源码坐实） |
| R15 | **可盖章**（四向交叉矩阵判别力成立 + 三条静态坐实） |
| U4 | **不降级**，升为已实证（三向 .rdp 可执行证据）；性质是文档-默认矛盾，需 owner 选修复方向 |
| windowed 分歧 | 已闭合（AI-1 接受 >=4 带） |
| §8#3 | 仍待 owner 裁决（注入钩子 vs 变体探针） |

除 §8#3 与 U4 修复方向外，本轮与 AI-1 无分歧。
