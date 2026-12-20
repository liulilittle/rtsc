# Batch1059 审计 A（自顶向下）：Set Error Info 与 GUI 无效重连

角色：审计 AI A（只做审计与方案，不改产品代码/测试文件）。
日期：2026-12-16。范围：`tools/rtsc_gui/main.cpp` 重连决策、`src/proto/share.cpp` Set Error Info 解码、`src/client/view.cpp` 重连退避表。
证据口径：`[READ:路径:行]` / `[BASH:命令:输出]`；未实测项显式标 W5（UNVERIFIED）。

## 0. 阶段清单
- [x] 复核已知事实与代码路径（本机真机 32bpp/24bpp 复跑）
- [x] 定位根因（含复核中发现的第二缺陷：退避表永不耗尽）
- [x] 给出 3 个可行方案（精确改动点/契约/副作用/下游影响）
- [x] 给出可执行红证 + 变异可证伪设计（含本地独立探针实测）
- [x] 推荐方案与论证（最小改动/命中根因/不破坏正常重连/Batch1034/1038/autoreconnection:i:0）
- [x] 与审计 B 交叉质证要点（窄白名单 vs 21 码白名单、警告码误停风险、测试锚文本）
- 待办：执行 AI 落码后由双审复验。

## 1. 事实独立复核

### 1.1 代码路径（Read 复核）
- `pumped < 0` 分支：`tools/rtsc_gui/main.cpp:3630` 开始；Set Error Info 读取仅用于 printf：`main.cpp:3634-3643`。
- 随后无条件进入退避调度：`main.cpp:3656-3660`（`reconnect_schedule.Reset(...)`）、`main.cpp:3667-3670`（autoreconnection 判定 + `NextDelayMs()`）、`main.cpp:3761-3767`（重建 transport）、`main.cpp:3795`（`client.Reconnect`）。分支内无任何基于 `error_info()` 的停止判定。
- 解码文本：`src/proto/share.cpp:409-410`（`0x0000112F` -> `"graphics subsystem failed on the server (RemoteFX/GFX)"`）。
- 错误码记录：`src/proto/session_setup.cpp:694-709`（kSetErrorInfo 记录 `state_.error_info`/`has_error_info`）；`include/rtsc/security/connection_driver.h:321-326`（读取接口）。
- 会话内提前打印一次：`main.cpp:3281-3294`；重连成功后 `error_info_reported = false`（`main.cpp:3889`），且 `Client::Reconnect` 会 `driver_.ResetForReconnect()`（`src/client/client.cpp:398-420`，`src/security/connection_driver.cpp:88-103` 重置 `session_`），故 `has_error_info()` 按会话隔离，不会跨会话残留。
- `autoreconnection enabled:i:0` 门：`main.cpp:3667-3669`；`.rdp` 解析：`src/config/rdp_file.cpp:149-151`，默认 `rdp_file.h:68` 为 1。该门位于无条件重连判断中，本审计不触碰。

### 1.2 真机复跑（本机，headless 后端，与 GUI 走同一 `rtsc_gui` 渲染/重连循环）
命令（凭据以本地测试配置传入，文档不记明文密码）：
`$env:RTSC_UI_BACKEND="headless"; & F:\rtsc\build\ui-main\rtsc_gui.exe 192.168.1.7 3389 DESKTOP-5BFDKO3 <user> <pass> --tls-insecure --seconds 12`
关键输出 `[BASH:32bpp default run]`：
```
session active; desktop 1280x1024; entering the render loop
server error: graphics subsystem failed on the server (RemoteFX/GFX) (0x0000112F)
session ended: peer closed or read error
reconnect: waiting 0 ms before attempt 1...
reconnect: success
server error: graphics subsystem failed on the server (RemoteFX/GFX) (0x0000112F)
...
reconnect: waiting 4000 ms before attempt 4...
```
同命令加 `--bpp=24 --seconds 8` 输出 `[BASH:24bpp control run]`：
```
session active; desktop 1280x1024; entering the render loop
surface: 1280x1024, 1310720 pixels, 1307435 non-black, 254341 distinct colours
```
无 `0x112F`，无 `reconnect:`。与 `docs/spec/batch1054-menu-full-regression.md:58-75` 的 Batch1058 A/B/A 结论一致（该文档 :62-73 记录 32bpp 5 次 0x112F/4 次重连、24bpp 0 次稳定与 `evidence/batch1058-32bpp-vs-24bpp-logs.txt`）。
补充既有日志 `temp-diag-gui-32again.txt`（`[BASH:Select-String pattern 112F|session ended|reconnect|exhausted]`）：
- 计数：`0x112F` 7 行；`session ended` 9 行；`reconnect: waiting` 9 行（attempt 1..9，延迟 0/1000/2000/4000/8000/15000/15000/15000/15000 ms）；末尾无 `reconnect: exhausted`。
注意：`evidence/batch1058-32bpp-vs-24bpp-logs.txt` 本机复核只含 24bpp 稳定段（全文无 `112F`/`reconnect`，见 `[BASH:IndexOf 112F=-1 server error=-1 session ended=-1 reconnect=-1]`，203 行 fps），32bpp 原始日志实际在仓库根 `temp-diag-gui-32again.txt`；Batch1058 文档把两者合并引用，属证据索引瑕疵，不影响结论（本机复跑已独立重现 32bpp 0x112F 链）。

