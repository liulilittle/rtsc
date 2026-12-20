# Batch1068 同机注入回授防护缺失审计（审计 A：自顶向下·输入注入安全契约）

审计角色：RTSC 独立审计 A，自顶向下，专注"输入注入事件的自注入回授防护"契约。
范围与纪律：纯研究定案；未改任何产品代码、未运行 GUI/桌面实验、未运行单测（受任务约束）。
本审计只评估"同机回授防护缺失"是否为值得修的真实缺陷，**与用户 192.168.1.7 跨机鼠标点不动报障无关**（该报障已由真实鼠标实验 input_forwarded 0→21 证明跨机链路正常 [READ:.opencode/process.md:2121]）。
操作性论断均附 [READ:路径:行]；未能静态验证者标 **UNVERIFIED**；不伪造任何输出、文件或数据。

---

## 零、结论速览

| 项 | 结论 |
|---|---|
| tag 意图推导（起点=设计文档，非实现反推） | `kInjectTag=0x52545343` 是**可观测性/取证标记**（本地排障 + "注入 vs 真人"区分），**不是控制面信号，也不是回授断路器**；契约**未要求**客户端按该 tag 过滤 [READ:docs/spec/input-injection-seam.md:410-425] |
| 三选一定级 | **② 仅理论风险**（受支持部署中不可达；同机回环为测试构造配置，稳定闭环未证且被多重机制抑制）。不升 ①，也不判 ③ |
| 是否值得现在改码 | **否**（当前证据不足以证明真实危害；防御性过滤属"若升级①再落地"的预案） |
| 跨机场景 | 完全不受影响：注入发生在远端机器，事件不进入本机客户端窗口 [READ:src/server/desktop_input_win32.cpp:762] + [READ:docs/spec/input-injection-seam.md:412] |

---

## 一、契约推导：tag 的意图是什么？客户端是否"应当"过滤？

### 1.1 推导起点（逆向工程硬纪律）

不从"代码里打了 tag"反推"期望接收端过滤"。起点取**先于实现存在的设计/取证文档**与**代码中的意图注释**：

1. `docs/spec/input-injection-seam.md` §2.4"输入回显 / 隐私"：
   - "指针会真的移动，键会落到**当前前台窗口**（`SendInput` 注入系统输入流，不是某个进程）" [READ:docs/spec/input-injection-seam.md:412]；
   - "本机用户能看到光标自己动……**没有任何 API 能让注入的输入对本机用户不可见**。唯一可区分点是 `dwExtraInfo`" [READ:docs/spec/input-injection-seam.md:413-416]；
   - "**已实现**：本仓用自有常量 `kInjectTag = 0x52545343`（ASCII 'RTSC'）……便于本地排障与'注入 vs 真人'取证区分" [READ:docs/spec/input-injection-seam.md:418-420]。
   → 意图被明确表述为 **observability / forensics**，而非 suppression。
2. 决策 D3 的理由："**不复用 `0x4321DCBA`**；用自有常量……`0x4321DCBA` 是 mstsc 自身注入标记，复用会与 mstsc/第三方过滤逻辑混淆" [READ:docs/spec/input-injection-evidence.md:552]。
   → 恰恰是"避免与别人的过滤逻辑混淆"，而非"建立一个自己的过滤协议"。
3. §4.3 UNVERIFIED 清单第 8 项："注入输入对本机用户是否可见（预期完全可见；`dwExtraInfo` 是否可被本机钩子读到）" [READ:docs/spec/input-injection-seam.md:666]。
   → 设计方把"tag 能否被读到"本身列为**未验证的可观测性问题**，没有任何"读到了要做什么"的下游契约。
4. 代码意图注释与文档一致："Marks the injected events for local diagnostics (see docs/spec/input-injection-seam.md 2.4): ASCII 'RTSC'" [READ:src/server/desktop_input_win32.cpp:121-123]。
5. 服务端 4 处打标覆盖键盘/移动/按钮/滚轮 [READ:src/server/desktop_input_win32.cpp:662,690,730,741]，经唯一出口 `::SendInput(1,&native,...)` [READ:src/server/desktop_input_win32.cpp:762] 注入到"服务端所在机器的系统输入流"。

