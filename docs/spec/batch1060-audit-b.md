# Batch1060 审计 B（自底向上）：连接对话框 off 开关被拒 + RTSC_RELAY 错误文案

角色：审计 AI B（只做独立审计与方案，禁止改产品代码/测试文件）。
日期：2026-12-16。工作目录：`F:\rtsc`（C++/MSVC /W4 /WX）。
对照审计 A：`ses_d8155980cffefVxVzJoy9Qlnvf`（其文档正文在互审阶段才阅读；本文结论先由 B 独立 READ+BASH 得出）。
证据口径：`[READ:路径:行]` / `[BASH:命令:输出]`；未实测项显式标 W5。

## 0. 阶段清单

- [x] 独立复核缺陷1（生成端 token vs main 解析分支、真实可执行红证）
- [x] 独立复核缺陷2（文案、全仓 `RTSC_RELAY` 检索、env 实测无效果）
- [x] 从 main.cpp 参数解析循环完整分支结构定位 `--no-microphone`/`--no-camera` 接入口
- [x] 三态语义、env/.rdp 默认源核查（mic/camera 无 env、无 .rdp 字段）
- [x] usage() 文档口径核对（mic/camera 裸形式与 `=false` 实测；clipboard/audio 裸形式矛盾）
- [x] 每个缺陷 2 方案 + 精确改动点 + 红证用例/命令/判据 + 变异可证伪
- [x] C7/C9 同型排查：枚举 `ConnectionRequestToArgs` 全部 `push_back`
- [x] 测试宿主与既有基线实测
- [x] 推荐方案、受影响测试、W5、反思
- [x] 与审计 A 互审（W11，见 §9）

## 1. 独立事实复核（B 自底向上，可执行红证）

### 1.1 缺陷1：off(=2) 生成 `--no-microphone`/`--no-camera`，main 只认正向形式

生成端：
- `[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.cpp:221-240]`：clipboard/audio/microphone/camera 均为三态：`1 -> --xxx=true`，`2 -> --no-xxx`。具体 microphone `:231-235`、camera `:236-240`。
- 已有单测锁定生成端确实发 `--no-camera` / `--no-microphone`：`[READ:F:\rtsc\tests\test_mstsc_args.cpp:532-564]`。

解析端（完整解析循环 `main.cpp:850-1242` 中相关分支）：
- clipboard：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:942-960]` 仅 `--clipboard=` 与 `--no-clipboard`（无裸 `--clipboard`）。
- audio：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:961-979]` 仅 `--audio=` 与 `--no-audio`（无裸 `--audio`）。
- microphone：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:980-996]` 条件 `strncmp(a,"--microphone=",13)==0 || strcmp(a,"--microphone")==0`；`with_value = a[12]=='='`；无值默认 `v=true`；无 `--no-microphone`。
- camera：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1002-1018]` 同构；无 `--no-camera`。
- 未知 `--` 拒绝：`[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1237-1240]` 打印 `rtsc_gui: unsupported option %s` 并 `return 2`。

B 自跑红证（当前构建 `F:\rtsc\build\ui-main\rtsc_gui.exe`，2026/12/16 16:15:12）：
- `[BASH:cmd /c "rtsc_gui.exe 127.0.0.1 3389 dom u p --no-microphone --save-rdp=%TEMP%\auditb.rdp"]`
  → `EXIT=2`，输出 `rtsc_gui: unsupported option --no-microphone`。
- 同命令 `--no-camera` → `EXIT=2`，输出 `rtsc_gui: unsupported option --no-camera`。
- 对照正向/三态被接受（同一 exe，配 `--save-rdp` 避免弹窗/网络）：
  - `--microphone=false` `EXIT=0`；`--camera=false` `EXIT=0`；裸 `--microphone` `EXIT=0`；裸 `--camera` `EXIT=0`；`--microphone=true`/`--camera=true` `EXIT=0`。
  - `--microphone=maybe` → `EXIT=2`，`rtsc_gui: invalid --microphone value 'maybe' (expected true or false)`。
  （BASH 实测输出，见本轮记录；全部 `saved connection file` 0 表示解析通过而非连接。）
- 所谓"连接失败"发生在无 `--save-rdp`/真实目标时：解析循环直接 EXIT=2，不进入连接。

三条真实可传入 code=2 的路径：
1. 无目标对话框重入：`[READ:main.cpp:1447-1485]` 对话框返回 `chosen` → `ConnectionRequestToArgs(chosen)`（`:1460-1461`）→ 追加 `recognised_options`（`:1476-1478`）→ 递归 `main(argc2, argv2)`（`:1485`）。`chosen.microphone/camera==2` 时第二轮 main 遇到 `--no-*` 即 EXIT=2。
2. 凭证修复对话框不走重入，直接 `ApplyDialogToggle(filled.microphone, microphone_switch)`（`[READ:main.cpp:1630-1633]`），不会触发 `--no-*` 解析；但对话框真实产码受 seeding 影响（见 §1.3 补漏）。
3. 模型/调试命令 `SetField("microphone","0")` → code 2（`[READ:tools/rtsc_gui/connect_dialog_model.cpp:416-423]`）；真实窗口 `RequestConnect()` 先 `CollectFromControls()`（`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:1235-1237,1208-1217]`）会被初始值重算覆盖。

### 1.2 缺陷2：错误文案引用不存在的 `RTSC_RELAY`

