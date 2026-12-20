# Batch1048 审计 A（自顶向下：debug 输入链路与计数器）

范围：debug HTTP input op → PendingCommandQueue → 主循环 → EncodeInput → transport；计数器全部写入点；超时分支。

## 自顶向下链路（均已 Read 确认）

1. HTTP 线程：`ui_debug_server.cpp:220-264` HandleRequest → ForEachCommand → `host->Execute()`。
2. 入队：`pending_command_queue.cpp:10-12` `Run()` 默认 5000ms；`:33-55` wait_for 超时返回 `"ui thread did not answer"`。
3. 主循环取命令：`main.cpp:3219` `while(!all_closed())`；唯一取命令点 `main.cpp:3280` `dbg_queue.Pop(cmd)`。
4. 输入处理：`main.cpp:3396-3484` → `ParseInputEvents`(`gui_debug_host.cpp:542`) → `ToUiInputEvents`(`:752`) → 按目的拆分（`:3434-3441`：kUiCommand/local 走 PushEventForTest，其余进 `pending_input`）→ 上限 `kMaxPendingInputEvents=256*1024`(`main.cpp:3159`)。
5. 节奏刷新：`main.cpp:3493-3514`，每轮 4 个(`:3154`)：`client.SendInput(...,&encoded)` → 仅 `if(encoded)` 才 `++input_sends`(`:3507-3508`)。
6. 编码：`client.cpp:832-857` SendInput → EncodeInput(`:660-802`) → fast/slow 选择(`:852-854`) → SendPdu(`:816-830`) → `ConnectionDriver::SendApplicationPdu`(`connection_driver.cpp:511-529`) → `transport.Write`。

## 计数器写入点全枚举

- `input_events_sent` ← 局部 `input_sends`（声明 `main.cpp:2047`），写入 3 处：`:3508`(CDP flush)、`:4159`(CtrlAltDel/Pause 命令)、`:4661`(窗口输入)。读 `:3302/:3467`。
- `input_forwarded`（声明 `:2051`）唯一写入 `:4662`（窗口输入路径），读 `:3303/:3468`，JSON 序列化 `gui_debug_host.cpp:189`。
- `NoteInputSent()` 权威实现 `client.cpp:186-189`（RTT 闭环）；实际调用点仅 2 处：`main.cpp:3509`(CDP flush)、`:4663`(窗口输入)。`:4197` 仅为注释（self-test/CtrlAltDel 路径未接 hook）。

## 结论

**A. `input_forwarded` 未增长 = 非缺陷（计数器语义 + 观察误读）。** CDP 注入走 `input_sends`/`input_events_sent`，按设计不进 `input_forwarded`。证据：`main.cpp:4662 vs :3508`；`gui_debug_host.h:85-89`（"must not report local mouse traffic as debug-injected"）；`test_ui.cpp:4020-4022`（"counter is fed by the window path, not the CDP input queue"）。真实"输入是否到远端"应读 `input_events_sent` + `outbound_bytes_total`。

**B. "ui thread did not answer" 偶发超时 = debug 缝在非渲染期无 drain（非产品输入缺陷）。** 统一根因：重连退避循环 `main.cpp:3683-3717` 以 250ms 分片睡最长 15s，期间仅 `PollEvent`(`:3696`) 处理 WM_NULL，**从不 drain `dbg_queue`**（该区间 grep 无 Pop/AnswerAllWith）。WM_NULL 10ms 响应只证明 UI 线程活着，不等于 debug 队列被取走（驱动断开时的 0x10CA/0x05 重连风暴见 discover.md 末尾）。退避结束后已入队的输入才会于 `:3493` 刷新，故表现为"超时 + 计数未涨"同时出现。

