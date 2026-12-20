# Batch1059 审计 B（自底向上）：Set Error Info 与 GUI 重连决策缺陷

审计角色：审计 AI B（自底向上：错误码语义 + 现有测试用例出发）。独立于审计 A，未阅读 A 的文档，未修改产品代码或测试文件。所有产品改动均为**提案**，由执行 AI 落地。

## 0. 审计对象与结论先行

真机 192.168.1.7:3389 默认 32bpp 会话在 active 后约 1 秒被服务器以 `Set Error Info = 0x0000112F (ERRINFO_GRAPHICSSUBSYSTEMFAILED)` 拒绝并关闭，GUI 走 `pumped<0` 分支后**无条件重连**（退避 0/1/2/4/8/15s），用户看到黑屏循环。

本审计的判定（已与审计 A 交叉质证，最终收敛版本见 §9）：
- **缺陷成立，根因在 GUI 重连决策**：`tools/rtsc_gui/main.cpp:3630-3669` 的 `pumped<0` 分支把 `Set Error Info` 只用于打印（L3634-3643），随后在“同一 .rdp + 同一客户端 + 同一服务器图形栈”下重复发起必然复现的连接。服务器端故障是**触发条件**，客户端重复无效重连是**可修缺陷**（R1）。
- **第二根因 R2（审计 A 发现、B 独立复核）**：`src/client/view.cpp:538-547` `Reset(false)` 把 `attempts_` 向下钳到 `kMaxAttempts-2=8`，使 `exhausted()` 永远不可达——快速拒绝下“10 次放弃”分支不可达，重连循环真无限。B 独立编译探针复现：`NOT-EXHAUSTED attempts=9 last_delay=15000 exhausted=0`（±1 见 §9）。
- **修复方向**：协议层新增分类器（**v1 窄白名单仅 `0x112F`，显式 `switch` 便于后续按红证扩码**），GUI 在 `pumped<0` 且命中时停止重连、置标题“已断开”、给可操作提示（含 `--bpp=24`）；其余错误码与现状完全一致（保护正常重连）。同批修 R2（去掉向下钳位）。
- 不采取“默认色深改 24”：与约束冲突，且会伤害正常 32bpp 服务器；不采取“把服务器故障当客户端协议缺陷”。

## 1. 事实与代码路径复核（逐条证据）

### 1.1 设置来源与解析链（自底向上）

1. **PDU 解析**：`Set Error Info`（share DATA PDU，`pdu_type2=0x2F`）在 `src/proto/session_setup.cpp:694-709` 解析：要求 `pdu_source==0` 且 `size >= ShareDataHeader::kSize + 4`，然后按 LE 32 位记录 `state_.error_info`、置 `state_.has_error_info=true`，并注明“does not change the state”（只记录不断状态）。
   - [READ:F:\rtsc\src\proto\session_setup.cpp:694-709]
2. **active 后的路由**：`src/security/connection_driver.cpp:74-75` 把 `kSetErrorInfo` 与 `kSaveSessionInfo` 同列为“会话级 PDU”（非图形），`src/security/connection_driver.cpp:430-443` 在 `session_->active()` 后交给 session machine，而不是落进图形管线（batch458 修复；注释明确：否则 `has_error_info()` 恒 false、真实断连原因丢失）。
   - [READ:F:\rtsc\src\security\connection_driver.cpp:69-76,430-443]
3. **Getter**：`include/rtsc/security/connection_driver.h:319-326`，`has_error_info()` 要求 `session_ != nullptr && state().has_error_info`；`error_info()` 无 session 时返回 0。
   - [READ:F:\rtsc\include\rtsc\security\connection_driver.h:319-326]
4. **单会话语义与清理**：`src/proto/session_setup.cpp:405-412` 在 Demand Active 时清零 `has_error_info/error_info/logon_info`（新会话不得沿用旧会话的断连原因）；`ConnectionDriver::ResetForReconnect`（`src/security/connection_driver.cpp:88-103`，L94 `session_.reset()`）丢弃 session machine，因此重连成功后 `has_error_info()` 自动为 false。`error_info_reported` 在 `tools/rtsc_gui/main.cpp:3230`（初始）/`:3281-3294`（每会话一次打印，`info==0` 不打印）/`:3889`（重连成功后复位）。
   - [READ:F:\rtsc\src\proto\session_setup.cpp:385-412]
   - [READ:F:\rtsc\src\security\connection_driver.cpp:88-103]
   - [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3230,3281-3294,3889]

### 1.2 缺陷所在：GUI 无条件重连

- `tools/rtsc_gui/main.cpp:3630` `if (pumped < 0) {` 分支：
  - L3634-3643：读 `client.driver().has_error_info()/error_info()`，仅 `printf("server error: ...")`（`info==0` 忽略）。
  - L3645：`printf("session ended: %s")`。
  - L3656-3660：仅“存在 transport”时按稳定阈值 `Reset` 退避。
  - L3667-3693：`autoreconnect_allowed` 后**无条件** `reconnect_schedule.NextDelayMs()` → 等待 → `transport` 重建 → `client.Reconnect`。没有任何依据 `error_info` 决定“是否值得重连”的分支。
  - [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3630-3693]