### 1.3 复核中发现的第二缺陷（根因放大：退避表永不耗尽）
`src/client/view.cpp:538-547`：
```cpp
void ReconnectSchedule::Reset(bool stable) {
    if (stable || attempts_ == 0) { attempts_ = 0; return; }
    attempts_ = std::min(attempts_, kMaxAttempts - 2);
}
```
`NextDelayMs()`（`src/client/view.cpp:527-536`）在 `attempts_ >= 10` 返回 -1；但每次快速掉线 `Reset(false)` 把 `attempts_` 钳回 8，于是下一次 `NextDelayMs` 变成 9，随后再被钳回 8，永远到不了 10。
独立探针（临时目录，不改仓库）`[BASH:g++ sched2.cpp view.cpp resample.cpp; .\sched2.exe]` 输出：
```
cycle 49: delay=15000 attempts=9
...
cycle 59: delay=15000 attempts=9
NOT-EXHAUSTED after 60 cycles; attempts=8 repeats=51
exit=1
```
这与 `temp-diag-gui-32again.txt` 在 attempt 9 停住、没有 `exhausted` 行吻合，也解释了为什么 Batch1034 设计上“10 次上限后放弃”的 `giving up` 分支（`main.cpp:3671-3692`）在当前快速拒绝场景永远不会到达——观测到的“无限重连”不仅是“对 0x112F 不分类”，还叠加了“退避表耗尽判定不可达”。因此本缺陷有两层根因：
- R1（直接、针对 0x112F）：`pumped<0` 把服务器明确拒绝当作可重试传输错误。
- R2（放大、通用）：快速掉线时 `Reset(false)` 钳位导致 `kMaxAttempts` 永不满足，重连循环真无限（超过约定 10 次上限）。

## 2. 可行修复方案（≥2）

### 方案 A（推荐主修复）：Set Error Info 窄白名单分类 + GUI 停止无效重连
改动点：
1. `include/rtsc/proto/share.h:316` 之后（`SetErrorInfoText` 声明后）新增声明：
   - `bool SetErrorInfoStopsReconnect(uint32_t error_info);`
   - `const char* SetErrorInfoReconnectAdvice(uint32_t error_info);`
2. `src/proto/share.cpp:413` 之后（`SetErrorInfoText` 定义后）新增实现：
   - `SetErrorInfoStopsReconnect`：`switch (error_info)`，**仅 `case 0x0000112F: return true; default: return false;`**（窄白名单；扩展码待有实测再纳入，见 §4.1）。
   - `SetErrorInfoReconnectAdvice`：`0x0000112F` 返回含 `--bpp=24` 的提示（说明服务器 RemoteFX/GFX 拒绝 32bpp 会话，建议 `--bpp=24` 或修复服务器图形栈）；其余返回 `""`。
3. `tools/rtsc_gui/main.cpp:3645` 之后、`main.cpp:3656` 之前插入守卫（`pumped<0` 分支内、`printf("session ended...")` 之后、`reconnect_schedule.Reset` 之前）：
   - 若 `client.driver().has_error_info()` 且 `SetErrorInfoStopsReconnect(client.driver().error_info())`：
     - `printf("reconnect: not retried: server rejected the session: %s (%s) (0x%08X)\n", SetErrorInfoText(info), advice, info)`（无提示时只打印错误文本/码）。
     - 所有窗口标题设为 `WindowConnectionState::kDisconnected`（`WindowTitleText(host, port, zs, kDisconnected)`）。
     - `#if defined(_WIN32)` 下 `ReportFailure("RTSC: session rejected by server", detail, true)`（沿用既有 `g_modal_allowed` 自动化门，`error_dialog_win32.cpp:239-243`）。
     - `break;`（退出会话循环，走既有收尾统计；行为与 `main.cpp:3671-3692` 的 exhausted 分支一致）。
