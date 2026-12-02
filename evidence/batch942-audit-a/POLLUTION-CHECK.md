# 污染告警核查报告（AI-1）

时间：2026-12-02 02:00 左右
触发：父代理告警「审计在产品代码注入两处变异，导致 C0 失败」

## 结论：**告警描述的两处污染在当前工作树中不存在；我未写入过任何产品文件**

我没有执行"还原"，因为按要求还原一段不存在的代码只会制造新的改动并污染快照。
下面是可复现的只读取证。

---

## 1. 告警项 1：`src/client/view.cpp:84-86` 两轴独立变异

**告警描述**
```cpp
        scale_x = ratio_x;  // AUDIT-B MUTATION: two-axis fit
        scale_y = ratio_y;  // (no min, aspect breaks)
        (void)ratio_x; (void)ratio_y;
```

**实际内容（UTF-8 字节读取）**
```
[BASH: 逐行打印 src/client/view.cpp L84-L87]
  L84: [        const double s = (ratio_x < ratio_y) ? ratio_x : ratio_y;]
  L85: [        scale_x = s;]
  L86: [        scale_y = s;]
  L87: [    } else {]

[BASH: 子串检查]
  contains 'AUDIT-B MUTATION'              : False
  contains '(void)ratio_x'                 : False
  contains 'scale_x = ratio_x;' (statement): False
```

⇒ 第 84-86 行**正是 E2 交付的等比 fit 实现**（`s = min(ratio_x, ratio_y)`），
不存在 `ratio_x` 直接赋值，也不存在 `(void)` 行。
**告警所描述的三行代码，在当前文件里一个字都没有。**

## 2. 告警项 2：`src/client/graphics.cpp:710` 只合并一次

**实际内容**
```
[BASH: 逐行打印 src/client/graphics.cpp L709-L711]
  L709: [        }]
  L710: [        if (intersects || cheap) {]
  L711: [            acc = u;]

[BASH: 子串检查]
  contains 'stop after the first merge': False
  contains 'MUTATION'                  : False
```
且 L700-716 的注释与逻辑完整：
"Fold in when the union stays within 25% of the sum of the two areas..."
`++i; continue;` 与 `dirty_regions_[i] = dirty_regions_.back(); pop_back(); continue;` 均在位，
**这是完整的多轮合并循环，不是"只合并一次"。**

## 3. 全仓残留搜索（门禁第 4 条）

```
[BASH: git grep -n -i -E 'AUDIT-A MUTATION|AUDIT-B MUTATION|MUTATION:' -- src/ include/ tests/ tools/]
  tests/test_server.cpp:2487:    //   Verified by mutation: 2-byte body + delete :1904 -> red; 4-byte body +
```
⇒ **只有 test_server.cpp:2487 这一条**，且它是叙述性注释（"Verified by mutation"），
不是变异代码，符合父代理"必须只剩 test_server.cpp 那条历史注释"的预期。

## 4. view.cpp / graphics.cpp 的 git diff 中无污染行

```
[BASH: git diff -- src/client/view.cpp | grep -E 'MUTATION|ratio_x;|(void)']
  +        const double s = (ratio_x < ratio_y) ? ratio_x : ratio_y;
```
（这是 E2 正常实现里的 `const double s = ...`，匹配到的是 `ratio_x` 子串，不是 `scale_x = ratio_x;`）

```
[BASH: git diff -- src/client/graphics.cpp | grep -E 'MUTATION|stop after the first merge']
  （空）
```

## 5. 关于"导致 C0 编译失败"的诊断

我复跑了 C0，**失败原因不是变异代码**：

```
[BASH: cmake --build F:\rtsc\build\ui-main --config Release]
BUILD_EXIT=1
error 计数 = 1
  F:\rtsc\tools\rtsc_gui\main.cpp : fatal error C1083:
  无法打开 ... CMakeFiles\rtsc_gui.dir\tools\rtsc_gui\main.cpp.obj: Permission denied
```
⇒ 当前的 C0 失败是 **Permission denied（文件被占用/并发写）**，不是 C4189→C2220。

