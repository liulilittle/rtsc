# Batch 941 — 独立复核 AI-1（A/B GUI 重连与交叉复核）

## 1. 阶段、范围与证据纪律

当前阶段：第二/第三轮交叉复核收敛；本工件只记录验证结论，不修改产品源码、测试断言或审计红证。

本轮读取了四个 `.opencode` 文件、A 审计报告、当前工作树中的 A/B/C1/C2 实现与测试：[READ:F:\rtsc\.opencode\discover.md:1-320]、[READ:F:\rtsc\.opencode\memory.md:1-537]、[READ:F:\rtsc\.opencode\plan.md:191-198]、[READ:F:\rtsc\.opencode\process.md:489-518]、[READ:F:\rtsc\docs\spec\batch941-audit-a.md:1-227]。

共享 `build` 目录仍受并发 MSBuild 竞态约束；本复核没有执行 build/clean，没有抢占共享构建目录。[READ:F:\rtsc\.opencode\plan.md:191-198] 当前树的 C0 重新构建与变异源码重编因此标为**未验证**。已运行的只读探针/既有可执行文件结果单独列出，不能冒充当前树的重新编译证明。

## 2. 结论总表

| 项目 | 结论 | 状态 |
|---|---|---|
| A：退避期间泵消息并及时响应关闭 | `PollEvent` 已位于 250ms slice 内且先于 `all_closed()`；Win32 `WM_CLOSE` 经该泵置 `closed_`。关闭响应目标局部盖章。 | **局部盖章** |
| A：退避实现的完整事件语义 | 内层 `while (PollEvent)` 取出所有事件，但只处理 `kClose`；其它 UI/input 事件被消费后丢失。没有独立需求证据证明退避期间这些事件必须保留。 | **边界反对/未验证** |
| B：重连后读取新静态 ID、注册新 handler、发送闭包使用新 ID | helper 在初连与重连成功路径执行；ID 通过 `ChannelIdForName` 更新，handler 通过当前 ID 注册，发送 lambda 按引用读取当前变量。 | **局部盖章** |
| B：旧静态 handler 映射清理 | 旧 key 被写入空 `std::function`，不是从 `channel_handlers_` 删除；旧 key 仍存在，映射集合会累积。 | **反对** |
| C1：`DrdynvcClient` 内部可靠发送结果传播 | `SendPdu`、CAPS、server CREATE、client CREATE、数据、CLOSE 的底层传播成立。 | **局部盖章** |
| C1：所有直接调用方传播 | RDPEI `SendSndin` 丢弃 bool；RDPGFX/DisplayControl 仍有异步失败结果未上送状态机。 | **反对广义盖章** |
| C2：control/Create 失败局部回滚 | control announce 失败与 CREATE 发送失败在写入本地 map 前返回；现有定向测试覆盖。 | **局部盖章** |
| C2：ADD_DEVICE/GUI 成功语义 | `AddDevice` 的同步 `true` 只表示 control announce + CREATE 已排队；GUI 随即计数/打印 redirected，而真正 ADD_DEVICE 在异步 CREATE_RSP 后才发送。 | **反对** |
| C2：control CHANNEL_CREATED、CloseChannel 失败路径 | control 回包失败后对象停在 started + capability-exchange；多处忽略 `CloseChannel` false，远端 DVC 与本地状态可能分叉。 | **反对** |

## 3. A：PollEvent 退避关闭处理

### 3.1 逐路径检查

退避循环按 250ms slice 遍历每个窗口，调用 `PollEvent`，发现 `kClose` 后对全部窗口调用 `Close()`，随后检查 `all_closed()`；transport rebuild 仅在 slice 循环结束且窗口仍未全部关闭时继续。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3376-3399]

Win32 `PollEvent` 使用非阻塞 `PeekMessageW(..., PM_REMOVE)`、`TranslateMessage` 和 `DispatchMessageW`；因此它确实会消费 native queue。[READ:F:\rtsc\src\ui\window_win32.cpp:475-493] `WM_CLOSE` 的 native handler 释放按键/按钮、置 `closed_=true`、清 native handle 并投递 `WM_QUIT`。[READ:F:\rtsc\src\ui\window_win32.cpp:510-524] `Window::Close()` 也释放输入状态、销毁窗口并置 `closed_`。[READ:F:\rtsc\src\ui\window_win32.cpp:495-504]

因此，针对“退避期间 WM_CLOSE pending、`all_closed()` 仍读到 false、继续重建 transport”的根因，当前顺序命中：消息泵在 `all_closed()` 之前，关闭后在 reconnect assignment 之前。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3380-3399]

