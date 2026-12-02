# Batch 941 — 审计组 A 验证报告

## 范围、纪律与证据口径

- 角色范围：`rtsc_gui` 用户可见失败路径、窗口消息、资源生命周期、通道发送/重连。
- W11：本轮没有修改产品源文件；只新增本报告和
  `evidence/batch941-audit-a/` 下的验证工件、构建批处理文件及日志。
- 所有缺陷断言先经过四步：查问题（源码/探针）→根因→方案→与组 B 协商。
- 受影响套件：窗口/GUI 结构套件、`rtsc_drdynvc_tests`、`rtsc_rdpusb_tests`。
  影响范围理由：A/B 在 GUI/连接驱动生命周期，C 在 DVC/RDPUSB 发送路径；未运行无关协议套件。

## 结论摘要

| 编号 | 结论 | 证据级别 |
|---|---|---|
| A | **确认缺陷**：重连退避期间不泵 Win32 消息，用户关闭窗口不会及时终止退避/重连。 | P 探针 `[RED]` + 控制绿证 |
| B | **确认实现契约缺陷，实际 peer 触发条件未在本轮端到端验证**：重连后静态通道 handler/id 不重绑。当前内置 server 固定 `1004+i`，不能作为协议稳定性证明。 | 独立 fake `ConnectionDriver` P 探针 `[RED]` + 重绑控制绿证 |
| C1 | **确认缺陷**：`DrdynvcClient::SendChannelData` 在可靠发送回调拒绝时仍返回 `true`。 | P 探针 `[RED]` + 接受控制绿证 |
| C2 | **确认用户可见缺陷**：RDPUSB `AddDevice` 忽略 DVC 发送失败，保留本地设备并返回成功；GUI 随后可打印“redirected”，但 wire 上没有 ADD 数据。 | P 探针 `[RED]` + 接受控制绿证 |
| D | **证伪，不上报**：GDI/DPI connection-bar bitmap 泄漏候选。64 次 `WM_DPICHANGED` 后 GDI 计数 delta=0。 | 反证探针 `EXIT=0` |

### 本轮新鲜 P 红证总表

四组 A-owned P 探针的逐字输出已留档：[READ:F:\rtsc\evidence\batch941-audit-a\p-red-summary.txt:1-54]。
本轮重新运行得到：A `RED_EXIT=1 CONTROL_EXIT=0`、B `RED_EXIT=1 CONTROL_EXIT=0`、C1 `RED_EXIT=1 CONTROL_EXIT=0`、C2 `RED_EXIT=1 CONTROL_EXIT=0`。组 B 独立 baseline/control 也重新得到三项 `[RED]` 后三项 `[GREEN]`：[BASH:$env:TEMP='F:\\rtsc\\.tmp'; $env:TMP='F:\\rtsc\\.tmp'; python 'F:\\rtsc\\evidence\\batch941-audit-b_probe.py'; python 'F:\\rtsc\\evidence\\batch941-audit-b_probe.py' --mutation: baseline 三 RED，control 三 GREEN，BASELINE_EXIT=0 CONTROL_EXIT=0]。

四步门禁逐项对应：①查问题由各 P 探针源码/运行输出先行；②根因在每节 `ROOTCAUSE`；③修复方案在每节 `plan:`；④组 B 双向磋商记录见本报告各节“协商”及组 B 工件：[READ:F:\rtsc\evidence\batch941-audit-b.md:72-77]。

---

## A：退避期间不泵窗口消息

### 查问题

重连退避只检查 `all_closed()`，然后 `sleep_for`；该段没有 `PollEvent()`：[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3358-3363]。

Win32 的 `PollEvent()` 才调用 `PeekMessageW`、`TranslateMessage`、`DispatchMessageW`：[READ:F:\rtsc\src\ui\window_win32.cpp:475-483]；`WM_CLOSE` 只有在 `OnNativeMessage` 被分发后才设置 `closed_ = true`：[READ:F:\rtsc\src\ui\window_win32.cpp:514-524]。

### 根因 / ROOTCAUSE

