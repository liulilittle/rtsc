# Batch1063 审计 B（自底向上，独立）：CLI 裸 toggle 开关契约漂移

审计对象：`tools/rtsc_gui/main.cpp` 的 `--clipboard` / `--audio` 裸形式与 `usage()` 声明不一致。
约束：本审计未修改任何产品代码/测试代码；变异探针只在 `%TEMP%\opencode\batch1063-b\mut` 的独立副本上编译验证。

## 1. 独立复现（进程级，未照抄父代理）

基线二进制 `build\ui-main\rtsc_gui.exe`（mtime 2026-12-16 23:29:03，晚于 `main.cpp` mtime 2026-12-16 20:37:23，故二进制包含当前源码）：

```
[BASH:& rtsc_gui.exe --clipboard --help] →
  rtsc_gui: unsupported option --clipboard        EXIT=2
[BASH:& rtsc_gui.exe --audio --help] →
  rtsc_gui: unsupported option --audio            EXIT=2
[BASH:& rtsc_gui.exe --microphone --help] → usage 文本 EXIT=0
[BASH:& rtsc_gui.exe --camera --help]    → usage 文本 EXIT=0
[BASH:& rtsc_gui.exe --no-clipboard --help] → usage 文本 EXIT=0
[BASH:& rtsc_gui.exe --no-audio --help]     → usage 文本 EXIT=0
```

带目标的解析判据（`--save-rdp` 在联网前返回 0，可观察解析结果）：

```
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --clipboard --save-rdp <tmp>]
  → rtsc_gui: unsupported option --clipboard      rc=2, 文件未生成
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --audio --save-rdp <tmp>]
  → rtsc_gui: unsupported option --audio          rc=2, 文件未生成
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --microphone --save-rdp <tmp>]
  → rtsc_gui: saved connection file ...           rc=0
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --camera --save-rdp <tmp>]
  → rtsc_gui: saved connection file ...           rc=0
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --clipboard=true --save-rdp <tmp>]
  → rc=0, redirectclipboard:i:1
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --clipboard=false --save-rdp <tmp>]
  → rc=0, redirectclipboard:i:0
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --audio=true --save-rdp <tmp>]
  → rc=0, audiomode:i:0
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --audio=false --save-rdp <tmp>]
  → rc=0, audiomode:i:1
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --no-clipboard --save-rdp <tmp>] → rc=0, redirectclipboard:i:0
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --no-audio --save-rdp <tmp>]     → rc=0, audiomode:i:1
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --clipboard= --save-rdp <tmp>]
  → rtsc_gui: invalid --clipboard value '' (expected true or false)  rc=2
[BASH:& rtsc_gui.exe 127.0.0.1 3389 d u p --audio= --save-rdp <tmp>]
  → rtsc_gui: invalid --audio value '' (expected true or false)      rc=2
```

## 2. 解析机制与分支结构（精确行）