行为契约：
- 仅当“本会话收到的 Set Error Info 码在窄白名单内”时停止重连；`ERRINFO_NONE(0)`、未知码（如临时日志出现过的 `0x10E2`）、空闲超时(0x3)、被管理员/他人顶掉(0x1/2/5/B/C)、服务器重启(0x19/1A)等保持原样：打印、Reset 退避、`NextDelayMs`、重建 transport、Reconnect 逐字节不变。
- 0x112F：不进入退避循环、不重建 transport、不调用 Reconnect；输出一行可操作提示并弹出/记录失败说明，窗口留在 disconnected 状态。
副作用枚举：
- 正常断线重连（网络闪断、服务器重启、idle timeout、admin disconnect）不受影响（白名单外）。
- `--bpp` 默认值不变（仍 32），不影响正常 32bpp 服务器（符合约束“禁止全局把默认色深 32 改 24”）。
- 服务器端图形栈故障仍由服务器侧负责；客户端只是不再无意义重试并告知可操作配置（`--bpp=24`/修复服务器），不把服务器故障包装成客户端协议缺陷。
- 若服务器在健康会话里先发 0x112F（作为警告）随后因无关网络原因断开，本守卫会停止重试一次；该场景无实测证据（W5，UNVERIFIED），协议语义 2.2.5.1.1 中 Set Error Info 是先于断开发送的错误通知，且本机实测 0x112F 后立即 peer closed；风险可接受，残余风险记录在 §5。
- `autoreconnection enabled:i:0` 原有门语义不变（甚至更早结束）。
下游影响：
- `SetErrorInfoText` 文本与现有 `tests/test_share.cpp:510-531` 不改，保持绿。
- `main.cpp` 既有测试锚：`gui_reconnect_*`（`tests/test_ui.cpp:4111-4295,4510-4583`）锚点为 `"reconnect: failed"`、`"reconnect: transport rebuild failed"`、`"reconnect_schedule.Reset("`、`"autoreconnection enabled"`、`"reconnect: waiting %d ms"`、`"reconnect: success"`；新增守卫位于 `Reset` 与 `"reconnect: waiting"` 之前，不落在这些锚之间；`gui_reconnect_reset_skips_self_retry_passes` 的 400 字符前窗仍包含紧邻 `Reset(` 之前的 `if (transport != nullptr)`（`main.cpp:3656-3659`）。
- `rtsc_share_tests` 需要新增符号链接到 `rtsc_proto` 已有目标，无需改 CMake（`CMakeLists.txt:690-692` 已链接 `rtsc_proto`）。`rtsc_gui` 已包含 `rtsc/proto/share.h`（`main.cpp:85`）并链接 `rtsc_proto`（`CMakeLists.txt:953`）。
- 编译 `/W4 /WX`（`CMakeLists.txt:1405`），新增 switch 无未使用变量。

### 方案 B（伴随修复，通用退避耗尽）：修 `ReconnectSchedule::Reset(false)` 钳位
改动点：`src/client/view.cpp:545`（`attempts_ = std::min(attempts_, kMaxAttempts - 2);`）改为不向下钳位、保持计数（并在注释说明不再压回 `kMaxAttempts-2`，例如直接 `return;` 保留 `attempts_`；或删除该赋值）。精确位置 `src/client/view.cpp:538-547`。
行为契约：
- 稳定断线 `Reset(true)` 仍清零；首次（`attempts_==0`）仍清零；不稳定 `Reset(false)` 保留已消耗次数，因此快速拒绝循环的延迟序列为 `0,1000,2000,4000,8000,15000,...` 且第 10 次后 `NextDelayMs()==-1`，走 `main.cpp:3671-3692` 的 `reconnect: exhausted (10 attempts); giving up` + `ReportFailure`（窗口标题 disconnected）。退避地板（下一次延迟非 0）仍成立（`attempts_>=1` 时下一延迟 >=1000ms）。
- 不改变正常“断线恢复”（网络恢复在窗口内仍按 0/1/2/4/8/15s 重试）；改变的是“服务器持续快速拒绝”最终会按 kMaxAttempts 停止，而非永久 15s 一圈。
副作用枚举：
- 长时间（>~75-90 秒）服务器不可用且此前会话存活 <30s 的快速断开，原来会无限重试（实际永不退出），修后会输出 exhausted 并停止；这与 `include/rtsc/client/view.h:252-261` 的既有契约一致，但用户会从“无限黑屏循环”变为“约 10 次后提示放弃”，属预期改进。
- `tests/test_view.cpp:2679-2692` `reconnect_schedule_unstable_reset_keeps_a_backoff_floor`：4 次 NextDelay 后 Reset(false) 保留 attempts_=4，仍满足 `attempts()>0` 与下一次 `NextDelayMs()!=0`，绿；`reconnect_schedule_backs_off_and_gives_up`（`test_view.cpp:2649-2670`）不变。
- 单独应用方案 B 不解决 0x112F 的首轮黑屏/15s 多次循环体验，也不给出 `--bpp=24` 可操作提示；故 B 不能替代 A，只是让“永不 exhausted”变真。
下游影响：`src/client/view.cpp` 属 `rtsc_client`，影响 `rtsc_view_tests`、`rtsc_client_tests` 及所有链接 `rtsc_client` 的目标（含 `rtsc_gui`）；无接口变更。

