# Batch1063 审计 A（自顶向下）：`--clipboard` / `--audio` 裸形式契约漂移

- 角色：审计 A（自顶向下），只读审计；未改动任何产品/测试代码。
- 对象：`tools/rtsc_gui/main.cpp` 的 `usage()` 与长选项解析分支。
- 结论：**确认为真缺陷（CLI 文档承诺裸形式可用，解析拒绝裸形式，EXIT=2）**。
- 推荐方案：**方案 A（parser 接受裸形式=true，复用 mic/camera 的 `with_value` 风格）**。
- 同型结果：全量 `[=...]` 可选值开关共 4 项，其中 microphone/camera 已接受裸形式，clipboard/audio 拒绝裸形式（仅这 2 项缺陷）。

---

## 1. 独立复核（READ + 进程级复现）

### 1.1 usage() 精确措辞

- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:249-257]`：
  - `--microphone[=true|false] / --no-microphone: redirect the local ...`
  - `--camera[=true|false] / --no-camera: redirect the local camera into ...`
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:280-282]`：
  - `--clipboard[=true|false] / --no-clipboard: share the clipboard.`
  - `--audio[=true|false] / --no-audio: redirect remote audio to the local device.`

四处使用完全相同的 `[=true|false]` 记号；按该记号，方括号内整体可省略，裸形式应可用。

### 1.2 解析分支精确行

- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:944-962]`（clipboard）：
  - 条件只有 `strncmp(a, "--clipboard=", 12) == 0 || strcmp(a, "--no-clipboard") == 0`；
  - `with_value = a[11] == '='`；非 `with_value` 分支只有 `v = false; // --no-clipboard`，没有裸 `--clipboard`。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:963-981]`（audio）：
  - 条件只有 `strncmp(a, "--audio=", 8) == 0 || strcmp(a, "--no-audio") == 0`；
  - 非 `with_value` 分支只有 `v = false; // --no-audio`，没有裸 `--audio`。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:982-1000]`（microphone）：条件含 `strcmp(a, "--microphone") == 0`，`bool v = true;`，裸形式即 true。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1007-1026]`（camera）：条件含 `strcmp(a, "--camera") == 0`，`bool v = true;`，裸形式即 true。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1245-1248]`：未消费的任何 `--xxx` 都落入 `rtsc_gui: unsupported option %s`，`return 2;`。

默认值/三态变量：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:763-775]`（clipboard/audio 默认 `true`；microphone/camera 默认 `false`；`have_*_switch` 区分“未给”与“显式给值”）。

### 1.3 进程级复现（本人独立执行，不照抄父代理）

测试对象：`F:\rtsc\build\ui-main\rtsc_gui.exe`（2026-12-16 的 Release 构建，未改动）。

| 输入 | 结果 |
|---|---|
| `--clipboard --help` | `EXIT=2`，首行 `rtsc_gui: unsupported option --clipboard` |
| `--audio --help` | `EXIT=2`，首行 `rtsc_gui: unsupported option --audio` |
| `--microphone --help` | `EXIT=0`，首行 `rtsc_gui 0.1.0`，无 `unsupported option` |
| `--camera --help` | `EXIT=0`，首行 `rtsc_gui 0.1.0`，无 `unsupported option` |
| `--clipboard=true/false`、`--no-clipboard` | 均 `EXIT=0` |
| `--audio=true/false`、`--no-audio` | 均 `EXIT=0` |
| `--microphone=true/false`、`--no-microphone` | 均 `EXIT=0` |
| `--camera=true/false`、`--no-camera` | 均 `EXIT=0` |

`--save-rdp` 语义对照（写 `.tmp/b1063/out-*.rdp` 后读取）：

| 输入（`127.0.0.1 3389 d u p <opt> --save-rdp ...`） | EXIT | 落盘字段 |
|---|---|---|
| `--clipboard=true` | 0 | `redirectclipboard:i:1; audiomode:i:0` |
| `--clipboard=false` | 0 | `redirectclipboard:i:0` |
| `--no-clipboard` | 0 | `redirectclipboard:i:0` |
| `--audio=true` | 0 | `audiomode:i:0` |
| `--audio=false` | 0 | `audiomode:i:1` |
| `--no-audio` | 0 | `audiomode:i:1` |
| `--microphone` / `--camera` | 0 | 保存成功（无 unsupported） |
| 裸 `--clipboard` / `--audio` | 2 | 不落盘；`unsupported option` |