- 文案点：`[READ:tools/rtsc_gui/main.cpp:585-591]`：`SplitGatewayAddress` 失败后 `error = "--relay / RTSC_RELAY must be host:port";`。
- 全仓检索 B 实测：`[BASH:Select-String -Path tools/rtsc_gui/main.cpp -Pattern RTSC_RELAY]` → 仅 `590: error = "--relay / RTSC_RELAY must be host:port";`；`[READ:docs/spec/feature-inventory.md:150,312]` 亦登记为未实现缺陷。全文件只有 `RTSC_GATEWAY` 的 env 回退：`[READ:main.cpp:1243-1253]`（以及 `RTSC_REDIRECT_*`、调试 env，见 `[BASH:grep RTSC_]` 结果）。
- `--relay` 仅 `--relay=` 形式：`[READ:main.cpp:1227-1232]`；裸 `--relay` 被 `[READ:main.cpp:1237-1240]` 拒；无 CRLF/NUL 前置校验（对比 gateway 在 `:1257-1262`）。
- `usage()` 只写 `--relay=host:port`（`[READ:main.cpp:275-276]`），不提 `RTSC_RELAY`。
- `SplitGatewayAddress` 语义：`[READ:main.cpp:462-504]`，默认 port=443，host-only 合法；port 0/>65535 判失败。

B 自跑红证：
- `[BASH:cmd /c "rtsc_gui.exe 127.0.0.1 3389 dom u p --relay=host:99999"]`
  → `EXIT=1`，输出：
  `rtsc_gui: relay host:99999 (server-relay byte forwarding)`
  `connection failed: --relay / RTSC_RELAY must be host:port`
  `RTSC: connection failed: --relay / RTSC_RELAY must be host:port`
- 对照边界：`--relay=:3389` → 同文案 EXIT=1；`--relay=bad` → 被当 host-only(port 443)，`connection failed: getaddrinfo failed for bad`；`--relay=` → 空串等同未指定，直连目标；裸 `--relay` → `unsupported option --relay` EXIT=2。
- env 实测：`RTSC_RELAY=127.0.0.1:9999` 下执行 `rtsc_gui.exe 127.0.0.1 3389 dom u p`
  → 无 `relay ...` 行，直接 `connection failed: connect to 127.0.0.1:3389 failed`。证明 env 完全未读取。

### 1.3 B 独立发现的补漏（比 A 更进一步）

1. **两个对话框调用点未 seeding microphone/camera**：
   - `[READ:main.cpp:1436-1446]`、`[READ:main.cpp:1551-1565]` 只设 `initial.clipboard/audio/printers`，没有 `initial.microphone/camera`。
   - 控件层：`[READ:connect_dialog_win32.cpp:206-207]` `initial_microphone_/camera_ = initial.*`；初始化勾选只在 `==1` 时 `SetChecked(..., true)`（`:1012-1016`）；`CollectFromControls` `:1208-1217` 未勾选且 `initial_* != 0` 才写 `"0"`（→ code 2），否则写 `""`（→ code 0）。
   - 后果：真实 Win32 复选框未勾选路径产出 code 0（unset），而不是 code 2（off）。从 CLI `--microphone` 开启后，凭证修复对话框显示为未勾选且取消勾选无法关闭它（`ApplyDialogToggle(0, true)` 保持 true）。这是缺陷1真实用户闭环的关联缺陷。
2. **无目标对话框重入的顺序会反压对话框选择**（A 文档未提及）：
   - `[READ:main.cpp:1460-1478]`：`args2 = dialog_args`，随后把原始 `recognised_options` 追加到末尾。解析器是 last-wins。
   - 因此即使补齐 1D seeding，`rtsc_gui --microphone`（无目标）在对话框取消勾选后：dialog_args 含 `--no-microphone`，但 replay 的 `--microphone` 在其后，最终仍为 true。同理不仅 mic/camera，clipboard/audio/drives/com/printers/usb 都受影响（既有潜伏问题）。
   - 建议：1D 若纳入本批，必须同时处理重入顺序（例如：先回放 recognised_options，再追加 dialog_args；或过滤 dialog 已显式设置的 toggle），否则"无目标 + CLI 开启 + 对话框关闭"仍关不掉。更保守则本批只做 1A + 1D seeding/显示修复并明确记录重入顺序残留为后续项。
3. **mic/camera 无任何 env 或 .rdp 默认源**（核实 A 磋商点 4）：
   - `[BASH:Select-String -Path tools/rtsc_gui/*.cpp,tools/rtsc_gui/*.h,src/config/*.cpp,include/rtsc/config/*.h -Pattern 'audiocapturemode|videocapturemode|RTSC_MICROPHONE|RTSC_CAMERA']` → 无命中。
   - `[READ:include/rtsc/config/rdp_file.h:24-141]` 无 microphone/camera 字段（只有 devicestoredirect、audiomode 等）；`[READ:src/config/rdp_file.cpp:97-136]` 仅解析 devicestoredirect/redirectclipboard/audiomode。故 `--no-*` 设 `switch=false && have_*_switch=true` 当前唯一来源为 CLI/对话框，但为未来默认源保留正确三态入口。

### 1.4 usage() 文档口径（任务点 3）

实测当前 exe（`--save-rdp` 判解析是否通过）：
- `--microphone` 裸形式：`EXIT=0`（接受，true）；`--microphone=false`：`EXIT=0`（接受，false）；`--microphone=maybe`：`EXIT=2` 报 invalid value。
- `--camera` 裸形式：`EXIT=0`；`--camera=false`：`EXIT=0`。
- 结论：`--microphone[=true|false]`/`--camera[=true|false]`（`[READ:main.cpp:249-255]`）与解析**一致**（方括号表示可省略 `=true|false`，裸形式=true），无需改文档。
- 但同类文档 `--clipboard[=true|false]`/`--audio[=true|false]`（`[READ:main.cpp:278-280]`）与解析**矛盾**：
  - `[BASH:rtsc_gui.exe ... --clipboard --save-rdp=...]` → `EXIT=2`，`rtsc_gui: unsupported option --clipboard`；
  - `--audio` 裸形式 → `EXIT=2`，`rtsc_gui: unsupported option --audio`；
  - 只有 `--audio=true/false`、`--no-audio`、`--clipboard=true/false`、`--no-clipboard` 被接受（`[READ:main.cpp:942-979]`）。
