# Batch1060 审计 A（自顶向下）：连接对话框关闭麦克风/摄像头导致连接失败 + RTSC_RELAY 错误文案

角色：审计 AI A（只做审计与方案，未改任何产品代码/测试文件）。
日期：2026-12-16。范围：`tools/rtsc_gui/mstsc_args.cpp`、`tools/rtsc_gui/main.cpp`、`tools/rtsc_gui/connect_dialog_model.cpp`、`tools/rtsc_gui/connect_dialog_win32.cpp`、`tests/test_mstsc_args.cpp`、`tests/test_connection_dialog.cpp`、`tests/test_ui.cpp`、`CMakeLists.txt`。
证据口径：`[READ:路径:行]` / `[BASH:命令:输出]`；未实测项显式标 W5（UNVERIFIED）。
对照审计 B 会话 ID：`ses_d815444a3ffeNs7DdJw3y3Czw2`。

## 0. 阶段清单
- [x] 独立复核缺陷1（`--no-microphone` / `--no-camera` 生成 vs 拒绝），并追踪完整对话路径
- [x] 独立复核缺陷2（`RTSC_RELAY` 文案 vs 实际 env 读取），核对 `--relay` 真正执行路径
- [x] 复核中发现的同链路补充缺陷：对话框 `initial.microphone/camera` 未 seeding（导致“取消勾选=关”的真实 GUI 路径不能把已开启的资源关掉；默认未 initial 时勾选再取消得到 0=unset 而非 2=off）
- [x] 每个缺陷 ≥2 个可行方案（精确改动点/契约/副作用/下游影响/三态一致性）
- [x] 可执行红证 + 变异可证伪设计（含测试宿主确认）
- [x] C7/C9 同型排查：`mstsc_args.cpp` 全部 `args.push_back` 对照 `main.cpp` 解析
- [x] 推荐方案与论证
- [ ] 与审计 B 交叉质证/撮合（W11，待回执）
- 待办：与 B 达成一致后向 parent 回报盖章方案；执行 AI 落码后双审复验。

## 1. 事实独立复核

### 1.1 缺陷1：`--no-microphone` / `--no-camera` 生成但 main 拒绝

生成端（纯层）：
- `[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.cpp:231-235]`：`req.microphone == 1` → `"--microphone=true"`；`== 2` → `"--no-microphone"`。
- `[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.cpp:236-240]`：`req.camera == 1` → `"--camera=true"`；`== 2` → `"--no-camera"`。
- 对比音频（被支持）：`[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.cpp:226-230]` 生成 `"--audio=true"` / `"--no-audio"`。
- 测试断言生成端确实发 `--no-*`：`[READ:F:\rtsc\tests\test_mstsc_args.cpp:532-564]`（`mstsc_connection_request_carries_microphone_and_camera` 断言 `--no-camera`、`--no-microphone`）。

解析端（main）：
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:980-996]`：只匹配 `--microphone=` / 裸 `--microphone`，`with_value = a[12] == '='`，无 `--no-microphone`。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1002-1018]`：只匹配 `--camera=` / 裸 `--camera`，无 `--no-camera`。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:961-979]`：`--audio=` / `--no-audio` 成对匹配（可复用风格）。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1237-1240]`：未知 `--` 开头的参数打印 `rtsc_gui: unsupported option %s` 并 `return 2`。
- `[READ:F:\rtsc\tools\rtsc_gui\main.cpp:249-255]`：`usage()` 只写 `--microphone[=true|false]` / `--camera[=true|false]`，未写 `--no-microphone`/`--no-camera`；而 `--audio` 文档 `[READ:main.cpp:278-280]` 明确写 `/ --no-audio`，`--clipboard` 写 `/ --no-clipboard`。口径不一致。

可执行红证（当前构建 `F:\rtsc\build\ui-main\rtsc_gui.exe`，时间 2026/12/16 16:15:12 晚于源码 main.cpp 16:14:59）：
- `[BASH:& F:\rtsc\build\ui-main\rtsc_gui.exe --no-camera; "EXIT=$LASTEXITCODE"]` → 输出 `rtsc_gui: unsupported option --no-camera`，`EXIT=2`。
- `[BASH:& F:\rtsc\build\ui-main\rtsc_gui.exe --no-microphone; "EXIT=$LASTEXITCODE"]` → `rtsc_gui: unsupported option --no-microphone`，`EXIT=2`。
- 对照正向形式被接受：`[BASH:rtsc_gui.exe badhost.invalid 3389 "" u p --microphone=false --frames 1]` → `EXIT=1`，输出 `rtsc_gui: connecting to badhost.invalid:3389 ... connection failed: getaddrinfo failed for badhost.invalid`（不是 unsupported option）。
- 对照正向形式被接受：`[BASH:rtsc_gui.exe badhost.invalid 3389 x u p --camera=false --frames 1]` → 同上 `EXIT=1`，无 unsupported option。
- 对照 opt-out 被接受：`[BASH:& rtsc_gui.exe --no-audio --help; "EXIT=$LASTEXITCODE"]` → 打印 usage，`EXIT=0`（证明 main 已 accept --no-audio 并继续到 --help）。
- 组合红证：`[BASH:& rtsc_gui.exe --no-camera --help; "EXIT=$LASTEXITCODE"]` → `unsupported option --no-camera`，`EXIT=2`；`--microphone=false --no-camera --help` 同样 `unsupported option --no-camera` EXIT=2（`[BASH]` 实测）。

调用链（谁会把生成结果重新喂给 main）：
- 无目标路径：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1447-1485]` 对话框返回 `chosen` → `ConnectionRequestToArgs(chosen)`（1460-1461）→ 与 `recognised_options` 拼接 → 递归 `main(argc2, argv2)`（1485）。只要 `chosen.microphone==2` 或 `camera==2`，第二次 main 解析 `--no-*` 即 EXIT=2。
- 凭证修复路径：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1566-1633]` 对话框返回 `filled`，不重入 main；`dialog_microphone/dialog_camera` 记录（1602-1603），`ApplyDialogToggle(filled.microphone, microphone_switch)`（1630-1633）直接改开关。

**复核中发现的关联事实（必须如实记录，影响缺陷1的真实可达性）**：
- 两个对话框调用点只 seeding `initial.clipboard/audio/printers`：`[READ:main.cpp:1436-1446]`、`[READ:main.cpp:1551-1565]`，**没有 `initial.microphone` / `initial.camera`**。
- 对话框控件收集：`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:1208-1217]` 未勾选时若 `initial_microphone_ != 0` 才写入 `"0"`（→ code 2），否则写 `""`（→ code 0）。`initial_microphone_` 来源 `[READ:connect_dialog_win32.cpp:206-207]`，而 main 从未给 initial 设置 mic/camera，故真实 Win32 复选框路径下“取消勾选”得到 code 0（unset），不是 code 2；`ConnectionRequestToArgs` 的 code 2 分支由单测/模型/调试层触发（`connect_dialog_model.cpp:416-423` `SetField("microphone","0")` → 2；但 `RequestConnect()` 先 `CollectFromControls()`，见 `[READ:connect_dialog_win32.cpp:1235-1237]`，会在真实窗口把调试写入的 0 覆盖回 unset，除非 initial 非 0）。
- 因此缺陷1在契约层是真缺陷（生成端发出、依赖它的测试存在、任何 code 2 输入都失败），且一旦把 seeding 按 `clipboard/audio` 同样方式补齐（推荐同批补齐，详见 §4.3），默认 off 的对话框连接将每次都发 `--no-microphone`/`--no-camera`，届时必然触发拒绝。当前真实复选框默认路径由于缺 seeding 尚未直接踩到，但已开启（CLI/env，未来 .rdp）后无法在对话框关掉。此为缺陷1的 C7 同链路延伸，不建议掩盖。