退避线程/循环在等待期间不消费 Win32 消息队列，因此用户的 `WM_CLOSE` 仍是 pending；`all_closed()` 在退避期间观察到旧的 `closed_=false`。退避结束后才可能进入主循环并泵消息，期间可能继续重建 transport/重连。

### P 红证与控制绿证

探针源码：[READ:F:\rtsc\evidence\batch941-audit-a\backoff_close_probe.cpp:1-43]。

可重放命令：

```text
cmd /c evidence\batch941-audit-a\run_backoff_probe.bat > evidence\batch941-audit-a\backoff-ascii.log 2>&1
```

输出：[BASH:cmd /c evidence\\batch941-audit-a\\run_backoff_probe.bat > evidence\\batch941-audit-a\\backoff-ascii.log 2>&1: `BUILD_EXIT=0`, `closed_without_poll=0 closed_after_poll=1`, `RED_EXIT=1`, `closed_after_pumped_backoff=1`, `CONTROL_EXIT=0`]。

精确日志文件：[READ:F:\rtsc\evidence\batch941-audit-a\backoff-ascii.log:1-20]。

其中 `closed_without_poll=0` 是当前失败；调用一次 `PollEvent()` 后变为 `closed_after_poll=1`。控制程序源码：[READ:F:\rtsc\evidence\batch941-audit-a\backoff_close_probe_control.cpp:1-36]。

### 方案 / plan:

在退避的 250ms slice 内泵每个窗口的 native messages，或抽出非阻塞 `PumpWindowMessages()`，再检查 `all_closed()`；消息泵失败/窗口已关闭时立即 break。修复后需保留一个 `WM_CLOSE` 排队的回归测试，且不能用 `sleep` 替代消息泵。

### 协商

组 B 独立复核了同一链条：`main.cpp:3358-3363` 无 `PollEvent`，`window_win32.cpp:475-483` 才泵消息，`:514-524` 才置 `closed_`。双方一致将 A 盖章为确认缺陷。

---

## B：重连后静态通道 handler/id 不重绑

### 查问题

初次 `Connect` 后，GUI 一次解析 `channel_rdpdr/cliprdr/rdpsnd` 并注册 handler：[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2354-2381]。

重连成功段只 `Reset/Start` `cliprdr`、`rdpdr`、`rdpsnd`，没有重新读取 `ChannelIdForName`，也没有重新 `RegisterChannel`：[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3438-3448]。

`ConnectionDriver::ResetForReconnect` 重建 `machine_`，但明确保留 `channel_handlers_`：[READ:F:\rtsc\src\security\connection_driver.cpp:88-103]。入站路由按收到的 MCS `sd.channel_id` 查旧 map：[READ:F:\rtsc\src\security\connection_driver.cpp:381-409]。

### 根因 / ROOTCAUSE

重连后的 Server Network Data 若为新静态 channel id，旧 handler map 仍只挂旧 id；新 id 在 `RoutePostConnect` 中无匹配而被丢弃。出站 `send_channel` 捕获的 `channel_rdpdr/cliprdr/rdpsnd` 也仍是首次连接的旧值（GUI 初始化见 [READ:F:\rtsc\tools\rtsc_gui\main.cpp:2058-2071]）。

### 反证边界

当前内置 server 按请求顺序固定从 `1004+i` 分配：[READ:F:\rtsc\src\server\server.cpp:1428-1487]。这只能证明当前内置 server 的一条实现路径不会产生不同 id，不能证明协议允许/所有真实 peer 都固定 id；GUI 自身注释也承认“ids are not fixed by the protocol”：[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2354-2358]。因此“实际服务器一定触发”在本轮标为 **未验证**，但“当前重连实现对合法新 id 无法重绑”的代码契约缺陷已由独立 fake-map P 探针实证。

### P 红证与控制绿证

B 探针不是字符串扫描，也不是当前 server 的固定 ID 假设；它直接构造独立 `ConnectionDriver`，先 `SeedStaticChannelsForTest({1004,1005,1006})` 并注册 handler，再 `ResetForReconnect()`，再注入第二次 id `{2004,2005,2006}`，最后向新 id 投递：[READ:F:\rtsc\evidence\batch941-audit-a\static_channel_reconnect_probe.cpp:1-31]。