- 最小修复（二选一）：
  - 方案 U1（推荐，不改文档/不破既有测试）：解析器接受裸 `--clipboard`/`--audio`（默认 true，同 `--microphone`/`--camera` 风格），保留 `remember_option(a)`；注意 `[READ:tests/test_ui.cpp:4481]` 断言 usage 字符串 `--clipboard[=true|false]` 仍存在，不能删。
  - 方案 U2：文档改为 `--clipboard=true|false`、`--audio=true|false`；但必须同步更新 `tests/test_ui.cpp:4481`，且破坏"不改既有测试"约束。
  - 此项属 C9 同型但不属于两确定缺陷的最小修复，建议列为可选跟随项或独立批，不阻塞本批。

## 2. 缺陷1 方案（2 个）与精确改动

### 三态契约基线
- `ConnectionRequest` code：0 unset、1 on、2 off（`[READ:mstsc_args.h:112-133]`；`ApplyDialogToggle` `[READ:mstsc_args.cpp:273-277]`）。
- 现状解析风格：
  - `--no-audio`：`main.cpp:961-979`，条件 `strncmp(a,"--audio=",8)==0 || strcmp(a,"--no-audio")==0`，`with_value = a[7]=='='`，否则 `v=false`；最后 `audio_switch=v; have_audio_switch=true; remember_option(a); continue;`。
  - `--no-drives`：`main.cpp:911-926`：`drive_spec_arg.clear(); have_drive_spec=true; remember_option(a);`（off 压过 env/.rdp，见 `:2195-2210`）。
  - `--no-redirect-printers`：`main.cpp:895-906` 成对清/置 flags，并在 `:1779-1798` 以 `no_redirect_printers_flag` 压过 env 与 .rdp。
  - `--no-usb`：`main.cpp:936-941`：`have_usb_spec=true; usb_spec_arg.clear()`，并在 `:1962-1966` 压过 RTSC_REDIRECT_USB 与 .rdp。
- 因此 `--no-microphone`/`--no-camera` 必须落入：`switch=false` 且 `have_*_switch=true`（已有变量 `main.cpp:768-773`），并 `remember_option(a)` 保持重入整 token。目前 `have_microphone_switch`/`have_camera_switch` 仅赋值未读取（`[BASH:Select-String]` 命中仅赋值行），若未来新增 env/.rdp 默认源，应在 effective 计算处沿用 `have_* ? switch : env/rdp`。

### 方案 1A（推荐）：main 解析分支补 `--no-microphone` / `--no-camera`（与 `--no-audio` 同构）+ usage 补文档
精确改动点（仅 `tools/rtsc_gui/main.cpp`）：
1. `:980-996` microphone 分支：
   - 条件改为同时匹配 `strncmp(a,"--microphone=",13)==0 || strcmp(a,"--microphone")==0 || strcmp(a,"--no-microphone")==0`（保留既有精确锚串供 `test_ui.cpp:4342-4344` 匹配）。
   - 取值：若 `strcmp(a,"--no-microphone")==0` 则 `bool v=false;` 且不走 `with_value`；否则保持 `bool v=true; const bool with_value = a[12]=='=';` 现有逻辑（`--microphone=...` 走 `ParseToggleValue`，非法仍 printf + return 2；裸 `--microphone` 保持 true）。
   - 末尾保持 `microphone_switch = v; have_microphone_switch = true; remember_option(a); continue;`。
   - 注意 `a[12]` 仅在两正向形式下访问，`--no-microphone` 长度为 15 但以 `-` 开头，不会越界；为清晰可仅在非 no 形式计算 `with_value`。
2. `:1002-1018` camera 分支同构：条件追加 `|| strcmp(a,"--no-camera")==0`，对应 `v=false`，保留 `std::strncmp(a,"--camera=",9)==0 ||` 与 `std::strcmp(a,"--camera")==0` 锚串（`test_ui.cpp:4339-4341`），`remember_option(a)` 保留。
3. `usage()` `:249-255` 补 `/ --no-microphone`、`/ --no-camera`（仿 `:278-280` 写法），避免帮助不完整；不删任何现有字符串。
行为契约：
- `--no-camera`/`--no-microphone` 不再走 `:1237-1240` 拒绝，不再 EXIT=2。
- 顺序 last-wins：`--camera --no-camera` → false；`--no-camera --camera` → true；`--camera=false` false；`--camera=maybe` 仍 EXIT=2；`--no-camera=true` 仍是未知 `--` EXIT=2（与 `--no-audio=true` 一致，无 `=value` opt-out 语义）。
- 显式 off 压过 env/.rdp：当前无 mic/camera env/.rdp 源；`have_*_switch=true` 为将来保留入口，符合 `--no-audio` 风格。
- 不误伤 `--microphone=true`/`--camera=true`：原条件与取值逻辑原样保留，实测/单测需回归。
副作用：`recognised_options` 保存整 token，无目标重入能回放；不改生成端 token，`test_mstsc_args.cpp` 全绿；无安全面扩大（off 是收紧共享）。

### 方案 1B（备选，最小改动但破既有测试）：改生成端为 `--microphone=false` / `--camera=false`
精确改动点：`tools/rtsc_gui/mstsc_args.cpp:234` 改 `"--no-microphone"` → `"--microphone=false"`；`:239` 改 `"--no-camera"` → `"--camera=false"`。
- 解析端已支持（`main.cpp:980-996,1002-1018`）。
- 但破坏 `[READ:tests/test_mstsc_args.cpp:544,562]` 既有断言，还必须改既有测试；且命令行仍无法使用 `--no-*` 形态，与 `--no-audio`/`--no-clipboard`/`--no-drives`/`--no-usb` 风格不一致；usage 暗示正向形式能表达 off 但用户需写 `--microphone=false` 也能工作。不推荐。

### 方案 1D（与 1A 同批的连带修复建议）：补齐对话框 seeding + 处理重入优先级
- 最小改动点：`[READ:main.cpp:1443-1446]` 与 `:1561-1565` 两处增加：
  `initial.microphone = rtsc::gui::ApplyDialogToggle(0, microphone_switch) ? 1 : 2;`
  `initial.camera = rtsc::gui::ApplyDialogToggle(0, camera_switch) ? 1 : 2;`
  （等价于 `microphone_switch ? 1 : 2`，与 clipboard/audio 一致）。
