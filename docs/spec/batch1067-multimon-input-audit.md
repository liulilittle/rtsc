# Batch1067 副屏/负坐标/DPI 鼠标事件风暴——代码根因审计

审计角色：explore（只读静态研究，未改任何产品代码，未运行 GUI/桌面实验）
审计对象：父代理本地实验（W5 未定案）观察到的 `input_forwarded` 0→15 万+ 暴涨、`input_dropped_unmapped=12983`、view(1846x1493)>desktop(1280x1024)。
实验来源记录：[READ:.opencode/process.md:2106-2115]（人为 `MoveWindow` 改尺寸+负坐标 + `desktop_control` 真实点击一次）。

## 一、结论（三选一，不模棱两可）

**② 测试工具副作用** —— 产品代码自身无法产生该事件风暴。

理由核心（源码级正向证明）：
- 产品代码里**不存在任何"处理鼠标事件时再产生鼠标事件"的回边**，也没有任何定时器/自驱源会生成鼠标消息；`input_forwarded` 与真正被驱动入线的鼠标事件 1:1 对应，不存在"计数 bug 虚涨"路径。
- 因此 15 万个 `input_forwarded` 必然对应 15 万个由 OS 投递到窗口的 `WM_MOUSEMOVE`/`WM_*BUTTON`。这些鼠标移动的唯一外部驱动源，就是本实验里的 `desktop_control` 注入 + 人为 `MoveWindow`/DWM 改尺寸这一工具侧组合，而非产品逻辑。
- 父代理实验本身已把场景标为"人为构造、真实场景未复现"，并明确列出"也可能是 desktop_control 在负坐标反复发鼠标移动的测试副作用"[READ:.opencode/process.md:2110]。本次静态审计用源码证据把该假设从"可能"提升为"产品代码层面排除自激，外部工具是唯一剩余驱动"。

**未把结论定为"③ 证据不足"的边界**：③ 适用于"无法判断产品能否自激"。本审计能对"产品能否自激"给出确定的否定回答（见第三节逐条源码证据），故问题实质已定案。仅"工具到底如何产生 15 万次移动"这一下游细节无法静态证明（禁桌面实验），列为残余项（第五节），不影响三选一主结论。

（说明：未运行单测，所有操作性论断均以 [READ:路径:行] 给出；"真机/桌面未验证"处标 UNVERIFIED。）

## 二、事件从产生到入线的完整路径

### 2.1 OS 消息 → `events_` 队列（生产者）
- `Win32Window::PollEvent` 用 `PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)` 抽出本窗口消息，`TranslateMessage`+`DispatchMessageW` 派发到 `WndProc`→`OnNativeMessage`[READ:src/ui/window_win32.cpp:746-754]。**PollEvent 自己不产生任何事件**，只是搬运。
- `WM_MOUSEMOVE`（[READ:src/ui/window_win32.cpp:1074-1149]）：一次消息 → 末尾**恰好一次** `events_.push_back(e)`（:1147），`e.kind=kMouseMove`。中途只做：`TrackMouseEvent(TME_LEAVE)` 请求离开通知（:1088-1092）、`bar_.OnMouseMove`（:1098）、hover 变化时 `InvalidateBar()`（:1107/:1132/:1138）。**处理体内没有 SendMessage/PostMessage 鼠标消息，没有 SetCursorPos/mouse_event/SendInput**。
- `WM_LBUTTON*/RBUTTON*/MBUTTON*/XBUTTON*`（[READ:src/ui/window_win32.cpp:1150-1281]）：一次消息 → 末尾**恰好一次** `events_.push_back(e)`（:1279），`e.kind=kMouseButton`。
- `PollEvent` 每次调用只 `events_.pop_front()` 弹出一个（[READ:src/ui/window_win32.cpp:770-773]）；主循环 `while (windows[wi]->PollEvent(ev))` 把队列排空[READ:tools/rtsc_gui/main.cpp:4205-4208]。

即：`events_` 的唯一真实来源是 OS 投递的鼠标消息；一条消息最多入队一个事件，不存在"一个事件放大成多个事件"。