### 1.2 推导结论

- **tag 的语义 = 诊断标记**：目的是让排障者/取证者能区分"这段输入是 RTSC 服务端注入的"与"这是真人操作"。
- **客户端窗口是否"应当"过滤？——契约层面不要求。** 文档从未定义"接收端见到 kInjectTag 必须丢弃"；反而明确"注入输入对本机完全可见"是预期行为 [READ:docs/spec/input-injection-seam.md:412-413]。在**受支持部署**（client 本机、server 远端）中，注入落在远端机器的前台窗口，客户端窗口根本不会收到带该 tag 的 OS 消息，因此也无需过滤。
- **不能把"缺少过滤"直接判为契约违背**：契约没要求这个过滤；它至多是"同机异常配置下可被利用的一个现成判别信号"。

### 1.3 该 tag 能否被 WndProc 读到？（事实 vs 未验证）

- 事实（本仓）：客户端 `WndProc` 经 `PeekMessageW`→`DispatchMessageW` 同步派发 [READ:src/ui/window_win32.cpp:746-754]；`OnNativeMessage` 的键盘 [READ:src/ui/window_win32.cpp:953-1056]、鼠标移动 [READ:src/ui/window_win32.cpp:1074-1148]、按钮 [READ:src/ui/window_win32.cpp:1150-1281]、滚轮 [READ:src/ui/window_win32.cpp:1292-1330] 分支都未调用 `GetMessageExtraInfo`。全工程 grep `GetMessageExtraInfo/LLMHF_INJECTED` 仅命中 `evidence/mstscax/imports.txt:598`（mstsc 自身导入表）与服务端/证据 harness 的定义。
- 外部事实 [BASH:websearch "GetMessageExtraInfo WM_MOUSEMOVE dwExtraInfo SendInput injected messages same thread retrieval"]：MSDN `MOUSEINPUT` 原文 "`An application calls GetMessageExtraInfo to obtain this extra information`"；StackOverflow 同主题已采纳答复确认"在 WM_* 处理函数中用 `GetMessageExtraInfo()` 读 `dwExtraInfo` 可行"，同时警告该手段 **brittle/unreliable**（系统也使用 extra-info 值，无保证不冲突的取值范围）。
- 故：技术上"能读到"有外部依据；但"读到的值在该场景稳定等于 kInjectTag"仍属 **UNVERIFIED**（受版本/系统占用影响，且本审计禁止桌面实验）。这与 seam.md:666 的既有 UNVERIFIED 一致。

---

## 二、三选一定级

### 2.1 逐项排除

**③ 设计如此（无需过滤）——排除（强意义）。**
契约只说"tag 用于排障/取证、注入对本机可见"，**从来没有**说"客户端应把注入事件回授给服务端"或"同机回环是被支持的部署形态"。因此不能说"设计明确要求不过滤所以这是设计"；准确说法是"设计未覆盖同机回环这一测试构造场景"。把"契约没要求过滤"等同于"设计认可回授"属于偷换，故排除 ③。

**① 真缺陷（可导致真实危害，如事件风暴/输入循环）——暂不成立，证据不足。**
要判 ① 必须证明存在可达的真实危害。逐一看：

- **"事件风暴"（无限增长，如 batch1067 的 15 万级）已被多重机制排除**：
  - 几何 fail-closed：几何不可信时整条 move 不产出 [READ:src/server/desktop_input_map.cpp:108-120]，`AbsoluteMoveMappable` 为假则丢弃，回授链在源头断；
  - 坐标映射为定点缩放 + 钳制，非放大 [READ:src/server/desktop_input_map.cpp:32-63]；batch1067 已源码证明产品无鼠标事件自激回边 [READ:docs/spec/batch1067-multimon-input-audit.md:43-53]；
  - 合并/限速：移动 4ms/250Hz 合并，会话 400/s、全局 1000/s 限流 [READ:docs/spec/input-injection-seam.md:640-642]（对应实现常量见 [READ:src/server/desktop_input_win32.cpp:120-123] 与 seam 同段）。
  → 即便存在闭环，其增长率被硬上界钳制，不能形成无界风暴。