- 影响：默认 mic/camera=false，seed=2（off）；真实对话框未勾选会写 `"0"` → code 2 → `ConnectionRequestToArgs` 发 `--no-*`。**必须先落 1A**，否则默认对话框连接全部在重入时 EXIT=2。
- 无目标重入优先级：`[READ:main.cpp:1460-1478]` 需把 `dialog_args` 与 `recognised_options` 的顺序调整为 dialog 覆盖原 toggle（或跳过被 dialog 显式设置的 toggle 类 recognized_options）；否则 1D 在无目标 + CLI 开启场景仍关不掉（§1.3-2）。此点请在最终定案明确是否纳入；若严控范围，可只落 1A + 1D 的 seeding 并在报告标注重入顺序残留（W5：真实 GUI 路径未跑桌面自动化，仅代码推导）。
- 既有结构测试 `[READ:tests/test_connection_dialog.cpp:1180-1214]` 计数 `initial.printers =` 两次；新增 mic/camera seed 不破坏，但建议增加计数=2 的契约断言。

## 3. 缺陷2 方案（2 个）与精确改动

### 方案 2A（推荐，最小、命中根因）：文案去掉虚构的 `RTSC_RELAY`
- 精确改动点：`tools/rtsc_gui/main.cpp:590`：`error = "--relay must be host:port";`。
- 理由：根因是"错误文案虚构了从未实现的 env 契约"；`usage()`（`:275-276`）只写 `--relay=host:port`；全仓无 `RTSC_RELAY` 读取；既有文档已把该文案登记为缺陷。与 gateway 文案 `:520` 区分（gateway 确实有 RTSC_GATEWAY，保留）。
- 行为：非法 relay（`host:99999`、`:3389` 等）仍 EXIT=1 连接失败路径，仅文案变化；env 仍不读取（原契约如此）。
- 风险：零逻辑变化，不破测试（tests 中无 `RTSC_RELAY` 断言）。
- 动态配置底线：不是删既有动态配置（RTSC_RELAY 从未实现）；不违背"禁止阉割动态配置"。

### 方案 2B（备选，功能增强）：实现 `RTSC_RELAY` env 回退与 `RTSC_GATEWAY` 对齐
- 精确改动点：
  1. `main.cpp:1243-1253` 后增加 `if (relay_address.empty()) { _dupenv_s(&env_relay,&len,"RTSC_RELAY"); ... }`，free 后赋值。
  2. `main.cpp:1257-1262` 同步对 `relay_address` 做 CRLF/NUL 拒绝（补充错误文案）。
  3. `usage()` `:275-276` 改 `--relay=host:port (or RTSC_RELAY)`。
  4. 优先级：CLI `--relay=` > env；relay 与 gateway 同时存在时 `CreateSessionTransport` `:585-599` 已优先 relay，需文档说明。
- 代价：新增配置面/校验/文档/进程测试；与 `RTSC_GATEWAY` 一致但超出两个"确定缺陷"最小修复。风险：env 值带 CRLF 必须前置拒绝，不能漏。
- 若产品明确要求 env 中继，则可把 2A 作为止血并另立功能批做 2B；本批推荐仅 2A。

## 4. 红证与变异可证伪（tests & 命令 & 判据）

### 4.1 测试宿主现实
- `test_mstsc_args.cpp` 仅链接 `mstsc_args.cpp`（`[READ:CMakeLists.txt:557-560]`）；`test_cli_args.cpp` 仅链接 `cli_args.cpp`（`[READ:CMakeLists.txt:578-582]`）。两者**不能链接 main.cpp**（main.cpp 编入 rtsc_gui 可执行，含全部 GUI/网络依赖）。
- 仓库已有进程级 CMake 测试范式：`[READ:tests/host_cli_check.cmake:1-163]` + `[READ:CMakeLists.txt:1302-1309]`（`cmake -DHOST=... -DCASE=... -P ...`）。建议新增 `tests/gui_cli_check.cmake` 并在 `CMakeLists.txt`（host_cli 注册处附近）用 `$<TARGET_FILE:rtsc_gui>` 注册 CTest。注意 `rtsc_gui` 不带 `--save-rdp` 时会建窗口/弹框，脚本必须要么带 `--help`，要么带 `--save-rdp=<temp>`（解析成功即退出 0），要么走连接失败前快速返回（如 `--relay=host:99999` EXIT=1 无弹窗—实测本机无交互阻塞）。
- main.cpp 源码契约断言沿用仓库既有风格：`tests/test_connection_dialog.cpp`（带 RTSC_SOURCE_DIR，`ReadSource("tools/rtsc_gui/main.cpp")`，见 `:28-34,1180-1255,1814-1858`）与 `tests/test_ui.cpp`（`:4328-4368`）。

### 4.2 缺陷1 红证与变异
新增进程级 CTest（`tests/gui_cli_check.cmake` CASE）：
- `gui_cli_no_camera_help`：args `--no-camera --help`；期望 `EXIT=0`，`must_have "usage: rtsc_gui"`，`must_not_have "unsupported option"`。
  - 现状红：实测当前 exe 在解析阶段 EXIT=2 输出 `unsupported option --no-camera`（脚本会因 exit/必须串失败）。
  - 修复后绿：EXIT=0。