其他边界实测：

- `--clipboard=` / `=maybe` / `=1` / `=TRUE` → 均 `EXIT=2`，`invalid --clipboard value '...' (expected true or false)`；`--audio=` / `=maybe` / `=1` 同型；`--microphone=1` / `--camera=1` 同型。
- `--no-clipboard=true` / `--no-audio=true` → `EXIT=2`，`unsupported option --no-clipboard=true` / `--no-audio=true`。
- `--clipboardfoo` / `--audiofoo` → `EXIT=2`，`unsupported option --clipboardfoo` / `--audiofoo`（无前缀误匹配）。
- last-wins：`--clipboard=false --clipboard=true` 保存为 `redirectclipboard:i:1`；`--no-clipboard --microphone` 保存为 `redirectclipboard:i:0` 且命令成功。
- 与 `.rdp` 文件交互（`127.0.0.1 3389 d u p --rdp-file off.rdp <opt> --save-rdp ...`，`off.rdp` 设 `redirectclipboard:i:0`、`audiomode:i:1`）：
  - 无 CLI 覆盖：`redirectclipboard:i:0 audiomode:i:1`；
  - `--clipboard=true`：`redirectclipboard:i:1`；`--clipboard=false` / `--no-clipboard`：`redirectclipboard:i:0`；
  - `--audio=true`：`audiomode:i:0`；`--audio=false` / `--no-audio`：`audiomode:i:1`；
  - 说明：显式 CLI 开关会覆盖 `.rdp` 文件值；`have_*_switch=true` 有实际作用，不是空操作（`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1757-1768]`）。
- 注意/已复现陷阱：仅给 `--rdp-file off.rdp` 而不给目标 host 会进入无目标的连接对话框分支并阻塞；测试必须带位置参数 target（或 `prompt for credentials:i:0` 另有行为）。本人两次以纯 `--rdp-file` 调用超时后清退了 `rtsc_gui` 进程，后续带 target 正常退出。

---

## 2. 缺陷判定

### 2.1 usage 是否明确承诺裸形式可用

是。`--clipboard[=true|false]` / `--audio[=true|false]` 与 `--microphone[=true|false]` / `--camera[=true|false]` 使用同一记号；全仓 `[=` 记号在 `main.cpp` 只有这 4 行（`[BASH:Select-String -Path tools/rtsc_gui/main.cpp -Pattern "\[="]` 仅返回 249/254/280/281）。按 CLI 惯例与同文件 mic/camera 的既有实测行为（裸形式 EXIT=0），方括号内容可省略，省略等价于 `=true`。因此解析拒绝裸形式构成明确的“文档—实现”契约漂移；并且用户按 usage 输入会得到 `unsupported option` EXIT=2，直接无法启动。

现有工程也已有该记录：`[READ:F:\rtsc\docs\spec\feature-inventory.md:152,154,311]` 将 `--clipboard`/`--audio` 裸形式被拒列为已登记源码级偏差（feature-inventory 第 8 节第 2 项）。Batch1060 双审也记录为 U1/C9 未修项（`[READ:F:\rtsc\docs\spec\batch1060-audit-a.md]` 末段、`batch1060-audit-b.md:94`），本批立项修复合理。

### 2.2 裸形式语义 =true 是否与 mic/camera 一致

一致且合理：

- mic/camera：`bool v = true;`，裸 token 表示“显式打开”，不受默认值/旧配置影响（`[READ:main.cpp:985-996]`、`[READ:main.cpp:1010-1021]`）。
- clipboard/audio 默认本来就是 on（`[READ:main.cpp:763-766]`），但显式裸形式必须设置 `have_*_switch=true`，才能压过 `.rdp` 的 `redirectclipboard:i:0` / `audiomode:i:1`（本人实测 `--clipboard=true` 已具备该行为）。所以裸形式=true 在语义上等于 `--clipboard=true` / `--audio=true`，与 mic/camera 的“裸=true”一致；不引入歧义。
- 是否可能把“裸形式当作 no-op”？不应：那会与 `[=true|false]` 省略即 true 的承诺及 mic/camera 语义不一致，且无法覆盖 `.rdp` 关闭值。推荐显式 `have_*_switch=true`。