- **"低速率稳态自喂"（零外部输入下 input_forwarded 以 ≤400/s 缓慢自增）是否可达——UNVERIFIED。** 回环成立需同时满足：
  1. client 与 server 同机同输入桌面（探针实测 session1/WinSta0/Default [READ:evidence/input-inject-mapping-probe.txt:57-63]）→ **可达**；
  2. 注入落点正落在客户端窗口且窗口为前台（回环测试中点击窗口后成立）→ **条件可达**；
  3. 几何可信（回环测试正常协商 1280x1024，成立）→ **可达**；
  4. `WM_MOUSEMOVE` 被 WndProc 无条件入队（无位置去重）[READ:src/ui/window_win32.cpp:1141-1147] → **可达**；
  5. **关键未证条件**：`SendInput` 以 `MOUSEEVENTF_ABSOLUTE` 注入到**与当前光标相同**的坐标时，OS 是否每次都产生一条新的 `WM_MOUSEMOVE`？回环时注入目标≈当前光标位置（定点打转），若 Windows 抑制"零位移"消息，则环在一步后因无新消息而终止；若不抑制，则形成稳态自喂。该 OS 行为版本相关，本审计禁桌面实验 → **UNVERIFIED**。
  → 因关键条件 5 未证，不能把"低速率自喂"写成已证实危害，故 ① 不成立。
- **键盘通道不构成更强的回环**：注入按键经 `Win32KeyState::Process` 有 down/up 状态跟踪 [READ:src/ui/window_win32.cpp:2402-2455]，同源回授同样是自喂而非放大；且 server 对 PAUSE 等序列有过滤 [READ:src/server/desktop_input_map.cpp:76-82]。无独立放大机制。

**② 仅理论风险——成立（本审计定级）。**
- 受支持部署（跨机）：注入在远端，本机客户端窗口收不到带 tag 的消息 → **实际不可达**，不存在缺陷 [READ:docs/spec/input-injection-seam.md:412]。
- 同机回环（仅测试构造）：机理可达，但稳定/自持续增长闭环的两个必备前提——"冗余绝对移动产生新消息"与"注入落点持续在窗口内不断移动"——均未被证明，且被 fail-closed、钳制、限流、定点收敛、状态跟踪多重抑制 [READ:docs/spec/batch1067-multimon-input-audit.md:69,73]。
- 因此：这是一个**潜在的防御性缺口**（tag 是现成的断路器信号但未被使用），而非当前已证实的真实缺陷。

### 2.2 定级（三选一）

> **② 仅理论风险。** 受支持部署中不可达；同机回环为测试构造配置，条件可达但稳定闭环未证且被多重机制阻断。保留 batch1067:73 同款条件分支：**若未来实证"零外部输入下 input_forwarded 持续增长"且回授消息携带 kInjectTag，则升级为 ① 并按下节修复。**

---

## 三、若升级为①：最小修复方案、红证与副作用（预案，当前不落地）

### 3.1 最小修复方案（精确位置 + 代码形态）