- `gui_cli_no_microphone_help`：args `--no-microphone --help`；同判据；现状红 EXIT=2。
- `gui_cli_no_audio_help`（正控）：args `--no-audio --help`；现状/修复后均应 EXIT=0（证明未破坏既有 opt-out 家族）。
- `gui_cli_microphone_camera_positive_forms`（回归防误伤）：依次执行 `--microphone=true --save-rdp=<tmp>`、`--camera=true --save-rdp=<tmp>`、`--microphone=false --save-rdp=<tmp>`、`--camera=false --save-rdp=<tmp>`，期望均 `EXIT=0` 且 `must_have "saved connection file"`；配套 `--camera=maybe --help` 期望 `EXIT=2` + `invalid --camera value`。
- 说明：`--no-camera`/`--no-microphone` 不是 `--help` 前置问题，解析循环顺序先分支后 help（`main.cpp:850-1027`），解析接受后到 help 输出 EXIT=0；红/绿可区分。
- 值语义（`v=false`）不能只靠进程 `--help` 抓：`v=false` 改 `v=true` 时 `--no-camera --help` 仍 EXIT=0。补源码契约测试（红/绿锚）：
  - `tests/test_connection_dialog.cpp` 新增 `connection_dialog_no_toggles_are_parsed_with_off_value`：读取 main.cpp，定位解析分支（注意跳过 usage() 文本；可从 `for (int i = 1; i < argc; ++i)` 或 `--no-microphone` 在分支中的出现位置定位，取附近 ~500 字符 block），断言：
    - `src.find("std::strcmp(a, \"--no-microphone\") == 0") != npos` 且其分支 block 内含 `microphone_switch` 前的 `v = false`/`bool v = false`（按最终实现的字面形式断言，执行 AI 需与测试同步）；
    - `src.find("std::strcmp(a, \"--no-camera\") == 0") != npos` 且 block 含 `v = false`；
    - 两个分支各自含 `have_microphone_switch = true`/`have_camera_switch = true` 与 `remember_option(a);`。
  - 或（更行为化，成本高）把 tri-state 解析抽到 `mstsc_args.{h,cpp}` 纯函数 `ApplyToggleArg` 并加 `test_mstsc_args.cpp` 用例；但会触碰 `test_ui.cpp:4339-4344`、`test_connection_dialog.cpp:1824-1857` 的精确串锚，不推荐作为本批最小修复。
- 变异可证伪（执行 AI 收尾必做，先红后恢复绿，且 /W4 /WX 编译过）：
  - M1（删分支）：删掉 camera 分支的 `--no-camera` 匹配 → 重建 → `gui_cli_no_camera_help` 红（EXIT=2）；恢复绿。
  - M2（错串）：`--no-camera` 改 `--no-cam` → 同用例红；恢复绿。
  - M3（值取反）：camera 分支 `--no-camera` 的 `v = false` 改 `v = true` → 进程 help 用例仍绿，但源码契约 `connection_dialog_no_toggles_are_parsed_with_off_value` 红（证明非假测试，值语义被锁）；恢复绿。
  - M4（丢 remember）：删 `--no-camera` 分支 `remember_option(a);` → 新增源码契约断言红（若执行也补 replay 用例则行为红）；恢复绿。
  - M5（误伤正向）：把 `--microphone=` 分支默认 `v` 改 false 或删 `|| std::strcmp(a,"--microphone")==0` → `gui_cli_microphone_camera_positive_forms` 或既有源码锚测试红；恢复绿。
  - 若选 1B：改回 `--no-camera` → 既有 `mstsc_connection_request_carries_microphone_and_camera` 红（因测试期望 `--no-camera`/`--no-microphone`）；但 1B 本身需改既有测试，违反最小破坏原则。
  - 若纳入 1D：mutate 删除一处 seed → 新 seed 计数契约测试红；注意必须在 1A 之后执行，否则 1D 自身会让默认对话框重入 EXIT=2（红证：若先做 1D 不做 1A，`ConnectionRequestToArgs` 默认 code2 产生 `--no-*` → 进程测试红）。

### 4.3 缺陷2 红证与变异
方案 2A：
- 新增进程 CTest `gui_cli_relay_bad_port_wording`（CASE=`relay_bad_port`）：
  - args：`127.0.0.1 3389 dom u p --relay=host:99999`（B 实测快速返回，无弹窗）。
  - 期望：`EXIT=1`，`must_have "rtsc_gui: relay host:99999"`，`must_have "connection failed: --relay must be host:port"`，`must_not_have "RTSC_RELAY"`。
  - 现状红：实测输出含 `--relay / RTSC_RELAY must be host:port`（`must_not_have` 与精确 must_have 均失败）。
  - 修复后绿：EXIT=1 且文案改为 `--relay must be host:port`。
- 正控/边界（可加）：
  - `gui_cli_relay_host_only_default_port`：`--relay=bad` → 保持接受 host-only（实测现状 `connection failed: getaddrinfo failed for bad`），确保未改动 SplitGatewayAddress。
  - `gui_cli_relay_env_ignored`（CMake `cmake -E env RTSC_RELAY=127.0.0.1:1` 跑 `127.0.0.1 3389 dom u p`，断言输出无 `relay 127.0.0.1:1`、含 `connect to 127.0.0.1:3389 failed`）：锁定 2A 不偷偷读到 env。注意该用例依赖本机 3389 无服务可在 3s 内失败（B 实测立即返回 EXIT=1）；跨环境可能连上真实服务而超时/成功 → 标注建议用 `--relay=:3389`? 不行 env 下直连；可用 `badhost.invalid`（getaddrinfo failed 快速）；B 实测 `badhost.invalid` 输出 connect failed。用 `badhost.invalid 3389 dom u p` 更稳定（无 DNS 快速失败，但环境 DNS 行为可能慢；加 TIMEOUT 25s）。可标 W5 可选。