### 1.2 缺陷2：错误文案引用不存在的 `RTSC_RELAY`

- 文案：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:585-591]` `if (!relay_address.empty()) { ... SplitGatewayAddress ... error = "--relay / RTSC_RELAY must be host:port"; return nullptr; }`；经 `[READ:main.cpp:1926-1942]` 打印 `connection failed: ...` 并 `ReportError`。
- 全仓检索 `RTSC_RELAY`：`[BASH:rg RTSC_RELAY F:\rtsc]` 仅命中 `tools/rtsc_gui/main.cpp:590` 与 `docs/spec/feature-inventory.md:150,312`（后者已登记为缺陷）。
- 实际解析：`[READ:main.cpp:1227-1232]` 只识别 `--relay=`；无 `--relay value` 空格形式。env 回退只有 `RTSC_GATEWAY`：`[READ:main.cpp:1243-1253]`；其 CRLF/NUL 校验在 `[READ:main.cpp:1257-1262]`；`relay_address` 没有对应的 CRLF/NUL 前置校验。
- `--relay` 校验点与用法：`[READ:main.cpp:574-598]`（`SplitGatewayAddress` 在 `[READ:main.cpp:462-504]`，默认 port 443，host-only 合法；`host:99999` 因 port>65535 返回 false 触发文案）；`usage()` 只写 `--relay=host:port`（`[READ:main.cpp:275-276]`），不写 `RTSC_RELAY`。
- 既有文档已登记：`[READ:F:\rtsc\docs\spec\feature-inventory.md:150]`、`[READ:docs/spec/feature-inventory.md:312]`。

可执行红证（对当前构建）：
- `[BASH:& F:\rtsc\build\ui-main\rtsc_gui.exe --relay=host:99999 badhost.invalid 3389 x u p --frames 1; "EXIT=$LASTEXITCODE"]` → 输出：
  ```
  rtsc_gui: relay host:99999 (server-relay byte forwarding)
  connection failed: --relay / RTSC_RELAY must be host:port
  RTSC: connection failed: --relay / RTSC_RELAY must be host:port
  EXIT=1
  ```
- 设 `RTSC_RELAY` 环境变量不生效：`[BASH:$env:RTSC_RELAY="127.0.0.1:1"; & rtsc_gui.exe badhost.invalid 3389 x u p --frames 1; ...]` → 输出无 `relay 127.0.0.1:1 ...` 行，直接 `connection failed: getaddrinfo failed for badhost.invalid`（按钮：`EXIT=1`），证明 env 完全未读取。
- 对照 `RTSC_GATEWAY` 风格：`[READ:main.cpp:1243-1253]` 读取并在 1257-1262 拒绝 CRLF/NUL；`--relay` 无对应回退/校验。

### 1.3 测试宿主与现有基线确认

- `tests/test_cli_args.cpp` 只链接 `tools/rtsc_gui/cli_args.cpp`（`[READ:CMakeLists.txt:578-582]`），只测 `ParseZoom/ParseBpp/ParsePort/ParseTargetPort/ParseDimensionArg/ParseNonNegativeLong/ParseOptionalDim`（`[READ:tests/test_cli_args.cpp:12-18]`）；**无法链接 main.cpp**。
- `tests/test_mstsc_args.cpp` 链接 `tests/test_mstsc_args.cpp + tools/rtsc_gui/mstsc_args.cpp`（`[READ:CMakeLists.txt:557-560]`），测试纯函数（含 `ConnectionRequestToArgs`），也**无法调用 main.cpp 的 argv 解析**。
- `tests/test_connection_dialog.cpp` 链接 `connect_dialog_model.cpp/error_dialog_layout.cpp/mstsc_args.cpp` 并带 `RTSC_SOURCE_DIR`（`[READ:CMakeLists.txt:565-573]`），现有惯例是用 `ReadSource("tools/rtsc_gui/main.cpp")` 做源码契约断言（如 `[READ:tests/test_connection_dialog.cpp:1216-1255,1793-1858]`）。
- `tests/test_ui.cpp` 同样带 `RTSC_SOURCE_DIR`，直接读 `tools/rtsc_gui/main.cpp` 做结构断言（如 `[READ:tests/test_ui.cpp:4328-4347,4349-4368,4461-4498]`）。
- `rtsc_gui` 是 Win32 可执行目标（`[READ:CMakeLists.txt:938-962]`），进程级测试可仿 `tests/host_cli_check.cmake`（`[READ:tests/host_cli_check.cmake:1-163]`）用 `cmake -P` + `$<TARGET_FILE:rtsc_gui>` 注册 CTest；目前 CMake 仅有 `host_cli_*` 进程用例（`[READ:CMakeLists.txt:1302-1309]`），无 `rtsc_gui` 自身 CLI 进程用例。
- 基线：`[BASH:& F:\rtsc\build\ui-main\rtsc_mstsc_args_tests.exe]` → `32 tests, 235 checks, 0 failing tests, 0 failed checks`，EXIT=0。
- 基线（相关但与本批无关）：`[BASH:& rtsc_connection_dialog_tests.exe]` → `109 tests, 900 checks, 1 failing tests, 4 failed checks`，失败项为 `agent_memory_files_stay_valid_utf8`（`tests/test_connection_dialog.cpp:2953 text.back() == '\n'`，工作树 `.opencode/memory.md` 等代理记忆文件尾换行问题，非本缺陷），其余全绿。执行前后需记录以免误判回归。
- `[BASH:& rtsc_ui_tests.exe RTSC_TEST_FILTER=gui_camera_microphone_match_long_options_exactly]` → 1 test/5 checks/0 fail；`gui_usage_documents_every_parsed_option` → 1 test/11 checks/0 fail。

## 2. 缺陷1 可行方案

### 三态语义基线（必须保持）
- `ConnectionRequest` 字段：0 = unset（不发开关，保留既有默认/未来 env/.rdp），1 = on，2 = off（`[READ:mstsc_args.h:112-133]`；`ParseDialogToggle`/`ApplyDialogToggle` 在 `mstsc_args.cpp:194-198,273-277`）。
- 当前 microphone/camera 无 env、无 `.rdp` 解析（`[BASH:rg 'microphone|camera|audiocapturemode|videocapturemode' src\config include\rtsc\config]` 无命中）；默认值 `false`（`[READ:main.cpp:765-773]`），CLI 正向默认开由显式 `--microphone/--camera` 决定。
- off 必须显式压过将来任何默认来源：解析器必须把 `--no-*` 落成 `switch=false` 且 `have_*_switch=true`（与 `--audio` 的 `[READ:main.cpp:961-979]` 一致）；同一命令行后者覆盖前者（顺序语义在解析循环自然成立）。

### 方案 1A（推荐）：在 main.cpp 解析器补齐 `--no-microphone` / `--no-camera`（与 `--no-audio` 同风格）+ 更新 usage
精确改动点：
1. `tools/rtsc_gui/main.cpp:980-996`（microphone 分支）改为同时匹配三种形式（必须保留既有测试锚串 `std::strncmp(a, "--microphone=", 13) == 0 ||` 与 `std::strcmp(a, "--microphone") == 0`，见 `[READ:tests/test_ui.cpp:4342-4344]`）：
   - 条件追加 `|| (std::strcmp(a, "--no-microphone") == 0)`；
   - 取值逻辑：若 `std::strcmp(a, "--no-microphone") == 0` 则 `v = false`；否则 `with_value = a[12] == '='`，有值走 `ParseToggleValue(a + 13, v)`（非法值仍 `printf("rtsc_gui: invalid --microphone value ...")` 并 `return 2`）；裸 `--microphone` 保持 `v = true`；
   - 仍然 `microphone_switch = v; have_microphone_switch = true; remember_option(a); continue;`（`remember_option(a)` 保存完整 token，保证对话框重入回放，测试锚 `[READ:tests/test_connection_dialog.cpp:1814-1858]` 与 `[READ:tests/test_ui.cpp:4328-4347]` 不破）。
2. `tools/rtsc_gui/main.cpp:1002-1018`（camera 分支）同构：追加 `--no-camera` → `v = false`，保留 `--camera=`/裸 `--camera` 及既有精确串锚（`[READ:tests/test_ui.cpp:4339-4341]`），同样 `remember_option(a)`。
3. `tools/rtsc_gui/main.cpp:249-255` `usage()`：在 microphone/camera 两条文案补 `/ --no-microphone`、`/ --no-camera`（参照 `[READ:main.cpp:278-280]` 音频写法），避免帮助再次暗示“只能 =true/false”。
行为契约：
- `--no-camera`/`--no-microphone` 被接受，不再走 `[READ:main.cpp:1237-1240]` 的未知 `--` 拒绝分支；退出码不再为 2（配 `--help` 为 0，配真实目标为连接路径 0/1 而非解析拒绝）。
- `--camera --no-camera` → `camera_switch=false`；`--no-camera --camera` → `true`；`--camera=false` 保持 false；`--camera=maybe` 保持 EXIT=2 报 invalid value；`--no-camera=true` 仍是未知 `--` 拒绝（EXIT=2，避免夹带值歧义，与 `--no-audio` 无 `=value` 一致）。
- 非 `_WIN32` 构建同样受益（解析逻辑平台无关）。
副作用/下游影响：
- `recognised_options` 现在可保存 `--no-camera`/`--no-microphone` 整串，无目标对话框重入回放可保真（修复前若真发出则在第二轮 EXIT=2）。
- `have_microphone_switch`/`have_camera_switch` 目前无读取点（`[BASH:rg have_microphone_switch|have_camera_switch tools/rtsc_gui/main.cpp]` 仅赋值），设置它们无损；将来若增加 env/.rdp 默认来源，不会出现 off 被 env/rdp 盖过（用这两个 have 标志优先）。不改变任何现有测试期望。
- 不改生成端 token，`test_mstsc_args.cpp:532-564` 现有断言全绿。
- 风险：仅多两个字符串分支；无安全面变化（off 是收紧共享）。

### 方案 1B：改生成端为 `--microphone=false` / `--camera=false`
精确改动点：`tools/rtsc_gui/mstsc_args.cpp:234` 改 `"--no-microphone"` → `"--microphone=false"`；`:239` 改 `"--no-camera"` → `"--camera=false"`。解析器已支持（`[READ:main.cpp:980-996,1002-1018]`）。
行为契约：对话框 code 2 生成 `=false`，被 main 接受并落为 `switch=false`；三态语义等价。
副作用/下游：
- **破坏既有测试**：`[READ:tests/test_mstsc_args.cpp:544]` 断言 `--no-camera`，`[READ:tests/test_mstsc_args.cpp:562]` 断言 `--no-microphone`，必须改测试；不符合“不破坏既有测试”。
- 命令行用户失去 `--no-microphone`/`--no-camera` 形态，与 `--no-audio`/`--no-clipboard`/`--no-drives`/`--no-usb` 等 opt-out 习惯不一致；usage 也仍缺说明。
- 改动更小（2 行）但不解决 CLI 一致性，且测试契约变更需额外论证。

### 方案 1C：仅在主解析器把对话框生成 token 重写/归一化
精确改动点：`tools/rtsc_gui/main.cpp:980-1018` 增加 `--no-*` 分支等价于 1A（无差异），或在 `ConnectionRequestToArgs` 后、递归 main 前映射（`main.cpp:1460-1462` 处把 `--no-camera` 替换为 `--camera=false`，仅无目标路径，凭证修复路径不经过 args 映射）。缺点：凭证修复路径不走该重入，行为分叉；不覆盖用户直接命令行 `--no-camera`；不推荐（仅作对照）。

### 方案 1D（推荐与1A同批补充）：补齐对话框 seeding，使“关”在真实 GUI 可表达且可回显
这只是让缺陷1的真实用户入口闭环，不替代 1A：
- `[READ:main.cpp:1443-1446]` 与 `[READ:main.cpp:1561-1565]` 增加：
  `initial.microphone = rtsc::gui::ApplyDialogToggle(0, microphone_switch) ? 1 : 2;`
  `initial.camera = rtsc::gui::ApplyDialogToggle(0, camera_switch) ? 1 : 2;`
  （与 clipboard/audio 同规则；由于 mic/camera 无 env/.rdp 默认来源，等价于 `microphone_switch ? 1 : 2`）。
- `[READ:connect_dialog_win32.cpp:1006-1029]` 已有 `if (initial_microphone_ == 1) SetChecked(microphone_, true);`，seed 后能正确显示当前开/关；未勾选且 `initial_* != 0` 时 `CollectFromControls` `[READ:connect_dialog_win32.cpp:1208-1217]` 写 `"0"` → code 2 → `ConnectionRequestToArgs` 发 `--no-microphone`/`--no-camera` → 依赖 1A 才能重入成功。
- 注意：补齐后无目标对话框默认（microphone_switch=false）会 seed 2，未勾选就发 `--no-microphone`/`--no-camera`，因此 **1A 必须先落码**，否则默认对话框连接反而全部 EXIT=2；测试必须覆盖“seed=2 的对话框 → args 含 --no-* → main 接受”。
- 既有 seed 结构测试 `[READ:tests/test_connection_dialog.cpp:1180-1214]` 只断言 clipboard/audio/printers 两次出现与 printers 规则；新增 mic/camera seed 不破既有断言，但建议新增结构断言（见 §2.红证）。
- 若本批严控“仅修复两个确定缺陷”，1D 可列为同批必要连带修复或单独子项，需双审定案；不补齐则真实 GUI 仍无法把已开启的麦克风/摄像头通过取消勾选关闭（尽管不再报 unsupported option）。

## 3. 缺陷2 可行方案

### 方案 2A（推荐，最小改动）：纠正错误文案，去掉不存在的 `RTSC_RELAY`
精确改动点：`tools/rtsc_gui/main.cpp:590` 改为 `error = "--relay must be host:port";`（与 `usage()` `[READ:main.cpp:275-276]` 和 `--gateway` 实际存在 RTSC_GATEWAY 的文案 `[READ:main.cpp:520]` 区分：gateway 保留 `RTSC_GATEWAY`，relay 不写不存在的 env）。
行为契约：
- 非法 `--relay`（如 `host:99999`、`[::1]:0` 等经 `SplitGatewayAddress` 判 false）输出不再引用 `RTSC_RELAY`，提示与 `usage()` 一致；退出码仍 1（连接失败路径 `[READ:main.cpp:1934-1942]`）。
- `RTSC_RELAY` 环境变量行为不变（仍被忽略，因为该变量从未是契约）。
副作用/下游：
- 单字符串改动，无逻辑风险；`tests/` 中无任何断言旧文案（`[BASH:Select-String -Path tests -Pattern 'RTSC_RELAY']` 无命中），无既有测试破坏。
- `docs/spec/feature-inventory.md:150,312` 描述仍可用（缺陷记录）；如要更新可标注已修，非本审计范围。
- 未覆盖：如果产品希望支持 env 配置中继，则 2A 只是止血；见 2B。

### 方案 2B：实现 `RTSC_RELAY` 环境变量回退（与 `RTSC_GATEWAY` 对齐），保留文案
精确改动点：
1. `tools/rtsc_gui/main.cpp:1243-1253` 之后（或紧邻）增加与 gateway 同风格回退：仅在 `relay_address.empty()` 时 `_dupenv_s(&env_relay, &env_len, "RTSC_RELAY")` 读取并赋值 `relay_address`，`std::free`。
2. `tools/rtsc_gui/main.cpp:1257-1262` 处同步对 `relay_address` 做 CRLF/NUL 前置拒绝（题：当前 relay 无此校验；加入 err 文案 `--relay / RTSC_RELAY contains CRLF or NUL`）。
3. `usage()` `[READ:main.cpp:275-276]` 补 `(or RTSC_RELAY)`。
4. 可选：若同时设 `--gateway`/`RTSC_GATEWAY` 与 relay，`CreateSessionTransport` 优先 relay（`[READ:main.cpp:585-599]`），保持既有优先级并在注释中写清。
行为契约：
- CLI `--relay=` 优先于 env；env 值为空/未设不启用；非法值走 `CreateSessionTransport` 的相同 host:port 校验并报原句（现已真实可实现）。
- 三态/env 优先级：CLI > env；与 `RTSC_GATEWAY`/`RTSC_REDIRECT_*` 一致。
副作用/下游：
- 新功能面（env 读取 + 校验 + 文档），需要新增进程级测试（见红证）；不改默认直连。
- 与 `--gateway` 同时配置时 relay 胜出是既有实现，需文档说明，避免用户误以为互斥。
- 实际上比 2A 大；是否属于本批“错误文案”缺陷修复取决于产品意图（见 §6 与 B 磋商点）。

### 方案 2C：提取共享的 env 读取辅助（gateway/relay 共用）并实现 env
精确改动点：在 main.cpp 匿名/静态辅助函数 `ReadEnvString(const char* name)` 放于 `[READ:main.cpp:459-504]` 附近，替换 `[READ:main.cpp:1243-1253]` 的 gateway 手写块，并用它读取 `RTSC_RELAY`（若选 2B）。行为等价 2B，改动稍多，减少重复；但增加对已工作 gateway 路径的触碰面，收益有限，不推荐优先于 2A/2B。

## 4. 红证与变异可证伪设计

### 4.1 通用测试设施建议
- 纯层测试放 `tests/test_mstsc_args.cpp`（可链接 `mstsc_args.cpp`），覆盖生成端 token（既有用例即可；如需加强见下）。
- main parser 行为不可直接被单测链接（`main.cpp` 仅编入 `rtsc_gui` 可执行，见 `[READ:CMakeLists.txt:939-952]`）；建议新增进程级 CTest：新建 `tests/gui_cli_check.cmake`（仿 `[READ:tests/host_cli_check.cmake]`，参数 `-DGUI=<target>` 或复用 `-DHOST`）并在 `CMakeLists.txt` `[READ:CMakeLists.txt:1302-1309]` 附近 `if(WIN32)` 注册 `add_test(NAME gui_cli_xxx COMMAND ${CMAKE_COMMAND} -DHOST=$<TARGET_FILE:rtsc_gui> -DCASE=... -P ...)`。进程用例使用 `--help` 或在无效主机 `badhost.invalid` 上跑到连接失败，避免真实窗口/网络依赖；必要时 `cmake -E env RTSC_RELAY=...` 测试 env。
- 备用源码契约断言放 `tests/test_connection_dialog.cpp` 或 `tests/test_ui.cpp`（它们已有 `ReadSource("tools/rtsc_gui/main.cpp")` 惯例），但**红证主判据用进程级行为**，源码断言只锁 token/值语义补充。

### 4.2 缺陷1 红证用例
用例名（建议）：
- `gui_cli_no_camera_is_accepted_and_help_exits_zero`（新 `gui_cli_check.cmake` CASE=`no_camera_help`）
  - 复现命令：`cmake -DHOST=F:/rtsc/build/ui-main/rtsc_gui.exe -DCASE=no_camera_help -P tests/gui_cli_check.cmake`（脚本内 `execute_process(COMMAND "${HOST}" --no-camera --help ...)`）。
  - 红（当前）：`rc=2`，stdout 含 `unsupported option --no-camera` → 脚本必须因 `expect_exit 0` 与 `must_not_have "unsupported option"` 报 FAIL。
  - 绿（修复后）：`rc=0`，stdout 含 `usage: rtsc_gui`，不含 `unsupported option`。
- `gui_cli_no_microphone_is_accepted_and_help_exits_zero`（CASE=`no_microphone_help`）：参数 `--no-microphone --help`；红=EXIT2+`unsupported option --no-microphone`；绿=EXIT0+usage。
- 对照 `gui_cli_no_audio_control`（CASE=`no_audio_help`）：参数 `--no-audio --help` 现状已 EXIT0（防止把整个 opt-out 家族改坏；应先绿，作为正控）。
- 顺序/值语义：
  - 纯层：`tests/test_mstsc_args.cpp` 新增/扩展用例 `mstsc_connection_request_off_tokens_are_parser_compatible`：对 `req.microphone=2`/`camera=2` 断言发射的 token 集合与 main 接受的形式集合一致（即每条以 `--no-` 开头的 emitted token 必须在允许列表；或直接断言 `--microphone=false` 也可接受——总结为“emitter 生成的每个开关 ∈ 解析器支持集合”）。**注意**：该纯测不能直接调用 main parser，需配合进程用例；若引入共享白名单常量/纯 helper 可做成真行为测试（见下“可选重构”）。
  - 源码契约（`tests/test_connection_dialog.cpp` 新增 `connection_dialog_emitted_switches_are_parsed_by_main`）：`ReadSource("tools/rtsc_gui/main.cpp")`，逐一断言包含解析分支串：`std::strcmp(a, "--no-camera") == 0`、`std::strcmp(a, "--no-microphone") == 0`，且这些分支块内出现 `v = false`（可用 block 片段断言）；红证在未改 main.cpp 前直接跑会 FAIL（缺失串）。变异：把 `--no-camera` 分支的 `v = false` 改成 `v = true` → 源码断言红 → 证明值语义被锁。
  - 三态/顺序行为（若执行允许，用本地回环哑服务器或 future test server）：`--camera --no-camera` 与 `--no-camera --camera` 在会话日志 `static channels` 行有/无 `drdynvc` 差异；当前无轻量 server 固定装置则标 UNVERIFIED（W5），以纯层 `ApplyDialogToggle`/源码断言覆盖顺序赋值。
- 方案 1D seeding 红证（若纳入同批）：
  - 源码契约 `connection_dialog_seeds_microphone_and_camera_toggles`：断言 `main.cpp` 出现两处（no-target 与 credential-repair）`initial.microphone = rtsc::gui::ApplyDialogToggle(` 与 `initial.camera = rtsc::gui::ApplyDialogToggle(`（两处计数=2，仿 `[READ:tests/test_connection_dialog.cpp:1204-1213]` 计数方式）；红证：现状两处计数 0 → FAIL。
  - 行为组合红证：进程 `rtsc_gui --no-camera --help` + 源码 seed 断言；以及解析端进程用例覆盖 seed 生成的 `--no-camera`/`--no-microphone`（与上面同一进程用例）。
- 变异设计汇总（缺陷1）：
  - M1A-1（删除分支）：删掉 main.cpp `--no-camera` 分支条件 → 重建 → `gui_cli_no_camera_is_accepted_and_help_exits_zero` 红（EXIT2 unsupported option）；恢复 → 绿。
  - M1A-2（改错比较串）：把 `std::strcmp(a, "--no-camera")` 改 `--no-cam` → 同用例红；恢复绿。
  - M1A-3（值语义取反）：`--no-camera` 分支 `v = false` 改 `v = true` → 进程 help 用例仍绿（假测试缺口），由源码契约 `v = false` 断言转红（或引入纯 helper 后行为测转红）；恢复绿。**注意**：此变异暴露仅靠 help 进程用例无法验证 off 生效，必须在方案中保留值语义断言或增加可观测路径；若双审认为源码断言不足，需评估把 tri-state 解析小函数抽到 `mstsc_args.{h,cpp}`（但会触碰结构性测试锚串 `[READ:tests/test_ui.cpp:4339-4344]` 与 `[READ:tests/test_connection_dialog.cpp:1824-1857]`，属更大改动，暂不推荐）。
  - M1A-4（记住选项缺失）：删除 microphone/camera 分支 `remember_option(a)` 或在 `--no-camera` 子分支不保存 → 无目标对话框回放测试（若补 `--no-camera` replay 用例）与现有 `connection_dialog_toggle_options_survive_reentry` 扫描可能仍绿（因为扫描只找 `"--microphone"` 字符串后的下一个 `remember_option(a)`），需新增断言 `--no-camera` 分支含 `remember_option(a)`；否则变异漏检，建议源码断言覆盖。
  - M1B（若选1B）：把 mstsc_args.cpp:239 改回 `--no-camera` 或 typo → `test_mstsc_args.cpp:544` 红；改回绿。

### 4.3 缺陷2 红证用例
- 若采用方案 2A：
  - 用例名 `gui_cli_relay_bad_port_error_names_only_relay`（`gui_cli_check.cmake` CASE=`relay_bad_port`）：参数 `--relay=host:99999 badhost.invalid 3389 x u p --frames 1`（注意 `--frames 1` 不阻塞；实测该命令快速返回 EXIT=1，需在脚本设置 TIMEOUT 如 20s；为防弹窗可继续沿用现状，实测有 `RTSC: connection failed` stdout 与 EXIT=1）。
  - 红（现状）：stdout 含 `RTSC_RELAY` 且期望 `--relay must be host:port` 不存在（含 `/ RTSC_RELAY`）→ `must_not_have "RTSC_RELAY"` FAIL。
  - 绿（修复后）：`rc=1`，stdout 含 `--relay must be host:port`，不含 `RTSC_RELAY`。
  - 变异设计：把 `main.cpp:590` 恢复为 `--relay / RTSC_RELAY must be host:port` → 用例红；恢复绿。若把文案误改成 `--relay / RTSC_GATEWAY ...` → `must_not_have RTSC_RELAY` 不抓，但应加 `must_have "--relay must be host:port"`（精确串）确保红。
  - env 回归（正控）：CASE=`relay_env_still_ignored_after_wording_fix`（可选）在 `RTSC_RELAY=127.0.0.1:1` 下对 `badhost.invalid ... --frames 1` 断言输出不含 `relay 127.0.0.1:1 (server-relay byte forwarding)` 且含 `getaddrinfo failed for badhost.invalid`；证明 2A 未暗中改变 env 行为（现状实测满足）。
- 若采用方案 2B：
  - 用例名 `gui_cli_relay_env_fallback`（CASE=`relay_env`）：执行 `cmake -E env RTSC_RELAY=127.0.0.1:1 "${HOST}" badhost.invalid 3389 x u p --frames 1`；绿判据：stdout 含 `relay 127.0.0.1:1 (server-relay byte forwarding)`（`[READ:main.cpp:1913-1915]` 打印），且失败原因是对 relay 的 ConnectTcp 连接失败（如 `127.0.0.1` 连接拒绝）而非 `getaddrinfo failed for badhost.invalid`；红（现状）：无 relay 行、输出 `getaddrinfo failed for badhost.invalid` → FAIL。
  - 优先级用例：`--relay=host:99999` + `RTSC_RELAY=127.0.0.1:1` 应走 CLI 值并报 `--relay / RTSC_RELAY must be host:port`（或共存时 CLI 胜出）；变异把 `if (relay_address.empty())` 去掉/反向 → CLI 被 env 覆盖，用例红。
  - CRLF 拒绝用例：`RTSC_RELAY` 含 `\r\n`（cmake 脚本设置 env 较麻烦，可用 `cmd /c set` 或 C++/PowerShell 辅助；若不便则在 C++ 测试宿主外标 W5 UNVERIFIED，或抽 `ReadRelayEnv` 纯辅助测试）。绿判据：EXIT=2 + 拒绝文案；变异删除校验 → 红（若允许进入到连接阶段）。
  - 变异设计：删 `_dupenv_s(..., "RTSC_RELAY", ...)` 读取块 → env 用例红；改读取变量名拼错 → 红；恢复绿。

### 4.4 测试宿主可行性核对（先确认 helper）
- `tests/test_mstsc_args.cpp` 可用 `RTSC_TEST`/`CHECK`/`CHECK_EQ`、已有 `std::find`（`[READ:tests/test_mstsc_args.cpp:3-12]`），直接加入 emitter 三态 token 断言可行。
- 但 main parser 不在该测试二进制链接范围（`[READ:CMakeLists.txt:557-560]`），因此 main 解析接受性测试必须用进程级 `rtsc_gui.exe`（不可在 `test_mstsc_args.cpp` 中 `#include main.cpp`，会重定义 `main`/链接全量 GUI 依赖）。若双审坚持“只改 test_cli_args/test_mstsc_args”，需把三态参数解析纯函数抽取到 `mstsc_args.{h,cpp}` 并让 main 调用——代价是触碰多条现有源码结构测试锚串，推荐不改架构、采用进程级 CTest + 既有源码契约测试文件。

## 5. 推荐方案与论证

### 5.1 缺陷1 推荐：方案 1A（+ 同批 1D）
- 最小改动命中根因：根因是 `ConnectionRequestToArgs` 与 `main` 解析器契约不一致（生成 `--no-*`，解析只认 `--microphone/--camera` 及 `=value`）。在 `main.cpp:980-1018` 复制 `--audio` 已验证模式补两个分支（各约 3-6 行）并更新 usage，即让契约闭合；不改纯层 token、不改测试期望。
- 三态语义正确：`--no-*` → `switch=false` 且 `have_*_switch=true`，显式 off 压过默认/未来 env/.rdp；`=false`、裸开关、非法值处理保持现状；最后出现者生效。
- 不破坏既有测试：`test_mstsc_args.cpp:532-564` 全绿；`test_ui.cpp:4328-4347` 精确串锚保留；`test_connection_dialog.cpp:1814-1858` remember_option 锚保留；`gui_usage_documents_every_parsed_option` 只查特定 token，追加文案不破坏。
- 1D seeding 补齐是让用户“在对话框看到当前开关并把开的关掉”真正生效的必要连带；但必须与 1A 同批落码（否则默认 off seed=2 会发 `--no-*` 触发缺陷1原失败）。若双审决定将 1D 拆出，需明确本批目标仅修契约拒绝、对话框 UI 关闭功能留待下一批，且必须在审计中标注该残留。

### 5.2 缺陷2 推荐：方案 2A
- 根因是“错误文案虚构了一个从未实现的 env 契约”，不是用户显式要求新增 env 功能。2A 一行修复让文案与实际行为一致，与 `usage()`（只提 `--relay=host:port`）一致，零行为变化、零风险、不破测试。
- 2B 虽与 `RTSC_GATEWAY` 风格一致，但引入新配置面/校验/文档/进程测试，属于功能增强而非本缺陷最小修复；若产品确需 env 中继应作为独立需求立项（并在 2A 基础上再评审）。
- 三态语义：不涉及资源开关；env 优先级若未来实现应按 CLI > env（同 `RTSC_GATEWAY`）。

### 5.3 推荐组合与改动清单（供执行 AI）
1. `tools/rtsc_gui/main.cpp:980-996`：补 `--no-microphone` 解析（`v=false`、remember_option(a)）。
2. `tools/rtsc_gui/main.cpp:1002-1018`：补 `--no-camera` 解析（`v=false`、remember_option(a)）。
3. `tools/rtsc_gui/main.cpp:249-255`：usage 补 `/ --no-microphone`、`/ --no-camera`。
4. `tools/rtsc_gui/main.cpp:590`：`error = "--relay must be host:port";`。
5. （建议同批，待与 B 确认）`tools/rtsc_gui/main.cpp:1443-1446,1561-1565`：补 `initial.microphone/camera = rtsc::gui::ApplyDialogToggle(0, microphone_switch/camera_switch) ? 1 : 2;`。
6. 测试：新增 `tests/gui_cli_check.cmake` + `CMakeLists.txt` 注册 `gui_cli_no_camera_help`、`gui_cli_no_microphone_help`、`gui_cli_no_audio_help`（正控）、`gui_cli_relay_bad_port`；在 `tests/test_connection_dialog.cpp` 或 `tests/test_ui.cpp` 增补解析分支存在性契约测试（若采纳 1D 再增补 seed 计数测试）；`tests/test_mstsc_args.cpp` 可补 emitter token 集合契约（若需要）。
7. 影响范围测试：`rtsc_gui` 构建（/W4 /WX 零错）+ `rtsc_mstsc_args_tests`（32/235 基线）+ `rtsc_connection_dialog_tests`（注意其既有无关失败 `agent_memory_files_stay_valid_utf8` 需记录为基线，非本批引入）+ `rtsc_ui_tests` 相关过滤/全量按执行阶段策略 + 新增 `gui_cli_*` CTest + 手工命令红/绿复核。

## 6. C7/C9 同型全量排查：`mstsc_args.cpp` 所有 `args.push_back` ↔ `main.cpp` 解析

逐条对照（生成 point / 解析 point / 是否接受 / 备注）：

| # | 生成 token（mstsc_args.cpp） | main 解析（main.cpp） | 接受? | 备注 |
|---|---|---|---|---|
| 1 | `req.host` / `req.port` / `req.domain` / `req.user` / `req.password`（:203-207） | 位置参数 `args`（:1241 收集；endpoint :1286-1298；domain/user/password :1503-1507） | 是 | 5 个位置槽始终存在，空串占位不漂移（测试 :218-230） |
| 2 | `width` / `height`（仅非 0，:210-213） | 位置 args[5]/args[6]，`ParseDimensionArg` 200..8192（:1649-1674）；对话框校验同范围（connect_dialog_model.cpp:55-64） | 是 | 合法值被接受 |
| 3 | `--bpp` + 值（:214-217） | `--bpp=`/`--bpp` 空格 + `ParseBpp`（:1112-1134） | 是 | 两 token 均在 remembered options 复制（:1122-1123） |
| 4 | `--clipboard=true` / `--no-clipboard`（:221-225） | `--clipboard=`/`--no-clipboard`（:942-960） | 是 | 裸 `--clipboard` 被拒（usage 278 暗示 `[=true|false]`，feature-inventory §8.2 已记，非对话框生成项） |
| 5 | `--audio=true` / `--no-audio`（:226-230） | `--audio=`/`--no-audio`（:961-979） | 是 | 实测 `--no-audio --help` EXIT=0 |
| 6 | `--microphone=true` / `--no-microphone`（:231-235） | `--microphone=`/裸 `--microphone`（:980-996） | **部分：`--no-microphone` 否** | 缺陷1；红证 EXIT=2 |
| 7 | `--camera=true` / `--no-camera`（:236-240） | `--camera=`/裸 `--camera`（:1002-1018） | **部分：`--no-camera` 否** | 缺陷1；红证 EXIT=2 |
| 8 | `--drives=ALL` / `--no-drives`（:244-248） | `--drives=`/`--drives`/`--no-drives`（:911-926） | 是 | `--no-drives` 清空 spec 并 have=true |
| 9 | `--redirect-com` / `--no-redirect-com`（:249-253） | :883-894 | 是 | 成对支持，flags/no_flag 清理正确 |
| 10 | `--redirect-printers` / `--no-redirect-printers`（:254-258） | :895-906 | 是 | 成对支持 |
| 11 | `--usb-spec=<spec>` / `--usb-spec=ALL` / `--no-usb`（:262-268） | `--usb-spec=`/`--usb-spec`（:927-935）/`--no-usb`（:936-941） | 是 | note :931 `usb_spec_arg = a + 11` 对裸 `--usb-spec` 会越界到 `'\0'` 指针（只读空串安全） |
| 12 | `--tls-insecure`（:269） | :1205-1209 | 是 | 与 `--gateway-insecure` 独立 |

结论：**唯一“对话框生成但 main 拒绝”的开关是 `--no-microphone` 和 `--no-camera`**；其余 10 类生成输出均被接受。附带不一致（非本缺陷，供记录）：usage 暗示裸 `--clipboard`/`--audio` 可用但解析器拒绝；`--bpp` 生成两 token；`--no-*` 的 `=value` 形式均不支持（与 `--no-audio` 一致）。

其他同型/关联项（C7 延伸，非“生成但拒绝”，但影响缺陷1真实闭环）：
1. `main.cpp:1443-1446,1561-1565` 未 seeding `initial.microphone/camera`（§1.1）→ 取消勾选真实路径产出 unset 而非 off，且无法回显当前开启状态。
2. 对话框控件 `[READ:connect_dialog_win32.cpp:1208-1217]` 的 `initial_* != 0 ? "0" : ""` 三态逻辑对四类开关复用；seed 补齐后工作正常，不需改控件。
3. `have_microphone_switch`/`have_camera_switch` 目前未被读取（`[BASH:rg]` 仅赋值）→ 对未来 env/.rdp 默认 off 覆盖保护不足，但当前无 env/.rdp 默认源，不构成现网故障；1A 不改变此点。
4. `main.cpp:1257-1262` 仅对 gateway 做 CRLF/NUL 校验，`relay_address` 无同等校验（若选 2B 应补；若选 2A 仅文案不改逻辑，可作为后续安全加固观察项，不在本批范围）。

## 7. 与审计 B 磋商要点（W11）
1. 缺陷2 推荐 2A（改文案）还是 2B（实现 RTSC_RELAY env）？A 证据：usage 只写 `--relay=host:port`（main.cpp:275-276），全仓 RTSC_RELAY 仅文案+feature-inventory 缺陷记录；2A 零风险最小。B 证据：`RTSC_GATEWAY` 有 env 回退（1243-1253）且 `--relay / RTSC_GATEWAY` 风格对称。请 B 给出取舍与是否影响动态配置底线。
2. 缺陷1 是否同批纳入 1D seeding（main.cpp:1443-1446,1561-1565）？若不纳入，需在最终报告明确“对话框 off 生效仍残留”；若纳入，必须 1A 先落且测试覆盖 seed=2 → `--no-*` → main 接受。
3. 缺陷1 值语义（`v=false`）的变异可证伪性：仅进程 `--help` 用例抓不到 `v=false→true` 变异（§4.2 M1A-3 假测试缺口）；请 B 评估是增加源码契约断言（沿用仓库风格）还是接受抽取纯 parse helper 的重构成本/破坏结构测试锚风险。
4. 三态 off 压过 env/.rdp 的论证：当前 mic/camera 无 env/.rdp 默认源（rg 证实），1A 设置 `have_*_switch=true` + `switch=false` 为将来做准备；请 B 核实是否有我漏掉的 `.rdp audiocapturemode/videocapturemode` 或 env 读取点。
5. 同型表是否有遗漏 `args.push_back` 或 main 解析分支（尤其 slash 参数与 `--` 分支）；请 B 从自底向上核对。

## 8. 反思与偏差记录
- 已覆盖任务要求：独立 READ+BASH 复核两缺陷、每缺陷 ≥2 方案、精确改动点/契约/副作用/下游/一致性、红证与变异设计、推荐论证、C7/C9 全量矩阵、测试宿主确认（test_mstsc_args 不能链接 main，需进程级 CTest 或源契约）。偏差/限制：未改任何产品/测试代码（任务禁止）；进程级修复后绿证须执行 AI 落码后由双审实测；`v=false` 变异依赖源码契约或后续观测，已在 §4.2 明示假测试风险；`connection_dialog` 基线存在无关失败 `agent_memory_files_stay_valid_utf8`，需在最终验证时区分。
- 教训：缺陷1 不能只停在“生成 vs 解析”字面——追踪到对话框真实 seeding 后发现真实 GUI 复选框当前产 0 而非 2，若不看会产生“修了 parser 就闭环”的错误结论；同批须决定 seeding 归属。缺陷2 容易误加 env 功能，必须区分“文案错误”与“功能缺失”的需求边界。
- 证据记录：`[READ:mstsc_args.cpp:200-270]`、`[READ:main.cpp:249-255,459-504,574-605,942-1018,1227-1262,1443-1446,1551-1565,1926-1942]`、`[READ:connect_dialog_win32.cpp:206-207,1006-1029,1208-1217,1235-1237]`、`[READ:mstsc_args.h:112-133]`、`[READ:test_mstsc_args.cpp:303-390,532-564]`、`[READ:test_connection_dialog.cpp:1180-1255,1793-1858]`、`[READ:test_ui.cpp:4328-4368,4461-4498]`、`[READ:CMakeLists.txt:557-582,938-962,1302-1309]`、`[READ:docs/spec/feature-inventory.md:150,312]`；`[BASH]` 红证见 §1.1/§1.2 与 §1.3 基线。

## 9. 与审计 B 互审定稿（W11，双方一致后更新）

已阅读 B 独立报告 `docs/spec/batch1060-audit-b.md`，逐点核对后确认如下（A/B 一致）：
1. 缺陷2：定案 **2A**（`main.cpp:590` 改 `error = "--relay must be host:port";`）。B 补充边界已复核：`--relay=:3389` 当前触发原 `RTSC_RELAY` 文案 EXIT=1（A 实测）；`--relay=bad` 为 host-only 被接受；`--relay=` 直连；裸 `--relay` EXIT=2。红证必须同时 `must_have "connection failed: --relay must be host:port"` 与 `must_not_have "RTSC_RELAY"`，防误改 `RTSC_GATEWAY` 仍绿。`--relay` 无 CRLF/NUL 前置校验列为后续安全观察项，非本批。
2. 缺陷1：定案 **1A**（`main.cpp:980-996,1002-1018` 补 `--no-microphone`/`--no-camera`，`v=false`、`have_*_switch=true`、`remember_option(a)`；`usage()` `main.cpp:249-255` 补 `/ --no-microphone`、`/ --no-camera`）。usage 口径核对：`--microphone[=true|false]`/`--camera[=true|false]` 与解析一致（A/B 实测裸形式及 `=false` 均 EXIT=0）；文档/解析矛盾仅在 `--clipboard[=true|false]`/`--audio[=true|false]` 裸形式（均实测 EXIT=2，A 本机复核 `[BASH:rtsc_gui.exe --clipboard --save-rdp ... → unsupported option --clipboard CLIP_EXIT=2；--audio → AUDIO_EXIT=2]`），不阻塞本批，列为 C9 非阻塞跟随项（建议 parser 接受裸 `--clipboard`/`--audio`，保留 `test_ui.cpp:4481` usage 断言）。
3. **同批纳入 1D seeding + 无目标对话框重入优先级最小修**（A 确认采用 B 补充的发现）：
   - seeding：`main.cpp:1443-1446`、`1561-1565` 增补 `initial.microphone = rtsc::gui::ApplyDialogToggle(0, microphone_switch) ? 1 : 2;` 与 `initial.camera = ... camera_switch ...`。必须 1A 先落（否则默认 off seed=2 会发 `--no-*` 触发 EXIT=2）。
   - 重入优先级：B 发现 `main.cpp:1460-1478` 将 `recognised_options` 追加在 `dialog_args` 之后，解析 last-wins，导致 `rtsc_gui --microphone` 无目标对话框取消勾选后仍被 replay 的 `--microphone` 覆盖；clipboard/audio/drives/com/printers/usb 同型。A 复核 `[READ:main.cpp:1460-1478]` 确认。建议最小改法（保持现有 positional/backend 布局不动）：在 `for (const std::string& opt : recognised_options) args2.push_back(opt);` 之后，把 `dialog_args` 的选项后缀再次追加到末尾，使对话框显式选项 last-wins：
     ```cpp
     const size_t dialog_option_start =
         (chosen.width != 0 && chosen.height != 0) ? 7u : 5u;
     for (size_t k = dialog_option_start; k < dialog_args.size(); ++k) {
         args2.push_back(dialog_args[k]);
     }
     ```
     （`ConnectionRequestToArgs` 的位置槽 base=5、width/height 成对出现见 `[READ:mstsc_args.cpp:203-213]`；后缀均为选项 token，重复解析幂等；`--bpp` 值随后缀成对追加；不触碰 backend 的 args2[7] 现有逻辑）。该修法同时让 clipboard/audio/drives/com/printers/usb/tls/bpp 的对话框显式选择压过 replay CLI 开关。若执行发现重复 token 触发任何既有测试问题，可替换为等价“过滤 recognised_options 中已被 dialog 显式设置的选项族”（二选一，行为契约=对话框显式值 last-wins）。
4. 值语义变异锁定：双方同意不抽纯 helper（避免触碰 `test_ui.cpp:4339-4344`、`test_connection_dialog.cpp:1824-1857` 精确串锚），在 `tests/test_connection_dialog.cpp`（或 `tests/test_ui.cpp`）增补 `ReadSource("tools/rtsc_gui/main.cpp")` 源码契约断言：两个 `--no-*` 分支条件存在、分支 block 内 `v = false`、`have_microphone_switch = true`/`have_camera_switch = true`、`remember_option(a)`；配合进程级 `--no-* --help` 用例与变异 M1/M2/M3/M4（`v=false→true` 仅源码契约转红）。
5. mic/camera env/.rdp 默认源：A/B 双向检索确认无命中（`audiocapturemode`/`videocapturemode`/`RTSC_MICROPHONE`/`RTSC_CAMERA`、`rdp_file.h/cpp` 无字段）。
6. 同型矩阵：A/B 独立结果一致，唯一“生成但 main 拒绝”为 `--no-microphone`/`--no-camera`；`--save-rdp` 分支不消费 mic/camera，不触发 `--no-*`。

### 最终盖章方案（A+B 一致，报 parent 派执行 AI）
改动点汇总：
- `tools/rtsc_gui/main.cpp`
  1. `:980-996` 补 `--no-microphone` 解析（`v=false`、`have_microphone_switch=true`、`remember_option(a)`，保留既有精确锚串）。
  2. `:1002-1018` 补 `--no-camera` 解析（同上）。
  3. `:249-255` usage 补 `/ --no-microphone`、`/ --no-camera`。
  4. `:590` 改 `error = "--relay must be host:port";`。
  5. `:1443-1446`、`:1561-1565` 补 `initial.microphone/camera` seeding。
  6. `:1476-1478` 后追加对话框选项后缀（对话框显式值 last-wins）。
- 测试（执行 AI 落码）：
  - 新增 `tests/gui_cli_check.cmake` + `CMakeLists.txt`（host_cli 注册区附近）注册进程级 CTest：`gui_cli_no_camera_help`、`gui_cli_no_microphone_help`、`gui_cli_no_audio_help`（正控）、`gui_cli_microphone_camera_positive_forms`（`--save-rdp` 判解析 + `--camera=maybe` 负控）、`gui_cli_relay_bad_port`（`host:99999` 或 `:3389`，must_have 精确串 `--relay must be host:port` + must_not_have `RTSC_RELAY`）。
  - `tests/test_connection_dialog.cpp`：新增 `--no-*` 解析分支值语义/标志/remember 源码契约；新增 mic/camera seeding 两处计数=2 契约；新增重入后对话框选项 last-wins 结构契约（可断言追加 suffix 循环在 replay 循环之后，或兼容过滤实现——执行 AI 与测试同步）。
  - 既有基线保持：`rtsc_mstsc_args_tests` 32/235 全绿、`rtsc_cli_args_tests` 8/69 全绿、`rtsc_ui_tests` 187/1140 全绿、`rtsc_connection_dialog_tests` 109/900 仅既有无关失败 `agent_memory_files_stay_valid_utf8`（须记录区分）。
  - 变异必做（执行后）：M1 删 `--no-camera` 分支→进程用例红；M2 改错串→红；M3 `v=false`→`true`→源码契约红；M4 删 `remember_option(a)` / 删 seeding 任一处→对应契约红；M5 恢复 `RTSC_RELAY` 文案→relay 进程用例红；全部恢复后绿。
- 影响范围测试（执行 AI）：重建 `rtsc_gui`（/W4 /WX C0 零错零警告）+ 运行受影响套件（`rtsc_mstsc_args_tests`、`rtsc_connection_dialog_tests`、`rtsc_ui_tests` 相关/全量按流程、新增 `gui_cli_*` CTest）+ 手工 exe 红绿复核。
- W5 保留：真实 Win32 对话框点击/取消勾选与无目标重入优先级为代码推导+纯层/源码契约，未跑桌面 UI 自动化（执行后建议双审尽量补实际 GUI 或 debug 路径验证）。
