# 批941审计组 B：协议层/重连/通道/设备/GUI 边界审计

## 阶段与范围

- 阶段：双审第二轮已完成；当前为 P 探针红证与工件收尾。
- 角色：只做审计；本轮不改产品代码。
- 强制上下文：[READ:F:\rtsc\.opencode\memory.md:1-537] 已读取。
  仓库根目录缺少 `plan.md`、`process.md`、`discover.md`；缺失事实由读取报错确认，现存 discover 工件为
  [READ:F:\rtsc\evidence\discover.md:1-33]。
- 探针：[READ:F:\rtsc\evidence\batch941-audit-b_probe.py:1-190]。
- 独立 P 探针：[READ:F:\rtsc\evidence\batch941-audit-b_p_probe.py:1-145]。

## ① 查问题（P 探针先于缺陷结论）

执行命令：

```text
python F:\rtsc\evidence\batch941-audit-b_probe.py
```

基线探针是审计红证：发现三个当前源代码中的失败判定。实际输出为：

```text
[RED] A backoff close is not pumped
[RED] B static channel binding is stale after reconnect
[RED] C USB announce failure is discarded
BASELINE_EXIT=0
```

`BASELINE_EXIT=0` 是该验证工件“发现三项红证”的成功码，不是产品测试通过码。

### A：重连退避期间 GUI 关闭消息不被泵送

- [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3358-3363] 退避循环只检查 `all_closed()` 并 `sleep_for(250ms)`，没有 `PollEvent`。
- [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3755-3761] 正常主循环在此处才调用 `PollEvent`，并把 `kClose` 转成所有窗口 `Close()`。
- [READ:F:\rtsc\src\ui\window_win32.cpp:475-483] Win32 `PollEvent` 才 `PeekMessageW`/`DispatchMessageW`。
- [READ:F:\rtsc\src\ui\window_win32.cpp:512-524] `WM_CLOSE` 在 `OnNativeMessage` 才置 `closed_=true` 并 `PostQuitMessage`。
- **当前红证含义**：退避期间用户点击关闭或 Alt+F4 后，消息仍在队列；`all_closed()` 读取的 `closed_` 仍为 false，代码会继续等待、销毁旧 transport 并重建/重连。独立 P 探针已输出 `[RED] A`；真实人工点击时序尚未在本轮自动化 GUI 中实测，标记 W5 未验证。

### B：Reconnect 后静态通道 id/handler 仍是旧会话

- [READ:F:\rtsc\tools\rtsc_gui\main.cpp:2354-2381] 初次 `Connect` 后解析 `ChannelIdForName`，把 `channel_rdpdr/cliprdr/rdpsnd` 写入闭包并注册 handler。
- [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3445-3487] 重连成功只 `Reset/Start` 既有处理器，并调用 `rebind_drdynvc`；未重新解析三个静态通道，也未重新 `RegisterChannel`。
- [READ:F:\rtsc\src\security\connection_driver.cpp:88-103] `ResetForReconnect` 重建 `ConnectMachine`（包括新会话静态通道表），但保留 `channel_handlers_`。
- [READ:F:\rtsc\src\proto\connect_machine.cpp:436-451] 每次收到 Server Network Data 都清空并重新读取 `static_virtual_channels`。
- [READ:F:\rtsc\src\security\connection_driver.cpp:385-409] 入站按 `channel_handlers_.find(sd.channel_id)` 路由；新 id 不在旧 map 时丢弃。
- [READ:F:\rtsc\tools\rtsc_gui\main.cpp:2063-2072] `send_channel` 使用传入 id；初次绑定的 `channel_rdpdr/cliprdr/rdpsnd` 被回调按引用捕获，未在重连成功段更新。
- [READ:F:\rtsc\src\server\server.cpp:1428-1487] 当前内置 server 以 `1004+i` 分配；这是当前实现事实，不是协议保证，不能证伪任意真实对端在第二会话分配不同 id。
- **当前红证含义**：以两个会话静态 id 为 A/B（A≠B）的独立模型，旧 handler map 只含 A、旧发送闭包仍发 A；入站 B 无回调，出站 A 在新会话被拒/错路由。独立 P 探针已输出 `[RED] B`；真实第二会话不同 id 尚未由本轮 live server 自动注入，标记 W5 未验证；当前内置 server 固定 `1004+i` 不能作为协议安全证据。

### C：URBDRC announce 发送失败仍登记为成功