- 变异：把 `main.cpp:590` 改回 `"--relay / RTSC_RELAY must be host:port"` → `gui_cli_relay_bad_port_wording` 红；恢复绿。若误改成 `--relay / RTSC_GATEWAY`：`must_have` 精确串 `--relay must be host:port` 仍能抓到（前提是 must_have 用精确串而非只靠 must_not_have RTSC_RELAY）；建议两个都写。
方案 2B（若选）：
- 新增 `gui_cli_relay_env_fallback`：`cmake -E env RTSC_RELAY=127.0.0.1:1 "${HOST}" badhost.invalid 3389 dom u p`；期望输出含 `relay 127.0.0.1:1 (server-relay byte forwarding)` 且失败原因为 relay 连接失败（B 现状红：无 relay 行，`getaddrinfo failed for badhost.invalid`）。
- CLI 优先用例：`RTSC_RELAY=127.0.0.1:1` + `--relay=host:99999` → 应走 CLI 报错（文案含 RTSC_RELAY 或 host:port）；变异把 `if (relay_address.empty())` 去掉导致 env 覆盖 CLI → 红。
- CRLF 拒绝：`RTSC_RELAY` 含换行用 `cmake -E env` 传实际换行较难，可用 PowerShell/cmd 辅助或抽纯 helper 测；绿期望 EXIT=2 拒绝；变异删校验 → 红（W5：进程传 CRLF 环境变量在本机未实测）。
- 变异：删 `_dupenv_s(..., "RTSC_RELAY", ...)` → env 用例红；恢复绿。

## 5. C7/C9 同型排查（B 自底向上枚举）

`ConnectionRequestToArgs` 全部 `push_back`（`[READ:tools/rtsc_gui/mstsc_args.cpp:200-270]`）逐个对 main：

| # | 生成 token（位置） | main 接受点 | 接受? | 备注 |
|---|---|---|---|---|
| 1 | host/port/domain/user/password（`:203-207`） | 位置参数收集 `:1241`；endpoint `:1286-1298`；domain/user/password `:1503-1507` | 是 | 5 槽固定（测试 :189-203,218-230） |
| 2 | width/height（`:210-213`，仅非0） | args[5]/[6] `ParseDimensionArg` `:1649-1674`（200..8192） | 是 | 与对话框校验同范围 |
| 3 | `--bpp` + 数值（`:214-217`） | `:1112-1134`（`--bpp=` 或空格），`remember_option` 保存两 token | 是 | 两 token 重入不漂移 |
| 4 | `--clipboard=true` / `--no-clipboard`（`:221-225`） | `:942-960` | 是 | 裸 `--clipboard` 被拒（usage 不一致，§1.4） |
| 5 | `--audio=true` / `--no-audio`（`:226-230`） | `:961-979` | 是 | 裸 `--audio` 被拒（usage 不一致，§1.4） |
| 6 | `--microphone=true` / `--no-microphone`（`:231-235`） | `:980-996` | **`--microphone=true` 是；`--no-microphone` 否** | 缺陷1；B 实测 EXIT=2 |
| 7 | `--camera=true` / `--no-camera`（`:236-240`） | `:1002-1018` | **`--camera=true` 是；`--no-camera` 否** | 缺陷1；B 实测 EXIT=2 |
| 8 | `--drives=ALL` / `--no-drives`（`:244-248`） | `:911-926` | 是 | `--no-drives` 清空并 `have_drive_spec=true`，压过 env/.rdp（`:2195-2210`） |
| 9 | `--redirect-com` / `--no-redirect-com`（`:249-253`） | `:883-894` + `:1759-1773` | 是 | `no_redirect_com_flag` 压过 env/.rdp |
| 10 | `--redirect-printers` / `--no-redirect-printers`（`:254-258`） | `:895-906` + `:1779-1798` | 是 | `no_redirect_printers_flag` 压过 env/.rdp |
| 11 | `--usb-spec=<spec>` / `--usb-spec=ALL` / `--no-usb`（`:262-268`） | `:927-941` + `:1951-1966` | 是 | `have_usb_spec` 压过 env/.rdp；`--usb-spec` 裸形式被接受（strcmp，a+11 为空串指针安全） |
| 12 | `--tls-insecure`（`:269`） | `:1205-1209` | 是 | 无值 flag |

结论（同 A）：**唯一"生成但被拒"的是 `--no-microphone`/`--no-camera`**。此外核查的文档/解析不一致：usage 的 `--clipboard[=true|false]`/`--audio[=true|false]` 暗示裸形式可用但被拒（§1.4）；`--microphone`/`--camera` 文档与解析一致。其他 slash 参数（`/v:` `/w:` `/h:` `/f` `/span` `/multimon` `/admin` `/public` `/edit` `/migrate` 未知 slash）与对话框生成无关；`--relay` 文档只写 `--relay=host:port`，裸形式被拒一致。无遗漏的 `args.push_back`（包括 `--save-rdp` 保存分支：`:1799-1832` 仅用 CLI/env/.rdp 解析结果，不消费 mic/camera，故不会触发 `--no-*`）。

## 6. 推荐方案与理由

1. **缺陷1：方案 1A**（main.cpp:980-996,1002-1018 补 `--no-microphone`/`--no-camera`，`v=false`、`have_*=true`、`remember_option(a)`；usage 249-255 补文档）。最小、复用 `--no-audio` 风格、三态 off 正确、不误伤正向形式、不改生成端 token、不破既有测试。
2. **缺陷2：方案 2A**（main.cpp:590 改 `"--relay must be host:port"`）。一句话纠正虚构契约，与 usage 一致，零行为风险。
3. **同批连带建议 1D**：补两处 `initial.microphone/camera` seeding（main.cpp:1443-1446,1561-1565）。若不纳入，真实 Win32 对话框取消勾选仍产 code 0（unset）而非 off，且无法回显/关闭 CLI 已开启资源；纳入时必须 1A 先落，并处理无目标重入 replay 顺序（§1.3-2，否则仍可能被后置 CLI toggle 覆盖）。请与 A 一致后在最终盖章明确 1D 是否本批；B 倾向纳入（否则用户报告的"对话框关掉麦克风/摄像头"在真实 GUI 仍可能关不掉），且增加 seed 计数契约测试。
4. **测试**：新增 `tests/gui_cli_check.cmake` + `CMakeLists.txt` 注册 3-5 个 `gui_cli_*` 进程 CTest；在 `tests/test_connection_dialog.cpp` 增补解析分支/值语义/可选 seed 源码契约；`tests/test_mstsc_args.cpp` 现有用例保留（可补 emitter token 集合校验，但非必须）；不改生成端期望。
5. **usage 不一致（clipboard/audio 裸形式）**：不阻塞本批；若要最小化文档矛盾且不破 `test_ui.cpp:4481`，建议解析器接受裸 `--clipboard`/`--audio`（true），作为独立 C9 小修。

