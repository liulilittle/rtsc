# Batch 941 — 独立复核 AI-2（C1/C2）

## 1. 复核范围与证据纪律

角色范围：只复核 C1（DVC reliable-send `false` 的返回值传播、所有直接消费方）和 C2（RDPUSB control/Create/ADD_DEVICE/Close 失败时的状态、资源、maps、provider、计数）。另记录搭档互审发现的 B 静态通道旧映射问题，作为交叉盲区，不重新审计 A。

已读取：

- `.opencode/.gitignore`、`discover.md`、`memory.md`、`plan.md`、`process.md`（四文件目录与内容由 [READ:F:\rtsc\.opencode:1-100]、[READ:F:\rtsc\.opencode\discover.md:1-320]、[READ:F:\rtsc\.opencode\memory.md:1-537]、[READ:F:\rtsc\.opencode\plan.md:188-199]、[READ:F:\rtsc\.opencode\process.md:1-267] 覆盖）。
- A 组报告 [READ:F:\rtsc\docs\spec\batch941-audit-a.md:113-181]、[READ:F:\rtsc\docs\spec\batch941-audit-a.md:204-227]。
- 当前 C1/C2 产品实现和头文件：[READ:F:\rtsc\src\channel\drdynvc_client.cpp:253-549]、[READ:F:\rtsc\include\rtsc\channel\drdynvc_client.h:60-209]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:76-390]、[READ:F:\rtsc\include\rtsc\channel\rdpusb_client.h:36-172]。
- 当前影响测试：[READ:F:\rtsc\tests\test_rdpusb.cpp:1280-1378]、[READ:F:\rtsc\tests\test_rdpusb.cpp:1737-1834]。

共享 `build` 目录仍存在并发风险；`.opencode/plan.md` 明确记录共享构建因并发 MSBuild 产生过 `LNK1104`，在安静前关闭构建 [READ:F:\rtsc\.opencode\plan.md:191-198]。本轮没有运行 build/clean，也没有修改产品源码、测试断言或审计红证；因此本工件本身没有新增产品编译结果，C0 的本轮独立重跑标为**未验证**。已有批 941 探针构建、红证、控制绿证和影响套件结果仅按 A 报告引用，不冒充本轮重跑 [READ:F:\rtsc\docs\spec\batch941-audit-a.md:204-211]。

## 2. 结论总表

| 项目 | 结论 | 盖章状态 |
|---|---|---|
| C1：`DrdynvcClient` 内部 `SendPdu` → 5 个内部入口 | `false` 已传播到 CAPS、服务端 CREATE 响应、客户端 CREATE、数据、CLOSE；失败前不提交相应本地状态的主要路径有证据 | **局部盖章** |
| C1：沿所有直接调用方传播 | RDPEI `SendSndin` 仍为 `void` 并丢弃 `SendChannelData` 返回值；RDPGFX 异步回调和 DisplayControl pending 发送也未把失败继续传给上层状态机 | **反对广义盖章** |
| C2：control `ADD_VIRTUAL_CHANNEL` 失败 | `AddDevice` 返回 false，设备仍由局部 `unique_ptr` 持有，maps/provider/计数未提交；对应测试覆盖 | **局部盖章** |
| C2：DVC `CreateChannel` 失败 | `CreateChannel` 返回 0、删除 pending；`AddDevice` 返回 false，未写入 devices/maps；对应测试覆盖 | **局部盖章** |
| C2：异步 `ADD_DEVICE` 失败 | 当前回滚删除本地 map/设备且不通知 provider，但关闭 DVC 的返回值被忽略；远端可能仍 open | **反对** |
| C2：GUI 成功计数/隐私提示 | GUI 在 `AddDevice`（仅提交 control announce + CREATE pending）返回 true 后立即计数并打印 redirected，早于异步 ADD_DEVICE 成功 | **反对** |
| C2：control `CHANNEL_CREATED` 回包失败 | `started_` 和 `kCapabilityExchange` 保留，control channel 仍记录为 open；无重试/回滚，后续 `Start()` 被 started 门禁挡住 | **反对** |
| C2：CloseChannel false 的资源一致性 | ADD 回滚、RemoveDevice、IO_CONTROL overflow 均忽略 `CloseChannel` 返回值；本地状态和远端 DVC 可能分叉 | **反对/边界未执行验证** |

## 3. C1：DVC reliable false 的逐入口复核

### 3.1 `SendPdu` 根和 `DrdynvcClient` 五入口