可重放命令：

```text
cmd /c evidence\batch941-audit-a\run_static_channel_probe.bat > evidence\batch941-audit-a\static-channel-ascii.log 2>&1
```

输出：[BASH:cmd /c evidence\\batch941-audit-a\\run_static_channel_probe.bat > evidence\\batch941-audit-a\\static-channel-ascii.log 2>&1: `BUILD_EXIT=0`, `new_id=2004 delivered=0`, `RED_EXIT=1`, `new_id=2004 delivered=1`, `CONTROL_EXIT=0`]。

精确日志文件：[READ:F:\rtsc\evidence\batch941-audit-a\static-channel-ascii.log:1-20]。

控制程序显式执行缺失的 `SetChannelHandler(2004, ...)`：[READ:F:\rtsc\evidence\batch941-audit-a\static_channel_reconnect_probe_control.cpp:1-28]。

### 方案 / plan:

重连成功后重新读取每个静态通道的 `ChannelIdForName`，先清理旧 id handler，再注册新 id；发送 lambda 不应捕获一次性旧 id，应按当前会话 id 或由统一 rebind 对象读取。需要增加“第一次 id 集合 != 第二次 id 集合”的重连测试；当前内置固定-id server 测试不足以覆盖该分支。

### 协商

组 B 独立确认初始注册在 `main.cpp:2359-2381`、重连段仅 reset 在 `3445-3448`、driver 保留 map 在 `connection_driver.cpp:88-103`，并提出相同的“需新 id P 探针”。双方将 B 标记为：实现缺陷确认；真实 peer 触发频率未验证。

---

## C1：DVC 可靠发送失败被吞

### 查问题

`SendChannelData` 检查通道/消息上限后逐个调用 `SendPdu`，无论 `SendPdu` 中的可靠发送是否返回 false，最后都 `return true`：[READ:F:\rtsc\src\channel\drdynvc_client.cpp:468-495]。`SendPdu` 在 reliable callback 返回 false 时直接 return，且自身为 `void`：[READ:F:\rtsc\src\channel\drdynvc_client.cpp:531-539]。

### 根因 / ROOTCAUSE

可靠 sender 的失败状态在 `void SendPdu` 边界被截断；上层收到 `true`，将“未接受任何 wire chunk”当成成功。

### P 红证与控制绿证

探针直接注入 `SetReliableSendFn` 并返回 false：[READ:F:\rtsc\evidence\batch941-audit-a\drdynvc_reliable_failure_probe.cpp:1-45]；控制注入接受 callback：[READ:F:\rtsc\evidence\batch941-audit-a\drdynvc_reliable_success_control.cpp:1-34]。

可重放命令：

```text
cmd /c evidence\batch941-audit-a\run_drdynvc_probe.bat > evidence\batch941-audit-a\drdynvc-ascii.log 2>&1
```

输出：[BASH:cmd /c evidence\\batch941-audit-a\\run_drdynvc_probe.bat > evidence\\batch941-audit-a\\drdynvc-ascii.log 2>&1: `BUILD_EXIT=0`, `reported_success=1 wire_delta=0 pending=0`, `RED_EXIT=1`, `reported_success=1 accepted=1`, `CONTROL_EXIT=0`]。

精确日志文件：[READ:F:\rtsc\evidence\batch941-audit-a\drdynvc-ascii.log:1-20]。

### 方案 / plan:

让 `SendPdu` 返回 bool，任一 chunk 被 reliable sender 拒绝即 false；`SendChannelData`、`CloseChannel`、创建/控制发送方必须传播 false，并为部分分片发送定义失败语义（不能报告整条消息成功）。

### 用户可见性

这是 C2 的底层根因；单独 C1 的可见症状是上层状态/诊断认为发送成功而对端没有数据。RDPUSB 的 C2 P 探针将其连接到 GUI 的“redirected”提示。

---