- 退避形状：`src/client/view.cpp:527-546` `NextDelayMs` = 0,1,2,4,8,15,15…；`include/rtsc/client/view.h:262-287` `kMaxAttempts=10`、`kMaxDelayMs=15000`。因此“重连必然复现”的场景最多浪费 10 次连接 + ~1.5 分钟黑屏。
  - [READ:F:\rtsc\src\client\view.cpp:527-546]
  - [READ:F:\rtsc\include\rtsc\client\view.h:262-287]
- 现有“放弃”出口（供新停机路径复用）：
  - 耗尽：L3671-3692（标题 `kDisconnected` + `ReportFailure("RTSC: connection lost", ..., true)` + `break`）。
  - 禁止重连（autoreconnection:i:0）：L3893-3913（同样的标题 + 报告 + `break`）。
  - `ReportFailure` 在 `--ui-debug-port` 下不阻塞自动化（由 `tests/test_ui.cpp` 的 `gui_error_report_does_not_block_automation` 锁定）。
  - [READ:F:\rtsc\tools\rtsc_gui\main.cpp:3671-3692,3893-3913]

### 1.3 真机证据复核（A/B/A 与单次运行内复现）

- `docs/spec/batch1054-menu-full-regression.md` Batch1058 节（A/B/A）：32bpp 两次各 5 次 `0x112F` + 4 次重连；`--bpp=24` 17 秒 0 次 `0x112F`、0 次重连、画面完整。
- `temp-diag-gui-32again.txt`（本机现有运行日志，非本次新增）：单次运行内 `0x0000112F` 出现 **7 次**、`0x000010E2`（`ERRINFO_SHAREDATATOOSHORT`，映射表中无文案，故打印 “unknown error”）出现 **2 次**，重连尝试 1..9 全部失败/复现。
  - [BASH:B1059-1] `Select-String -Path temp-diag-gui-32again.txt -Pattern '112F|10E2|session ended|reconnect'` → 7x 0x112F + 2x 0x10E2 + `session ended` 9 次 + `reconnect: waiting ... attempt 1..9`。
- `evidence/batch1058-32bpp-vs-24bpp-logs.txt`（203 行）为 24bpp 稳定会话日志：`session active` 后持续 `fps:` 行 ~17 秒，**无** `session ended`、**无** `server error`、**无** `reconnect`。
  - [READ:F:\rtsc\evidence\batch1058-32bpp-vs-24bpp-logs.txt:1-203]

结论：`0x112F` 对该（客户端配置, 服务器图形栈）组合是**确定性拒绝**（同参重连必然再犯）；这不是网络抖动，A/B/A 已排除“偶发”。

## 2. 错误码分类（v1 已收敛：仅 0x112F；其余降级为候选池）

### 2.0 v1 收敛声明（与审计 A 磋商后，双方一致）
分类判据（双方一致）：
- **terminal（停机）**：本轮有可执行红证证明“同一客户端、同一配置、首连即必然复现”的码。
- **retry（保持现状）**：其余一切码（含未知码）——**无红证不得停机**，因为误停会剥夺本可成功的正常重连。
- 禁止宽区间判定；分类函数必须显式 `switch`，后续每加一码必须先有该码自己的红证。
- 禁止“注释里列一堆码 + 测试断言这些码”（会把无证据分类固化成测试）。
- **本审计原 21 码宽白名单方案已撤回**：其中 `0x10E2` 被真机日志反证（见 §2.2），其余码缺本轮红证；v1 实现范围仅 `0x112F`。

仓库内规范引用（`bcgr.txt` 原文不随仓库分发，见 `evidence/capabilities/bcgr-source.md`；下面引用的仓库文档逐行转录了 [MS-RDPBCGR] 2.2.5.1.1 与 S54 表）：

### 2.1 候选码池（文档语义分析，**v1 未纳入实现**；仅作后续逐码添加的参考，不得写成断言/宽区间）

以下为文档语义上“服务器拒绝客户端本次发出内容/服务器图形栈故障”的候选（按 [MS-RDPBCGR] 2.2.5.1.1 / S54 的仓库转录）：`0x0000000F`、`0x00000010`、`0x00000011`、`0x00000012`（图形类）；`0x000010C9/CA/CB/CD/CE/CF/D0/D4/D5/DA-DE/E0/E7/E8/E9/EA/EF/F4`（客户端字节/能力集类）。**全部缺本轮红证，v1 一律按 retry 处理。**