1. `SendPdu` 在无 sender 时返回 false；reliable callback 任一 chunk 返回 false 时立即返回 false；全部 chunk 完成才返回 true [READ:F:\rtsc\src\channel\drdynvc_client.cpp:539-549]。
2. CAPS 响应只有 `SendPdu` 成功后才增加 `caps_response_count_`、置 `caps_done_` 并通知 listener；失败直接 return [READ:F:\rtsc\src\channel\drdynvc_client.cpp:232-259]。
3. 服务端发起 CREATE 请求只有回复 PDU 发送成功后才把 id 放入 `open_channels_` 并通知接受；失败直接 return [READ:F:\rtsc\src\channel\drdynvc_client.cpp:312-339]。
4. 客户端 `CreateChannel` 先放入 pending，发送失败后 erase 并返回 0；成功才增加 request 计数 [READ:F:\rtsc\src\channel\drdynvc_client.cpp:456-470]。
5. `SendChannelData` 逐 PDU检查 `SendPdu`，任一失败返回 false [READ:F:\rtsc\src\channel\drdynvc_client.cpp:473-500]。
6. `CloseChannel` 先检查 id，再发送 CLOSE；发送失败在 `open_channels_`/`pending_`/`closing_`/`abandoned_creates_` 变更之前返回 false [READ:F:\rtsc\src\channel\drdynvc_client.cpp:503-537]。

以上六点（根函数 + 五入口）对本批 C1 的底层接口传播成立。测试逐项对应：数据单 chunk、CAPS、服务端 CREATE、部分分片、客户端 CREATE、CLOSE 失败分别位于 [READ:F:\rtsc\tests\test_rdpusb.cpp:1280-1378]。A 组保存的原始 P 红证是可靠 sender 拒绝时 `reported_success=1 wire_delta=0`，控制组为 accepted wire chunk [READ:F:\rtsc\evidence\batch941-audit-a\drdynvc_reliable_failure_probe.cpp:23-42]、[READ:F:\rtsc\evidence\batch941-audit-a\drdynvc-ascii.log:3-7]；A 报告记录同一红/绿结果 [READ:F:\rtsc\docs\spec\batch941-audit-a.md:123-139]。

### 3.2 直接消费方全扫：广义“所有调用方”不能盖章

本轮未接受“C1 已沿所有调用方传播”的广义结论，原因如下：

- RDPEI 的 `SendSndin` 声明和实现仍为 `void`，仅调用 `transport_->SendChannelData(channel_id_, pdu)`，返回值被丢弃 [READ:F:\rtsc\src\channel\rdpei_client.cpp:126-133]。其 Version、Formats、OpenReply（多个分支）以及 DataIncoming/Data 的调用点都继续执行或更新计数，不观察发送失败 [READ:F:\rtsc\src\channel\rdpei_client.cpp:168-192]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:194-243]、[READ:F:\rtsc\src\channel\rdpei_client.cpp:308-317]。这不是 C1 五入口内部传播的反证，但确实反驳“所有直接调用方已传播”。
- RDPGFX 的四个公开发送 helper 本身返回 false，但 `OnChannelCreateAccepted`、`OnChannelCreated` 忽略 `SendCapsAdvertise()` 的返回值；`OnEndFrame` 也忽略 `SendFrameAcknowledge()` 的返回值 [READ:F:\rtsc\src\channel\rdpgfx_client.cpp:52-110]、[READ:F:\rtsc\src\channel\rdpgfx_client.cpp:164-204]。失败后的 channel/ready/诊断状态是否需要转入错误态，本轮没有执行态探针，标为**未验证**，但调用方传播不完整是源码已证事实。
- DisplayControl 的 `OnChannelData` 直接调用 `SendPending()` 而忽略 bool；`SendPending` 还在发送前清空 pending，发送失败后没有恢复 pending [READ:F:\rtsc\src\channel\display_control_client.cpp:47-61]、[READ:F:\rtsc\src\channel\display_control_client.cpp:105-119]。这属于同类可靠失败消费边界，现有 C1 测试没有覆盖。
- RDPUSB 的 `SendControl`/`SendOnChannel` 已返回并传递 bool；C2 的 control、ADD、completion、IO_CONTROL 关键位置使用了该 bool，但关闭清理处的返回值处理仍不完整，见第 4 节 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:87-135]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:317-325]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:381-390]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:455-511]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:844-874]。

**C1 复核盖章：**“底层 `DrdynvcClient` 五入口传播”盖章；“C1 reliable false 沿所有 RETURN/调用方传播”反对。最小返工边界是先把 RDPEI `SendSndin` 改成可观测 bool 或明确的失败状态机，并给 RDPGFX/DisplayControl 的异步调用方定义失败后的状态/重试契约；不能用当前五个 Drdynvc 单元测试替代这些调用方验证。