### 3.2 红/绿控制与边界

独立关闭探针的红/绿控制输出为 `closed_without_poll=0 closed_after_poll=1`、`closed_after_pumped_backoff=1`、`BACKOFF_RED_EXIT=1 CONTROL_EXIT=0`：[BASH:`backoff_close_probe.exe`; `backoff_close_probe_control.exe`: red exit 1, control exit 0]。该探针证明“泵操作”是判定敏感点，但它是独立验证工件，不是完整 GUI 重连 socket 时序。

现有结构测试要求 slice loop、`PollEvent` 和 `all_closed` 顺序：[READ:F:\rtsc\tests\test_ui.cpp:2968-2994]。该测试没有断言 `kClose` 实际从 Win32 queue 到达，也没有断言 transport 未被重建；完整人工 Alt+F4/网络重连时序仍未验证。[READ:F:\rtsc\docs\spec\batch941-audit-a.md:204-213]

### 3.3 非关闭事件副作用

`while (w->PollEvent(backoff_event))` 会把一个窗口的所有排队事件抽干，但分支只对 `kClose` 做动作；`kUiCommand`、键盘、鼠标等事件在退避段没有转发、重放或保存。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3380-3396] 正常主循环会逐项处理 `kClose`、SAS/Pause、断开、全屏等事件；退避段没有同等分发逻辑。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3791-3840]

本轮没有独立需求或执行红证证明“退避期间非关闭事件必须保留”，故不把它升级为已证实产品缺陷；但从队列所有权看，这是实现副作用，当前 A 只能**局部盖章**。最小返工方案：抽出只泵 native close 的接口，或让退避阶段保存并在恢复后重放非关闭事件；同时增加一条排队 `kUiCommand`/输入事件不丢失的测试。若产品契约明确退避时必须丢弃输入，则应在接口注释和测试中固定该契约，避免隐式丢弃。

## 4. B：静态通道重绑与旧映射清理

### 4.1 新 ID 解析、handler 注册与发送闭包

初次连接后，`rebind_static_channels` 读取 `ChannelIdForName(kNameRdpdr/Cliprdr/Rdpsnd)`，对缺失值使用已有 fallback，并分别 `RegisterChannel` 三个 handler。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2354-2403]

重连成功顺序为：`client.Reconnect` 成功 → `reconnect_schedule.Reset()` → `rebind_static_channels()` → 旧客户端对象 Reset/Start。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3440-3484] 因而 helper 确实在重连成功路径执行，且在静态客户端 Reset/Start 前更新 handler。

发送 lambda 捕获 `channel_rdpdr`、`channel_cliprdr`、`channel_rdpsnd` 的引用；每次调用读取变量当前值，而不是复制初次连接的 ID。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2058-2072]、[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2096-2110]、[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2254-2262]。这部分对“新会话发送必须使用新 ID”的局部要求盖章。

### 4.2 旧映射并未删除

helper 所谓“清理旧 binding”实际调用 `client.RegisterChannel(old_id, std::function<...>{})`。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2360-2377] `Client::RegisterChannel` 只是转发到 `ConnectionDriver::SetChannelHandler`。[READ:F:\rtsc\include\rtsc\client\client.h:84-92] `SetChannelHandler` 无条件执行 `channel_handlers_[channel_id] = std::move(handler)`；传入空 function 只留下一个存在但不可调用的 key，并不 erase。[READ:F:\rtsc\include\rtsc\security\connection_driver.h:134-152]

路由端先 `find(sd.channel_id)`，只有 key 存在且 function 非空才调用；旧 key 因为空 function 不会触发 handler，但仍留在 map 中。[READ:F:\rtsc\src\security\connection_driver.cpp:381-409] 所以“旧 ID 不再调用”局部成立，“旧映射已清理”不成立；多次 ID 变化时 map 会累积 tombstone key。

当前测试只在 helper 文本中计数三处空 `std::function` 并确认 `ChannelIdForName` 存在，不观察 map key 集合、旧 ID 投递和新 ID 投递。[READ:F:\rtsc\tests\test_ui.cpp:2874-2915] 因此该测试不能证明旧映射删除，且变异为“空赋值而非 erase”时仍会通过，测试强度不足。