- 依据（仅文档语义）：`src/proto/share.cpp:386-390`、`docs/spec/share-data.md:1402-1408,1675,1695-1696,1772-1788`、`docs/spec/capabilities.audit-b.md:515-517`、`docs/spec/capabilities.md:1126-1128`、`docs/spec/capabilities.consult-a.md:59-60`。
- **为何不纳入**：`0x0F-0x12` 在服务器重启 DWM/显示驱动后可能自愈（瞬态）；客户端非法字节/能力集类属于要修的客户端协议缺陷，用“停机”掩盖会丢失调试信号；且均无本轮实测。

### 2.2 明确反例：`0x000010E2`（`ERRINFO_SHAREDATATOOSHORT`）**不是** terminal
- 真机日志 `temp-diag-gui-32again.txt` 实测：前 7 次会话首连全部是 `0x112F`（L13/21/29/36/43/50/57）；`0x10E2` 只在 attempt 8/9 出现（L64、L71）。说明它是服务器在反复重连后的退化/瞬态状态，不是“同参首连必然复现”。若列入 terminal 会误停可能恢复的会话。
  - [BASH:B1059-5] `Select-String temp-diag-gui-32again.txt -Pattern 'server error|reconnect: waiting'` → L13..57 七次 0x112F 配 attempt 1..7，L64/71 两次 0x10E2 配 attempt 8/9。
- 这同时证明测试负向断言必须包含 `0x10E2 → false`（见 §4.1）。

### 2.3 Retry 面（v1 与现状逐字节一致，含负向断言必须覆盖的样本）
- `0x00000000`（`ERRINFO_NONE`，规范忽略）、`0x00000003`（空闲超时）、`0x00000005`（另一用户接管）、`0x0000001A`（服务器重启）、`0x000010E2`、未知码 `0xDEADBEEF`：**必须 retry**（单元测试负向断言锁定，见 §4.1）。
- 其余 0x00-0x0C / 0x17-0x1A 及安全层码 `0x1111/1112/1192/1193/1195` 全部不在 v1 白名单 → 走原重连 + 退避（R2 修复后受 10 次上限约束）。
- 依据：`src/proto/share.cpp:364-413`（现有文案表）；安全层码排除理由为“重连会重新协商安全层，结果不必然相同”（UNVERIFIED，保守选择）。

## 3. 修复方案（v1 已收敛：方案 A + 方案 R2；精确改动点）

### 方案 A（v1 主修复，窄白名单仅 0x112F）：协议层分类器 + GUI 停机守卫

**改动点（file:line 为当前工作树行号）：**

1. `include/rtsc/proto/share.h:316`（`SetErrorInfoText` 声明之后）新增：
   ```cpp
   // True when reconnecting with the same client configuration cannot recover
   // and would only repeat the server's rejection. v1 recognises only
   // ERRINFO_GRAPHICSSUBSYSTEMFAILED (0x0000112F), proven in the field; add
   // codes one at a time with their own red evidence, never a range check.
   bool SetErrorInfoStopsReconnect(uint32_t error_info);
   // Operator-facing advice for a terminal code; empty for retryable codes.
   const char* SetErrorInfoReconnectAdvice(uint32_t error_info);
   ```
2. `src/proto/share.cpp:413`（`SetErrorInfoText` 函数体之后）实现（显式 switch、仅单 case，无宽区间）：
   ```cpp
   bool SetErrorInfoStopsReconnect(uint32_t error_info) {
       switch (error_info) {
           case 0x0000112F: return true;
           default: return false;
       }
   }
   const char* SetErrorInfoReconnectAdvice(uint32_t error_info) {
       switch (error_info) {
           case 0x0000112F:
               return "the server's graphics subsystem rejected this session; "
                      "it will reject a retry. Try --bpp=24, or disable "
                      "RemoteFX/GFX on the server";
           default: return "";
       }
   }
   ```
3. `tools/rtsc_gui/main.cpp:3645` 之后、L3656 之前（`printf("session ended: ...")` 之后、`reconnect_schedule.Reset(...)` 之前）插入守卫：
   ```cpp
   if (client.driver().has_error_info()) {
       const uint32_t info = client.driver().error_info();
       if (rtsc::proto::SetErrorInfoStopsReconnect(info)) {
           const char* advice = rtsc::proto::SetErrorInfoReconnectAdvice(info);
           std::printf("reconnect: not retried: %s\n",
                       advice[0] != '\0'
                           ? advice
                           : rtsc::proto::SetErrorInfoText(info));
           for (auto& w : windows) {
               w->SetTitle(rtsc::client::WindowTitleText(
                   host, port, zs,
                   rtsc::client::WindowConnectionState::kDisconnected));
           }
   #if defined(_WIN32)
           rtsc::gui::ReportFailure(
               "RTSC: session rejected by server",
               advice[0] != '\0' ? advice
                                 : rtsc::proto::SetErrorInfoText(info),
               true);
   #endif
           break;
       }
   }
   ```
   注：`server error: ...` 文案已由 L3634-3643（及 L3281-3294）打印，守卫**不重复码值**；`advice` 对 0x112F 已含 `--bpp=24` 与原因。