## 4. C2：RDPUSB 失败路径的状态、资源、maps、provider、计数

### 4.1 control announce 失败

`AddDevice` 先打开设备；`SendControl(ADD_VIRTUAL_CHANNEL)` 失败时立即返回 false，局部 `unique_ptr` 析构释放设备，没有递增 `add_virtual_channel_count_`，也没有写入 `devices_`/`channel_to_device_` 或通知 provider [READ:F:\rtsc\src\channel\rdpusb_client.cpp:328-339]。测试覆盖 `device_count=0`、计数、pending、last channel、provider [READ:F:\rtsc\tests\test_rdpusb.cpp:1737-1764]。该局部路径可盖章；真实 WinUSB 打开失败和真实控制通道写失败未做端到端验证 [READ:F:\rtsc\docs\spec\batch941-audit-a.md:213-213]。

### 4.2 Create 发送失败

`CreateChannel` 失败返回 0；`AddDevice` 在此处返回 false，尚未把设备写入两个 map，且 `next_usb_device_` 只在 channel id 非零后递增 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:340-354]。测试以第一次 reliable send 接受 control announce、第二次拒绝 CREATE，检查返回 false、device_count=0、pending=0、last channel=0 [READ:F:\rtsc\tests\test_rdpusb.cpp:1766-1789]。该局部路径可盖章。

### 4.3 ADD_DEVICE 是异步提交：当前成功语义与 GUI 计数倒置

`AddDevice` 在发送 control announce 和 CREATE 后就把 `Device` 写入 `devices_`、把 channel 写入 `channel_to_device_`、设置 `last_device_channel_`，随后立即返回 true；此时 CREATE_RSP 尚未到达，ADD_DEVICE 尚未发送 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:328-354]。真正的 ADD_DEVICE 只在之后的 `OnChannelCreated` 中构造并发送 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:87-121]。

GUI 将 `AddDevice(action.info)==true` 直接视为本帧已新增设备，递增 `usb_devices_added_count`、`usb_added_this_frame` 并打印“remote peer can access”隐私提示 [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3598-3622]。因此当前测试虽能在随后喂 CREATE_RSP、让 ADD_DEVICE 失败后断言 map 被删和 provider 未通知 [READ:F:\rtsc\tests\test_rdpusb.cpp:1791-1834]，却没有覆盖 GUI 计数；而且 GUI 成功计数已在异步失败发生前完成，不能撤销。

ADD_DEVICE 失败的当前回滚顺序为：先 erase `channel_to_device_` 和 `devices_`，清 `last_device_channel_`，再调用 `transport_->CloseChannel(channel_id)`，最后 return [READ:F:\rtsc\src\channel\rdpusb_client.cpp:121-135]。这里有两个独立反对点：

1. 本地 map/资源虽被撤销，但 `CloseChannel` 的 bool 被丢弃。若 close reliable send 失败，DVC 的 open 状态仍可能保留，形成远端通道与本地 USB 状态不一致 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:121-130]、[READ:F:\rtsc\src\channel\drdynvc_client.cpp:503-537]。
2. `provider_->OnDeviceAdded` 只在 ADD_DEVICE 成功后调用，失败不通知 provider，这一局部契约是正确的；但 GUI 自己的计数/提示不依赖 provider，仍会产生用户可见假成功 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:131-135]、[READ:F:\rtsc\tools\rtsc_gui\main.cpp:3608-3622]。

**C2 ADD_DEVICE 结论：反对盖章。** 最小返工需先定义提交点：要么让 `AddDevice` 只返回“请求已排队”并由确认回调/事件驱动 GUI 计数；要么提供 `OnDeviceAdded`/`OnDeviceAnnouncementConfirmed` 的单一成功源，GUI 只在 ADD_DEVICE reliable send 成功且本地提交完成后计数。失败时必须让 close 失败可观测，并定义通道仍 open 时的重试/保留/销毁策略；不能只 erase map 后忽略 close bool。

### 4.4 control `CHANNEL_CREATED` 发送失败