- 根因定位：客户端窗口入口 `Win32Window::OnNativeMessage` 未利用 `GetMessageExtraInfo()` 丢弃自身服务端的注入事件 [READ:src/ui/window_win32.cpp:794,953-1056,1074-1148,1150-1281,1292-1330]。
- tag 可见性：当前 `kInjectTag` 仅在 server 定义 [READ:src/server/desktop_input_win32.cpp:123]，需提升为**共享头**（如 `include/rtsc/...` 的公共常量头），client 与 server 同源引用，避免两处魔数漂移。
- 过滤点：`OnNativeMessage` 顶部统一拦截（在 `switch(msg)` 之前或在键盘/鼠标/滚轮各分支入口）。因 `WndProc` 在 `DispatchMessageW` 上下文中同步调用 [READ:src/ui/window_win32.cpp:752-753,1460-1475]，`GetMessageExtraInfo()` 返回的正是当前派发消息的 extra-info。
- 代码形态（提案，**未实施**）：
  ```cpp
  // 共享头：constexpr ULONG_PTR kInjectTag = 0x52545343;
  bool OnNativeMessage(UINT msg, WPARAM wp, LPARAM lp) {
      if (static_cast<ULONG_PTR>(GetMessageExtraInfo()) == kInjectTag) {
          return true;  // 吞掉服务端自注入事件，不入队、不转发、不再回授
      }
      switch (msg) { /* 原逻辑不变 */ }
  }
  ```
  注意：应仅过滤"入队/转发"分支，不能吞掉 `WM_CLOSE`/`WM_SETICON`/menu 等非注入关心的消息——更稳妥的做法是把判断放在 `case WM_KEY*/WM_MOUSE*/WM_MOUSEWHEEL` 各分支顶部，只对输入类消息生效，return true 表示已消费。
- 副作用分析：
  - **跨机正常转发不受影响**：真实鼠标/键盘事件的 `dwExtraInfo` 不带 kInjectTag，且跨机输入以协议 PDU 到达、非本机注入 OS 消息，过滤不命中 → 正常转发（用户报障场景零影响）。
  - **同机回环测试**：服务端注入事件将被客户端吞掉，回环不再把注入当成用户新输入——这正是期望行为（避免双重施加/自喂）。
  - **残余风险**：`GetMessageExtraInfo()` 的 brittle 性（系统自用的 extra-info 值理论上可能冲突 [BASH:websearch 同上]）→ 误过滤概率极低但非零，属理论风险；应记录日志便于观测。
  - **CDP/调试注入不受影响**：该路径用 `PushEventForTest` 直接入队 [READ:tools/rtsc_gui/main.cpp:3482]，不经 WndProc、不带 dwExtraInfo，过滤器触及不到（也不需要）。

### 2.3 红证设计（可证伪）

前置：同机 client+test-pattern server，client 窗口为前台且几何可信。
1. 用 `evidence/input-inject-mapping-harness.cpp`（纯函数、不实际注入 [READ:evidence/input-inject-mapping-harness.cpp:1-4]）算出注入落点，或复用 `DesktopInputEmitHook` 在 `Emit` 中记录实际注入坐标 [READ:src/server/desktop_input_win32.cpp:754-762]。
2. 真实鼠标移动一次使 client 转发（建立基线 input_forwarded=N）。
3. **移除全部外部输入**，观察 5s。若 input_forwarded 持续自增且抓到的 `WM_MOUSEMOVE` 满足 `GetMessageExtraInfo()==kInjectTag` → 自注入回授成立，判 ①（红）。
4. 变异测试（第 16 条）：加入上节过滤后重放，自增必须消失（绿）；删除过滤后必须恢复自增（红）。"变坏仍绿"即为假证伪，须重写探针。
5. 阴性对照：真实硬件鼠标（无 tag）在同一窗口仍能正常转发，证明过滤不误伤。

---

## 四、同型排查：其它"注入/合成输入"入口