### 2.2 `events_` → 协议发送（消费者 / `input_forwarded` 写入点）
- 主循环对每个 `ev`：先 `ApplyZoomInput(ev, zs, geo)`（[READ:tools/rtsc_gui/main.cpp:4610-4637]），被消费则改视图并 `continue`（:4638-4673），不入线。
- 未被消费的鼠标事件做什么坐标变换：单窗口模式 `MapViewportPoint`（[READ:tools/rtsc_gui/main.cpp:4709-4725]）；`/multimon` 模式 `MapMonitorPointToDesktop`（[READ:tools/rtsc_gui/main.cpp:4675-4707]）。
- 真正入线：`client.SendInput(...)`后 `if (!encoded) continue;` 再 `++input_sends; ++input_forwarded;`（[READ:tools/rtsc_gui/main.cpp:4732-4749]）。**`input_forwarded` 全工程唯一 `++` 点就是 :4748**（CDP 注入冲刷路径 main.cpp:3544-3555 只 `++input_sends`，不碰 `input_forwarded`；历史审计亦确认此语义 [READ:docs/spec/batch1048-audit-b.md:11-13]）。
- `Client::SendInput` 只做 `EncodeInput`→`SendPdu`→传输写，**不含任何本地光标移动/注入调用**（[READ:src/client/client.cpp:848-879]）。即客户端转发不会再在本机产生新的鼠标移动。

## 三、逐项排查（任务第 2 点的四个关键问题）

### 3.1 SetCapture 是否可能不释放导致无限重投？—— 否（且即使卡住也不能自激）
- 按下首键才 `SetCapture`：普通图片按下 [READ:src/ui/window_win32.cpp:1272-1274]、连接栏按下 [READ:src/ui/window_win32.cpp:1214-1218]；最后一键抬起即 `ReleaseCapture`：[:1275-1277]、连接栏 [:1220-1223]、bar_press 释放 [:1201-1206]。
- 捕获丢失的兜底：`WM_CAPTURECHANGED`→`ReleaseHeldButtons()`[READ:src/ui/window_win32.cpp:1282-1290]；`WM_KILLFOCUS`/`WM_ACTIVATE(WA_INACTIVE)`/`WM_CLOSE` 同样调用[READ:src/ui/window_win32.cpp:819-843]；`ReleaseHeldButtons` 清 mask 且仅当 `GetCapture()==hwnd_` 才 `ReleaseCapture`（[READ:src/ui/window_win32.cpp:1916-1934]）。**不存在"捕获永不释放"的结构性缺陷**。
- 更关键：`SetCapture` 的语义只是"把后续**真实发生的**鼠标消息继续投递给本窗口"，它**本身不生成鼠标移动**。即使假设捕获被卡住，空闲状态下没有物理/工具移动，就不会有 `WM_MOUSEMOVE`，`input_forwarded` 不会涨。故捕获卡住无法解释"空闲 5s 仍持续暴涨"[READ:.opencode/process.md:2109]。

### 3.2 是否有"事件处理产生新事件"的回边？—— 无
穷举 `window_win32.cpp` 全部 `SendMessage/PostMessage`（grep 结果，逐条）：
- [READ:src/ui/window_win32.cpp:579] `PostMessageW(hwnd_, kDeferredFullscreenToggle, ...)`：仅全屏切换自消息，消息 ID 独立，消费一次计数减一（[READ:tools/rtsc_gui/main.cpp:4762-4768]），非鼠标、不自激。
- [READ:src/ui/window_win32.cpp:931] `SendMessageW(..., WM_NCHITTEST, ...)`：仅在 `WM_CONTEXTMENU`（标题栏右键）里同步查询命中，产出的是菜单，不产生鼠标事件。
- [READ:src/ui/window_win32.cpp:1249] `PostMessageW(hwnd_, WM_CLOSE, ...)`：仅连接栏"关闭"按钮。
- [READ:src/ui/window_win32.cpp:390,394] `WM_SETICON`：仅窗口创建期。
- `WM_MOUSEMOVE`/鼠标按键处理体内**没有**任何 `SendMessage`/`PostMessage` 鼠标消息，也没有 `SetCursorPos`/`mouse_event`/`SendInput`（全工程 `SetCursorPos` 仅出现在只读探针证据文件，不在产品窗口代码：`grep` 命中仅 evidence/input-inject-mapping-*）。
- `InvalidateRect` 相关：`WM_MOUSEMOVE` 里 hover 变化会 `InvalidateBar()`（[READ:src/ui/window_win32.cpp:2021-2029]），它只请求 `WM_PAINT`；`WM_PAINT` 处理体只做 BitBlt/绘制/呈现（[READ:src/ui/window_win32.cpp:1382-1450]），**不产生输入、不 PostMessage**。代码还刻意不在 `PresentRect` 调 `UpdateWindow` 以免同步重绘阻塞[READ:src/ui/window_win32.cpp:740-742]。`PollEvent` 里 `bar_.Tick` 只改可见性并可能 `InvalidateBar`[READ:src/ui/window_win32.cpp:760-769]，`Tick` 体只读写时间戳/可见性（[READ:src/ui/connection_bar.cpp:52-67]），不产生鼠标事件。
- **无 `WM_TIMER`/`SetTimer`**：窗口后端中不存在任何定时器周期投递鼠标消息（grep 无命中）。

