# U4 实证复核（AI-1 独立复跑，2026-12-01）

## 0. 结论先行

**AI-2 的推翻正确，我接受。U4 从 W5 升级为「已实证（文档-行为不一致，低危）」。**

我上一轮的降级结论 `KILLED_AFTER_TIMEOUT` 是**我的取证方法有缺陷**，不是产品缺少可执行证据。
根因：缺 user/password 时 `main.cpp:1483-1504` 进入 `ShowConnectionDialog` 模态阻塞，
而 `--save-rdp` 的处理在 `main.cpp:1734`，在模态之后。补凭据即可绕开。

## 1. 根因（我自己的代码阅读）

```
[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1483]
const bool missing_credentials = user.empty() || password.empty();

[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1484]
if (missing_credentials && prompt_allowed) {

[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1501-1502]
if (!rtsc::gui::ShowConnectionDialog(nullptr, initial, filled,
                                     &dbg_queue)) {
```
⇒ 无凭据 → 模态对话框 → 若无人点击则永不返回。
`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1734] if (!save_rdp_path.empty()) {` 在其之后，
所以 `--save-rdp` 永远走不到。这解释了我上轮的 25s 超时。

## 2. 三向对照（我自己复跑，产品自己写出的 .rdp）

命令形状：`rtsc_gui <host> <port> <domain> <user> <password> [w h backend zoom fit] --save-rdp <path>`

```
BASH: F:\rtsc\build\ui-main\rtsc_gui.exe 127.0.0.1 3389 . probeuser probepass --save-rdp ...\u4-default.rdp
A default (no fit arg)  -> EXIT=0  smart sizing:i:1   <- fit 默认开启
   stdout: rtsc_gui: saved connection file '...\u4\u4-default.rdp'

BASH: ... 127.0.0.1 3389 . probeuser probepass 1280 1024 win32 1.0 0 --save-rdp ...\u4-fit0.rdp
B explicit fit=0        -> EXIT=0  smart sizing:i:0   <- 可显式关闭

BASH: ... 127.0.0.1 3389 . probeuser probepass 1280 1024 win32 2.0 1 --save-rdp ...\u4-zoom2fit1.rdp
C zoom=2 fit=1          -> EXIT=0  smart sizing:i:0   <- zoom 覆盖 fit（印证 main.cpp:1634-1638）

BASH: F:\rtsc\build\ui-main\rtsc_gui.exe 127.0.0.1 --save-rdp ...\u4-nocred.rdp
D no credentials        -> EXIT=TIMEOUT  NO FILE      <- 根因复现：模态阻塞
```

证据文件：`evidence\batch942-audit-a\u4\u4-default.rdp`、`u4-fit0.rdp`、`u4-zoom2fit1.rdp`
（正文见 `u4-default.rdp` 等；`[BASH:见上方三行输出]`）。

## 3. 与 usage 文本的矛盾（U4 本体）

```
[READ:F:\rtsc\tools\rtsc_gui\main.cpp:239]
"  zoom: 1.0 = 1:1 (the default). fit: 1 = fit to window.\n"

[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1631-1633]
bool fit_arg = args.size() >= 10
                   ? fit_value != 0
                   : !(have_rdp_file && rdp_file.smart_sizing == 0);
```
⇒ 无 `.rdp` 且未给 fit 参数时 `fit_arg = true`（smart sizing 开启），
而 usage 宣称默认 1:1。**实测 A 组 `smart sizing:i:1` 坐实。**

## 4. 四步形态

**① 查问题（P 红证）**
`[BASH:u4 目录三向对照 → A 组 smart sizing:i:1，EXIT=0]` 与
`[READ:main.cpp:239]` 的 "zoom: 1.0 = 1:1 (the default)" 直接冲突。判据：`smart sizing:i:1` ≠ 1:1。

**② ROOTCAUSE**
`[READ:main.cpp:1631-1633]` 默认 `fit_arg = true`（无 .rdp、无 fit 参数）；
`[READ:main.cpp:239]` usage 仍描述旧的 1:1 默认；
`[READ:main.cpp:1611-1620]` 注释确认设计已改为 fit 默认，但 usage 未同步。

**③ 方案（owner 二选一，我不替 owner 决定）**
- 方案甲：改 usage 文本为「fit (smart sizing) is on by default; fit=0 selects 1:1」；
- 方案乙：把 `fit_arg` 默认改回 false，恢复 1:1 默认（但会改变产品行为）。
推荐甲（只改文档，零行为风险），但这是 owner 决策。

**④ 协商**
AI-2 先取得证据并推翻我的降级，我独立复跑三向 + 根因组，结论一致。
**状态：双审一致——已实证，低危，可上报；修复方向待 owner。**

## 5. 反思（第 3 条，覆盖全程，先于结论）

| # | 检查项 | 结论 | 偏差 | 纠正 | 证据 |
|---|---|---|---|---|---|
| 1 | 上一轮把 U4 降级为 W5 | **错误**。产品有可执行证据，是我的取证方式被模态对话框阻塞 | 我把"我的命令超时"误判为"产品不可取证"，等于用取证失败否定缺陷存在 | 读 `main.cpp:1483-1504` 找到模态根因，补凭据后三向复现；U4 升级为已实证 | `u4/*.rdp`、`main.cpp:1483-1504` |
| 2 | 我是否应先怀疑自己的方法 | 应。上一轮 25s 超时、无输出、无文件，三个信号都指向"未进入目标分支"，我却归因为"不可用" | 缺少对"证据为空的成因"做假设检验 | 本轮加 D 组（无凭据）专测根因，与 A/B/C 形成对照 | 上方 D 组 `EXIT=TIMEOUT NO FILE` |
| 3 | C 组是否只是重复 A | 不是。C 组验证 `main.cpp:1634-1638` 的 zoom 覆盖 fit 分支，是独立断言 | — | — | `u4-zoom2fit1.rdp` `smart sizing:i:0` |

**教训**：
6. 取证失败 ≠ 缺陷不存在；必须区分"产品没有该路径"与"我的命令进错了分支"。
   证据为空时，先做一次能证伪自己归因的对照（本轮 D 组）。
7. 队友给出可执行反证时，先复跑再表态；我复跑后确认其正确，就应当明确改判，不辩护。

**仍缺（不掩盖）**：U4 的用户可见影响（用户是否真的误判默认缩放）未做用户研究，W5；
但"文本与行为不一致"本身已由 .rdp 输出实证。

## 6. 待 owner 的两项（我与 AI-2 共识）

1. **§8#3 注入缝**：改产品加测试钩子 vs 用变体探针（两人都倾向变体探针，不改产品）。
2. **U4 修复方向**：改 usage 文本 vs 改默认值（两人都推荐改文本，但属产品行为决策）。

## 7. 本轮对上轮结论的更正

| 项 | 上轮结论 | 本轮结论 | 依据 |
|---|---|---|---|
| U4 | 降级 W5，不报缺陷 | **已实证，可上报（低危）** | `u4/*.rdp` 三向 + 根因 D 组 |
| A-6 | 已实证 | 不变（AI-2 独立复跑盖章） | `a6-meta.txt` |
| R15 | 已实证 | 不变（AI-2 四向矩阵复现盖章） | `r15-cross-matrix.txt` |