### 2.3 修复是否破坏既有测试/锚点

已核对全部相关锚点：

- `[READ:tests/test_ui.cpp:4306-4326]` `gui_clipboard_toggle_uses_correct_equals_index`：在 `src.find("--clipboard=")` 之后 300 字符块内必须存在字面量 `const bool with_value = a[11] == '=';`，且不存在 `a[9] == '='`。实测偏移：`idxClip=45899`，`with_value` 在 delta=123（<300），`a[9] ==` 全源码不存在；该测试当前 1 test/3 checks 通过。**方案 A 必须保留该字面量行**，仅改条件与默认 `bool v`/else 分支即可保持绿。
- `[READ:tests/test_ui.cpp:4481]` `gui_usage_documents_every_parsed_option`：要求 `usage()` 子串内存在字面量 `--clipboard[=true|false]`；当前 1 test/11 checks 通过。**方案 B 改 usage 会弄红此测试**；方案 A 不动 usage 则保持绿。
- `[READ:tests/gui_cli_check.cmake:78-90]` `CASE=no_audio_help` 要求输出含 `--audio[=true|false]`、`--no-audio`；当前 `--no-audio --help` EXIT=0，脚本输出 `CASE no_audio_help: OK`。同样支持方案 A、反对方案 B。
- `[READ:tests/test_connection_dialog.cpp:1814-1857]` `connection_dialog_toggle_options_survive_reentry`：
  - `kBareSplits` 禁止出现字面量 `remember_option("--clipboard");`、`remember_option("--audio");` 等（拼接拆分会破坏重入位置槽）；当前该测试 1 test/16 checks 通过。
  - `kEqualFlags` 依次扫描 `--drives=`、`--clipboard=`、`--audio=`、`--microphone`、`--camera`，要求每个命中后最近的 `remember_option(a);` 存在。
  - 方案 A 保持 `remember_option(a);` 在分支尾部且不新增裸拆分字面量即可兼容。**注意**：该测试对“分支内漏写 remember_option(a)”并不强（扫描是全局最近，下一分支的 `remember_option(a);` 可能顶替），见 §4 变异盲点。
- `[READ:tests/test_ui.cpp:4328-4347]` `gui_camera_microphone_match_long_options_exactly` 锚定 camera/microphone 的精确/等号双匹配，方案 A 不改这两支。
- `[READ:tests/test_mstsc_args.cpp:303-318,339-347]`：对话框 emitter 仍产出 `--clipboard=true` / `--no-clipboard` / `--audio=true` / `--no-audio`（`[READ:tools/rtsc_gui/mstsc_args.cpp:221-240]`），方案 A 不改 emitter，token 契约不变。
- 结论：**方案 A 无需改动任何现有测试即可保持全部锚点绿，并新增行为测试锁住裸形式；方案 B 需要改动 2 处现有测试/CTest 断言且仍留 mic/camera 记号不一致。**

### 2.4 判定

**真缺陷，需修。** 证据等级：进程级红证（EXIT=2 实测）+ usage/parser 行级对照 + 同型对照 mic/camera EXIT=0 + 已有测试锚点兼容性核实。

---

## 3. 修复方案（至少 2 个）

### 方案 A（推荐）：parser 接受裸形式 = true，复用 mic/camera `with_value` 风格

精确改动点（仅 `tools/rtsc_gui/main.cpp`）：

1. `:944-962` clipboard 分支：
   - 条件追加 `|| std::strcmp(a, "--clipboard") == 0`；
   - `bool v = false;` 改为 `bool v = true;`（裸形式默认 true，或保留 `bool v=false` 并加显式 `else if` 分支，但推荐与 mic/camera 完全同构）；
   - 保持 `const bool with_value = a[11] == '=';` 字面量（测试锚点 `test_ui.cpp:4306-4326`）；
   - 非 `with_value` 分支由 `else { v = false; /* --no-clipboard */ }` 改为 `else if (std::strcmp(a, "--no-clipboard") == 0) { v = false; }`，裸 `--clipboard` 保持 true；
   - 尾部保留 `clipboard_switch = v; have_clipboard_switch = true; remember_option(a); continue;`。