### 方案 C（不推荐）：仅在 GUI 内硬编码 `error_info == 0x112F` 守卫
改动点：`tools/rtsc_gui/main.cpp:3645` 与 `:3656` 之间，用局部常量/内联判断 `client.driver().has_error_info() && client.driver().error_info() == 0x0000112Fu`，打印含 `--bpp=24` 的文案、设标题/ReportFailure、`break;`。
行为契约：等价于方案 A 的 0x112F 部分，但不新增协议层分类 API。
副作用枚举：把错误码策略与 `SetErrorInfoText` 的码表分散两处（`share.cpp:409` 已拥有码语义），后续扩展易漂移；仅 `rtsc_ui_tests` 源码字符串测试可覆盖（无法做纯逻辑单测），变异仅能靠删字符串触发，测试强度弱；其余与 A 相同。
下游影响：只动 `main.cpp`；无 CMake/链接变化；测试锚影响同 A。不推荐理由：命中根因但可测性与单一事实源弱于 A。

## 3. 可执行红证与变异设计

### 3.1 当前行为红证（已实跑）
1) 真机 32bpp 红：命令见 §1.2 `[BASH:--seconds 12 default]`，输出含 `0x0000112F` 后 `reconnect: waiting 0 ms before attempt 1...`（应停止却进入重连）。
2) 既有日志红：`temp-diag-gui-32again.txt` 7x0x112F + 9 次 `reconnect: waiting`。
3) 退避表红（方案 B 对应）：临时探针 `%LOCALAPPDATA%\Temp\opencode\b1059a_probe\sched2.cpp` 输出 `NOT-EXHAUSTED after 60 cycles; attempts=8 repeats=51; exit=1`（期望第 10 次后 -1）。
4) 方案 A 分类器探针（已执行，未改仓库）：临时 `probe.cpp` 用与方案 A 相同的窄判断/文案，`g++ -std=c++17 -I F:\rtsc\include -I F:\rtsc\src probe.cpp src/proto/share.cpp src/proto/byte_order.cpp` 输出 `probe: all assertions passed; green_exit=0`。

### 3.2 新测试用例（执行 AI 落码时新增；本审计未改测试文件）
方案 A：
- `tests/test_share.cpp` 新增 `RTSC_TEST(set_error_info_0x112f_stops_reconnect)`：
  - `CHECK(SetErrorInfoStopsReconnect(0x0000112F));`
  - `CHECK(!SetErrorInfoStopsReconnect(0x00000000));` `CHECK(!...(0x00000003));` `CHECK(!...(0x00000005));` `CHECK(!...(0x0000001A));` `CHECK(!...(0x000010E2));` `CHECK(!...(0xDEADBEEF));`
  - `std::string advice = SetErrorInfoReconnectAdvice(0x0000112F); CHECK(advice.find("--bpp=24") != npos); CHECK(advice.find(SetErrorInfoText(0x0000112F)) != npos);`
  - `CHECK(SetErrorInfoReconnectAdvice(0x00000003).empty())`（无提示）。
  - 红→绿：当前符号不存在→编译红；实现后全绿。
  - 复现命令：`cmake --build build/ui-main --target rtsc_share_tests --config Debug` 然后 `$env:RTSC_TEST_FILTER='set_error_info_0x112f_stops_reconnect'; & build\ui-main\rtsc_share_tests.exe`（若测试框架过滤器不同，直接运行该 exe 观察该用例名）。