## 7. 受影响既有测试基线（B 实测）

- `[BASH:& F:\rtsc\build\ui-main\rtsc_mstsc_args_tests.exe]` → `32 tests, 235 checks, 0 failing tests, 0 failed checks`，EXIT=0。
- `[BASH:& F:\rtsc\build\ui-main\rtsc_cli_args_tests.exe]` → `8 tests, 69 checks, 0 failing tests, 0 failed checks`，EXIT=0。
- `[BASH:& F:\rtsc\build\ui-main\rtsc_ui_tests.exe]` → `187 tests, 1140 checks, 0 failing tests, 0 failed checks`，EXIT=0（含 `gui_camera_microphone_match_long_options_exactly`、`gui_unknown_long_option_is_rejected`、`gui_usage_documents_every_parsed_option` 全 OK）。
- `[BASH:& F:\rtsc\build\ui-main\rtsc_connection_dialog_tests.exe]` → `109 tests, 900 checks, 1 failing tests, 4 failed checks`，EXIT=1。唯一失败 `agent_memory_files_stay_valid_utf8`（`[READ:tests/test_connection_dialog.cpp:2953]` `text.back() == '\n'`），与代理记忆文件 `.opencode/*.md` 工作树未提交修改有关，非本批缺陷；执行前后须记录并区分。
- 改码后影响范围（执行 AI 必跑）：`rtsc_gui` 目标重建（C0 `/W4 /WX` 零错零警告）、`rtsc_ui_tests`（读 main.cpp 源码锚）、`rtsc_connection_dialog_tests`（源码契约+纯层）、`rtsc_mstsc_args_tests`（生成端）、新增 `gui_cli_*` CTest。`rtsc_cli_args_tests` 未被修改文件影响，可作为基线参考；无需全量测试。

## 8. W5/未验证项

- 真实 Win32 对话框点击/取消勾选的桌面交互路径（对 seeded/unseeded 行为）为代码推导 + 纯层逻辑确认，未跑 UI 自动化（W5）。
- 无目标对话框重入顺序（replay 后置覆盖 dialog`--no-*`）为代码路径推导，未在实际 GUI 中执行完整双击/点击流程（W5）。
- `--relay` 非法值路径的连接失败弹窗在无 `--ui-debug-port` 下会触发 ReportError，但 B 实测命令行执行快速返回并打印 stdout，未验证弹窗是否可自动关闭（W5）；新 ctest 建议带 `--ui-debug-port`? 注意 `--ui-debug-port=0` 会启动 ephemeral server 且 `SetModalReportsAllowed(false)`? `SetModalReportsAllowed(ui_debug_port == 0)` 若给 `--ui-debug-port=0` 则 ui_debug_port==0 仍允许 modal；实测脚本用 stdout 判据且进程已退出，未阻塞。可改用 `--relay=host:99999 --ui-debug-port=65530` 防弹窗（端口可能冲突）；或保留实测命令。
- 2B 的 CRLF 环境变量进程测试方式未实测（W5）。

## 9. 与审计 A 互审结论（W11 首轮）

B 独立完成后阅读 `docs/spec/batch1060-audit-a.md` 正文，逐点核对：
1. 缺陷2：同意 A 推荐 **2A**（改文案）。2B 属新功能（env 回退+CRLF 校验+usage+进程测试），不应混入本缺陷最小修复；且不是阉割既有动态配置（RTSC_RELAY 从未实现）。
2. 缺陷1 1D seeding：同意 A 的关联事实，并新增发现（B 独有）：无目标重入 `recognised_options` 追加在 dialog_args 之后（main.cpp:1460-1478），即使 seed 修复，CLI 开启 + 对话框关闭仍会被后置 CLI toggle 压回。故 B 建议：若纳入 1D，必须同时修重入优先级；若严控本批范围则 1A 必做、1D 作为同批连带并显式测试 seed=2→`--no-*`→main 接受（1A 先决）。
3. 值语义变异（A 磋商点 3）：同意仅进程 `--help` 抓不到 `v=false→true`；B 建议源码契约断言（沿用 `test_connection_dialog.cpp`/`test_ui.cpp` 的 `ReadSource("tools/rtsc_gui/main.cpp")` 风格），不抽取纯 helper 以免触碰 `test_ui.cpp:4339-4344`、`test_connection_dialog.cpp:1824-1857` 精确串锚；并建议源码 block 同时锁 `have_*_switch=true` 与 `remember_option(a)`。
4. mic/camera env/.rdp 默认源（A 磋商点 4）：B 独立检索确认无 `audiocapturemode`/`videocapturemode`/`RTSC_MICROPHONE`/`RTSC_CAMERA` 命中；`rdp_file.h/cpp` 无对应字段；A 无漏。
5. 同型矩阵（A 磋商点 5）：B 独立枚举与 A 一致——唯一生成但被拒 `--no-microphone`/`--no-camera`；另确认 usage 的 `--clipboard[=true|false]`/`--audio[=true|false]` 裸形式被拒（实测 EXIT=2），而 `--microphone`/`--camera` 裸形式与 `=false` 均被接受（实测 EXIT=0），故任务点 3 的“文档与解析矛盾”只存在于 clipboard/audio，不在 mic/camera；最小非破坏修复为 parser 接受裸 clipboard/audio（保 test_ui.cpp:4481），可列为非阻塞跟随项。
6. B 新增补充（供 A 复核）：`--relay=bad` 被接受（host-only 默认 port 443，非错误文案触发点）；`--relay=:3389` 与 `--relay=host:99999` 触发原 `--relay / RTSC_RELAY` 文案；裸 `--relay` EXIT=2；`--relay=` 等同未指定直连。`--no-audio`/`--no-drives` 等 opt-out 均已接受。