2. `:963-981` audio 分支：完全同型：
   - 条件追加 `|| std::strcmp(a, "--audio") == 0`；
   - `bool v = true;`（同 mic/camera 风格），`const bool with_value = a[7] == '=';` 不变；
   - 非 `with_value` 分支改 `else if (std::strcmp(a, "--no-audio") == 0) { v = false; }`；
   - 尾部保留 `audio_switch = v; have_audio_switch = true; remember_option(a); continue;`。
3. usage()（`:280-281`）无需改动（继续写 `[=true|false]`，与实现一致）。可选非必需：注释 `:909-911` 可补一句“裸开关显式打开；--no-* 是关闭形式”，非行为变更。

行为契约：

- `--clipboard` / `--audio` 等价于 `--clipboard=true` / `--audio=true`（EXIT=0，设置 `have_*_switch=true`，覆盖 `.rdp`/默认值，`--save-rdp` 落 `redirectclipboard:i:1` / `audiomode:i:0`）。
- 严格保持：`--clipboard=<true|false>` / `--audio=<true|false>`（其他值仍 `invalid ...` EXIT=2）；`--no-clipboard` / `--no-audio` 仍 false；`--no-*=true` 仍 unsupported EXIT=2；`--clipboardfoo` / `--audiofoo` 仍 unsupported EXIT=2（精确匹配，不使用前缀）。
- 顺序 last-wins：与现有解析一致（`--clipboard --no-clipboard` false，反向 true）。
- 重入（无目标对话框）：`remember_option(a)` 记录完整原始 token `--clipboard`/`--audio`；第二次解析同样接受并=true，且不会作为位置参数偏移 width/height（这正是 `tests/test_connection_dialog.cpp` 注释担心的场景，现已安全）。
- 动态配置：未触及 env/.rdp 读取逻辑；CLI 优先级仍为 CLI > `.rdp`（与 `--clipboard=true` 既有行为一致）。

副作用/下游影响：

- 仅接受两个此前被拒绝的 token；不会改变任何已接受 token 的结果。
- `ConnectionRequestToArgs` 产物不变（`main.cpp:221-240`），`test_mstsc_args.cpp` 不受影响。
- 现有 `test_ui` / `connection_dialog` 源码锚点保持绿（前提：保留 `const bool with_value = a[11] == '=';` 与 `remember_option(a);` 写法，不引入 `remember_option("--clipboard");`）。
- 无新歧义：`--clipboard` 是精确 token，不与 `--clipboard=...`/`--no-clipboard`/`--clipboardfoo` 重叠；与 mic/camera 行为完全对称。

### 方案 B（不推荐）：改 usage 文档去掉裸形式暗示

精确改动点：

- `tools/rtsc_gui/main.cpp:280` 改为 `--clipboard=<true|false> / --no-clipboard: ...`；
- `:281` 改为 `--audio=<true|false> / --no-audio: ...`；
- 同步更新 `tests/test_ui.cpp:4481` 的断言字符串，以及 `tests/gui_cli_check.cmake:89` `must_have "--audio[=true|false]"`（改为新字符串）；`tests/gui_cli_check.cmake` 的 `no_audio_help`/其它 usage 断言同步核对；
- `docs/spec/feature-inventory.md:152,154` 记录更新为“裸形式不支持，文档用 =<bool>”。

行为契约：解析器不变，裸 `--clipboard`/`--audio` 继续 unsupported EXIT=2；只有 `=true/false` 与 `--no-*` 可用。

副作用/下游影响：