| 入口 | 是否产品代码 | 是否打 kInjectTag | 是否需要同类过滤判定 | 证据 |
|---|---|---|---|---|
| `::SendInput`（服务端 sink） | 是，唯一 OS 注入出口 | 是（4 类） | 这是**注入源**；接收端是否需要过滤见第二节 | [READ:src/server/desktop_input_win32.cpp:762,662,690,730,741] |
| `keybd_event` / `mouse_event` | **产品 src/tools 中无调用**（仅 mstsc 取证文档记录对端用 `0x4321DCBA`） | N/A | 无入口可判，不需 | [READ:docs/spec/input-evidence.md:45]；[READ:.opencode/memory.md:350]（mstsc 逆向） |
| `SetCursorPos` | 仅证据探针，非产品窗口代码 | N/A | 不需 | [READ:docs/spec/batch1067-multimon-input-audit.md:49] |
| CDP/UI debug 注入 `ParseInputEvents`→`ToUiInputEvents`→`PushEventForTest` | 是（调试面） | 否（直接构造 `InputEvent`，不经 OS 消息、无 dwExtraInfo） | **不需**：直接入队、不产生桌面注入，不构成 OS 消息回授；且为有意测试注入 | [READ:src/debug/gui_debug_host.cpp:704-764]、[READ:tools/rtsc_gui/main.cpp:3442-3482] |
| CDP 冲刷路径（只 `++input_sends`） | 是 | 否 | 不计 `input_forwarded`，与回授判据无关 | [READ:tools/rtsc_gui/main.cpp:3539-3555] |
| `window_win32.cpp` 内 `PostMessage/SendMessage` | 是 | N/A | 均为全屏切换/WM_NCHITTEST/WM_CLOSE 等非鼠标消息，无鼠标重投 | [READ:docs/spec/batch1067-multimon-input-audit.md:44-51] |
| X11/Wayland 后端 | 是（非 Win32） | N/A | 直接由平台事件生成 `InputEvent`，无 SendInput→OS 消息队列→窗口的回授链 | [READ:src/ui/window_x11.cpp:132]、[READ:src/ui/window_wayland.cpp:185] |

结论：**唯一需要"是否过滤"判定的入口就是客户端 Win32 WndProc 对带 kInjectTag 的 OS 消息**；其余入口要么是注入源本身、要么不经 OS 消息、要么产品里不存在。

---

## 五、与审计 B 的交叉验证与分歧

已通过 relay 互通：B 的会话 ID = `ses_d775b3e4dffeVBWxhKZzYdLd1B`（我侧所见发送方一致）；我的会话 ID 当前工具无"读自身 ID"接口且父代理本轮未下发，标 **UNVERIFIED**，已在 relay parent 时请求下发后转 B。

**一致点**：机理/数据通路、tag 意图（可观测性而非过滤）、跨机不受影响、③排除、②定级方向、"稳定风暴不可达"。

**我对 B 的两点挑战/补充**：
1. B 把最坏情形概括为"偶发/单步回授一两条"。我补充：限流/合并**只bounded不eliminate**——若"冗余绝对移动产生新 WM_MOUSEMOVE"成立（UNVERIFIED），最坏是"低速率稳态自喂（≤400/s）"，而非仅一两条。不过这仍属 UNVERIFIED、且只在测试构造配置出现，**不改变 ② 定级**。
2. B 的修复预案把"缺少 GetMessageExtraInfo 过滤"当作潜在缺陷信号，我同意作为**防御性加固预案**，但强调：契约层并未要求该过滤（第一节），因此这是"若升级①再做的 hardening"，不是"当前已违契约的 bug"；且需提示 `GetMessageExtraInfo` 的 brittle 性作为残余风险（[BASH:websearch ...] 已采纳答复）。

---

## 六、反思（先于结论，覆盖全程）