独立静态通道模型红/绿输出为 `new_id=2004 delivered=0`、`new_id=2004 delivered=1`、`STATIC_RED_EXIT=1 CONTROL_EXIT=0`：[BASH:`static_channel_reconnect_probe.exe`; `static_channel_reconnect_probe_control.exe`: red exit 1, control exit 0]。它证明未重绑时新 ID 不路由、显式注册后可路由；它不证明当前 GUI helper 的旧 key 已删除，因此不能覆盖本节反对项。

### 4.3 B 返工方案与未验证边界

最小返工方案之一：新增 `EraseChannelHandler(uint16_t)`/`UnregisterChannel`，helper 对旧 ID 调用真实 erase，再注册当前 ID；另一方案是明确规定 `SetChannelHandler(id, empty)` 语义为 erase，并在 driver 内实现 erase。测试必须用 old/new 两组 ID，断言 old key 不存在（或可观察的 map size/lookup 状态）、old 投递不触发、new 投递触发；还要覆盖新 ID 与旧 ID 相同的覆盖路径。

当前内置 server 按请求顺序生成 `1004+i`，不能证明真实 peer 在第二会话一定改变静态 ID。[READ:F:\rtsc\src\server\server.cpp:1428-1487] 真实异 ID 第二次连接、真实静态通道入站/出站均为**未验证**。[READ:F:\rtsc\docs\spec\batch941-audit-a.md:83-109]

## 5. C1/C2 交叉复核结论

搭档 AI-2 的复核工件已读取：[READ:F:\rtsc\docs\spec\batch941-review-2.md:16-27]、[READ:F:\rtsc\docs\spec\batch941-review-2.md:42-90]。本轮没有与其结论分歧：C1 只对 `DrdynvcClient` 内部传播局部盖章，不能广义声称所有调用方传播；C2 control/Create 局部路径可盖章，但 ADD_DEVICE 异步提交、GUI 计数、control CHANNEL_CREATED 失败和 CloseChannel false 均反对。

### 5.1 C1 底层与直接调用方

`SendPdu` 在无 sender 或可靠回调拒绝任一 chunk 时返回 false；全部 chunk 接受才返回 true。[READ:F:\rtsc\src\channel\drdynvc_client.cpp:539-549] CAPS、server CREATE、client CREATE、SendChannelData、CloseChannel 都在本地状态提交前检查该结果。[READ:F:\rtsc\src\channel\drdynvc_client.cpp:232-259]、[READ:F:\rtsc\src\channel\drdynvc_client.cpp:312-339]、[READ:F:\rtsc\src\channel\drdynvc_client.cpp:456-500]、[READ:F:\rtsc\src\channel\drdynvc_client.cpp:503-537]。这部分局部盖章。

广义调用方仍有缺口：RDPEI `SendSndin` 为 void，直接丢弃 `SendChannelData` bool，Version/Formats/OpenReply/DataIncoming/Data 调用继续更新状态或计数。[READ:F:\rtsc\src\channel\rdpei_client.cpp:126-133]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:168-192]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:194-243]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:308-317] RDPGFX 的 `OnChannelCreateAccepted`/`OnChannelCreated` 忽略 `SendCapsAdvertise()`，`OnEndFrame` 忽略 `SendFrameAcknowledge()`。[READ:F:\rtsc\src\channel\rdpgfx_client.cpp:52-110]、[READ:F:\rtsc\src\channel\rdpgfx_client.cpp:164-204] DisplayControl 的 `OnChannelData` 忽略 `SendPending()`，且 helper 在发送前清 pending，失败不会恢复。[READ:F:\rtsc\src\channel\display_control_client.cpp:47-61]、[READ:F:\rtsc\src\channel\display_control_client.cpp:105-119]

返工边界：若本批只承诺底层五入口，则必须在报告和接口注释中明确“caller propagation 不在范围”；若承诺“可靠 false 沿所有调用方传播”，则至少要为 RDPEI、RDPGFX、DisplayControl 定义失败状态/重试/计数契约并各有直接失败测试。当前不能盖广义章。

### 5.2 C2 异步 ADD_DEVICE 与 GUI 假成功

`AddDevice` 在 control announce 和 CREATE 请求成功后写入两个 map、设置 `last_device_channel_` 并返回 true；此时尚未收到 CREATE_RSP，也尚未发送 ADD_DEVICE。[READ:F:\rtsc\src\channel\rdpusb_client.cpp:328-354] ADD_DEVICE 只在后续 `OnChannelCreated` 构造和发送。[READ:F:\rtsc\src\channel\rdpusb_client.cpp:87-135]