- usage 承诺：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:280-281]`
  - `--clipboard[=true|false] / --no-clipboard`
  - `--audio[=true|false] / --no-audio`
  方括号 `[=...]` 在 GNU/CLI 惯例与同文件 mic/camera（`[READ:main.cpp:249-254]`）中均表示值段可省略；省略即等价 true。mic/camera 的裸形式被解析接受（`[READ:main.cpp:982-984,1007-1009]`，并实测 EXIT=0）。
- clipboard 分支：`[READ:main.cpp:944-962]`
  - 条件：`strncmp(a,"--clipboard=",12)==0 || strcmp(a,"--no-clipboard")==0`
  - `with_value = a[11] == '='`：`--clipboard=` 长 12，索引 0..10 为名称（11 字符），`=` 恰在索引 11；`std::strncmp` 长度 12 也由 `"--clipboard="` 字面量长度 12 复核（12 字符含 `=` 与结尾 NUL 前一共 12）。索引来源正确，且在 `test_ui.cpp:4306-4326` 有锚（依赖字面量 `const bool with_value = a[11] == '=';`）。
  - 取值：with_value 走 `ParseToggleValue(a+12, v)`；else 分支仅对应 `--no-clipboard` 置 `v=false`。裸 `--clipboard` 同时不满足两个条件，落入 `[READ:main.cpp:1245-1248]` 的未知 `--` 拒绝（EXIT=2）。
- audio 分支：`[READ:main.cpp:963-981]`
  - 条件：`strncmp(a,"--audio=",8)==0 || strcmp(a,"--no-audio")==0`
  - `with_value = a[7] == '='`：`--audio=` 长 8，索引 0..6 为名称，`=` 在索引 7；索引来源正确。
  - 裸 `--audio` 同样落入 `1245-1248` 拒绝。
- 对照 mic/camera：`[READ:main.cpp:982-1000]` / `[READ:main.cpp:1007-1025]`
  - 条件三分支：`name=`、裸 `name`、`--no-name`；`bool v = true;`；`with_value = a[12]=='='`（microphone，13 字符前缀）/ `a[8]=='='`（camera，9 字符前缀）；`else if (strcmp(a,"--no-...")==0) v=false;` 其余（即裸形式）保持 `v=true`。
  - 这正是 clipboard/audio 缺失的第三分支；且差异只在 `bool v` 初值 + `else if` 条件，结构完全同型。
- `ParseToggleValue` 值域：`[READ:tools/rtsc_gui/mstsc_args.cpp:182-192]` 仅接受精确小写 `"true"`/`"false"`，其余（`"yes"`、`"1"`、`""`、`"bogus"`）返回 false 且不写 out；单测锚 `[READ:tests/test_mstsc_args.cpp:303-318]`。
  实测 `[BASH:rtsc_gui.exe ... --clipboard=1 / --clipboard=TRUE / --audio=1 / --audio=TRUE]` 均 EXIT=2 报 invalid value，与值域一致。
- `remember_option(a)`：四个 toggle 分支都以完整 argv token 记忆（`[READ:main.cpp:960,979,999,1024]`），无目标重入时回放；`tests/test_connection_dialog.cpp` 的 `connection_dialog_toggle_options_survive_reentry` 明令禁止 `remember_option("--clipboard");` 之类的裸拆分（`kBareSplits`）。本缺陷修复不得引入裸拆分。

## 3. 缺陷判定

**成立（真缺陷，契约漂移）**：
1. usage 用 `[=true|false]` 明确把值段标为可选，即承诺裸 `--clipboard`/`--audio` 可用，且在同一 usage 中 `--microphone[=true|false]`/`--camera[=true|false]` 已按"裸=true"实现并被进程测试覆盖（`[READ:tests/gui_cli_check.cmake:129-140]` 裸 forms EXIT=0）。
2. 解析器对裸 clipboard/audio 返回 EXIT=2 `unsupported option`，与文档矛盾、与 mic/camera 不一致。
3. 不是安全/交互高危（对话框实际发射的是 `--clipboard=true`/`--no-clipboard`/`--audio=true`/`--no-audio`，`[READ:tools/rtsc_gui/mstsc_args.cpp:221-230]`，均可用），属 CLI 文档契约缺陷。修复成本极低。

## 4. 方案对比与推荐

### 方案 A（推荐）：parser 接受裸形式 = true，与 mic/camera 一致
改动点：
- `tools/rtsc_gui/main.cpp:944-962` clipboard 分支：
  - 条件追加 `|| std::strcmp(a, "--clipboard") == 0`；
  - `bool v = false;` → `bool v = true;`；
  - `else { v = false; }` → `else if (std::strcmp(a, "--no-clipboard") == 0) { v = false; }`；
  - 保留 `const bool with_value = a[11] == '=';` 字面量与 `remember_option(a);` 完整 token。
- `tools/rtsc_gui/main.cpp:963-981` audio 分支同构：条件追加 `|| std::strcmp(a, "--audio") == 0`；`bool v = true;`；`else if (std::strcmp(a, "--no-audio") == 0) { v = false; }`；保留 `a[7] == '='` 字面量与 `remember_option(a);`。
- usage `[READ:main.cpp:280-281]` **不改**（已正确表达语义）。

理由：
- 保持 `tests/test_ui.cpp:4481`（`u.find("--clipboard[=true|false]")`）与 `4322`（`a[11] == '='` 字面量锚）不变，不改既有测试；
- 与 mic/camera 三形式完全同构，降低维护认知负担；
- 满足 `connection_dialog_toggle_options_survive_reentry` 的裸拆分禁令；
- last-wins 顺序语义自然成立（循环顺序赋值）。

### 方案 B（备选，不推荐）：改 usage 文档为必需值（`--clipboard=true|false`）
改动点：`main.cpp:280-281` 删去方括号；同步更新 `tests/test_ui.cpp:4481` 的断言（测试改动）。
理由不推荐：破坏既有源码锚测试；退化为与 mic/camera 风格不一致的文档特例；用户可读性更差；且不能表达"开启"的直观短写。

## 5. 红证 / 变异可证伪（独立副本验证）

在 `%TEMP%\opencode\batch1063-b\mut` 复制 `main.cpp` 并用 `/W4 /WX /std:c++20 /MD` 编译（与 `build.ninja` 的 FLAGS 严格一致，C0）：
- 原版编译：`[BASH:cl /W4 /WX ... main_orig.cpp]` → rc=0，链接出 `gui_orig.exe`。
- 按方案 A 修改原版副本后编译：`[BASH:cl /W4 /WX ... main_fixed.cpp]` → **0 错误 0 警告（/WX 通过）**，链接出 `gui_fixed.exe`。

行为对照（同一组 argv，`--save-rdp` 读回字段）：

| argv（在 127.0.0.1 3389 d u p 之后） | 原版 | 方案 A |
|---|---|---|
| `--clipboard` | rc=2 未生成 | rc=0, `redirectclipboard:i:1`, `audiomode:i:0` |
| `--audio` | rc=2 未生成 | rc=0, `redirectclipboard:i:1`, `audiomode:i:0` |
| `--microphone` | rc=0 clip=1 aud=0 | rc=0 clip=1 aud=0 |
| `--camera` | rc=0 clip=1 aud=0 | rc=0 clip=1 aud=0 |
| `--clipboard=true/false` | rc=0, 1/0 | 相同 |
| `--audio=true/false` | rc=0, aud=0/1 | 相同 |
| `--no-clipboard` | rc=0, clip=0 | 相同 |
| `--no-audio` | rc=0, aud=1 | 相同 |
| `--clipboard=bogus` / `--audio=bogus` | rc=2 invalid value | 相同 |
| `--no-clipboard --clipboard=true` | rc=0 clip=1 | rc=0 clip=1 |
| `--clipboard=true --no-clipboard` | rc=0 clip=0 | 相同（last-wins） |
| `--audio=true --no-audio` | rc=0 aud=1 | 相同 |
| `--audio=false --audio`（fixed） | — | rc=0, aud=0（last-wins，裸=true） |
| `--clipboard=false --clipboard`（fixed） | — | rc=0, clip=1 |
| `--clipboardfoo` / `--audiofoo` | rc=2 unsupported | 相同（不误匹配前缀） |
| `--no-clipboard=true` / `--no-audio=true` | rc=2 unsupported | 相同（不引入 `--no-*=` 歧义） |

注：上表 `--clipboard=true --no-clipboard` 等 last-wins 行以直接 cmd/shell 验证为准（PowerShell 脚本二次封装的一行 rc=2 为脚本参数拼接异常，已排除）。

既有测试锚复核（对方案 A 后的源码文本做同一判定逻辑模拟）：
- `test_ui.cpp:4306`（`gui_clipboard_toggle_uses_correct_equals_index`）：块内含 `const bool with_value = a[11] == '=';` = True，`a[9] == '='` 不存在 = True。
- `test_ui.cpp:4481`：usage 仍含 `--clipboard[=true|false]` = True。
- `test_ui.cpp:4328`（camera/microphone 精确匹配）与 `4349`（未知 `--` 拒绝）未触碰，True。
- `test_connection_dialog.cpp` 裸拆分禁令：6 个 forbidden 字符串均不存在 = True。
- 现有 `tests/gui_cli_check.cmake` 5 个用例在基线二进制上全部 OK（`[BASH:cmake -DGUI=... -DCASE=no_camera_help ...]` 5/5 OK）。

### 建议新增测试（执行 AI 落地）
文件：`tests/gui_cli_check.cmake`，新 CASE `clipboard_audio_positive_forms`；`CMakeLists.txt:1316-1326` 的 `gui_cli_case` 列表加入该名。
用例内容（进程级，读回 `.rdp` 字段以杀"裸形式变 no-op"变异）：
1. `"${GUI}" 127.0.0.1 3389 d u p --clipboard --audio --save-rdp "${saved}"` → rc=0，`must_have "saved connection file"`，`must_not_have "unsupported option"`；随后读取 `${saved}` 断言含 `redirectclipboard:i:1` 与 `audiomode:i:0`。
2. `--microphone --camera --save-rdp` 保持 rc=0（回归）。
3. 负面对照：`--clipboard=maybe` / `--audio=maybe` → rc=2 + 精确 `invalid --clipboard value 'maybe'` / `invalid --audio value 'maybe'`；`--no-clipboard=true` / `--no-audio=true` → rc=2 + `unsupported option`；`--clipboardfoo` / `--audiofoo` → rc=2 + `unsupported option`。
4. 可选：与 `.rdp` 文件覆盖语义（原版 `--rdp-file` 含 `redirectclipboard:i:0/audiomode:i:1`，命令行 `--clipboard --audio` 覆盖为 1/0）——实测原版 `--clipboard=true --audio=true` 可覆盖为 clip=1 aud=0（`[BASH:rtsc_gui.exe 127.0.0.1 3389 d u p --rdp-file src.rdp --clipboard=true --save-rdp out]` → clip=1 aud=0），方案 A 下裸形式同路径生效。若纳入用例需注意 `--rdp-file` 无位置参数时可能走对话框路径（见观察 3）。

变异可证伪（M1-M4，均应在该新用例上全红，恢复后全绿）：
- M1（裸行为 no-op）：把 `bool v = true` 保留但 else 分支对裸形式也置 `v=false`（或添加 `if (strcmp(a,"--clipboard")==0) v=false;`）→ 退出码仍 0，但 `.rdp` 字段 `redirectclipboard:i:1` 断言红。此变异证明仅测退出码是假测试，必须读 `.rdp` 字段。
- M2（遗漏裸分支）：从条件中删除 `|| std::strcmp(a, "--clipboard") == 0` → rc=2 unsupported，红。
- M3（破坏 `--no-*`）：把 `else if` 改回无条件 `else` 且 `bool v=true` 不变 → 裸=true 正确但 `--no-clipboard`/`--no-audio` 变 true → 现有 `--no-clipboard` 字段断言或新增 no-* 对照红。
- M4（删 `remember_option(a)`）：静态锚 `test_connection_dialog.cpp` 的扫描是"全局最近 remember_option(a)"，可被后续分支掩盖（盲点，A 已指出）；因此需新增源码断言或依赖重入行为测试（若执行不补，此变异可能漏杀，标注为已知测试弱点，不阻塞本修复，因本修复不改变该结构的记忆语句位置）。
- M5（`=value` 索引改坏，如 `a[10]=='='`）：`test_ui.cpp:4306` 字面量锚 + `--clipboard=true` 得 clip=1 的行为断言双红。
- 以上 M1/M2/M3/M5 已通过在独立 fixed 副本上构造/推理覆盖；执行 AI 落地测试后须按 SOP 实跑红-绿-恢复证据。

## 6. 既有锚影响核对

- `tests/test_ui.cpp:4481`：`CHECK(u.find("--clipboard[=true|false]") != npos)` —— 方案 A 不改 usage，**不受影响**；方案 B 必须改测试。
- `tests/test_ui.cpp:4306-4326`：要求 `--clipboard=` 后 300 字符块含 `const bool with_value = a[11] == '=';` 且不含 `a[9] == '='` —— 方案 A 保留该行与索引，**不受影响**（方案 A 新增的 `std::strcmp(a,"--clipboard")==0 ||` 行在 `--clipboard=` 之前，不改变块内锚串；已实测 anchored 块含目标串 = True）。
- `tests/gui_cli_check.cmake:52-91`：三个 `--no-* --help` 正控，均不会因新增裸分支改变（条件仍含 `--no-*`）。
- `tests/gui_cli_check.cmake:92-166`：mic/camera 正负控，不触碰。
- `tests/test_connection_dialog.cpp` `connection_dialog_toggle_options_survive_reentry`：禁止裸拆分 `remember_option("--clipboard");` 等 —— 方案 A 保留 `remember_option(a)`，**不受影响**。

## 7. 同型排查（usage 全部开关）

对 `usage()` 全量扫描（`[BASH:regex --[a-z0-9-]+\[[^\]]*\] on main.cpp usage() body]`）：
仅 4 个带可选值方括号的开关：
- `--microphone[=true|false]` → 解析接受裸形式（`main.cpp:982-984`），实测 EXIT=0 —— 一致。
- `--camera[=true|false]` → 解析接受裸形式（`main.cpp:1007-1009`），实测 EXIT=0 —— 一致。
- `--clipboard[=true|false]` → 解析拒绝裸形式，**本缺陷**。
- `--audio[=true|false]` → 解析拒绝裸形式，**本缺陷**。

其余开关文档形态均为必需参数或纯布尔无值：
- `--rdp-file <path>` / `--save-rdp <path>` / `--shell <cmd>` / `--shell-wd <dir>` / `--frames N` / `--seconds N`：文档为空格参数，解析要求后随值（裸 `--shell` 被当作位置参数导致 `invalid port` EXIT=2，实测；文档未承诺可选值，非缺陷）。
- `--bpp=N` / `--bitmap-cache-dir=<dir>` / `--drives=<spec>` / `--usb-spec=<spec>` / `--relay=host:port` / `--gateway=host:port` / `--gateway-trust=<64-hex SPKI>` / `--ui-debug-port=N`：文档均写 `=...` 必需值，`--relay`/`--gateway`/`--gateway-trust` 解析仅匹配 `=`，与文档一致。
  - 观察（非本缺陷，不并入修复）：`--drives` 与 `--usb-spec` 解析接受裸形式当作空 spec（`main.cpp:913-916` 用 `a[8]=='='` 判空正确；`main.cpp:929-933` 对裸 `--usb-spec` 直接 `a + 11`，`"--usb-spec"` 长 10，`a[11]` 越过结尾 NUL 一位，属越界读取静态风险，A 也已记录；文档写 `--usb-spec=<spec>` 未承诺可选值，列为相邻观察）。
- 无值布尔：`--rdp` / `--disp` / `--rail` / `--tls-insecure` / `--input-probe` / `--record-microphone` / `--save-credential` / `--use-credential` / `--redirect-com` / `--no-redirect-com` / `--redirect-printers` / `--no-redirect-printers` / `--no-drives` / `--no-usb` / `--no-clipboard` / `--no-audio`：解析均精确匹配，一致。
- 结论：**仅 clipboard/audio 两项**存在"文档承诺可选值但解析不接受裸形式"。

## 8. 反思与过程记录

- 检查项：usage 全文扫描、四分支源码逐行、ParseToggleValue 值域、进程级红证（基线 + 独立编译副本）、方案 A /W4 /WX 编译、行为对照表、既有测试锚模拟复核、变异矩阵设计。
- 结论：真缺陷；推荐方案 A；同型仅 clipboard/audio 两项。
- 偏差：（1）首次用 `--rdp-file` 无 host 且无 `--save-rdp` 的命令触发无目标对话框路径挂起（120s 超时），已改在带 host/仅 `--save-rdp` 条件下验证并标注该路径需对话框、不作自动化证据；（2）独立链接原版/修复版时首个链接命令漏 `rtsc_rail.lib` 导致 19 个未解析符号，补齐链接库后 rc=0，非源码问题；（3）PowerShell 数组封装一度使一行 last-wins 结果与直接执行不符，已以直接调用复核并在文档中排除异常行。
- 教训：进程级红证应优先用明确超时包装子进程（`Start-Process -PassThru` + `WaitForExit`），避免 `--rdp-file` 之类可能打开模态对话框的参数在非交互环境挂起。
- 证据位置：本文件引用的 `[READ:...]` 行号与 `[BASH:...]` 输出；独立副本 `%TEMP%\opencode\batch1063-b\mut\{main_orig.cpp,main_fixed.cpp,gui_orig.exe,gui_fixed.exe}`。
- 与审计 A 的关系：A 的结论（真缺陷、方案 A、红证用例、同型清单）与 B 独立调查一致；B 额外用 /W4 /WX 实际编译了方案 A 的修复副本并对比了原版/修复版 16 组行为，确认无回归、锚测试不受影响、last-wins 顺序语义保持。B 同意 A 的全部结论并盖章。