**C（独立可报缺陷，双审一致）：`SendPdu` 在 `wire.empty()` 时返回 true 致计数器虚涨。** `client.cpp:823` `if (wire.empty()) return true`；driver 在 `user_channel==0 || io_channel_id_==0` 时返回空(`connection_driver.cpp:520-521`)。重连/0x10CA 期间 id 未就绪时输入被静默丢弃，但 `main.cpp:3508/4662` 仍 `++input_sends`/`++input_forwarded`，debug 显示"已发送"而 wire 无字节。类比佐证：`SendChannelPdu` 早在 batch377 就为同类问题加了 wire_empty/write_failed/wire_ok 三计数(`client.h:436-448`、`client.cpp:870`)，input 路径独缺。这与 batch1047「计数不涨+超时」方向相反（此处是虚涨），真机需区分。红证：Driver 置无效 channel id 后 SendInput，断言存在 dropped 计数>0 且 input_sends 不计；变异把 `wire.empty()` 分支计数删除 → 红，恢复 → 绿。

**未验证（UNVERIFIED）：** 未跑真机复现、未执行下述变异；"退避即超时"及 C 的 wire.empty 触发均为静态推断，需运行态验证。

## 修复方案（≥2，均为提案，未改产品/测试代码）

### 方案 A：退避循环内 drain debug 队列
- 根因假设：见 B。
- 证据：`main.cpp:3683-3717`、`main.cpp:3280`、`pending_command_queue.cpp:11,33-55`、`main.cpp:3696`。
- 影响范围：仅 `tools/rtsc_gui/main.cpp` 退避循环；debug 通道默认关闭，产品行为不变。
- 红证设计：新增结构/行为测试断言退避循环体内含 `dbg_queue.Pop`/`AnswerTo` 且模拟退避时入队命令 <5s 得到答复。变异：删除新增 drain 语句留空（可编译，参照 batch1045"删语句留空>改名"）→ 断言红；恢复 → 绿。

### 方案 B：让 input_forwarded 覆盖 CDP 远端注入（或明确另立计数器/改名）
- 根因假设：`input_forwarded` 语义排除 CDP 注入，操作员误读为"所有到远端的输入"。
- 证据：`main.cpp:4662 vs :3508`、`gui_debug_host.h:85-89`、`test_ui.cpp:4020-4022`。
- 影响范围：`main.cpp` 计数器写入 + `gui_debug_host.h` 注释 + 测试；仅可观测性，不动 wire。
- 红证设计：断言"一次成功 flush 到 wire 的 CDP key 事件使 input_forwarded +1"。变异：删除 flush 路径的 `++input_forwarded` → 红；恢复 → 绿。注意需同步更新 `test_ui.cpp:4020-4022` 的"两计数必须区分"断言，否则语义冲突。

### 方案 C（次要）：能力门丢事件导致 `input_events_sent` 不涨
- 根因假设：`EncodeInput` 对 unicode/relative/mousex/hwheel 在服务端缺 flag 时返回空 → `encoded=false`，`:3507` continue 使 `input_sends` 不增。
- 证据：`client.cpp:681-684,697-700,720-723,738-741`；`main.cpp:3507`。
- 裁决：操作员注入的是普通 key（scancode，无能力门，`client.cpp:669-672`），故本例不太可能；登记为替代解释。

### 方案 D（对应缺陷 C）：input 路径对齐 channel 的三计数 triage
- 根因假设：见 C，input 缺 wire_empty 可见性。
- 证据：`client.cpp:818-823`、`connection_driver.cpp:520-521`、`client.h:436-448`、`client.cpp:870`。
- 影响范围：`client.cpp/client.h` 加计数 + `DebugSnapshot`/`gui_debug_host.cpp` 暴露 + 测试；不改 wire 协议。
- 红证设计：无效 channel id 下 SendInput 后断言 input_wire_empty_count>0 且 input_sends 不增；变异删除新增计数 → 红，恢复 → 绿。

## 测试覆盖缺口

- `test_gui_debug_host.cpp:80-99` 只测 state 字段序列化；无测试覆盖 CDP 注入后 `input_forwarded`/`input_events_sent` 的实际变化。
- `test_ui.cpp:4004-4022` 仅源码文本结构断言，不能证明链接时语义，也不覆盖退避期 drain。
- 无测试覆盖 `pending_command_queue` 在非渲染期（退避/连接前）超时的根因；`tests/test_ui_debug.cpp:230` 仅覆盖"5s 超时"本身。