GUI 将 `AddDevice(action.info)` 的同步 true 直接转为 `usb_devices_added_count++`、本帧新增计数和“remote peer can access”提示。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3598-3622] 因而现有 `rdpusb_client_add_device_send_failure_rolls_back_open_channel` 在之后喂 CREATE_RSP 的测试，只证明 client map/provider 的局部回滚，不能证明 GUI 计数没有先发生。[READ:F:\rtsc\tests\test_rdpusb.cpp:1791-1834]

最小返工：让 GUI 只消费 `OnDeviceAdded`/confirmed-add 事件，或把 `AddDevice` 改成明确的“排队”结果并另设异步完成回调；成功计数只能在 ADD_DEVICE reliable send 成功、本地提交完成后发生。失败则必须定义动态通道关闭失败时的保留/重试/销毁策略。

control `CHANNEL_CREATED` 回包失败时直接 return，`started_` 仍为 true、state 仍是 `kCapabilityExchange`、control id 仍非零；`Start()` 的 started 门禁阻止同对象重试。[READ:F:\rtsc\src\channel\rdpusb_client.cpp:76-100]、[READ:F:\rtsc\include\rtsc\channel\rdpusb_client.h:72-79] 现有三条 C2 测试覆盖 control announce、CREATE、ADD_DEVICE，但没有覆盖 control CHANNEL_CREATED 回包失败。[READ:F:\rtsc\tests\test_rdpusb.cpp:1737-1834]

ADD 回滚先删 map 再调用 `CloseChannel`，忽略 bool；RemoveDevice 同样忽略 close 结果；IO_CONTROL overflow 也调用 CloseChannel 后直接返回。[READ:F:\rtsc\src\channel\rdpusb_client.cpp:121-130]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:381-390]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:478-484]。若 reliable close 被拒绝，`DrdynvcClient::CloseChannel` 在状态提交前返回 false，故远端 open 状态可能残留。[READ:F:\rtsc\src\channel\drdynvc_client.cpp:503-537] 该边界当前无执行红证，标为“源码反对、执行未验证”。

## 6. 只读验证与变异状态

已执行的只读探针/现有二进制结果：

- 关闭探针红、控制绿：`BACKOFF_RED_EXIT=1 CONTROL_EXIT=0`。[BASH:`backoff_close_probe.exe`; `backoff_close_probe_control.exe`]
- 静态通道模型红、控制绿：`STATIC_RED_EXIT=1 CONTROL_EXIT=0`。[BASH:`static_channel_reconnect_probe.exe`; `static_channel_reconnect_probe_control.exe`]
- C1 探针红、控制绿：`reported_success=1 wire_delta=0 pending=0`，随后 `reported_success=1 accepted=1`，`C1_RED_EXIT=1 CONTROL_EXIT=0`。[BASH:`drdynvc_reliable_failure_probe.exe`; `drdynvc_reliable_success_control.exe`]
- C2 探针红、控制绿：`reported_success=1 device_count=1 accepted_delta=0 pending_channels=1`，随后 `reported_success=1 device_count=1 accepted=2`，`C2_RED_EXIT=1 CONTROL_EXIT=0`。[BASH:`rdpusb_announce_failure_probe.exe`; `rdpusb_announce_success_control.exe`]
- 当前已有 Debug 可执行文件影响套件：UI `132 tests, 738 checks, 0 failing`；RDPUSB `139 tests, 738 checks, 0 failing`；Client `59 tests, 335 checks, 0 failing`；RDPEI `12 tests, 95 checks, 0 failing`；RDPGFX `77 tests, 556 checks, 0 failing`。[BASH:Debug suite executables: all five exit 0 with outputs above]

这些运行没有执行构建，不能证明当前源码与可执行文件一致；`C0` 当前树重编、当前影响套件从当前树重建后的结果，以及“改坏源码→编译→测试红→恢复→测试绿”的完整变异回放均为**未验证**。共享 build 安静前禁止补跑。[READ:F:\rtsc\.opencode\plan.md:191-198]

## 7. 全程反思（结论前）