**行为契约：**
- `pumped<0` 且 `has_error_info() && SetErrorInfoStopsReconnect(info)` → **不**调用 `NextDelayMs()`、**不**重建 transport、**不**调用 `Reconnect`；窗口保留、标题“已断开”、`ReportFailure` 一次（自动化门控）、`break` 退出会话循环（与 `main.cpp:3671-3692`/`:3893-3913` 既有出口同型）。
- 非 0x112F 码、`ERRINFO_NONE`、无 error_info → **行为逐字节等同现状**（R2 修复后受 10 次上限约束）。
- `.rdp autoreconnection enabled:i:0` → 守卫先于 autoreconnect 分支生效：同样停机（原因更明确）。
- 自动化（`--ui-debug-port`）不阻塞：复用 `ReportFailure` 既有 `g_modal_allowed` 门（`tools/rtsc_gui/error_dialog_win32.cpp:243` `if (!g_modal_allowed) return;`）。
- 重连成功后 `has_error_info()` 由 `ResetForReconnect`（`src/security/connection_driver.cpp:94` `session_.reset()`）清零，不会把旧会话的码带入新会话误停。

**副作用：**
- 仅新增两个纯函数与一个守卫块；无 wire 变更、无默认参变更、无正常 32bpp 服务器路径变更、无默认 bpp 改动。
- 残余风险：若服务器在健康会话里先发 0x112F（警告）随后因无关网络原因断开，守卫会少重试一次；本机 0x112F 均紧跟 peer closed（7/7 会话），无该反例；按双方一致不加 `session_active` 时长条件（首版 0x112F 在 active 后 ~1s 内到达，时长阈值反可能漏停），标 UNVERIFIED。

### 方案 R2（v1 同批伴随修复，双方一致纳入）：`ReconnectSchedule::Reset(false)` 去掉向下钳位

**改动点**：`src/client/view.cpp:538-547`，把
```cpp
attempts_ = std::min(attempts_, kMaxAttempts - 2);
```
改为保留已消耗次数（例如 `return;` 不再赋值，或删去该最小化赋值；`stable || attempts_ == 0` 分支的 `attempts_ = 0` 必须保留）。

**行为契约：**
- `Reset(true)` 仍清零；`Reset(false)` 且 `attempts_==0` 仍清零（首次）；`Reset(false)` 且 `attempts_>0` 保留 `attempts_`。
- 快速拒绝循环延迟序列仍为 0,1,2,4,8,15,…（下一次延迟 `>=1000`，退避地板保持），第 10 次后 `NextDelayMs()==-1` 且 `exhausted()`——走既有 `main.cpp:3671-3692` 的 `reconnect: exhausted (10 attempts); giving up` + `ReportFailure`。
- 与 `include/rtsc/client/view.h:252-287` 声明的 kMaxAttempts=10 契约一致；消除 Batch1034 所述“Reset(true) 每轮清零”的同类问题之外的“Reset(false) 钳死计数”问题。

**副作用与测试影响：**
- 纯函数一行；链接方 `rtsc_view_tests`/`rtsc_client_tests`/`rtsc_gui` 无接口变更。
- 既有 `reconnect_schedule_backs_off_and_gives_up`（`tests/test_view.cpp:2649-2670`）不变（走 `Reset(true)`）；既有 `reconnect_schedule_unstable_reset_keeps_a_backoff_floor`（`tests/test_view.cpp:2679-2692`）仍绿（4 次后 `attempts_ > 0` 且下一次延迟 != 0）。
- 用户可见变化：持续快速拒绝从“无限 15s 循环”变为“约 10 次后提示放弃”（符合既有契约）。

### 方案 Alternatives（不推荐/已评估）

- **方案 B'（仅 GUI 特判，不改 proto）**：在 `main.cpp:3645` 后直接 `info == 0x112F` 判断——功能等价，但码策略分散、无法纯逻辑单测、扩展易漂移；仅作降级。
- **方案 C（命中 0x112F 自动降 bpp 重连）**：静默改变用户显式 `--bpp=32`、单主机证据不足证 bpp 为根因，可能掩盖服务端故障；不推荐，应作为用户可见选择而非自动行为。
- **方案 D（21 码宽白名单）**：**已撤回**（§2.0/§2.2：0x10E2 被真机反证、其余缺红证，误停风险大于收益）。

## 4. 可执行红证（用例名/命令/红绿判据/变异可证伪）

执行 AI 落地（本审计不改测试）。测试风格沿用现有 `gui_reconnect_*`（源码守卫 + proto 单测）。

### 4.1 用例 1：`rtsc_share_tests` 新增 `set_error_info_0x112f_stops_reconnect`