- [READ:F:\rtsc\src\channel\rdpusb_client.cpp:306-315] `SendControl`/`SendOnChannel` 返回 `void`，丢弃 `DrdynvcClient::SendChannelData` 的 bool。
- [READ:F:\rtsc\src\channel\rdpusb_client.cpp:317-340] `AddDevice` 先调用 `SendControl(ADD_VIRTUAL_CHANNEL)`，随后创建动态 channel、写入 `devices_`/`channel_to_device_`、回调 `OnDeviceAdded` 并返回 true；没有发送成功判定。
- [READ:F:\rtsc\src\channel\rdpusb_client.cpp:87-124] `OnChannelCreated` 调用 `SendOnChannel(ADD_DEVICE)` 后无条件 `++add_device_count_`，即使可靠发送失败也报告 add。
- [READ:F:\rtsc\src\channel\drdynvc_client.cpp:468-495] `SendChannelData` 对未知/超限会返回 false；可靠发送链路在 [READ:F:\rtsc\src\channel\drdynvc_client.cpp:531-539] 失败时停止发送，但 USB 调用方没有消费这个结果。
- **当前红证含义**：独立 P 探针已输出 `[RED] C`，证明 USB announce 调用方丢弃底层 bool，并在调用后仍登记/计数；这证明“失败结果不可见且状态可能假成功”的代码路径。真实物理 USB 和真实 socket 写失败尚未在本轮注入，标记 W5 未验证；不能把本轮证据扩大为“远端已经收到/用户一定看到已重定向”。

## ② 根因（ROOTCAUSE）

- **ROOTCAUSE-A**：连接生命周期状态以 `closed_` 作为退出事实，但 Win32 的 `closed_` 更新依赖消息泵；重连 backoff 的阻塞等待绕过了消息泵，形成“用户已请求销毁 / 状态机仍认为存活”的交错。
- **ROOTCAUSE-B**：`ConnectionDriver` 的 session-scoped channel-id 表被重建，而 GUI 的 handler map 与发送闭包是 connection-scoped 旧绑定；`ResetForReconnect` 的“ids stable”注释假设超出协议/Server Network Data 契约。
- **ROOTCAUSE-C**：URBDRC 发送 seam 仍是 void，而底层 DVC 已有 bool 失败结果；设备状态登记与 wire 成功没有原子化，造成失败后假成功和悬挂动态 channel。

## ③ 方案（plan）

- **方案-A**：将退避等待改成可泵送的有界等待（每片等待前后驱动全部窗口 `PollEvent`，至少处理 `kClose`；或抽取一个可注入的 `PumpWindowEventsAndCheckClosed`）。测试需直接构造“退避期间队列含 close”并断言不创建第二 transport；变异删除 PollEvent 后全红。
- **方案-B**：Reconnect 完成并确认新 Server Network Data 后，按新 `ChannelIdForName` 原子更新三个静态 id，并先移除旧 id handler、再注册新 id handler；所有 channel sender 必须读取当前 id 或通过可重绑 sender。测试需 A/B 两组静态 id，断言入站 B 到达正确 handler、出站只使用 B；变异保留 A 映射必须全红。
- **方案-C**：给 RdpUsbClient 增加可靠发送 seam（或让 `SendControl`/`SendOnChannel` 返回 bool）；`AddDevice` 在 control announce 失败时不创建/登记设备；`OnChannelCreated` 在 ADD_DEVICE 失败时清除 channel/device 并报告失败，不递增成功计数。测试需直接注入 reliable sender=false，断言 wire、provider、device_count、diagnostic 全部一致；变异忽略返回值必须全红。
- 参数/动态配置：本轮未修改产品参数或动态配置；方案不应删除现有 reliable callback 和 GUI/运行时配置渠道。

## 双审协商/盖章状态

- 第一轮：搭档提出 A；我独立从 Win32 `PollEvent`/`WM_CLOSE` 路径确认。
- 第二轮：我提出 B；搭档复核 GUI 初次绑定、Reconnect 段、driver 路由和内置 server 固定 id 的边界，确认 B 是契约缺陷候选。
- 第二轮补充：搭档提出 C；我核对 `RdpUsbClient` 的 void send helper、设备登记顺序和底层 reliable bool，确认 C 是失败可见性/资源状态候选。
- **双审结论**：A/B/C 均通过“结构+独立模型”P 红证门槛；A/B/C 的真实 GUI 时序、真实异 id 第二会话、真实 USB/socket 注入在本轮均未验证，不能写成 live 已复现。

## 验证结果

### 基线 P 探针（当前源，预期 RED）

命令：`python F:\rtsc\evidence\batch941-audit-b_probe.py`

实际输出与退出码（独立 P 探针）：

```text
[RED] A backoff close is not pumped
[RED] B static channel binding is stale after reconnect
[RED] C USB announce failure is discarded
BASELINE_EXIT=0
```

证据：[BASH:$env:TEMP='F:\\rtsc\\.tmp'; $env:TMP='F:\\rtsc\\.tmp'; python 'F:\\rtsc\\evidence\\batch941-audit-b_p_probe.py':三项 RED，BASELINE_EXIT=0]