结论：产品代码不存在事件回边或自驱源，鼠标事件流严格由外部 OS 消息驱动。

### 3.3 desktop_control 的 mouse_click 是否单次注入？15 万事件从哪来？—— 产品侧无法给出来源，必为外部持续驱动
- 产品代码没有任何"点击一次 → 生成 15 万事件"的结构（3.1/3.2 已证）。每条入线事件都对应一次 OS 鼠标消息（2.1/2.2）。
- `desktop_control` 工具本身带键鼠争用等待、`±2px` 光标回读校验与"注入点漂移即拒绝/重取 rect 重试"机制（工具契约描述）。在**负坐标 + 跨 DPI + 窗口 rect 被 DWM 放大到 1850x1570** 的场景下，窗口 rect 的口径（窗口图像相对 vs 绝对）与实际落点极易不一致，工具的回读/漂移重试极可能反复校正注入，从而持续产生鼠标移动——这是工具侧行为，不在本仓库源码内，标 **UNVERIFIED**（禁桌面实验，无法静态确认其具体触发次数）。
- 遥测旁证：`input_injected=48751` 与 `input_forwarded=157869` 约 1:3，且 `input_dropped_unmapped=12983`[READ:.opencode/process.md:2109]。大量移动被服务端按"几何不可信"fail-closed 丢弃（[READ:src/server/desktop_input_win32.cpp:168-173]、[READ:src/server/server.cpp:1031-1064]），说明注入几何在实验中一度不可映射——这与"人为改尺寸+负坐标导致注入几何错乱"一致，而非产品事件自激。

### 3.4 `input_forwarded` 是否可能被错误累加（计数 bug）？—— 否，是 1:1 真实计数
- 唯一 `++` 在 [READ:tools/rtsc_gui/main.cpp:4748]，且被 `if (!encoded) continue;`（:4746）守卫：`encoded = !pdu.empty() && !dropped`（[READ:src/client/client.cpp:878]），未真正组包/被 driver 丢弃的不计数。
- 两条发送路径计数刻意分离：CDP 注入冲刷路径只 `++input_sends`（[READ:tools/rtsc_gui/main.cpp:3544-3555]），窗口路径才 `++input_forwarded`（:4748）。所以 `input_forwarded` 暴涨**只能**来自窗口 `PollEvent` 排出的真实鼠标事件，不存在"同一事件被重复计数"或"CDP 注入误计入"的累加 bug。
- 已知独立可观测性缺陷（batch1048）在此不适用为根因：`SendPdu` 在 channel id 为 0 时可能使 `encoded` 仍为 true 而线上无字节[READ:docs/spec/batch1048-audit-a.md:26]，但该缺陷只造成"虚涨上界"，仍需 15 万次 `SendInput` 调用（即 15 万次真实事件）才能涨到 15 万；它不能凭空产生事件，且跨屏/负坐标无关。

## 四、为什么 view>desktop / 负坐标 / DPI 不是"自激触发器"
- `view=1846x1493 > desktop=1280x1024` 且 `fit=true` 是 `MoveWindow` 把窗口改成 1850x1570 后客户端窗口 surface 随之 `Resize` 的结果（[READ:src/ui/window_win32.cpp:877-882]、[READ:src/ui/window_win32.cpp:492-503]），纯粹是人为改尺寸的后果，不会反过来生成鼠标消息。
- 坐标映射有钳制，不会产生"越界→再触发"的链：`MapViewportPoint` 把 `sx/sy` 钳到 `[0, src-1]`[READ:src/client/view.cpp:235-259]；`MapMonitorPointToDesktop` 处理负 monitor origin 并把结果钳到 union 内（[READ:src/client/view.cpp:261-287]）。映射只改变事件携带的坐标值，不改变事件数量，也不回写光标位置。
- `WM_DPICHANGED` 只重建连接栏并用系统建议 rect `SetWindowPos`（[READ:src/ui/window_win32.cpp:844-875]），不改鼠标状态、不 PostMessage 鼠标消息。
- 服务端注入虽然调用 `::SendInput(...MOUSEEVENTF_VIRTUALDESK)`（[READ:src/server/desktop_input_win32.cpp:683-691,762]）并打 `kInjectTag`[READ:src/server/desktop_input_win32.cpp:123]，但客户端窗口**不按 `dwExtraInfo`/`GetMessageExtraInfo` 过滤注入事件**（全工程 `GetMessageExtraInfo`/`LLMHF_INJECTED` grep 无命中）。这构成理论上的"同机 loopback 注入回授"可能，但：(a) 本实验大量移动被 unmapped fail-closed 丢弃，回授链被打断；(b) 粗略几何推演下回授点迅速移出窗口、数步即收敛/终止，无法维持 15 万次持续增长；(c) 该假设需要证明"注入落点持续落在窗口内且不断移动"，静态不可验证。列为残余项（第五节），不作为主结论。