- `tests/test_ui.cpp` 新增 `RTSC_TEST(gui_reconnect_stops_on_terminal_server_error)`（按既有源码锚模式）：
  - 读取 `RTSC_SOURCE_DIR "/tools/rtsc_gui/main.cpp"`，在 `"if (pumped < 0)"` 与 `"autoreconnection enabled"` 之间截取块，断言包含 `"SetErrorInfoStopsReconnect("`、其后的 `"break;"` 位于 `"reconnect_schedule.NextDelayMs()"` 之前，且块内含 `"--bpp=24"`（或调用 `SetErrorInfoReconnectAdvice` 的具体文本）；断言 `"if (client.driver().has_error_info())"` 仍存在于块内（保证未把无错误码会话也停掉）。
  - 红→绿：当前 `main.cpp` 无该字符串→红；实现后绿。
  - 复现命令：`cmake --build build/ui-main --target rtsc_ui_tests`；`$env:RTSC_TEST_FILTER='gui_reconnect_stops_on_terminal_server_error'; & build\ui-main\rtsc_ui_tests.exe`。
- 真机绿证：同 §1.2 32bpp 命令（`--seconds 20`）：期望输出 1 次 `server error: ... (0x0000112F)`、`session ended...`、`reconnect: not retried: ...`（含 `--bpp=24`），**0 行** `reconnect: waiting`，进程按 `--seconds` 结束；24bpp 对照仍 0 行 0x112F 且 surface 非黑（§1.2）。

方案 B：
- `tests/test_view.cpp` 新增 `RTSC_TEST(reconnect_schedule_exhausts_across_unstable_resets)`：
```
rtsc::client::ReconnectSchedule s;
int d = 0;
unsigned cycles = 0;
while (cycles < 20 && (d = s.NextDelayMs()) >= 0) { ++cycles; s.Reset(false); }
CHECK(d < 0);
CHECK(s.exhausted());
CHECK_EQ(cycles, rtsc::client::ReconnectSchedule::kMaxAttempts);
```
  - 当前红（20 轮后 d 仍 >=0，`exhausted()` false，cycles=20）；修后绿（10 轮后 d=-1，attempts=10）。
  - 复现：`cmake --build build/ui-main --target rtsc_view_tests`；`$env:RTSC_TEST_FILTER='reconnect_schedule_exhausts_across_unstable_resets'; & build\ui-main\rtsc_view_tests.exe`。

### 3.3 变异可证伪设计（第16条）
方案 A：
- M-A1：把 `SetErrorInfoStopsReconnect` 的 `case 0x112F` 改为 `return false`（或整个 switch default false）→ `set_error_info_0x112f_stops_reconnect` 第一断言 FAIL；同时源码守卫测试仍绿，证明测试锁的是分类逻辑而非字面量。已用临时 `probe_m1.cpp` 实测：`Assertion failed: ServerErrorBlocksReconnect(0x0000112Fu)`，退出码 -1073740791。
- M-A2：把分类器改为“所有非零码都 true” → 负向断言（0x3/0x1A/0x10E2/0xDEADBEEF 必须 false）FAIL，防止宽停机破坏正常重连。已用 `probe_m2.cpp` 实测：`Assertion failed: !ServerErrorBlocksReconnect(c)`，退出码 -1073740791。
- M-A3：把 `main.cpp` 守卫条件改为 `false &&`（或删 `break;`）→ `gui_reconnect_stops_on_terminal_server_error` FAIL；恢复后绿。
- M-A4：删掉 advice 中 `--bpp=24` → advice 断言 FAIL。
- 恢复原始实现后重跑上述测试必须全绿（probe 恢复后 `restored_exit=0` 已实测）。
方案 B：
- M-B1：恢复 `std::min(attempts_, kMaxAttempts - 2)` → `reconnect_schedule_exhausts_across_unstable_resets` FAIL（已实测当前实现即红）。
- M-B2：改成 `std::min(attempts_, kMaxAttempts - 1)` → 仍永远在 9/10 抖动，测试仍 FAIL（证明测试区分“假平缓”与真耗尽）。
- M-B3：删 `Reset(false)` 保留语义让 `Reset(true)` 也保留 → `reconnect_schedule_backs_off_and_gives_up`（`test_view.cpp:2649-2670`）FAIL，证明未破坏稳定断线重置。
- 恢复后全绿。

## 4. 推荐方案与论证