- 破坏 `test_ui.cpp:4481` 与 `gui_cli_check.cmake:89`（必须改测试，且违背既有“usage 文档每个解析选项”约束的初衷弱化）；
- 与 `--microphone[=true|false]` / `--camera[=true|false]` 的同型记号不一致（同一 usage 里出现两种布尔写法），用户仍会按 mic/camera 惯例尝试裸 `--clipboard`/`--audio`；
- 用户失去“显式打开覆盖 .rdp 关闭值”的短写法（只能 `=true`），CLI 便利性下降；虽然功能上可由 `=true` 等价表达。
- 不改变风险面，仅把“文档漂移”改成“文档降级”。

**推荐：方案 A。最小、与其他开关一致、无需改现有测试锚点、补齐文档承诺。**

---

## 4. 可执行红证与变异设计

测试宿主可用性核实：

- 单元/源码宿主：`tests/test_cli_args.cpp` 仅覆盖 `cli_args.cpp` 的数值/端口解析（`[READ:tests/test_cli_args.cpp:1-137]`），**不覆盖 main.cpp 开关分支**；`tests/test_ui.cpp`、`tests/test_connection_dialog.cpp` 有 `ReadSource("tools/rtsc_gui/main.cpp")` 源码锚点和进程/渲染无关测试（`[READ:tests/test_ui.cpp:4306,4461]`、`[READ:tests/test_connection_dialog.cpp:1814]`）。
- 进程 CTest 宿主：`tests/gui_cli_check.cmake` 已存在（Batch1060 建立），按 `cmake -DGUI=<exe> -DCASE=<case> -DWORK_DIR=<dir> -P tests/gui_cli_check.cmake` 调用；`CMakeLists.txt:1315-1326` 在 `WIN32` 下将 `gui_cli_*` 注册为 CTest；可新增 CASE。已实测现有 `no_audio_help` OK、`microphone_camera_positive_forms` OK。
- 本机可用的现有 exe：`build\ui-main\rtsc_gui.exe`、`build\ui-main\rtsc_ui_tests.exe`、`build\ui-main\rtsc_connection_dialog_tests.exe`、`build\ui-main\rtsc_mstsc_args_tests.exe`。

建议新增进程 CTest（执行 AI 加在 `tests/gui_cli_check.cmake` + `CMakeLists.txt:1316` foreach 列表）：

1. `bare_clipboard_audio_positive_forms`（关键红→绿用例）
   - 命令（脚本内）：
     - `"${GUI}" 127.0.0.1 3389 d u p --clipboard --audio --save-rdp "${saved}"`
     - 读取 `${saved}`，断言含 `redirectclipboard:i:1` 与 `audiomode:i:0`，且输出不含 `unsupported option`、`invalid --`；rc 期望 0。
   - 红（当前）：`rc=2`，输出 `rtsc_gui: unsupported option --clipboard` → FAIL。
   - 本人已用临时副本 `F:\rtsc\.tmp\b1063\gui_cli_bare_check.cmake`（在 `tests/gui_cli_check.cmake` 副本的 else 前插入该 CASE，不改仓库文件）实测：
     `[BASH:cmake -DGUI=F:/rtsc/build/ui-main/rtsc_gui.exe -DCASE=bare_clipboard_audio_positive_forms -DWORK_DIR=F:/rtsc/.tmp/b1063 -P F:/rtsc/.tmp/b1063/gui_cli_bare_check.cmake]` → `CMake Error ... exit status '2', expected '0'. Output: rtsc_gui: unsupported option --clipboard`，`RC=1`。
   - 绿（方案 A 后）：`rc=0`，保存文件存在且两字段正确，脚本 `CASE ...: OK`。
   - 同一 CASE 内建议追加负面对照（防前缀误匹配/值解析回归）：
     - `--clipboard --save-rdp` 单裸形式（确认单开关也工作，不依赖同时给两个）；
     - `--clipboardfoo --help` 与 `--audiofoo --help` 期望 rc=2 + `unsupported option`；
     - `--clipboard=maybe --help` / `--audio=maybe --help` 期望 rc=2 + `invalid --clipboard value 'maybe'` / `invalid --audio value 'maybe'`；
     - `--no-clipboard=true --help` / `--no-audio=true --help` 期望 rc=2 + `unsupported option`。