## 五、残余项与证据需求（不改变主结论，仅用于进一步收紧）
1. 【工具侧，UNVERIFIED】`desktop_control` 在负坐标/跨 DPI 窗口上 `mouse_click` 的实际键鼠事件序列与次数。需要的证据：工具侧注入日志/钩子记录一次 `mouse_click` 在该 rect 下发出多少次 `WM_MOUSEMOVE`/按键，以及 `input_idle_ms`/光标回读漂移重试是否触发。
2. 【loopback 回授，低概率】若 client 与 server 同机且服务端注入光标持续落回本窗口，可形成回授。需要的证据：服务端 `::SendInput` 落点坐标轨迹（`evidence/input-inject-mapping-harness.cpp` 可改作探针）与客户端 `WM_MOUSEMOVE` 时序对齐；确认注入事件的 `dwExtraInfo==kInjectTag` 是否被窗口接收。若证实存在稳定回授闭环，则结论应升级为"① 真缺陷（缺注入事件过滤）"，修复建议：客户端 `OnNativeMessage` 对携带 `kInjectTag` 的鼠标消息不入队/不转发。
3. 【真实场景】用户在"窗口位于副屏但尺寸为默认 1280x1024、物理点击"条件下是否复现（父代理下一步计划 [READ:.opencode/process.md:2111]）。若真实场景不复现，进一步印证②。

## 六、红证设计（若要把残余项 2 升级为"真缺陷"）
- 前置：同机 loopback，client 窗口位于副屏负坐标，注入几何可映射（`AbsoluteMoveMappable==true`，否则链已断）。
- 红证：用 `evidence/input-inject-mapping-harness.cpp` 记录的 `::SendInput` 落点（带 `kInjectTag`）作为输入，驱动一次鼠标移动，断言：窗口收到的下一个 `WM_MOUSEMOVE` 的 `dwExtraInfo==kInjectTag` 被转发 → `input_forwarded` +1 且无需任何外部鼠标动作。若出现"零外部输入下计数自增"，即为产品缺陷回边。
- 变异测试：在 `window_win32.cpp::OnNativeMessage` 的鼠标分支加入 `if (GetMessageExtraInfo()==kInjectTag) return true;` 过滤，重放上述回授序列；若"自发自增"消失（绿），证明根因是缺注入过滤；删去过滤恢复红。当前源码无此过滤[READ:src/ui/window_win32.cpp:1074-1149]（故该变异为"新增"而非"删除"）。

## 七、审计依据汇总
- [READ:.opencode/process.md:2106-2115] 实验现象与"人为场景、W5 未定案、工具副作用可能"记录。
- [READ:src/ui/window_win32.cpp:746-774,1074-1291,1382-1450,1916-1934,2021-2029,844-875,492-503,877-882,579,931,1249,390,394] 鼠标消息生产、SetCapture 生命周期、无回边。
- [READ:tools/rtsc_gui/main.cpp:4205-4208,4610-4673,4675-4749,3544-3555,3482,4762-4768] 事件消费、`input_forwarded` 唯一写入点。
- [READ:src/client/client.cpp:848-879] 客户端发送仅走网络，不产生本地光标注入。
- [READ:src/client/view.cpp:235-259,261-287,308-387,64-100] 坐标映射钳制、fit 变换、无事件放大。
- [READ:src/server/desktop_input_win32.cpp:123,168-173,683-691,762] 服务端注入与 unmapped 丢弃。
- [READ:src/server/server.cpp:1021-1064] lease/unmappable 处理。
- [READ:docs/spec/batch1048-audit-a.md:22-26]、[READ:docs/spec/batch1048-audit-b.md:11-13,19] 计数器语义与已知独立缺陷。
- UNVERIFIED：未运行单测、未做桌面实验（任务约束）；工具侧精确注入次数与 loopback 回授落点未静态确认。