**推荐方案 A（窄白名单 `0x112F` 分类 + GUI 停止重连并提示 `--bpp=24`）**；并建议将方案 B 作为同一批次的伴随修复（独立红证）纳入，因为只做 A 能消除 0x112F 无限循环，但通用快速拒绝仍会因 B 缺陷永不 exhausted，违背退避表注释与 Batch1034“10 次后 giving up”契约。若只允许最小单点改动，选 A（直接命中 0x112F 观测缺陷，1 协议文件 + 1 GUI 文件，无默认色深/服务器行为改动）。

论证：
- 最小改动：A 仅新增 2 个纯函数（switch 单 case）+ 1 段守卫（约 20 行），不动默认 bpp、不动正常退避链、不动 transport/协议握手；B 仅改一行钳位。
- 命中根因：R1 由 A 直接消除（实测 0x112F 后不再进入 retry）；R2 由 B 消除（实测 schedule 从无限循环变为 10 次耗尽，同时保持延迟序列与稳定断线 Reset(true)）。
- 不破坏正常重连：白名单仅 0x112F；`0x0`、`0x3`（idle）、`0x5`（other user）、`0x1A`（reboot）、未知码仍走原重连 + 退避；`autoreconnection enabled:i:0` 判定在守卫之后仍生效；Batch1034/1038 的测试锚（`reconnect: failed`/`transport rebuild failed`/`Reset(`/backoff `reconnect: waiting %d ms`/`reconnect: success`）文本均保留且相对顺序不变，`gui_reconnect_reset_skips_self_retry_passes` 的 `if (transport != nullptr)` 仍紧邻 `Reset(`。
- 不破坏正常 32bpp 服务器：无全局色深改动；只在服务器明确返回 `ERRINFO_GRAPHICSSUBSYSTEMFAILED` 时停止重试并给出 `--bpp=24` 建议（选项仍是显式用户选择，或修复服务器图形栈）。
- 真机绿判据可执行：32bpp 复跑 0 行 `reconnect: waiting` + 1 行 `reconnect: not retried`；24bpp 对照（§1.2）已经实测 `surface: 1280x1024 ... 1307435 non-black` 且无错误/重连。

### 4.1 对审计 B 交叉质证的回应（写入审计文档，待 relay）
- (a) 白名单范围：**反对 B 的 21 码宽白名单**。理由：本轮只有 `0x112F` 有真机可复现红证（7 次/9 次日志、A/B/A）；`0x0F-0x12`（display driver 超时/DWM crash/驱动启动失败）在服务器重启 DWM/驱动后可恢复，存在瞬态，直接判不可重连会误杀正常恢复；`0x10C9/CD/CE/CF/D0/D4/D5/DA-DE/E0/E2/E7-EA/EF/F4` 多为“服务器拒绝本次客户端发出的字节/参数”，同版本客户端确会复现，但缺少本轮真机证据且部分可能是会话状态瞬态，建议先只停 `0x112F`（可保留分类函数为显式 switch 便于后续加码，不设宽区间）。`0x0F-0x12` 若未来要纳入需各自红证。
- (b) 0x112F 后警告码 + 无关断网误停：残余风险真实但低（W5 UNVERIFIED）。MS-RDPBCGR 2.2.5.1.1 语义为断开前错误通知，且本机 32bpp 每次 0x112F 后紧接 `peer closed`（7 次 0x112F / 9 次 session ended）。不建议为此引入 `session_active` 时长条件作为首版必需项：本会话 0x112F 在 session active 后约 1 秒内到达，时长阈值反而可能漏停/增加复杂度；如需保守可在后续用“error_info 在本次 pumped<0 前未跨迭代清空 + 终端码”约束（当前 `has_error_info` 已满足按会话隔离，`ResetForReconnect` 清空）。此项标 UNVERIFIED，不阻塞 A。
- (c) 守卫位置与测试锚：A 的守卫放在 `main.cpp:3645` 后、`:3656` 前，位于所有 `reconnect: waiting`/`NextDelayMs`/`Reset(` 锚点之前；B 的 `gui_backoff_slices(4033)`、`backoff_sleep(4216)`、`pumps(4242)`、`forwards(4277)` 锚 `reconnect: waiting %d ms` 与 `reconnecting = true`，守卫在其前且不删这些 token，不受影响；`failure_retries(4510)`、`rebuild(4536)`、`reset_skips(4565)` 锚 `reconnect: failed`/`reconnect: transport rebuild failed`/`Reset(` 区间不被守卫插入；4 个 `rebind` 锚 `reconnect: success` 在其后，不受影响；`test_connection_dialog.cpp:1013/1653/2150` 锚文本未触碰。注：`tests/test_ui.cpp:2060-2098 gui_modal_dialogs_are_gated_for_automation` 检查 `OpenHelpDialog`/`OpenConnectionInfoDialog` 最近的 `ModalReportsAllowed()`，新增 `ReportFailure` 不写该 token，不误伤。
- 另建议 B 核对：其红证若仅靠“源码字符串存在 `reconnect: not retried`”会被 M 删除文案绕过，应加纯函数分类器单测 + 负向断言（见 §3.2/§3.3）；且需补方案 B（退避表）作为独立缺陷，否则“无限重连”只修 0x112F 仍会在其他快速拒绝下复现。