断言（绿，v1 仅 0x112F + 必须含负向断言）：
- `CHECK(rtsc::proto::SetErrorInfoStopsReconnect(0x0000112F));`
- **负向断言（防宽停机变异，必须保留）**：
  `CHECK(!rtsc::proto::SetErrorInfoStopsReconnect(0x00000000));`
  `CHECK(!rtsc::proto::SetErrorInfoStopsReconnect(0x00000003));`
  `CHECK(!rtsc::proto::SetErrorInfoStopsReconnect(0x00000005));`
  `CHECK(!rtsc::proto::SetErrorInfoStopsReconnect(0x0000001A));`
  `CHECK(!rtsc::proto::SetErrorInfoStopsReconnect(0x000010E2));`  ← 真机反例码（§2.2）
  `CHECK(!rtsc::proto::SetErrorInfoStopsReconnect(0xDEADBEEF));`
- advice：`std::string a = SetErrorInfoReconnectAdvice(0x0000112F); CHECK(a.find("--bpp=24") != npos); CHECK(a.find("graphics") != npos); CHECK(SetErrorInfoReconnectAdvice(0x00000003).empty());`
- 既有 `set_error_info_text_is_readable`（`tests/test_share.cpp:510-529`）不变。
- 禁止在用例中断言“候选池其他码也为 true”（§2.0：无红证分类不得固化）——v1 中它们必须为 `false`。

红（当前）：新增用例引用不存在的符号 → **编译失败即红**（先红后绿，无假测试）。
复现命令：
```
$env:RTSC_TEST_FILTER='set_error_info_0x112f_stops_reconnect'; & build\ui-main\rtsc_share_tests.exe; "EXIT=$LASTEXITCODE"
```
实现后期望 `EXIT=0`；未实现时期望编译错误（红）。

### 4.2 用例 2：`rtsc_ui_tests` 新增 `gui_reconnect_stops_on_terminal_server_error`

源码守卫断言（绿）：
- 取 `pumped < 0` 区间：`const size_t b = src.find("if (pumped < 0) {"); const size_t e = src.find("autoreconnection enabled", b);` 断言 `b/e != npos`；
- 区间内含 `"SetErrorInfoStopsReconnect("`、`"reconnect: not retried"`、`"kDisconnected"`、`"break;"`；
- **禁止宽停机（锁 M3）**：区间内 `"SetErrorInfoStopsReconnect"` 必须出现在 `"break;"` 之前且该 `break;` 位于 `"reconnect: waiting %d ms"` 之前；同时区间内存在对 `has_error_info()` 的判定（保证无 error_info 的普通断线不被停）；
- **守卫必须先于重连入场**：`src.find("SetErrorInfoStopsReconnect(") < src.find("reconnect_schedule.NextDelayMs()")`（首次出现位置比较）；
- `src.find("--bpp=24") != npos` 且位于 `SetErrorInfoReconnectAdvice` 实现所在的 `share.cpp` 中（或若 advice 文本放 share.cpp，则断言 `share.cpp` 含 `--bpp=24` 与 `0x0000112F` case）；
- `share.cpp` 中 `SetErrorInfoStopsReconnect` 函数体不得含范围判定（例如断言不含 `>= 0x000010`、`<= 0x` 之类的区间比较；可做最小断言：函数体内 `switch` 存在且 `default: return false;` 存在）。

红（当前，已实测）：源码中不存在该分类器与守卫。
- [BASH:B1059-2] 探针（PowerShell 文本扫描 `tools/rtsc_gui/main.cpp` + `src/proto/share.cpp`）：
  ```
  RED-CURRENT: helper_in_share_cpp=False guard_in_main=False
  GREEN-FIXED(临时副本): helper_in_share_cpp=True guard_in_main=True
  ```
  → 该用例在当前源码必然 `[ FAIL ]`；实现后 `[ OK ]`。
复现命令：
```
$env:RTSC_TEST_FILTER='gui_reconnect_stops_on_terminal_server_error'; & build\ui-main\rtsc_ui_tests.exe; "EXIT=$LASTEXITCODE"
```
（红：`[ FAIL ]` + exit 1。当前该名字不存在时 `RTSC_TEST_FILTER` 未命中会以 exit 2 显式失败，见 `tests/test_main.h:83-90`——因此用例必须先随执行一起落盘。）

### 4.2b 用例 2b（R2）：`rtsc_view_tests` 新增 `reconnect_schedule_exhausts_across_unstable_resets`

```cpp
RTSC_TEST(reconnect_schedule_exhausts_across_unstable_resets) {
    rtsc::client::ReconnectSchedule s;
    int d = 0;
    unsigned cycles = 0;
    while (cycles < 20 && (d = s.NextDelayMs()) >= 0) {
        ++cycles;
        s.Reset(false);
    }
    CHECK(d < 0);
    CHECK(s.exhausted());
    CHECK_EQ(cycles, rtsc::client::ReconnectSchedule::kMaxAttempts);
}
```
- 当前红（B 本机编译探针 + A 的探针独立复现）：20 轮后 `d` 仍 >=0、`exhausted()==false`；B 探针原样输出 `NOT-EXHAUSTED attempts=9 last_delay=15000 exhausted=0`（`[BASH:B1059-R2]` 临时目录 `r2_probe.cpp` 链接 `rtsc_client.lib` 编译运行，exit=1）。
- 修后绿：第 10 次后 `NextDelayMs()==-1`、`attempts()==10`、cycles==10。
- 复现：`$env:RTSC_TEST_FILTER='reconnect_schedule_exhausts_across_unstable_resets'; & build\ui-main\rtsc_view_tests.exe; "EXIT=$LASTEXITCODE"`。

