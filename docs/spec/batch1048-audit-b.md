# Batch1048 审计 B（自底向上）：debug 注入 counter 与超时观察项

## 结论
- **input_forwarded 不增长：非缺陷（正常行为）**。该计数器只统计窗口自身产生并转发的事件，不统计 debug 注入事件；后者走另一条路径，观察项误读了计数器语义。
- **debug state 偶发超时：根因锁定（与 AI-1 交叉验证）**。重连退避 main.cpp:3683-3717（250ms 分片睡最长 15s）期间只 PollEvent+PushEventForTest，**无 dbg_queue.Pop**（唯一 drain 在 :3280）。命令入队无人 Answer → Run() 5s 超时（pending_command_queue.cpp:11/33）。WM_NULL 10ms 仅证明消息泵活，不等于队列被取。
- **新增独立缺陷（可观测性，自底向上发现；AI-1 补强先例）**：`SendPdu` 在 `wire.empty()` 时返回 true（client.cpp:818-823），而 driver 在 user_channel==0 或 io_channel_id_==0 时返回空（connection_driver.cpp:520-521）。重连/0x10CA 期间输入被静默丢弃，但 main.cpp 仍 ++input_sends/++input_forwarded（:3508/:4662），debug state「已发送」而线上无字节——计数器虚涨。与 batch1047「不涨」是相反两态，真机须区分。
  强先例：同文件 `SendChannelPdu` 在 batch377 已为同类 wire_empty 加三计数（client.h:436-450 + client.cpp:870）区分「TLS 前丢弃 / write 失败 / 写出成功」；input 路径独缺此分诊，把 C 从「理论问题」升级为「已知模式的遗漏」。
UNVERIFIED：SendApplicationPdu 在真机 0x10CA 重连期是否真的返回空、虚涨是否实际发生（无抓包/计时证据）。

## 自底向上证据链
1. 计数器权威写者：`input_forwarded` 声明 main.cpp:2051，**唯一++** 在 main.cpp:4662（窗口 PollEvent 发送路径 4655-4663），读取填快照 main.cpp:3303/3468、序列化 gui_debug_host.cpp:189，语义注释 gui_debug_host.h:85-89 明言「window itself produced…Kept separate from input_injected」。
2. debug 注入路径：ParseInputEvents(gui_debug_host.cpp:542-702) 要求键名 `events`；key 需要 scancode 1..255、可选 down/extended(:564-575)；ToUiInputEvent(:704-712) 映射 scancode/release/extended。事件入 pending_input(main.cpp:3452)，在 3493-3514 冲刷：仅 `++input_sends`(3508) 与 NoteInputSent(3509)，**不++ input_forwarded**。
3. SendInput 全返回路径 client.cpp:832-857：EncodeInput(kKey) 恒非空（无能力门，:669-672）→ `server_supports_fastpath_input()` 选帧(845-854)→SendPdu(816-830)→driver.SendApplicationPdu(connection_driver.cpp:511-530，user_channel/io=0 或 wire 空则静默丢弃)→transport.Write。失败/丢弃分支：EncodeInput 对 unicode/relative/extended/hwheel 门(:681/697/720/738)记 dropped_* 并返回空→encoded=false→3507 跳过计数。即**真实注入 key 确实到达 wire，但只增加 input_events_sent/input_injected，不增加 input_forwarded**。
4. 两路径差异：`fastpath_input_supported=true` 在真机与合成会话一致，仅决定 fast-path vs slow-path 封装(client.cpp:845-855)，不改变计数器归属；差异是入口（窗口 vs CDP），非能力。
5. 超时机制：pending_command_queue.cpp:11 固定 5s；命令在渲染循环顶 main.cpp:3270-3280 Pop、3486-3487 AnswerTo；WM_NULL 10ms 证明该 UI 线程消息泵在跑。

## 修复方案（均不改产品代码，此处仅提案）

**方案A（counter 可观测性）** 根因：两发送路径计数器不对称，operator 监控了 window-only 的 input_forwarded。影响：GUI main.cpp 计数 + debug JSON，无协议变更。修法：CDP 冲刷(3508)也 ++input_forwarded，或在 `input` 回复中显式给出「已入队/已上线」双计数并在文档指明 query input_events_sent/input_injected。红证：新增 UI 测试注入 key 后断言 state().input_forwarded==1（当前=0 即红）；变异「删去 3508 的 ++input_sends」应使断言转红，证明测试锁定该行。

**方案B（超时硬化，根因更新为重连退避）** 根因：重连退避 main.cpp:3683-3717 期间不 drain dbg_queue（唯一 drain 在 :3280），5s 预算(pending_command_queue.cpp:11)必然耗尽。影响：仅 debug 通道命令响应。修法：退避分片循环内每片调 `dbg_queue.AnswerAllWith("busy: reconnecting…")` 或 Pop/Answer，使调用方拿到明确 busy 而非泛化超时。红证：测试构造 backoff 期间 enqueue 命令，断言回复为显式 busy（当前=超时错误即红）；变异「删去退避内 AnswerAllWith 调用」使测试转红。

**方案C（计数器虚涨，独立缺陷；建议直接复用 batch377 三计数模式）** 根因：`SendPdu` wire.empty()→true（client.cpp:818-823），driver 守卫返回空时（connection_driver.cpp:520-521）输入静默丢弃，但调用方照常++计数（main.cpp:3508/4662）。影响：debug state 在重连期误报「已发送」。修法：照搬 channel 三计数（client.h:436-450）——为 input 增 wire_empty/write_failed/wire_ok 计数，wire.empty() 时不++input_events_sent。红证：单测令 driver user_channel=0 调 SendPdu，断言 input wire_empty 计数++ 且 input_events_sent 不涨；变异「把 wire.empty() 分支改成 return true 不计数」使测试转红。UNVERIFIED：真机 0x10CA 期间守卫是否真触发（需抓包/计时）。

UNVERIFIED 项：两方案真机因果未复现；需抓包/计时确认守卫触发与退避时序。

## 反思（覆盖全程）
- 检查项：计数器写入/读取全枚举、SendInput→wire 全返回路径、debug JSON→InputEvent 字段映射、两路径差异、失败/丢弃分支、超时队列机制、对方三点质证逐条核对。
- 结论：观察项 1 非缺陷（误读计数器），观察项 2 根因锁定为退避期不 drain，另发现计数器虚涨独立缺陷。
- 偏差与纠正：初版我把超时误归为「渲染迭代慢」；AI-1 指出退避循环不 drain 后，逐行核对 main.cpp:3683-3717 证实并改判。教训：WM_NULL 存活≠命令队列被服务，二者必须分开验证。
- 不足：真机 wire 是否写出、守卫是否触发均无抓包/计时证据，标 UNVERIFIED；三方案均为提案，红证仅为设计未执行。
- 未执行 C0/变异（W4/W5）：本角色被明确禁止改产品/测试代码，编译、测试与变异执行由执行 AI 完成；本报告只交付可编译变异的**设计**。本会话未创建子代理，无待 delete 解散对象。
