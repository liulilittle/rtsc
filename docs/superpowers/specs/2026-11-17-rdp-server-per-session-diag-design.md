# RdpServer 每会话诊断聚合（2026-11-17）

## 意图与背景

批534 曾把 cliprdr/rdpdr/rdpsnd server 的 per-session 计数定性为「结构性不可达」，理由是宿主 `RdpSession` 在匿名命名空间且无聚合接口。本轮复核发现该定性有误：`RdpServer::Impl::Registry` 持有 `std::vector<std::shared_ptr<RdpSession>>`（src/server/server.cpp:2457），且 `session_count()` 已在 registry 锁内遍历（server.cpp:3020-3021），因此 host 侧**可以**到达每个会话对象。

目标：让 `rtsc_server` 能周期性打印每个会话的 cliprdr/rdpdr/rdpsnd 计数，使「零消费三项」（`channel_created_count`/`device_io_completion_count`/`quality_mode_timeout_count`）及其余约 40 项可观测、可回归。

## 目标 / 非目标

- **目标**：`RdpServer` 暴露只读的每会话快照；`rtsc_server` 按周期打印；新增纯格式化函数与测试（沿用 diag_format 模式）。
- **非目标**：不改动 GUI（GUI 是客户端，无 RdpServer）；不改协议行为；不做累计式 Server 级计数器（用户已选 A）。
- **反目标**：不得在 registry 锁内调用 channel 对象的计数访问器之外的重操作；不得引入跨线程写。

## 约束

- **线程安全（关键）**：`cliprdr_`/`rdpdr_`/`rdpsnd_` 仅在会话线程被读写（server.cpp:1096/1848-1854/1879/1915-1921）。host 线程（accept loop）读其计数属数据竞争。
- **既有先例**：`unknown_input_events`/`malformed_input_pdus` 用 `shared_ptr<std::atomic<size_t>>` 由会话线程自增、host 线程原子读（server.cpp:2487-2491），正是为规避同类竞争。
- **锁序**：registry 锁是唯一允许的取数入口，禁止与 `stop_mu` 同时持有（server.cpp:2515-2519）。

## 方案（已选 A：每会话一行聚合行）

### 机制

1. 在 `RdpSession` 上对每类 channel 增加**线程安全的累计计数器镜像**：会话线程在调用 channel 的同时自增对应 atomic（与 `unknown_input_events` 同型），或由 channel 对象内部改为 atomic。优先「channel 内部改 atomic」，避免在每个调用点重复记账（C9 同型排查）。
2. 新增 `struct SessionDiagCounters`（POD，纯数据）与 `RdpServer::SnapshotSessions()`：在 registry 锁内收集每个 live 会话的计数器快照，返回 `std::vector<SessionDiagSample>`（含 session_id）。
3. `tools/rtsc_server/diag_format.{h,cpp}` 新增 `FormatSessionDiagLine(...)`（纯函数，挂测试目标）。
4. `tools/rtsc_server/main.cpp` 周期采样并在计数变化时打印（沿用既有 `log_protocol_counters` 的变化检测模式，main.cpp:600-624）。

### 取舍

- **为何不在 registry 锁内直接读 channel 对象**：跨线程读非 atomic 计数是数据竞争（§约束）。
- **为何不用累计式**：丢失会话归因，无法区分「哪次会话」异常（用户已否决 C）。
- **为何不逐调用点记账**：调用点分散且同型（C9），改 channel 内部为 atomic 是唯一权威写者（第17条一）。

## 待 builder 决定

- 每行字段集合（建议每类 channel 取全部 `*count*` 访问器，机械枚举）。
- 变化检测口径（沿用既有「仅在计数移动时打印」）。
- 快照是否包含 0 值会话。

## 验证

- 单测：`rtsc_server_diag_format_tests`（新目标）覆盖每字段 + bool 双向。
- 变异：关键字段 `*0` 必须 RED。
- C0 双配置 0 error 0 warning；ctest 全绿。
- 真机：`rtsc_server --seconds N` 输出每会话行，与实际连接数一致。