而在此之前我抓到的那次失败是**另一个真实缺陷**（与告警无关）：
```
[BASH: build-full.log]
F:\rtsc\tools\rtsc_gui\main.cpp(3652): error C2373: "usb_added_this_frame": 重定义；不同的类型修饰符
F:\rtsc\tools\rtsc_gui\main.cpp(3631): note: 参见 "usb_added_this_frame" 的声明
```
根因（原文取证）：
```
[BASH: git grep -n 'usb_added_this_frame' -- tools/rtsc_gui/main.cpp]
tools/rtsc_gui/main.cpp:3631:            unsigned usb_added_this_frame = 0;
tools/rtsc_gui/main.cpp:3652:            const unsigned usb_added_this_frame =
tools/rtsc_gui/main.cpp:3654:            if (usb_added_this_frame > 0) {
tools/rtsc_gui/main.cpp:3662:                    usb_added_this_frame,
```
同一作用域内先声明 `unsigned`，再以 `const unsigned` 重复声明同名变量 → C2373。
该符号在 HEAD 中已存在（HEAD 3 处），但 `const unsigned` 的那处是**未提交新增**：
```
[BASH: git grep -n 'usb_added_this_frame' HEAD -- tools/rtsc_gui/main.cpp]
HEAD:tools/rtsc_gui/main.cpp:3562:            unsigned usb_added_this_frame = 0;
HEAD:tools/rtsc_gui/main.cpp:3574:                    ++usb_added_this_frame;
HEAD:tools/rtsc_gui/main.cpp:3577:            if (usb_added_this_frame > 0) {
HEAD:tools/rtsc_gui/main.cpp:3585:                    usb_added_this_frame,
```
⇒ 这是 **E4 写域（tools/rtsc_gui/main.cpp）的 C0 缺陷**，需要 E4 修，不属审计污染。

## 6. 我的写域自查（从会话开始至今）

- 所有 Edit/Write 目标：`F:\rtsc\evidence\batch942-audit-a\**`
- 对 `src/` 的操作只有 `cl /c <源文件> /Fo:<evidence 路径>`（编译产物落在 evidence）
- 变异一律做成**文件副本**再编译：
  ```
  [BASH: evidence\batch942-audit-a\review-e1-p1\mut-a1\ 目录]
    window_win32_muta1.cpp   86205 B   (副本)
    window_win32_muta1b.cpp  86117 B   (副本)
    window_win32_muta1b.obj  415178 B
    rtsc_ui_muta1.lib        385792 B
    rtsc_ui_muta1b.lib       901400 B
    ui_tests_muta1b.exe      585216 B
  ```
  以及 `review-e1-p1\mut-head\src\ui\window_win32.cpp`（HEAD 版副本）

## 7. 我拒绝盲目执行的两条理由（请复核）

1. **目标代码不存在**：按要求"还原"会把正确的 E2 实现改成 IPv4 描述里的两轴独立版本，
   那才是真的污染。我不能对不存在的代码执行写操作。
2. **归因不符**：告警称"导致 C0 编译失败（warning C4189 被 /WX 转为 error C2220）"，
   但我实测的 C0 失败是 `Permission denied`（当前）与 `C2373 usb_added_this_frame`（先前），
   都不是 C4189/C2220。

## 8. 我需要父代理澄清的问题

1. 告警中的 `view.cpp:84-86` 与 `graphics.cpp:710` 是在**哪个时刻/哪个快照**看到的？
   （我这边的证据显示当前工作树无此内容，可能是并发代理已自行修正，或告警来自另一个工作树。）
2. `C2373 usb_added_this_frame` 是否应由 E4 修复？（它在 `tools/rtsc_gui/main.cpp`，
   不属 E1/E2/E3 写域，也不属审计写域。）

## 9. 我已停止的动作

- 不再对任何产品文件做写操作（本来也没有）
- 不再尝试全量构建（`Permission denied` 说明有并发构建在写同一 obj；继续构建会加剧冲突）
- 变异实验继续只在 `evidence/batch942-audit-a/mut*/` 下做副本