## C2：RDPUSB AddDevice 在发送失败后仍报告成功

### 查问题

`SendControl` 和 `SendOnChannel` 都丢弃 `SendChannelData` 返回值：[READ:F:\rtsc\src\channel\rdpusb_client.cpp:306-315]。`AddDevice` 打开本地设备后先发 `ADD_VIRTUAL_CHANNEL`，再创建 channel、写入 `devices_`、通知 provider，最后无条件 `return true`：[READ:F:\rtsc\src\channel\rdpusb_client.cpp:317-340]。

GUI 把 `AddDevice(action.info)==true` 计入新增设备，并打印“redirected ... remote peer can access ...”：[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3562-3586]。

### 根因 / ROOTCAUSE

本地资源所有权/状态在 wire announce 成功前提交；可靠发送失败没有回滚设备、channel 映射或 provider 通知，且 GUI 的成功计数依赖错误的 bool。

### P 红证与控制绿证

C-USB 探针直接对 `DrdynvcClient::SetReliableSendFn` 注入 `false`，不是模拟物理 USB 失败；`Enumerator`/`Device` 是 fake，故实验隔离在发送错误路径：[READ:F:\rtsc\evidence\batch941-audit-a\rdpusb_announce_failure_probe.cpp:1-108]。

用户可见性观测点为：`reported_success=1`（GUI/调用方会走成功分支）、`device_count=1`（本地状态已提交）、`accepted_delta=0`（无新 wire chunk 被可靠 sender 接受）；`pending_channels=1` 显示动态 channel 也遗留 pending 状态。

可重放命令：

```text
cmd /c evidence\batch941-audit-a\run_rdpusb_probe.bat > evidence\batch941-audit-a\rdpusb-ascii.log 2>&1
```

输出：[BASH:cmd /c evidence\\batch941-audit-a\\run_rdpusb_probe.bat > evidence\\batch941-audit-a\\rdpusb-ascii.log 2>&1: `BUILD_EXIT=0`, `reported_success=1 device_count=1 accepted_delta=0 pending_channels=1`, `RED_EXIT=1`, `reported_success=1 device_count=1 accepted=2`, `CONTROL_EXIT=0`]。

精确日志文件：[READ:F:\rtsc\evidence\batch941-audit-a\rdpusb-ascii.log:1-20]。

### 方案 / plan:

让 `SendControl`/`SendOnChannel` 返回 bool；`AddDevice` 采用提交前顺序或 scope rollback：控制 announce、CreateChannel、ADD_DEVICE 任一发送失败时关闭/撤销 channel、释放 device、清理 maps，不调用 `OnDeviceAdded`，并返回 false。GUI 只有在完整 wire 提交成功后才增加“redirected”计数/提示。

### 协商

组 B 已复核 C 的实现点，并独立建议用 `ReliableSendFn=false` 观察 `device_count`/accepted wire delta；该 P 探针已复现并由控制 sender 绿证。双方一致盖章 C2 为用户可见缺陷。

---

## D：候选证伪（不作为缺陷）

怀疑 `CreateConnectionBarDib` 在 DPI 重建中删除仍被 DC 选中的 bitmap 会泄漏。候选路径：[READ:F:\rtsc\src\ui\window_win32.cpp:539-566]、[READ:F:\rtsc\src\ui\window_win32.cpp:1450-1473]。

P 探针：[READ:F:\rtsc\evidence\batch941-audit-a\gdi_bar_recreate_probe.cpp:1-81]；命令：

```text
cmd /c evidence\batch941-audit-a\build_probe.bat
evidence\batch941-audit-a\gdi_bar_recreate_probe.exe
```

输出：[BASH:cmd /c evidence\\batch941-audit-a\\build_probe.bat; evidence\\batch941-audit-a\\gdi_bar_recreate_probe.exe: `gdi_before=16 gdi_after=16 delta=0`, `control_delete_selected=1`, `control_delete_after_deselect=1`, `EXIT=0`]。

精确日志：[READ:F:\rtsc\evidence\batch941-audit-a\gdi-candidate-rebuttal.log:1-10]。