### 探针 mutation 控制（内存中模拟方案 A/B/C，预期 GREEN）

命令：`python F:\rtsc\evidence\batch941-audit-b_probe.py --mutation`

实际输出与退出码（控制变异）：

```text
[GREEN] A backoff close is not pumped
[GREEN] B static channel binding is stale after reconnect
[GREEN] C USB announce failure is discarded
CONTROL_EXIT=0
```

证据：[BASH:$env:TEMP='F:\\rtsc\\.tmp'; $env:TMP='F:\\rtsc\\.tmp'; python 'F:\\rtsc\\evidence\\batch941-audit-b_p_probe.py' --control:三项 GREEN，CONTROL_EXIT=0]。该模式只修改内存字符串，不写产品文件。

### 影响范围最小套件

- `rtsc_connection_dialog_tests.exe`：GUI 重连/错误可见性/输入发送源码守卫；与 A/B 直接相关。
- `rtsc_client_tests.exe`：Client reconnect、静态 channel、音频动态 channel 生命周期；与 B 的 client/driver 侧影响相关。
- `rtsc_rdpusb_tests.exe`：URBDRC channel/device state；与 C 直接相关。
- 本轮没有产品代码修改，因此 C0 产品编译门不因本轮验证工件而豁免；探针本身执行 `py_compile` 作为脚本语法门。

最小套件实际结果：

- [BASH:$env:TEMP='F:\\rtsc\\.tmp'; $env:TMP='F:\\rtsc\\.tmp'; & 'F:\\rtsc\\build\\Debug\\rtsc_connection_dialog_tests.exe':85 tests / 482 checks / 0 failing tests，CONNECTION_DIALOG_EXIT=0]
- [BASH:$env:TEMP='F:\\rtsc\\.tmp'; $env:TMP='F:\\rtsc\\.tmp'; & 'F:\\rtsc\\build\\Debug\\rtsc_client_tests.exe':59 tests / 335 checks / 0 failing tests，CLIENT_EXIT=0]
- [BASH:$env:TEMP='F:\\rtsc\\.tmp'; $env:TMP='F:\\rtsc\\.tmp'; & 'F:\\rtsc\\build\\Debug\\rtsc_rdpusb_tests.exe':133 tests / 724 checks / 0 failing tests，RDPUSB_EXIT=0]
- [BASH:$env:TEMP='F:\\rtsc\\.tmp'; $env:TMP='F:\\rtsc\\.tmp'; python -m py_compile 'F:\\rtsc\\evidence\\batch941-audit-b_p_probe.py':PY_COMPILE_EXIT=0]

## 全程反思（结论前）

| 检查项 | 结论 | 偏差 | 纠正措施 | 证据位置 |
|---|---|---|---|---|
| 强制上下文 | memory 与现存 discover 已读 | 根目录三文件不存在 | 明确记录缺失，未伪造文件 | [READ:F:\rtsc\.opencode\memory.md:1-537]；[READ:F:\rtsc\evidence\discover.md:1-33] |
| A 根因 | 消息泵与退避线程交错成立 | 没有本轮 GUI 人工时序录像 | 只报源码/P 探针红证，标 W5 | [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3358-3363]；[READ:F:\rtsc\src\ui\window_win32.cpp:475-524] |
| B 根因 | 新 id 表重建、旧 handler/闭包保留 | 未注入第二个真实异 id server | 只报独立 A/B 模型红证，标 W5 | [READ:F:\rtsc\src\proto\connect_machine.cpp:436-451]；[READ:F:\rtsc\src\security\connection_driver.cpp:385-409] |
| C 根因 | void seam 丢底层可靠发送结果 | 未注入真实 USB/socket 写失败 | 只报 source+fake reliable 模型红证，标 W5 | [READ:F:\rtsc\src\channel\rdpusb_client.cpp:306-340]；[READ:F:\rtsc\src\channel\drdynvc_client.cpp:531-539] |
| 变异 | 基线三项 RED，控制三项 GREEN | 已执行 | 保留独立 P 探针与实际输出；控制只改内存字符串 | [READ:F:\rtsc\evidence\batch941-audit-b_p_probe.py:1-145]；[BASH:两次 python 命令输出见“验证结果”] |
| 工作树纪律 | 仅写 evidence 验证工件 | 工作树已有其他代理未提交态 | 未触碰产品/不执行回退类 git | [BASH:git status --short:已有大量他代理改动，未执行回退] |

## 当前结论边界

在 P 探针和控制变异均执行成功后，本工件报告 A/B/C 为**审计候选缺陷，具备当前源码红证**；真实 live GUI 时序、真实异 id 第二会话、真实 USB/socket 注入仍分别为 W5 未验证项。没有产品代码改动，故无产品修复可声称。