| 检查项 | 结论 | 偏差 | 纠正措施 | 证据位置 |
|---|---|---|---|---|
| 推导起点是否来自实现反推 | 否，起点取设计/取证文档与代码意图注释 | 无 | 坚持"文档先于实现"的逆向纪律 | 第一节 1.1 |
| 操作性论断是否附证据 | 是，均 [READ]/[BASH] | 无 | UNVERIFIED 处显式标注（OS 冗余移动行为、我的会话 ID、GetMessageExtraInfo 本场景稳定性） | 全文、第七节 |
| 是否伪造输出/文件/数据 | 否 | 无 | 未编造探针输出；harness 实测值均来自已存在文件 | [READ:evidence/input-inject-mapping-probe.txt:55-63] |
| 是否把报障与审计对象混同 | 否 | 无 | 开篇即隔离 192.168.1.7 跨机报障 | 第零节、[READ:.opencode/process.md:2121] |
| 是否先红后绿/变异测试 | 不适用：本任务为纯研究定案，禁止改产品代码，无实现可"改坏" | B 清单第 8 条要求变异测试 | 已在 2.3/3.3 给出**可执行但本轮不运行**的红证与变异设计；运行数/编译数标 N/A 并说明原因 | 第三节 3.2、3.3 |
| 是否编译测试零错 | 不适用：未改任何代码 | B 清单第 4 条 | 无改动即无 C0 门；不谎称"已编译通过" | 第零节元信息 |
| 是否需要解散子代理 | 否 | B 清单第 6 条 | 我本身是被派发子代理，无自身 delete 权限；B 处于互审进行中不可解散；收尾由父代理统一处理 | 第五节 |

教训：①"打了 tag"不等于"接收端应过滤"——契约意图必须先从设计文档正向推导；②"缺少某防护"只有在危害可达时才算缺陷，限流器能 bound 但不能 eliminate，二者必须分开论证；③"未证"必须显式落到具体前提（本例是 OS 是否对冗余绝对移动发新消息），而非笼统写"可能有问题"。

---

## 七、证据清单与 UNVERIFIED 汇总

**证据**
- [READ:docs/spec/input-injection-seam.md:410-425,666,640-642] tag 意图=可观测性；UNVERIFIED 清单；限流参数。
- [READ:docs/spec/input-injection-evidence.md:552] D3 不复用 mstsc 标记的理由。
- [READ:src/server/desktop_input_win32.cpp:121-123,662,690,730,741,754-769] tag 定义/4 处打标/唯一 SendInput 出口。
- [READ:src/ui/window_win32.cpp:746-754,794,953-1056,1074-1148,1150-1281,1292-1330,1460-1475,2402-2455] 窗口入口与键盘/鼠标/滚轮/状态机，无 GetMessageExtraInfo。
- [READ:tools/rtsc_gui/main.cpp:3442-3482,3539-3555,4734-4748] CDP 注入与 input_forwarded 唯一写入点。
- [READ:src/debug/gui_debug_host.cpp:704-764] CDP InputEvent 构造（无 dwExtraInfo）。
- [READ:src/server/desktop_input_map.cpp:32-63,108-120] 定点映射/钳制/fail-closed。
- [READ:evidence/input-inject-mapping-probe.txt:57-63] 同机 session/WinSta0/Default 注入可达。
- [READ:evidence/input-inject-mapping-harness.cpp:1-4] harness 不实际注入。
- [READ:docs/spec/batch1067-multimon-input-audit.md:43-53,69,73,78-79] 产品无自激回边、残余项与红证设计。
- [READ:.opencode/process.md:2121] 跨机报障与审计对象隔离。
- [BASH:websearch "GetMessageExtraInfo WM_MOUSEMOVE dwExtraInfo SendInput injected messages same thread retrieval"] MSDN + 已采纳 SO：`GetMessageExtraInfo` 可读 dwExtraInfo，但 brittle。

**UNVERIFIED（无法静态验证，禁止写成已证）**
1. `SendInput` 以 `MOUSEEVENTF_ABSOLUTE` 注入到当前光标坐标时是否每次都产生新 `WM_MOUSEMOVE`——决定"低速率稳态自喂"是否可达（第六节纪律，禁桌面实验）。
2. `GetMessageExtraInfo()` 在本场景是否稳定返回 kInjectTag（seam.md:666 既有 UNVERIFIED；外部资料警告 brittle）。
3. 我的自身会话 ID（工具无接口、父代理本轮未下发）。
4. 本轮未运行任何编译/单测/探针（任务约束），故 2.3 红证与变异设计为提案而非实测结果。