控制 DVC 建立后，`OnChannelCreated` 构造 CHANNEL_CREATED 并调用 `SendControl`；失败直接 return，`state_` 尚未改为 Ready [READ:F:\rtsc\src\channel\rdpusb_client.cpp:87-100]。但此时 `control_channel_` 仍为非零、`started_` 仍为 true、状态停在 `kCapabilityExchange`；`Start()` 的 `if (started_) return` 使同一对象不能自动重试 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:76-81]、[READ:F:\rtsc\include\rtsc\channel\rdpusb_client.h:72-79]。现有 control-failure 测试是在 `AddDevice` 阶段，未覆盖这个更早的 channel-created 回包失败分支 [READ:F:\rtsc\tests\test_rdpusb.cpp:1737-1764]。

**结论：反对。** 最小返工是失败时清除控制会话状态并关闭/标记 control DVC，或让 `Start`/显式恢复接口可再次创建；同时新增测试断言 `started=false` 或明确的 retry state、`ready=false`、control id/transport 状态和 provider 不变。

### 4.5 RemoveDevice、IO_CONTROL overflow 的 CloseChannel 失败

物理移除路径调用 `CloseChannel` 后无论 bool 结果如何都 erase channel map、erase device、通知 provider [READ:F:\rtsc\src\channel\rdpusb_client.cpp:381-390]。IO_CONTROL 输出超限路径同样调用 `CloseChannel` 后直接 return，只有本地 overflow 计数增加 [READ:F:\rtsc\src\channel\rdpusb_client.cpp:478-484]。这两处都没有测试 reliable close 拒绝时远端 DVC 是否仍 active，也没有定义本地先删还是等待远端 close 的契约，故状态/资源/maps/provider 的一致性为**未验证且当前源码反对**。

## 5. 交叉互审补充：B 旧静态映射清理

搭档 AI-1 的独立复核发现 B 实现的清理语义不足，本轮核实后同意其反对项：`SetChannelHandler` 只是给 map key 赋值，传入空 `std::function` 不会 erase key [READ:F:\rtsc\include\rtsc\security\connection_driver.h:134-143]。重绑 helper 对旧 id 赋空函数后再取新 id、注册新 handler [READ:F:\rtsc\tools\rtsc_gui\main.cpp:2354-2400]；路由仍能 find 旧 key，但因函数为空而不调用 [READ:F:\rtsc\src\security\connection_driver.cpp:381-409]。现有 test 只数 3 个空函数，不断言 key 被删除或旧 id 投递不触发 [READ:F:\rtsc\tests\test_ui.cpp:2874-2915]。

B 返工建议：提供真正的 `EraseChannelHandler`/`UnregisterChannel`，或在 driver 内把空 handler 赋值解释为 erase；增加 old-id/new-id fake map 测试，断言旧 id 不再存在且新 id 能投递。当前真实 peer 二次连接 id 变化仍未验证，A 报告也明确保留该边界 [READ:F:\rtsc\docs\spec\batch941-audit-a.md:83-109]。

搭档另提出退避中 `PollEvent` 会消费非 close 事件的候选。当前代码确实 drain 每个窗口队列，但只对 `kClose` 做动作 [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3380-3396]；本轮没有独立探针证明菜单/输入事件在退避期间必须保留，也没有把它纳入 C1/C2 结论，记为**未验证边界**。

## 6. 测试需求性、变异有效性与影响范围

### 6.1 需求性

- C1 六个新增测试分别锁住“不报告可靠失败”“CAPS 不 ready”“服务端 CREATE 不 active”“部分分片失败”“CREATE 不留 pending”“CLOSE 失败保留 open”，每条均直接作用于对应入口，而不是只扫描源码 [READ:F:\rtsc\tests\test_rdpusb.cpp:1280-1378]。
- C2 三个新增测试分别覆盖 control announce、CREATE、ADD_DEVICE 三个时序点，并检查 map、pending、last channel、provider 或计数 [READ:F:\rtsc\tests\test_rdpusb.cpp:1737-1834]。但第三条没有 GUI 计数，也没有 CloseChannel false 后 transport open 状态的可观测断言；因此它只能证明“本地回滚的一部分”，不能证明 C2 完整需求。

### 6.2 变异有效性

静态变异判定：

- 将 `SendChannelData` 忽略 `SendPdu` 返回值，会使可靠 sender failure、partial failure 两条断言失效；将 CAPS/CREATE/Close 入口的失败分支恢复为旧行为，会分别使 ready/open/pending/open-channel 断言失效。A 报告记录四组 probe 的 `BUILD_EXIT=0`、红证 `RED_EXIT=1`、控制 `CONTROL_EXIT=0` [READ:F:\rtsc\docs\spec\batch941-audit-a.md:24-27]、[READ:F:\rtsc\docs\spec\batch941-audit-a.md:123-139]。
- 将 C2 control/Create/ADD_DEVICE 的失败处理恢复为旧的忽略返回值，会分别让新增测试看到成功返回、残留 device/map 或 provider/add 计数；对应测试输入和断言位置见 [READ:F:\rtsc\tests\test_rdpusb.cpp:1737-1834]。
- 本轮没有重新改坏源码并构建变异体，原因是共享 build 尚未安静且用户明确禁止抢跑；因此变异的本轮独立 replay 为**未验证**。已有日志/报告不是本轮重新执行的替代品，不能据此声称本轮全绿。