### 4.3 用例 3（行为红证，真机，执行 AI 跑）：

- 红（现状已存档）：32bpp 连接 192.168.1.7:3389 → 无限重连黑屏。已有 `temp-diag-gui-32again.txt` 作红证据（7x 0x112F + attempts 1..9 + 2x 0x10E2）；审计 A 本机 headless 复跑同现（attempt 1..4 后 0x112F 重复）；24bpp 对照 0x112F=0/reconnect=0/非黑画面（`surface: 1280x1024 ... 1307435 non-black`）。
- 绿（修复后）：同一 32bpp 命令 → 1 次会话、`server error: ... (0x0000112F)`、`session ended...`、1 行 `reconnect: not retried: ... --bpp=24 ...`、**0 行** `reconnect: waiting`、标题“已断开”、错误对话框一次；24bpp 对照仍稳定。

### 4.4 变异可证伪（执行 AI 收尾必须做；A 已实测 M1/M2 类变异）

| 变异 | 操作 | 期望 |
|---|---|---|
| M1 | `share.cpp` 分类器体改 `return false;` | 用例 1 红（0x112F 断言失败）；用例 2 仍绿（调用仍在）→ 证明用例 1 锁行为、非锁字面 |
| M2 | 分类器改“所有非零码都 true” | 用例 1 红（负向断言 0x3/0x5/0x1A/0x10E2/0xDEADBEEF 失败）；用例 2 绿 → 证明负向断言真实有效（A 探针实测断言失败 exit=-1073740791） |
| M3 | `main.cpp` 守卫去掉分类器，仅 `if (has_error_info())` | 用例 2 红（`SetErrorInfoStopsReconnect` 缺失 / 禁止宽停机断言失败）；若执行 AI 未写禁止宽停机断言，必须补，否则该变异仍绿=假测试 |
| M4 | `main.cpp` 删守卫块 | 用例 2 红（`reconnect: not retried` / `kDisconnected` / `break;` 缺失） |
| M5 | `share.cpp` advice 对 retry 码（如 0x3）返回非空 | 用例 1 红（`advice(0x3).empty()` 失败，防误提示） |
| M-B1 | `view.cpp` 恢复 `std::min(attempts_, kMaxAttempts - 2)` | 用例 2b 红（当前实现即红） |
| M-B2 | `view.cpp` 改成 `std::min(attempts_, kMaxAttempts - 1)` | 用例 2b 仍红（9/10 抖动、exhausted 仍不可达，证明测试区分假平缓） |
| M-B3 | `Reset(true)` 也不清零（破坏 stable 分支） | 既有 `reconnect_schedule_backs_off_and_gives_up`（`tests/test_view.cpp:2649-2670`）红 |
| 恢复 | 全部还原 | 新增 3 用例 + 既有 gui_reconnect_*/gui_backoff_*/view 用例全绿 |

## 5. 风险与 UNVERIFIED（W5）

- **UNVERIFIED**：0x112F“警告后因无关网络故障断开”时会被误判停机——本仓库证据中 0x112F 一律紧跟 peer close（9/9 会话），未见反例；如需更保守，可在将来用“码到达时距 session active 已 >= kReconnectStableThreshold(30s)”作为附加条件，但当前无证据支持该修正，故不纳入。
- **UNVERIFIED**：0x07/0x09/0x0A 保持重试的代价上限（≤10 次连接/约 1.5 分钟）未实测；分类依据为“凭据/策略可被操作者修正”。
- **UNVERIFIED**：0x1111/0x1112/0x1192/0x1193/0x1195 重连结果不必然相同（安全层重协商），因此排除出 terminal 只是保守选择，未实测。
- **UNVERIFIED**：修复后的真机行为（4.3 绿）需执行 AI 在 192.168.1.7 实测；本审计按约束未改产品代码，只做源码级红/绿探针（§4.2）与静态证据。
- 规范原文 `.tmp/bcgr.txt` 不随仓库分发，本审计的协议语义引用仓库内转录文档（`docs/spec/share-data.md`、`docs/spec/capabilities*.md`、`evidence/capabilities/bcgr-source.md` 说明可重现方法），未直接读 bcgr.docx。
- 0x10E2 在真机日志中显示为 “unknown error”：`SetErrorInfoText` 表未覆盖该码（`src/proto/share.cpp:364-413` 无 `0x10E2` case）。这是**文案缺口**（非本次缺陷），执行 AI 可顺手补 case（不影响本方案判定）。