分歧/待确认：1D 是否本批 + 重入顺序是否同批；B 认为应将 1D 作为同批连带修复（含重入顺序最小修）或因范围延后并在报告标注。待 A 回复后定稿盖章并报 parent。

### 9.1 二轮互审定稿（B 已核对 A §9，双方盖章一致）

A 回复确认：2A 定案（红证 must_have 精确串 `connection failed: --relay must be host:port` + must_not_have `RTSC_RELAY`；`--relay` 无 CRLF/NUL 校验列后续观察项）；1A 定案（usage mic/camera 口径一致，clipboard/audio 裸形式为 C9 非阻塞跟随项）；同批纳入 1D seeding + 无目标重入优先级最小修；值语义用源码契约断言不抽 helper；mic/camera 无 env/.rdp 默认源；同型矩阵一致。

B 对 A 提出的重入最小改法复核（`[READ:tools/rtsc_gui/main.cpp:1460-1478]`、`[READ:tools/rtsc_gui/mstsc_args.cpp:200-270]`）：
- `ConnectionRequestToArgs` 输出顺序：0..4 位置槽 → 可选 width/height（仅二者均非0，成对，索引5/6）→ 可选 `--bpp <值>` → 资源开关 → 可选 `--tls-insecure`。故选项后缀起点 `(chosen.width != 0 && chosen.height != 0) ? 7u : 5u` 正确；若宽高缺省，索引5即第一个选项（`--bpp` 也不受宽高影响，成对追加保留 token 完整性）。
- 在 `recognised_options` replay 循环后追加 `dialog_args[dialog_option_start..]`，last-wins 使对话框显式选项压过 replay CLI 开关；重复 token 幂等（`--drives=`/`--usb-spec=`/`--bpp` 成对、`--no-*` 与正向开关均顺序覆盖；`--tls-insecure` 幂等）。
- B 标注残留（既有，不在本批引入）：`[READ:main.cpp:1462-1469]` 用 `args2[7] = backend_arg` 覆盖第8槽，若 dialog_args 已含 width/height（索引5/6）且原命令行带 backend，则索引7原为首个选项（如 `--bpp`）会被 backend 覆盖；该既有缺陷与本批无直接因果，列入 W5 观察项不阻塞本批（执行 AI 若无范围外授权不应顺手改）。

**定案汇总（A+B 一致，报 parent 派执行 AI）**：
1. `main.cpp:980-996,1002-1018` 补 `--no-microphone`/`--no-camera`（`v=false`、`have_*_switch=true`、`remember_option(a)`，保留既有锚串）；`usage()` `:249-255` 补 `/ --no-microphone`、`/ --no-camera`。
2. `main.cpp:590` 改 `error = "--relay must be host:port";`。
3. `main.cpp:1443-1446,1561-1565` 补 `initial.microphone/camera` seeding（1A 先落）。
4. `main.cpp:1476-1478` 后追加 dialog 选项后缀（对话框显式 last-wins；或等价过滤 recognised_options 选项族，二选一）。
5. 测试：新增 `tests/gui_cli_check.cmake` + `CMakeLists.txt` 进程 CTest（`gui_cli_no_camera_help`、`gui_cli_no_microphone_help`、`gui_cli_no_audio_help` 正控、`gui_cli_microphone_camera_positive_forms`、`gui_cli_relay_bad_port`）；`tests/test_connection_dialog.cpp` 增补 `--no-*` 值语义/标志/remember 源码契约、mic/camera seeding 计数=2 契约、重入 last-wins 契约。
6. 变异：M1 删分支红、M2 错串红、M3 `v=false→true` 源码契约红、M4 删 seeding/remember 红、M5 恢复 `RTSC_RELAY` 文案红，恢复全绿（/W4 /WX）。
7. 受影响基线：`rtsc_gui` C0、`rtsc_mstsc_args_tests`（32/235）、`rtsc_connection_dialog_tests`（既有无关失败 `agent_memory_files_stay_valid_utf8` 区分记录）、`rtsc_ui_tests`（187/1140,0 fail）、新增 `gui_cli_*` CTest。

盖章状态：B 已核对 A §9 未发现新分歧，**审计 B 盖章同意**；待执行 AI 落码后双审复验。

## 10. 反思（先于结论，覆盖任务全程）

- 检查项：独立 READ 精确行 + 自跑 exe 红证；解析循环全分支梳理；生成端全部 push_back 枚举；env/.rdp 检索；usage 裸/等号实测；测试宿主与基线实测；2 方案/缺陷；变异设计含值语义假测试风险；反思记录。
- 结论：两缺陷均独立证实：defect1 为生成端 `--no-microphone`/`--no-camera` 与 main 解析契约不一致（实测 EXIT=2），推荐 1A（+1D 连带及重入顺序修）；defect2 为错误文案虚构 `RTSC_RELAY`（无 env 读取），推荐 2A。
- 偏差/不足：①最初只看生成/解析字面，进一步追踪才发现对话框 seeding 缺失与无目标重入后置覆盖（A 发现前者，B 补后者），说明不能停在“补 parser”就宣称 GUI 闭环；②无法直接链接 main.cpp 单测，值语义只能靠源码契约/后续行为观测，已如实标 W5 与假测试缺口；③connection_dialog 既有 1 个无关失败基线，必须区分非本批；④未改产品/测试代码符合任务约束，因此修复后绿证与变异由执行 AI 完成并需双审复验。
- 纠正措施/教训：方案与报告显式区分“确定缺陷最小修复（1A/2A）”与“同链路连带（1D/重入顺序/usage 裸形式）”；值语义测试必须配源码契约或行为观测，不能只靠 `--help` 进程用例；重入/seed 类功能必须检查参数回放顺序，不只检查列表内容。
- 证据位置：见 §1.1-§1.4 BASH/READ、§7 基线、§9 互审。