| 检查项 | 结论 | 偏差 | 纠正措施 | 证据 |
|---|---|---|---|---|
| 强制上下文和历史工件 | 四个 `.opencode` 文件、A 报告、当前源码、测试均已读取 | 历史文件包含大量旧批次记录，不能替代当前树验证 | 只把当前源码行号和本轮命令作为新鲜依据；历史只用于 build 门禁与方法约束 | [READ:F:\rtsc\.opencode\plan.md:191-198] |
| A 关闭处理 | `PollEvent` 在 close 检查前，Win32 WM_CLOSE 会置 closed | 完整 GUI/网络时序未运行；非 close 事件丢失未由需求钉住 | A 标记局部盖章；完整时序和非 close 事件保留列未验证/边界反对 | [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3380-3399] |
| B 新 ID 绑定 | 新 ID 读取、handler 注册、发送引用和成功调用均已核对 | 真实 peer 异 ID 二次连接未运行 | 只盖局部新 ID 路径；旧 key 未 erase 明确反对 | [READ:F:\rtsc\tools\rtsc_gui\main.cpp:2354-2403] |
| B 旧映射清理 | 空 function 赋值不等于 erase | 现有结构测试只检查文本，不检查 map | 给出 Unregister/erase 最小返工与 old/new fake 测试要求 | [READ:F:\rtsc\include\rtsc\security\connection_driver.h:139-152] |
| C1/C2 交叉复核 | 与 AI-2 review-2 结论一致 | caller 异步失败尚无完整执行探针 | 分离底层局部盖章与广义反对；C2 强调 GUI 早计数 | [READ:F:\rtsc\docs\spec\batch941-review-2.md:42-90] |
| 变异/C0 | 只读控制探针和已有二进制均有输出 | 未重编、未做当前树完整变异 replay | 明确列为未验证，不将旧日志升级为当前树证据 | [BASH:四组 probe red/control；Debug suites exit 0] |

教训：重连审计必须分别验证“新绑定建立”和“旧绑定删除”；异步 API 的同步 true 只代表请求排队，不代表远端提交成功；资源回滚若忽略 close 的 bool，局部 map 清理会掩盖远端残留。后续验收应先列状态提交点、异步确认点、GUI 消费点和每个失败出口，再为每个点安排可归因变异。

## 8. 给 parent 的最终报告

本复核**不批准 A/B/C1/C2 整体盖章**：A 仅对退避关闭及时响应局部盖章，非关闭事件消费副作用未验证且实现边界反对；B 新 ID 注册/发送局部盖章，但旧静态 handler key 未 erase，明确反对；C1 仅 `DrdynvcClient` 内部五入口传播盖章，所有直接调用方广义传播反对；C2 control/Create 局部失败盖章，ADD_DEVICE 异步 GUI 早报成功、control CHANNEL_CREATED 失败卡状态、CloseChannel false 资源分叉明确反对。真实 peer/WinUSB、当前树 C0、完整变异 replay 均未验证。

## 9. 最终双向磋商逐项裁决

本节是与 AI-2 的最终双向磋商结果；五项均为**同意 AI-2、无足够证据反驳**。因此未把任何未解决项升级为整体盖章。

### 9.1 C1 上层消费方：同意反对广义盖章

`DrdynvcClient` 内部 `SendPdu` 到 CAPS、服务端 CREATE、客户端 CREATE、数据和 CLOSE 的局部传播仍可盖章：[READ:F:\rtsc\src\channel\drdynvc_client.cpp:232-259]、[READ:F:\rtsc\src\channel\drdynvc_client.cpp:312-339]、[READ:F:\rtsc\src\channel\drdynvc_client.cpp:456-500]、[READ:F:\rtsc\src\channel\drdynvc_client.cpp:503-549]。

但“所有直接调用方都传播 reliable false”不能盖章：RDPEI `SendSndin` 为 void 且丢弃 `SendChannelData` 返回值，其 Version/Formats/OpenReply/DataIncoming/Data 调用继续推进或计数：[READ:F:\rtsc\src\channel\rdpei_client.cpp:126-133]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:168-192]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:194-243]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:308-317]。RDPGFX 的异步建立/帧确认路径忽略发送 helper 的 bool：[READ:F:\rtsc\src\channel\rdpgfx_client.cpp:52-110]、[READ:F:\rtsc\src\channel\rdpgfx_client.cpp:164-204]。DisplayControl 直接忽略 `SendPending()`，且发送前清 pending，失败不恢复：[READ:F:\rtsc\src\channel\display_control_client.cpp:47-61]、[READ:F:\rtsc\src\channel\display_control_client.cpp:105-119]。

返工清单：明确本批是否只承诺五个底层入口；若承诺全调用方，则为 RDPEI 增加可观测 bool/失败状态，为 RDPGFX 和 DisplayControl 定义失败后的状态、重试或计数契约，并分别添加可靠 sender=false 的直接测试。当前这些调用方的失败后语义执行验证为 W5 未验证，不能据此盖章。