2. `bare_clipboard_audio_override_rdp_file`（语义=显式 true，证明不是“默认 no-op”）
   - 脚本生成输入 `.rdp`：`full address:s:127.0.0.1:3389`、`username:s:u`、`domain:s:d`、`redirectclipboard:i:0`、`audiomode:i:1`（CRLF ASCII）。
   - 命令：`"${GUI}" 127.0.0.1 3389 d u p --rdp-file "${in}" --clipboard --audio --save-rdp "${out}"`（必须带位置 target，避免无目标对话框阻塞）。
   - 断言 rc=0，`${out}` 含 `redirectclipboard:i:1` 与 `audiomode:i:0`；对照用例不带 CLI 开关应保留 file 的 `redirectclipboard:i:0`、`audiomode:i:1`。
   - 红（当前）：rc=2 `unsupported option --clipboard`。绿（方案 A）：rc=0 且两字段被覆盖为 1/0。
   - 说明：本人已用等价手动命令验证基线（`--rdp-file off.rdp --clipboard=true` 覆盖为 `redirectclipboard:i:1`，无 CLI 保留 `i:0`；见 §1.3），仅裸形式现在红。
3. 现有回归（执行 AI 复跑）：
   - 现有 `gui_cli_no_camera_help`、`gui_cli_no_microphone_help`、`gui_cli_no_audio_help`、`gui_cli_microphone_camera_positive_forms`、`gui_cli_relay_bad_port`；
   - `rtsc_ui_tests` 的 `gui_clipboard_toggle_uses_correct_equals_index`、`gui_camera_microphone_match_long_options_exactly`、`gui_usage_documents_every_parsed_option`、`gui_unknown_long_option_is_rejected`；
   - `rtsc_connection_dialog_tests` 的 `connection_dialog_toggle_options_survive_reentry`、`connection_dialog_usb_spec_survives_reentry`、`connection_dialog_source_seeds_resource_toggles_before_showing`；
   - `rtsc_mstsc_args_tests`（emitter token 契约）。
   - 本人基线实测：`rtsc_ui_tests` 上述 3 个用例 0 failing（1/3、1/11 checks），`rtsc_connection_dialog_tests` `connection_dialog_toggle_options_survive_reentry` 1/16 通过、`connection_dialog_source_seeds_resource_toggles_before_showing` 1/5 通过；`rtsc_gui --help` EXIT=0。

变异可证伪设计（要求 `/W4 /WX` 编译通过；改坏后新用例必须红，恢复后必须绿）：

- M1（删裸匹配）：删除条件中的 `|| std::strcmp(a, "--clipboard") == 0`（或 audio 对称项）→ 重编 `rtsc_gui`（/W4 /WX 无警告）→ `gui_cli_bare_clipboard_audio_positive_forms` 必须红（`unsupported option --clipboard` / EXIT=2），恢复后绿。
- M2（裸值语义反了）：在方案 A 实现分支里把 `bool v = true;` 改回 `bool v = false;`（保持裸匹配）→ 裸 `--clipboard --audio --save-rdp` 会保存 `redirectclipboard:i:0` / `audiomode:i:1`，正例断言 `i:1`/`i:0` 必须红；恢复后绿。注意：如果测试只检查“退出码=0 且无 unsupported”而不读保存字段，M2 会漏杀——所以正例必须读 `.rdp` 字段（本设计已要求）。
- M3（前缀误匹配）：把 `std::strcmp(a, "--clipboard") == 0` 改成 `std::strncmp(a, "--clipboard", 11) == 0` → `--clipboardfoo` 会被误接收并可能按裸形式置 true；负面对照 `--clipboardfoo --help` 期望 EXIT=2 必须红；恢复后绿。
- M4（remember_option 缺失）：删除 clipboard/audio 分支尾部 `remember_option(a);`。说明：现有 `connection_dialog_toggle_options_survive_reentry` 的扫描是“命中 flag 后全局找最近 `remember_option(a);`”，可能被下一分支的 `remember_option(a);` 掩盖而仍绿（**已发现既有源码测试盲点**，见 §6）。若执行 AI 需要覆盖重入，可增补结构约束（例如：clipboard 分支块内、在下一个 `--audio=` 分支之前必须出现 `remember_option(a);`；或在测试用例里做进程级无目标对话框重入验证，但后者依赖 UI/dialog，建议仅结构约束，避免引入 UI 依赖），否则该变异点为 W5 未覆盖。
- M5（usage 改坏）：方案 A 不改 usage；现有 `gui_usage_documents_every_parsed_option` 与 `no_audio_help` 可防止有人顺手把 `[=...]` 改成 `<...>` 弄坏文档。