### 6.3 影响套件与 C0

按源码依赖，C1/C2 影响主套件为 `rtsc_rdpusb_tests`（其中寄居 Drdynvc client 测试）以及直接消费 `DrdynvcClient` 的 `rtsc_rdpei_client_tests`、`rtsc_rdpgfx_client_tests`、`rtsc_display_control_client_tests`；C2 GUI 计数还影响 `rtsc_ui_tests`。A 报告提供的已运行结果包括 rdpusb 133/724、drdynvc 26/259、GUI 129/722 等 [READ:F:\rtsc\docs\spec\batch941-audit-a.md:204-211]，但由于当前工作树有后续 C1/C2 执行改动且共享 build 竞态，本复核没有把旧日志升级为当前树的 C0 证明。当前树的编译零错零警告和影响套件重跑均标为**未验证**。

## 7. 全程反思

| 检查项 | 结论 | 偏差 | 纠正措施 | 证据位置 |
|---|---|---|---|---|
| 四个 `.opencode` 文件、A 报告、源码、测试是否读取 | 已读取并逐路径追踪 | `Read` 对部分历史 `.log` 二进制拒绝直接展开 | 不把不可读日志当作新鲜证据，改用可读源码、测试、A 报告行号；日志结论标为已有记录 | [READ:F:\rtsc\docs\spec\batch941-audit-a.md:204-227] |
| C1 是否只看 `SendPdu` 而漏调用方 | 未漏；发现 RDPEI/RDPGFX/DisplayControl 消费边界 | 初轮可能把“底层五入口闭合”误写成“全调用方闭合” | 分离局部盖章和广义反对，逐一列出直接消费方 | [READ:F:\rtsc\src\channel\rdpei_client.cpp:126-133]、[READ:F:\rtsc\src\channel\rdpgfx_client.cpp:164-204] |
| C2 是否只看本地 map 而漏 GUI/远端资源 | 未漏；发现异步 GUI 先计数、Close false 分叉、control 回包失败卡状态 | 初始 C2 三测试容易给出“回滚完成”的过强印象 | 把 AddDevice 返回时序、GUI 计数和 Close bool 单独列为反对项 | [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3598-3622]、[READ:F:\rtsc\src\channel\rdpusb_client.cpp:121-130] |
| 变异是否先确认编译、红绿是否真实 | 现有报告有探针 BUILD/RED/CONTROL 记录；本轮未重跑 | 共享 build 竞态禁止本轮构建，不能声称当前树 C0/变异通过 | 明确区分已有批报告与本轮未验证；建议安静后由主代理执行影响套件和变异 replay | [READ:F:\rtsc\docs\spec\batch941-audit-a.md:24-27]、[READ:F:\rtsc\.opencode\plan.md:194-198] |
| 是否扩大到 A 或执行修复 | 未执行修复；A 仅记未验证候选 | 搭档提出 PollEvent 非 close 事件问题，但无 C1/C2 红证 | 保留为未验证边界，不作为本轮盖章/反对的产品结论 | [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3380-3396] |

教训：可靠发送的“底层 bool 已返回”不等于“调用方已消费”；异步 API 的同步 `true` 只能代表请求排队，不能代表远端提交；回滚还必须验证关闭操作本身的返回值，否则本地 map 清理可能掩盖远端资源残留。下一轮审计应先列出状态提交点、异步确认点和 GUI 消费点，再设计红证与变异，而不是只验证底层函数返回值。

## 8. 给 parent 的最终判定

**不批准 C1/C2 整体盖章。** C1 仅批准 `DrdynvcClient` 内部五入口传播；反对“所有调用方均传播”的说法，因 RDPEI 等直接消费方仍丢弃 bool。C2 的 control/Create 局部失败路径可批准，但 ADD_DEVICE 的异步提交、GUI 计数、control CHANNEL_CREATED 失败状态和 CloseChannel false 清理均反对。B 的旧 handler 清理也反对。真实 WinUSB/真实 peer、当前树 C0、当前树影响套件和本轮变异 replay均为未验证。