结论：本环境下 64 次 DPI 消息没有观察到 GDI 计数增长，候选不成立；不报告为产品缺陷。控制 `DeleteObject` 结果为成功，不能把“选中对象删除失败”当作本实现已泄漏的充分证据。

---

## 影响范围验证、C0 与不足

- `rtsc_ui_tests.exe`：129 tests / 722 checks / 0 failing：[BASH:build\\Release\\rtsc_ui_tests.exe: `129 tests, 722 checks, 0 failing tests, 0 failed checks`]。
- `rtsc_connection_dialog_tests.exe`：85 tests / 482 checks / 0 failing：[BASH:build\\Release\\rtsc_connection_dialog_tests.exe: `85 tests, 482 checks, 0 failing tests, 0 failed checks`]。
- `rtsc_client_tests.exe`：59 tests / 335 checks / 0 failing：[BASH:build\\Release\\rtsc_client_tests.exe: `59 tests, 335 checks, 0 failing tests, 0 failed checks`]。
- `rtsc_rdpusb_tests.exe`：133 tests / 724 checks / 0 failing；`rtsc_drdynvc_tests.exe`：26 tests / 259 checks / 0 failing：[BASH:build\\Release\\rtsc_rdpusb_tests.exe; build\\Release\\rtsc_drdynvc_tests.exe: `RDPUSB_EXIT=0 DRDYNVC_EXIT=0`]。
- 四组 P 探针构建均 `BUILD_EXIT=0`；每组红证均 `RED_EXIT=1`，对应控制均 `CONTROL_EXIT=0`。这是本轮 C0/变异敏感性证据；本轮没有产品代码修改，故没有产品增量编译可报告。
- 收口复核时首次单独运行 `rtsc_ui_tests.exe` 出现一次环境/时序波动（`win32_ctrl_alt_end_raises_sas_and_swallows_end` 2 checks failed）；立即独立重跑两次均恢复为 `129 tests, 722 checks, 0 failing tests, 0 failed checks`，并记录于 [READ:F:\rtsc\evidence\batch941-audit-a\ui-recheck-1.log:1-999]、[READ:F:\rtsc\evidence\batch941-audit-a\ui-recheck-2.log:1-999]。该波动与本批 A/B/C 证据无关，未修改产品代码处理。

不足：B 的 fake driver 已证明实现对“新静态 id”不重绑，但当前内置 server 的真实二次连接 id 变化未验证；不能把该触发频率写成已观测事实。A 的 P 探针复现窗口消息语义，未启动完整 GUI 重连 socket；完整端到端时序仍需后续专门探针。C 的 USB fake 只验证可靠发送拒绝，不验证具体 WinUSB/设备枚举故障；用户可见层由 GUI 源路径和 `AddDevice` 成功分支构成，真实硬件故障未验证。

## 全程反思

检查项：四个强制文件读取、双审多轮互审、每个缺陷先 P 红后方案、控制绿证、影响范围测试、C0、回退禁令、W11。

结论：A/C 已有可执行红证和控制绿证；B 有独立 fake-map 红证但真实 peer 触发保持未验证；D 已有反证并撤回候选。

偏差：早期仅有工具摘要和一次 UTF-16 日志，不能直接作为 W5 引用；另外初始 GDI 探针构建脚本带有错误源路径并产生 warning。

纠正措施：移除错误源路径，统一 `/utf-8` 构建；新增 ASCII replay `.bat` 与 `*-ascii.log`；逐项保存 BUILD/RED/CONTROL exit；未把 GDI 候选写成缺陷；B 报告明确 fake-map 条件与真实 peer 未验证边界。

证据位置：本文件引用的 `READ` 源码行、`evidence/batch941-audit-a/*.cpp` 探针、`run_*.bat` 重放命令和四个 `*-ascii.log`。

教训：固定 ID 的内置 server 不能代替协议变化探针；“发送函数返回 true”必须与实际 accepted wire chunk 分开断言；资源状态提交必须晚于可靠发送成功，或由回滚守卫覆盖。