## 6. 对现有测试的影响（tests/test_ui.cpp 的 gui_reconnect_*/gui_backoff_*）

基线（现状，BASH 实测）：
- [BASH:B1059-3] `RTSC_TEST_FILTER='gui_reconnect'` → `10 tests, 43 checks, 0 failing tests, 0 failed checks`，`EXIT=0`。
- [BASH:B1059-4] `RTSC_TEST_FILTER='gui_backoff'` → `1 tests, 4 checks, 0 failing tests, 0 failed checks`，`EXIT=0`。

逐用例评估（新增守卫位于 L3645 之后、L3656 之前；所有既有断言扫描区域均在该位置之外或不受影响）：
- `gui_backoff_slices_answer_debug_queue_with_busy`（`tests/test_ui.cpp:4033-4053`）：扫描 `"for (int waited ...)"`→首个 `sleep_for` 区间；新增块在其上游，**不受影响**。
- `gui_reconnect_backoff_sleep_is_interruptible`（`:4216-4240`）：`"reconnect: waiting %d ms before attempt"` 之后的文本；守卫在该行之前，**不受影响**。
- `gui_reconnect_backoff_pumps_window_messages_before_close_check`（`:4242-4268`）：区间 `"reconnect: waiting %d ms"`→`"reconnecting = true;"`；**不受影响**。
- `gui_reconnect_backoff_forwards_the_disconnect_command`（`:4277-4304`）：同区间；**不受影响**。
- `gui_reconnect_failure_retries_instead_of_exiting`（`:4510-4528`）：扫描 `"reconnect: failed"`→`"reconnect: success"` 的 `continue;`/无 `break;`；守卫不在该区间（它在失败处理之前、且守卫的 `break` 位于 `pumped<0` 顶层），**不受影响**。执行 AI 必须确认“守卫块不在 `reconnect: failed` 与 `reconnect: success` 之间”这一位置约束。
- `gui_reconnect_rebuild_failure_retries_instead_of_exiting`（`:4536-4554`）：区间 `"reconnect: transport rebuild failed"`→`"if (!client.Reconnect("`；**不受影响**。
- `gui_reconnect_reset_skips_self_retry_passes`（`:4565-4583`）：围绕 `reconnect_schedule.Reset(` 前后 400 字符含 `"if (transport != nullptr)"`；守卫在其之前，不改该表达式，**不受影响**。
- `gui_reconnect_resets_the_audio_input_channel` / `..._rebinds_drdynvc_static_channel` / `..._rebinds_all_static_channel_handlers` / `..._invokes_static_channel_rebind_after_success`（`:4111-4214`）：扫描 `"reconnect: success"` 之后区域；**不受影响**。
- 邻近套件（同样读 main.cpp，需回归）：`tests/test_connection_dialog.cpp:1013-1064`（`connection_reconnect_failures_report_to_the_user`、`..._success_restores_the_live_title`）、`:1653-1670`（`connection_dialog_reconnect_exhausted_reports_disconnected`）、`:2147-2165`（`connection_reconnect_backoff_shows_connecting_title`）：所依赖的 `"reconnect: failed"`、`"reconnect: success"`、`"reconnect: exhausted ("`、`"reconnect: waiting %d ms"` 文本与顺序均不改动，**预期不受影响**，但必须跑 `rtsc_connection_dialog_tests` 全量确认。

影响范围测试建议（执行报告必须列明）：
1. `rtsc_share_tests`（`src/proto/share.cpp` 改动）——新增分类器单测 + 既有码表用例。
2. `rtsc_ui_tests` 全量（新源码守卫 + 既有 186 用例回归）。
3. `rtsc_view_tests`（`src/client/view.cpp` R2 改动）——新增退避耗尽用例 + 既有 `reconnect_schedule_*`。
4. `rtsc_connection_dialog_tests` 全量（同源 main.cpp 文本断言）；`rtsc_client_tests`（链接 rtsc_client）。
5. C0：`cmake --build build/ui-main` 0 error / 0 warning（新增 proto 符号与 view.cpp 改动影响所有链接方）。
6. 不合入 21 码候选池的任何断言；仅 v1 的 0x112F + 负向 retry 断言。

## 7. 反思（覆盖全程，先于最终结论）