C0 要求：执行 AI 改 `main.cpp` 后必须走项目 MSVC 环境编译 `rtsc_gui`（`/W4 /WX`，`CMakeLists.txt:1423`），0 error/0 warning；然后跑上述影响范围测试（不跑全量非相关套件）。审计阶段未改产品代码，故无新编译产物；基线测试已列于上。

---

## 5. 同型排查：usage() 所有 `[=...]` 可选值开关

全量扫描结果（`[BASH:Select-String -Path tools/rtsc_gui/main.cpp -Pattern "\[="]`）：`main.cpp` 中仅 4 行含 `[=`：

| # | usage 行 | 开关 | usage 是否承诺裸形式 | 解析分支 | 裸形式实测 | 判定 |
|---|---|---|---|---|---|---|
| 1 | `:249-250` | `--microphone[=true|false] / --no-microphone` | 是 | `:982-1000` 含 `strcmp("--microphone")`，`bool v=true` | `--microphone --help` EXIT=0 | 一致，无缺陷 |
| 2 | `:254-255` | `--camera[=true|false] / --no-camera` | 是 | `:1007-1026` 含 `strcmp("--camera")`，`bool v=true` | `--camera --help` EXIT=0 | 一致，无缺陷 |
| 3 | `:280` | `--clipboard[=true|false] / --no-clipboard` | 是 | `:944-962` 仅 `--clipboard=` / `--no-clipboard` | `--clipboard --help` EXIT=2 `unsupported option --clipboard` | **缺陷（本次目标）** |
| 4 | `:281-282` | `--audio[=true|false] / --no-audio` | 是 | `:963-981` 仅 `--audio=` / `--no-audio` | `--audio --help` EXIT=2 `unsupported option --audio` | **缺陷（本次目标）** |

“文档承诺裸形式但解析拒绝”的项：**仅 #3 `--clipboard`、#4 `--audio`**。mic/camera 已支持裸形式；不存在第 5 个 `[=...]` 项。

### 5.1 相邻观察（不属于 `[=...]` 承诺类，供 B/父代理交叉确认，不建议混入本次最小修复）

- `--usb-spec=<spec>` / `--no-usb`（usage `:274-276`，未写 `[=...]`）：解析 `:929-935` 条件包含 `strcmp(a, "--usb-spec") == 0`，随后 `usb_spec_arg = a + 11;`。`"--usb-spec"` 长度为 10（索引 0..9，`a[10]=='\0'`），`a + 11` 跳过 NUL 读取越界/相邻 argv 字节——静态阅读即可确认 UB 风险（`[READ:tools/rtsc_gui/main.cpp:929-935]`）。进程实测 `--usb-spec --save-rdp ...` 返回 EXIT=0 并保存（未观测崩溃/取值内容，UNVERIFIED/W5）。该开关 usage 未承诺裸形式，故不是“文档承诺裸形式却被拒”类缺陷；但属于同文件同型 `=` 开关的相邻安全问题，建议记录并另行评估（本审计不扩大范围，不修改代码）。
- `--drives=<spec>`（usage `:272-273`，无 `[=...]`）：解析 `:913-915` 用 `a[8] == '=' ? a + 9 : ""`，裸 `--drives` 安全得空串，实测 `--drives --save-rdp` EXIT=0；属容错接受，不违反文档承诺（文档只写 `=<spec>`，未承诺裸形式；无破坏性）。
- 其余 `=` 形态开关：`--bitmap-cache-dir=<dir>`、`--relay=host:port`、`--ui-debug-port=N`、`--gateway=host:port`、`--gateway-trust=<64-hex>`、`--bpp=N`、`--shell <cmd>`、`--frames N`、`--seconds N` 等均无 `[=...]` 可选值记号；`--drives`/`--usb-spec` 的裸形式属 `=<spec>` 额外容错而非文档承诺，不在 C9 “文档承诺裸形式但解析拒绝”清单内。