### 9.2 C2 异步 ADD_DEVICE 与 GUI 计数：同意反对

`AddDevice` 的同步 `true` 发生在 control announce、CREATE 请求成功并写入本地 map 之后；真实 `ADD_DEVICE` 要等异步 CREATE_RSP 后才在 `OnChannelCreated` 发送：[READ:F:\rtsc\src\channel\rdpusb_client.cpp:328-354]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:87-135]。GUI 却在 `AddDevice(action.info)` 返回 true 后立即递增 `usb_devices_added_count`/本帧计数并打印“remote peer can access”：[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3598-3622]。

现有测试在先观察 `AddDevice` 返回 true 后才注入 CREATE_RSP，因此只验证之后的本地回滚和 provider 未通知；它没有覆盖 GUI 计数已经发生的时序：[READ:F:\rtsc\tests\test_rdpusb.cpp:1791-1834]。没有足够证据反驳该异步成功语义反对项。

返工清单：引入 confirmed-add/provider 事件作为 GUI 唯一成功源，或把 `AddDevice` 明确改为“请求已排队”并由异步完成回调递增 GUI 计数；只有 `ADD_DEVICE` reliable send 成功且本地提交完成后才打印 redirected/privacy success。

### 9.3 C2 `CloseChannel` false：同意反对

ADD_DEVICE 失败回滚、RemoveDevice 和 IO_CONTROL overflow 都调用 `CloseChannel` 后忽略其返回值：[READ:F:\rtsc\src\channel\rdpusb_client.cpp:121-130]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:381-390]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:478-484]。`DrdynvcClient::CloseChannel` 在 reliable sender 拒绝时于本地 open/pending/closing/abandoned 状态修改前返回 false：[READ:F:\rtsc\src\channel\drdynvc_client.cpp:503-537]。因此本地 USB map/provider 可能已经删除，而远端 DVC 仍保持 open；该状态分叉是源码级反对，具体 close-false 执行红证本轮未验证。[READ:F:\rtsc\docs\spec\batch941-review-2.md:82-84]

返工清单：对 close 失败定义保留本地状态、重试、显式 orphan 诊断或强制 session reset 的契约；增加 reliable close=false 测试，分别覆盖 ADD rollback、RemoveDevice 和 overflow。

### 9.4 C2 control `CHANNEL_CREATED` 恢复：同意反对

控制 DVC 的 `CHANNEL_CREATED` 回包发送失败会直接 return，保留 `started_ == true`、`state_ == kCapabilityExchange` 和非零 control id：[READ:F:\rtsc\src\channel\rdpusb_client.cpp:76-100]。`Start()` 受 `started_` 门禁约束，不能在同一对象上自动重试：[READ:F:\rtsc\include\rtsc\channel\rdpusb_client.h:72-79]。现有三条 C2 测试覆盖 AddDevice 阶段的 control/Create/ADD_DEVICE 失败，不覆盖该更早的 CHANNEL_CREATED 回包失败：[READ:F:\rtsc\tests\test_rdpusb.cpp:1737-1834]。

返工清单：失败时清除控制会话状态并关闭/标记 control DVC，或引入显式可重试状态/恢复 API；测试断言 `started`、state、control id、ready 和 retry 行为。当前无足够证据推翻该反对。

### 9.5 B 旧静态 handler：同意“需要 true erase”反对

重绑 helper 对旧 ID 写入空 `std::function`：[READ:F:\rtsc\tools\rtsc_gui\main.cpp:2354-2400]。`SetChannelHandler` 只是 `channel_handlers_[channel_id] = std::move(handler)`，不删除 map key：[READ:F:\rtsc\include\rtsc\security\connection_driver.h:134-152]。路由仍会找到旧 key，但因 function 为空而不调用：[READ:F:\rtsc\src\security\connection_driver.cpp:381-409]。现有测试只检查三处空赋值和新 ID 查找，不检查旧 key 删除或 old/new 投递：[READ:F:\rtsc\tests\test_ui.cpp:2874-2915]。

返工清单：新增 `UnregisterChannel`/`EraseChannelHandler` 并在 helper 使用，或明确实现空 handler 即 erase；补 old/new fake-map 测试，断言 old key 不存在、old 投递不触发、new 投递触发。真实 peer 异 ID 二次连接仍 W5 未验证，不能以当前固定 ID server 代替。[READ:F:\rtsc\src\server\server.cpp:1428-1487]