- **检查项**：错误码设置来源（解析→路由→getter→单会话清理）、GUI 决策路径（pumped<0 全分支、退避、耗尽与非重连出口）、真机 A/B/A 与单运行复现、现有 11 个相关测试的扫描区间与基线、仓库内规范转写文档的码表语义、proto→GUI 的分层归属、退避表 `Reset(false)` 计数可达性（R2，A 发现后 B 独立编译探针复现）。
- **结论**：R1（GUI 对 terminal 码无条件重连）与 R2（Reset(false) 钳位致 exhausted 不可达）均成立；v1 修复 = 方案 A（窄白名单仅 0x112F）+ 方案 R2；守卫位置与既有测试零冲突。
- **偏差与纠正**：
  1. 起初考虑“0x112F 自动降 bpp 重连一次”，按约束与单主机证据边界纠正为“评估后不推荐”。
  2. 起初拟 21 码宽白名单，经与 A 交叉质证后**撤回**：A 指出 `0x10E2` 在 `temp-diag-gui-32again.txt:64/71` 只出现在 attempt 8/9（前 7 次首连全是 0x112F），是反复重连后的退化态而非确定性拒绝——B 已用 BASH 复核该反证（[BASH:B1059-5]）；且其余码缺本轮红证、0x0F-0x12 可瞬态自愈、客户端字节类码属客户端缺陷不应以停机掩盖。v1 收敛为仅 0x112F、显式 switch、负向断言锁 retry 码（含 0x10E2）。
  3. 起初把“不改 proto、GUI 直接判 0x112F”仅列为备选，双方一致维持协议层分类器（单一事实源 + 可纯逻辑单测）。
  4. 探针环境：cl 缺标准库头/MT-MD 运行库不匹配，改用 vcvars64 + `/MD` 链接 `rtsc_client.lib` 得 R2 实测 `NOT-EXHAUSTED attempts=9 exhausted=0`；`rg` 不存在改用 `Select-String`。
- **不足/教训**：无真机执行（受角色约束），4.3 绿为待执行 AI 验证项；0x112F 警告后无关断网的误停风险标 UNVERIFIED；教训：①宽白名单会把无证据分类固化成测试/引入误停回归面，必须“先红证后加码”；②“10 次上限”不能只看常量定义，必须验证分支可达性（R2 正是上限不可达）；③红证必须含负向断言，否则“全真”变异仍绿=假测试。
- **未做**：未创建子代理（无 delete 对象）；未改产品代码/测试（红证为源码探针与设计，落地由执行 AI 完成）。

## 8. 推荐（双方一致盖章）

**采用 v1 = 方案 A（窄白名单仅 0x112F）+ 方案 R2（同批）**：
- `include/rtsc/proto/share.h:316` 后声明 + `src/proto/share.cpp:413` 后实现 `SetErrorInfoStopsReconnect`（`switch` 仅 `case 0x0000112F: return true; default: return false;`）/ `SetErrorInfoReconnectAdvice`（0x112F 返回含 `--bpp=24` 与 `graphics` 的文案，其余返回 `""`）；
- `tools/rtsc_gui/main.cpp:3645` 后、L3656 前守卫：`has_error_info()` 且分类命中 → `printf("reconnect: not retried: ...")`、标题 `kDisconnected`、`ReportFailure`（自动化门控）、`break`；
- `src/client/view.cpp:545` 去掉 `std::min(attempts_, kMaxAttempts - 2)` 向下钳位（保留 `Reset(true)`/首次清零语义）；
- 新测试：`set_error_info_0x112f_stops_reconnect`（share）、`gui_reconnect_stops_on_terminal_server_error`（ui 源码守卫）、`reconnect_schedule_exhausts_across_unstable_resets`（view）。

理由：命中 R1+R2 双层根因；不触碰默认色深、正常 32bpp 服务器、正常断线重连；复用既有标题/ReportFailure/break 出口；改动仅 3 个产品文件 + 3 个测试，可被单元/源码双重红证与 M1-M5/M-B1-B3 变异锁死。

## 9. 与审计 A 的交叉磋商记录（收敛结论）

- A 文档：`docs/spec/batch1059-reconnect-audit-a.md`。双方一致点：R1 缺陷、守卫位置（`main.cpp:3645` 后/`:3656` 前）、接口与文案形状、既有测试锚零冲突（含 `gui_modal_dialogs_are_gated_for_automation` 不误伤、`connection_dialog` 三处锚不改）、真机红绿判据、变异框架。
- 分歧 1（白名单）：B 原 21 码 → **接受 A 的折中/最终立场：v1 仅 0x112F**；候选池仅作注释参考，不写入断言；负向断言必须含 `0x10E2 → false`（A 的反例已复核）。
- 分歧 2（R2）：**B 接受纳入同批**；B 独立编译探针复现（`NOT-EXHAUSTED attempts=9 exhausted=0`, exit=1），与 `temp-diag-gui-32again.txt` 停在 attempt 9 无 exhausted 吻合；A 的 M-B1/M-B2/M-B3 变异设计与既有 `test_view.cpp:2649/2679` 影响评估一致。
- 附加一致：`evidence/batch1058-32bpp-vs-24bpp-logs.txt` 实为 24bpp 稳定段（无 112F/reconnect，203 行），32bpp 原始日志在仓库根 `temp-diag-gui-32again.txt`；Batch1058 文档索引属证据瑕疵，已在 §1.3/§5 及本节记录（不影响结论）。
- 结论：**双方一致，可提交主代理转执行 AI 落码**；落码后由双审按 §4 红绿/变异复验。