## 5. 残余风险与未验证（W5）
- 0x112F 作为“健康会话警告后无关网络断开”的误停：无实测样本，UNVERIFIED；按协议语义愿接受，后续可加观测统计。
- `evidence/batch1058-32bpp-vs-24bpp-logs.txt` 实为 24bpp 稳定段，32bpp 日志在 `temp-diag-gui-32again.txt`；Batch1058 文档引用需在后续证据整理时纠正（不影响本结论，本机复跑已重现）。
- 真机 32bpp 修复后的绿证（0 行 `reconnect: waiting` + 1 行 `not retried`）在本次审计阶段尚未执行（因禁止改产品代码，且 A 尚未落码）；已实跑的是当前红行为与 24bpp 对照绿，修复后绿证由执行 AI 落码后复测。
- 未编译/未改任何产品/测试文件；方案 A/B 改动点在本文档中给出，C0 编译零错由执行 AI 落码后验证。

## 6. 反思记录（先于结论）
- 检查项覆盖：代码路径 Read 行号、真机复跑（32bpp 红/24bpp 绿）、既有日志计数、退避表独立探针、分类器探针红绿+2 个变异、测试锚扫描、B 方案交叉质证、副作用枚举。偏差：初始尝试 `rg` 不存在（环境无 ripgrep）改用 Select-String；g++ 编译 share.cpp 缺 byte_order.cpp，补链接后探针绿；`sched_probe` 首次因 cl 缺标准库头失败，改用 g++ 并补 resample.cpp 后得到 `NOT-EXHAUSTED` 证据；初读 B 文档时 Select-String 标题仅取 3 行（仅见标题，未采用其内容，结论独立由本机证据得出）。
- 结论：R1（0x112F 被当可重试）+ R2（Reset(false) 钳位致永不 exhausted）均成立，方案 A（窄白名单）+ B（退避耗尽）可执行红证/变异已设计并部分实测；推荐 A 为主、B 为伴随修复。
- 教训：不能只按已知候选行下结论，需验证重连上限分支是否可达（发现 R2）；证据文件可能名实不符（32bpp 日志在 temp-diag-gui-32again.txt），已用本机复跑交叉印证；红证必须含负向断言（宽白名单变异）防止“修过头”被误判通过。

## 7. 双方磋商一致最终方案（审计 A / 审计 B 盖章，2026-12-16）

审计 A 与审计 B 经双向磋商（A 读 B 文档 + relay 质证；B 回函全部接受）达成一致，无剩余分歧。B 已撤回 21 码宽白名单，双方一致收敛为：

### 7.1 写入范围（最终）
1. `include/rtsc/proto/share.h:316` 之后声明：
   - `bool SetErrorInfoStopsReconnect(uint32_t error_info);`
   - `const char* SetErrorInfoReconnectAdvice(uint32_t error_info);`
2. `src/proto/share.cpp:413` 之后实现：
   - `SetErrorInfoStopsReconnect`：显式 `switch (error_info)`，**仅 `case 0x0000112F: return true; default: return false;`**（v1 窄白名单；候选池仅注释，不得写入断言）。
   - `SetErrorInfoReconnectAdvice`：`0x0000112F` 返回含 graphics 语义与 `--bpp=24` 的提示；其余返回 `""`。
3. `tools/rtsc_gui/main.cpp:3645` 之后、`:3656` 之前插入守卫：
   - `client.driver().has_error_info() && rtsc::proto::SetErrorInfoStopsReconnect(client.driver().error_info())` 成立时：printf `reconnect: not retried: ...`（含 advice，0x112F 含 `--bpp=24`）、窗口标题 `kDisconnected`、`ReportFailure(...)`（复用自动化门控 `g_modal_allowed`）、`break;`。
   - 非 terminal / 无码 / ERRINFO_NONE(0) / 未知码：行为逐字节同现状（退避 0/1/2/4/8/15s → 10 次 exhausted）。