---

## 6. 反思与偏差记录（第 3/9 条）

- 检查项（逐项核对）：usage 措辞（READ 行号齐全）；解析分支（4 个开关逐行 READ）；本人进程级红证（裸/带值/`--no-*`/非法值/前缀/last-wins/`.rdp` 覆盖，均自己运行 exe）；判定三问（承诺/语义/锚点）；至少 2 方案（A 推荐、B 备选，含精确改动点/契约/副作用/下游）；红绿用例+变异设计+宿主可用性（CMake 脚本、exe、test 套件实测）；`[=...]` 全量同型扫描；未改产品/测试代码（`git status` 未出现本次新增的产品/测试修改；仅写本审计文档与 `.tmp` 探测文件）。
- 偏差/纠正：
  1. 初次 `RTSC_TEST_FILTER` 用 `|` 连接多用例导致“matched no test case”（框架按子串只匹配单次），已改为逐用例过滤重跑并拿到通过证据；这是测试命令用法问题，不是产品缺陷，已在 §4 记录可用过滤用法。
  2. 初次用 `--rdp-file off.rdp` 且不给位置 target 运行导致无目标对话框阻塞并超时（两次），已清理 `rtsc_gui` 进程；纠正为带 `127.0.0.1 3389 d u p` 目标并成功取证；在 §1.3/§4 写入“测试必须带 target”的防陷阱提醒。
  3. `--usb-spec` 裸形式 OOB 是审计中发现的额外相邻风险，按“涂宽范围禁令”不并入本次主缺陷修复，只在 §5.1 记录并标明 static reading / runtime UNVERIFIED。
  4. 现有 `connection_dialog_toggle_options_survive_reentry` 对“分支内漏 `remember_option(a)`”是弱约束（全局扫描下一分支可顶替）；记录为变异盲点 M4，不夸大其覆盖能力。
- 教训：源码级/进程级锚点测试（如 `test_ui.cpp:4481` 锁定 usage 字面量、`gui_cli_check.cmake` 锁定 help 文本）会直接决定方案选择；修复前必须先读测试锚点再判断“改文档还是改解析”。同时，必须实际读 `.rdp` 输出字段才能证明“裸形式语义=true”，仅检查 EXIT=0 无法区分裸形式被忽略（若未来误写成 no-op 默认 true 时在无 `.rdp` 场景还会假绿——所以正例要配 `.rdp` 关闭值覆盖与字段读取）。
- 未验证（W5）：
  - 未重新编译修复后的 `rtsc_gui`（本角色禁止改代码）；绿证由后续执行 AI 提供，本人只提供红证与基线。
  - `--usb-spec` 裸形式越界读取的实际崩溃/取值未做运行时可观测验证（仅静态阅读）。
  - 无目标连接对话框重入场景下裸 `--clipboard`/`--audio` 的端到端回放未做 UI/调试端口实测（只做了解析器逻辑与源码路径分析；建议执行 AI 用结构约束或既有 dialog 测试扩展，或标 W5）。
  - 未验证 CDP/对话流程对 `remember_option` replay 的运行时影响；仅依据 `[READ:main.cpp:1470-1495]` 与现有源码测试。
- 证据索引：
  - `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:218-297,249-257,280-282,763-775,909-981,982-1026,1245-1248,1445-1455,1470-1495,1757-1768]`
  - `[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.cpp:200-240,182-198,273-277,303-318]`
  - `[READ:F:\rtsc\tests\test_ui.cpp:4306-4326,4328-4347,4461-4481]`
  - `[READ:F:\rtsc\tests\test_connection_dialog.cpp:1814-1857,1191-1255]`
  - `[READ:F:\rtsc\tests\gui_cli_check.cmake:46-90,92-165]`、`[READ:F:\rtsc\CMakeLists.txt:1315-1326,1423]`
  - `[READ:F:\rtsc\docs\spec\feature-inventory.md:152,154,311]`
  - `[BASH]` 进程实测输出（§1.3）、临时红证 CMake 输出（§4）、基线测试过滤输出（§4）。