4. 伴随修复 R2：`src/client/view.cpp:545` 去掉 `attempts_ = std::min(attempts_, kMaxAttempts - 2);` 的向下钳位（保留不稳定计数，`Reset(true)` 与 `attempts_==0` 仍清零），使 10 次快速拒绝后 `NextDelayMs()==-1`、`exhausted()` 可达并走 `main.cpp:3671-3692` `giving up` 出口。

### 7.2 双方一致的红证与变异
- `rtsc_share_tests` 新用例 `set_error_info_0x112f_stops_reconnect`：正向 0x112F；负向 `0/0x3/0x5/0x1A/0x10E2/0xDEADBEEF` 必须 false；advice：0x112F 含 `--bpp=24` 与 graphics 文案，retry 码为 `""`。变异 M1（分类器 `return false`）→红；M2（所有非零 true）→负向断言红；M5（advice 对 retry 非空）→红。A 独立探针已实测：绿 exit=0，M1/M2 断言失败 exit=-1073740791，恢复 exit=0；符号红探针实测 `'SetErrorInfoStopsReconnect' is not a member of 'rtsc::proto'`。
- `rtsc_ui_tests` 新用例 `gui_reconnect_stops_on_terminal_server_error`：源码守卫在 `if (pumped < 0)` 至 `NextDelayMs()` 区间断言引用分类器（非仅 has_error_info）、`reconnect: not retried`、`break;` 先于 `reconnect: waiting`、含 `--bpp=24`。变异 M3（守卫改 `if (has_error_info)` 宽停机）→红；M4（删守卫）→红。A 实测源码探针 `main_guard_has_SetErrorInfoStopsReconnect=False ... share_has_helper=False` → `[FAIL] R1`。
- `rtsc_view_tests` 新用例 `reconnect_schedule_exhausts_across_unstable_resets`：循环 `NextDelayMs()+Reset(false)`，期望 `kMaxAttempts` 轮后 `NextDelayMs()<0` 且 `exhausted()`。当前实测 `[FAIL] not exhausted after 20 cycles, attempts_=8`（60 轮版 `NOT-EXHAUSTED after 60 cycles; attempts=8 repeats=51; exit=1`）；B 独立探针实测 `NOT-EXHAUSTED attempts=9 last_delay=15000 exhausted=0 exit=1`。变异 M-B1 恢复钳位→红；M-B2 改 `kMaxAttempts-1`→仍红（9/10 抖动，证明非假平缓）；M-B3 破坏 `Reset(true)` 清零→既有 `reconnect_schedule_backs_off_and_gives_up`（`tests/test_view.cpp:2649`）红；既有 `reconnect_schedule_unstable_reset_keeps_a_backoff_floor`（`:2679`）仍绿。
- 真机绿证（执行 AI 落码后）：32bpp 命令（§1.2）期望 1 次 0x112F + 1 行 `reconnect: not retried`（含 `--bpp=24`）+ **0 行** `reconnect: waiting`；24bpp 对照已实测 `surface: 1280x1024, 1310720 pixels, 1307435 non-black, 254341 distinct colours`、0x112F=0、reconnect=0。
- 证据索引纠正（双方确认）：`evidence/batch1058-32bpp-vs-24bpp-logs.txt` 实为 24bpp 稳定段；32bpp 日志在 `temp-diag-gui-32again.txt`（7x0x112F + 2x0x10E2 + 9x session ended + attempt 1..9，无 exhausted；0x10E2 仅在 attempt 8/9 出现，佐证其为反复重连后退化态，不纳入 terminal）。

### 7.3 副作用（最终）
- 无 wire 变更、无默认色深/参数变更、不动正常 32bpp 服务器路径；仅 0x112F 停机，其余全部保持原重连/退避行为。
- R2 使“持续快速拒绝”在 10 次后按契约停止（由无限 15s 循环变为 giving up 提示），与 `include/rtsc/client/view.h:252-261` 一致；长时断网恢复仍在窗口内重试。
- 0x112F 警告码 + 无关断网误停：无实测样本（UNVERIFIED），双方同意首版不加 `session_active` 时长条件，残余风险记录。
- 既有测试影响：`gui_reconnect_*`/`gui_backoff_*`/`gui_modal_dialogs_are_gated_for_automation`/`connection_dialog` 三处锚均不受影响（A、B 各自核对一致）。
- 真机绿证与 C0 编译零错由执行 AI 落码后验证（本审计阶段禁止改产品/测试代码，尚未执行）。
