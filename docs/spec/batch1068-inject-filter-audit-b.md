# Batch1068 输入注入"自注入回授"防护审计——审计 B（自底向上：运行时可达性与危害定级）

审计角色：独立审计 B，自底向上（运行时可达性 + 危害定级）。纯研究定案，未改任何产品/工程文件，未运行 GUI/桌面实验，未向用户桌面注入任何输入。
审计对象：客户端窗口是否应过滤 `dwExtraInfo==kInjectTag` 的注入事件，以防同机 client+server 回环时的"自注入回授"。
会话 ID：`ses_d775b3e4dffeVBWxhKZzYdLd1B`（由审计 A 在收到本人 relay 时回读确认）。
协作审计 A：会话 ID `ses_d775c279fffetE5ML3YbNHgARs`（真实 ID，已双向 relay 磋商）。

## 0. 方法与约束
- 全部操作性论断用 `[READ:路径:行]` / `[BASH:命令:输出]` 给出；需真机/桌面才能确认者标 **UNVERIFIED**。
- 未写产品代码（研究定案角色）；唯一"写工程文件"动作是本报告 `docs/spec/batch1068-inject-filter-audit-b.md`（交付物，见第 9 节 W4 说明）。
- 未做编译/单测（无代码改动，C0 不适用）；引用既有只读探针/单测证据时注明出处。
- 与用户报障（192.168.1.7 跨机真机鼠标点不动，已用真实鼠标实验证明跨机链路正常）严格隔离；本报告只评估"同机回授防护缺失"是否为真实缺陷。

---

## 1. 机理：SendInput 的 dwExtraInfo → MSG → GetMessageExtraInfo 数据通路（成立）

结论：**该数据通路在 Win32 上成立，代码层面确认；真机同机投递标 UNVERIFIED（禁桌面实验）。**

证据链：
1. 服务端打标：`kInjectTag = 0x52545343`（ASCII "RTSC"）定义于 `[READ:src/server/desktop_input_win32.cpp:123]`；键盘/鼠标移动/鼠标按键/滚轮四处 `::SendInput` 分别把 `dwExtraInfo=kInjectTag` 写入 `INPUT.ki/mi`：`[READ:src/server/desktop_input_win32.cpp:662]`、`:690`、`:730`、`:741`；实际注入调用 `::SendInput(1,&native,sizeof(INPUT))` 在 `[READ:src/server/desktop_input_win32.cpp:762]`。
2. 系统侧携带：项目自己的设计文档引用 MSDN 明确说明 `GetMessageExtraInfo` 可取该值——`[READ:docs/spec/input-injection-seam.md:414-420]`（"Use the GetMessageExtraInfo function to obtain this information"，原文标【未复验】）。这是标准 Win32 语义：`SendInput` 的 `dwExtraInfo` 随输入进入系统队列，派发给窗口的 `MSG` 可由 `GetMessageExtraInfo()` 读到。
3. 客户端未过滤：`Win32Window::PollEvent` 用 `PeekMessageW(&msg,hwnd_,0,0,PM_REMOVE)` + `TranslateMessage` + `DispatchMessageW` 派发 `[READ:src/ui/window_win32.cpp:746-754]`，`MSG` 的 extra info 被保留；`OnNativeMessage` 入口 `[READ:src/ui/window_win32.cpp:794]` 之后：`WM_MOUSEMOVE` 处理体 `[READ:src/ui/window_win32.cpp:1074-1148]`、`WM_KEYDOWN/KEYUP/SYS*` 处理体 `[READ:src/ui/window_win32.cpp:953-1056]`、鼠标按键 `[READ:src/ui/window_win32.cpp:1150-1281]`、滚轮 `[READ:src/ui/window_win32.cpp:1292-1328]` **均无 `GetMessageExtraInfo()` / `dwExtraInfo` / `kInjectTag` 判断**，直接 `events_.push_back`。全工程 `GetMessageExtraInfo` grep 仅命中 mstsc 导入表与 evidence（审计 A 交叉确认），产品代码零命中。
4. 同桌面投递可达：既有只读探针实测注入进程处于 session 1 / `WinSta0` / 输入桌面 `Default`，与本地 GUI 同会话同输入桌面 `[READ:evidence/input-inject-mapping-probe.txt:57-63]`。故同机回环时注入事件会进入与客户端窗口相同的输入桌面，物理上能投递到该窗口。

> 机理层"客户端缺过滤"是**真实代码事实**，不是误报。但"缺过滤"是否能形成**有害回授闭环**，取决于第 2 节的可达性条件。

---

## 2. 可达性定级：条件可达，但稳定有害闭环不可达；被审计的 test-pattern 场景已被 fail-closed 大幅阻断

### 2.1 注入坐标的来源与钳制（自底向上）
- 客户端把窗口内指针坐标打包为 wire `x/y`（`WM_MOUSEMOVE`：`e.x/e.y` 取 `GET_X_LPARAM/GET_Y_LPARAM`，负数钳到 0，`[READ:src/ui/window_win32.cpp:1074-1148]`），经 `Client::SendInput` 走网络上送。
- 服务端 `TranslateInput` 把 wire 坐标经 `MapAxis` 四步映射（clamp wire→帧缓冲→捕获像素→虚拟桌面→0..65535）`[READ:src/server/desktop_input_map.cpp:32-63,103-121]`；`desktop_input_win32.cpp` 的 `BuildNative` 把结果写入 `INPUT.mi.dx/dy`，配 `MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK` 注入 `[READ:src/server/desktop_input_win32.cpp:683-691]`。注入落点 = 远端指针在服务端虚拟桌面上的对应物理点。
- 同机回环时，服务端虚拟桌面 = 客户端所在物理桌面，注入落点近似等于客户端当前指针在桌面上的位置。**这是一个不动点（fixed point）**：落点≈当前指针位置，客户端再把它当新 `WM_MOUSEMOVE` 转发同一坐标，循环不会放大位移，只会"在同一位置自激"。

### 2.2 决定性阻断：被审计场景的 test-pattern source 让 move 注入 fail-closed
- `InjectGeometry.mapped` 来自 `DesktopSource::Geometry()`：`[READ:src/server/server.cpp:1627-1644]`，基类默认实现返回 `{}`（`mapped=false, pixels_are_physical=false`）`[READ:include/rtsc/server/server.h:205-232]`。
- 同机回环测试用的 `TestPatternSource`（`--test-pattern`）**未 override `Geometry()`** `[READ:src/server/server.cpp:3375-3414]`，故 `mapped=false`。
- `AbsoluteMoveMappable` 要求 `mapped && pixels_are_physical`，否则 false `[READ:include/rtsc/server/desktop_input_map.h:79-84]`；此时 `TranslateInput` 对纯 move **不产出 `kMouseMove`（fail-closed）** `[READ:src/server/desktop_input_map.cpp:108-121]`，`server.cpp` 在租约关卡也先丢弃不可映射纯 move 并计入 `dropped_unmapped` `[READ:src/server/server.cpp:1026-1060]`、`[READ:src/server/desktop_input_win32.cpp:164-180]`。
- 旁证：父代理实验记录 `input_dropped_unmapped=12983` `[READ:docs/spec/batch1067-multimon-input-audit.md:5,58]`，证明该同机实验中大部分移动确实被 fail-closed 丢弃，回授的**主载体（WM_MOUSEMOVE）在源头即被打断**。
- 注意边界：fail-closed 只针对**纯 move**；按键、滚轮、以及按键携带的按钮（button）仍会被注入 `[READ:include/rtsc/server/desktop_input_map.h:243-250]`。因此不能说"回授 100% 不可能"，只能说"主导的移动回授在 test-pattern 场景下被阻断"。

### 2.3 即便在可映射条件下，闭环仍被多重机制限幅（无指数风暴）
1. 服务端移动合并 + 250Hz（每 4ms 一次）`[READ:src/server/desktop_input_win32.cpp:103,11-14]`；按键/按钮可即时 flush，故不是严格 250Hz，但受下一条限流。
2. 会话级 400 动作/秒 + 全局 1000 动作/秒（burst 800/2000）`[READ:src/server/desktop_input_win32.cpp:44-50]`、`[READ:src/server/desktop_input_map.cpp:247-265]`。任何自激回授都被限到 ≤~400/s 量级，**不可能形成指数增长的事件风暴**。
3. 队列软/硬限 256/1024 与丢弃策略 `[READ:src/server/desktop_input_win32.cpp:97-102]`、`[READ:src/server/desktop_input_map.cpp:163-175]`，进一步封顶。
4. 不动点几何（2.1）：同一位置的重复注入不产生位移放大，最坏是"定点自激滴答"，不是"光标乱窜的风暴"。

### 2.4 可达性结论
**条件可达，但"稳定的、可持续增长的有害闭环"在当前被审计配置下不可达。**
- 触发回授所需的合取条件：同机 + 同输入桌面（已证可达）＋ 客户端窗口为前台（键盘注入落到前台窗口）＋ `GetMessageExtraInfo==kInjectTag` 的注入事件落回客户端窗口内（窗口全屏/最大化时几乎覆盖整屏，条件易满足）＋ 注入几何可映射（**test-pattern 场景不满足，纯 move 被 fail-closed**）。
- 前四条在"全屏 + 真实 GDI 桌面源"的同机配置下可能成立，但由于 2.3 的限幅与不动点性质，最坏是低速率定点自激，不是事件风暴。
- batch1067 独立源码审计已证明产品**无任何自激回边**，并把"loopback 回授"列为低概率残余项、明确"静态不可验证" `[READ:docs/spec/batch1067-multimon-input-audit.md:69,73,76-79]`。本次自底向上分析未推翻该结论，反而补上了"fail-closed 主载体 + 限幅"两条新的阻断证据。

---

## 3. 危害（若回授可达）
- 影响面**仅限同机 client+server 回环测试配置**（GUI 与 server 注入落在同一交互桌面）。表现上限：低速率（≤~400/s）定点自激/光标抖动、`input_forwarded` 计数虚增、按钮状态可能被反复重放导致本地按键"黏住"、CPU/带宽浪费。因限幅存在，**不构成可扩展的事件风暴或拒绝服务**。
- 生产使用形态（client 与 server 分处两端）不走此回边，故实际用户不受影响。

## 4. 跨机是否受影响——明确回答
**跨机完全不受影响。** 跨机时服务端 `::SendInput` 注入发生在**远端机器**的桌面，远端客户端窗口发出的输入经网络送达服务端注入；本地 GUI 客户端窗口不会收到自己发出的注入事件，也不存在"本地注入→本地窗口"的物理通路（[READ:src/client/client.cpp:848-879] 客户端发送仅走网络、不在本机注入；服务端注入目标桌面 [READ:evidence/input-inject-mapping-probe.txt:57-63]）。因此用户 192.168.1.7 跨机报障与本审计对象**无因果关系**，本报告不支持、也不否定该报障的既有结论（其已由真实鼠标实验独立证明跨机链路正常）。

---

## 5. 三选一结论

**② 仅理论风险（不可达 / 已被阻断）。**

判定依据（归一化到三选一口径）：
- "① 真缺陷（达真实危害、值得修）"不成立：未证明稳定可达的有害闭环；被审计的 test-pattern 同机场景下移动注入被 fail-closed 阻断（2.2），其余通道被限幅到良性量级（2.3），无指数风暴、无跨机影响（4）。
- "③ 设计如此（无需过滤）"不成立：设计文档把 tag 定位为"排障/取证区分"、未要求接收端过滤 `[READ:docs/spec/input-injection-seam.md:418-420]`，且 `mstsc` 自身导入 `GetMessageExtraInfo`（审计 A 提供 `[READ:evidence/mstscax/imports.txt:598]`）说明"接收方过滤注入事件"是业界已知关注点；把它一概归为"设计如此、永不需要"缺乏证据。
- 因此取②：数据通路真实存在，但**在受审计配置下不可达成害**；属于"理论上应加固、但当前不构成真实缺陷"。

**升级为①的条件（UNVERIFIED，需桌面实验）**：在"同机 + 真实 GDI 桌面源（`mapped=true`）+ 客户端窗口前台/全屏"下，用零外部输入实测证明 `input_forwarded` 持续自增且注入事件 `GetMessageExtraInfo()==kInjectTag` 落回窗口。若证实，则升级为①并执行第 6 节修复。当前源码无此过滤，故若升级，该修复为"新增过滤"而非"删除"。

---

## 6. 若升级为①：最小修复 / 红证 / 变异 / 副作用（**设计草案，全部 UNVERIFIED，未实施**）

- **最小修复（精确位置）**：在 `Win32Window::OnNativeMessage`（`[READ:src/ui/window_win32.cpp:794]`）进入 `switch` 前加注入事件过滤，对鼠标与键盘消息直接吞掉（返回 `true` 表示已处理）：
  ```
  const bool kbd = (msg==WM_KEYDOWN||msg==WM_KEYUP||msg==WM_SYSKEYDOWN||msg==WM_SYSKEYUP);
  const bool mouse = (msg==WM_MOUSEMOVE||msg==WM_LBUTTONDOWN||.../*各按键*/||msg==WM_MOUSEWHEEL||msg==WM_MOUSEHWHEEL);
  if ((kbd||mouse) && GetMessageExtraInfo()==(LPARAM)kInjectTag) return true;
  ```
  `kInjectTag` 目前是 server 匿名命名空间私有常量 `[READ:src/server/desktop_input_win32.cpp:87,123]`，需提取到共享头（如 `include/rtsc/input_inject_tag.h`，`constexpr ULONG_PTR kInjectTag = 0x52545343;`）由 server 与 client 共同 include；`0x52545343` 在 32/64 位均可表示，无溢出。
  - 副作用边界：仅当 `GetMessageExtraInfo()==kInjectTag` 时吞掉；真实鼠标/键盘该值不等于 `kInjectTag`（server 是唯一打此 tag 的实现 `[READ:src/server/desktop_input_win32.cpp:123,662,690,730,741]`），故**跨机正常输入不受影响**——此结论为代码层推理，真机复验标 UNVERIFIED。
- **红证（零外部输入，同机回授不自增）**：可映射几何 + 客户端前台 + 全屏，记录 N 秒内 `input_forwarded` 增量。基线（无过滤）应出现自发自增；加过滤后应恒为 0。**当前无桌面实验，UNVERIFIED。**
- **变异**：删去上述过滤 → 红证恢复红（自增重现）；恢复过滤 → 绿。过滤当前不存在，故这是"新增型变异"。项目已有变异纪律的旁证：`input-inject-mapping-harness` 的 BASELINE 42/0 绿、MUTANT 1–7 全红 `[READ:evidence/input-inject-mapping-harness.txt:1-35]`，但该 harness 测的是映射而非本过滤（过滤尚不存在）。
- **影响范围测试（若将来实施）**：改的是 `src/ui/window_win32.cpp`，影响窗口输入入口 → 跑 `rtsc_ui_tests` / `rtsc_view_tests` / `rtsc_gui_send_tests` 及窗口事件相关套件；C0 门要求编译/类型检查零错零警告（含 `/Werror` 的 `-Wmissing-field-initializers` 等，参照 `[READ:src/server/server.cpp:1629-1632]` 的写法约束）。本审计未改码，故本条为预案，未执行。

---

## 7. 与审计 A 的交叉验证（多轮磋商，已收敛）
- 第 1 轮：互通会话 ID（B=`ses_d775b3e4dffeVBWxhKZzYdLd1B`，A 回读确认；A 自身 ID 暂 UNVERIFIED，工具无读自身 ID 接口、父代理未下发）。B 向 A 发送机理/可达性/危害/结论初稿并请其挑战第 2、4 点。
- A 回告补充事实：design doc `:410-420` tag 意图为排障/取证且未要求过滤、`:666` 把"extra info 能否被本机钩子读到"列 UNVERIFIED；全工程 grep 仅 mstsc 导入表命中；场景限定为"同源同机 test-pattern+GUI"。
- 第 2 轮：B 发出含"fail-closed 主载体 + 限幅"新证据的初判（②），并明确挑战"是否把缺过滤本身视为防御性缺陷"。
- 第 3 轮（收敛）：A **盖章同意 ②，不主张 ①**。A 独立复核 B 的三条可达性证据全部成立，并给出更强的 Server 侧补充：`IsInjectable` 门把不可映射纯 move 拦在 `Inject()` 之前并计 `NoteUnmappableMove` `[READ:src/server/server.cpp:1038-1063]`。对挑战点的裁决=**否**：tag 契约被明确定义为可观测性/取证——`[READ:docs/spec/input-injection-seam.md:418-420]`、D3"不复用 mstsc 常量以免与第三方过滤逻辑混淆" `[READ:docs/spec/input-injection-evidence.md:552]`、"注入对本机完全可见"是预期行为 `[READ:docs/spec/input-injection-seam.md:412-413]`；契约从未定义"接收端见 tag 必丢"，故缺过滤不构成违契约的当前缺陷，只是"现成但未使用的断路器信号"，属升级①后才落地的 hardening 预案。
- **最终结论：A、B 双审一致盖章 ② 仅理论风险。** 双方报告均落盘（A：`docs/spec/batch1068-inject-filter-audit-a.md`；B：本文件），编码均 UTF8 无 BOM、末尾 `\n`。保留的 UNVERIFIED（不影响②）：冗余绝对坐标注入是否每次产生新 WM_MOUSEMOVE、`GetMessageExtraInfo` 本场景是否稳定返回 kInjectTag、A 自身会话 ID。

---

## 8. 证据汇总
- `[READ:src/server/desktop_input_win32.cpp:44-50,87,97-103,103,123,160-189,662,690,730,741,762]` 注入打标、SendInput、限流/队列边界。
- `[READ:src/ui/window_win32.cpp:746-794,794,953-1056,1074-1148,1150-1281,1292-1328]` 客户端派发与各输入消息处理（无 GetMessageExtraInfo 过滤）。
- `[READ:docs/spec/input-injection-seam.md:412-420]` MSDN GetMessageExtraInfo 引用、注入对本机可见的预期、tag 设计意图（排障/取证，非过滤契约）。
- `[READ:docs/spec/input-injection-evidence.md:552]` D3：不复用 mstsc 常量以免与第三方过滤逻辑混淆（A 提供，佐证"tag 非过滤契约"）。
- `[READ:evidence/input-inject-mapping-probe.txt:34-36,57-63]` 虚拟桌面尺寸与同会话/同输入桌面实测。
- `[READ:src/server/desktop_input_map.cpp:32-63,103-121,163-175,247-265]` 坐标映射、fail-closed、限流/队列策略。
- `[READ:include/rtsc/server/desktop_input_map.h:59-84,243-250]` `AbsoluteMoveMappable` 与 `IsInjectable` 的几何守门。
- `[READ:src/server/server.cpp:1026-1060,1627-1644,3375-3414]` 租约关卡、几何来源、test-pattern source 未 override Geometry。
- `[READ:include/rtsc/server/server.h:205-232]` `DesktopSource::Geometry()` 默认 `mapped=false`。
- `[READ:docs/spec/batch1067-multimon-input-audit.md:5,58,69,73,76-79]` 前序审计的残余项、实验旁证、红证设计。
- `[READ:evidence/input-inject-mapping-harness.txt:1-35]` 既有变异纪律旁证（映射 harness，非本过滤）。
- **UNVERIFIED**：真机同机回授是否真实发生与稳定自激；`GetMessageExtraInfo()==kInjectTag` 在本版本同机实测；跨机真实鼠标 extra info 不含 tag 的实测；第 6 节全部修复/红证/变异结果（禁桌面实验 + 无代码改动）。

---

## 9. 反思（清单第 9 条，覆盖全程）

| 检查项 | 结论 | 偏差 | 纠正措施 | 证据位置 |
|---|---|---|---|---|
| SOP/用户提示词逐款遵守 | 遵守：纯研究、未改产品码、未跑 GUI/桌面实验、探针只读 | 无 | — | 全文；0 节 |
| 写工程文件（W4） | 本报告即交付工程文件 `docs/spec/batch1068-inject-filter-audit-b.md`（UTF8 无 BOM、末尾 \n）；未写产品代码因角色是研究定案且未升级为① | 无 | — | 本文件 |
| 操作性论断附证据（W5） | 全部附 `[READ:...]`；真机类标 UNVERIFIED | 无 | — | 第 1–8 节 |
| 编译/测试零错零警告（C0） | 无代码改动，C0 不适用；引用既有 harness 绿/红作为纪律旁证 | 无（未声称通过任何新测试） | — | 8 节 harness 证据 |
| 禁"没问题/应该可以" | 用条件化措辞（条件可达/UNVERIFIED/升级条件）替代断言 | 无 | — | 第 2、5、6 节 |
| 子代理完成后 delete | 本审计为被派发子代理，无下属子代理可解散 | 不适用 | — | — |
| 回合结束 relay parent | 已/将经 `manage_subagent relay parent` 报告结论摘要 | 无 | — | 交付动作 |
| 变异测试（第 16 条） | 无被测实现改动，本任务不触发产品变异；引用既有 harness BASELINE/MUTANT 证明项目纪律；第 6 节给出"若升级为①"的过滤新增+变异方案并标 UNVERIFIED | **不足**：未亲手执行过滤的 red→green→mutant（因过滤不存在且禁桌面实验） | 明确标 UNVERIFIED，不冒充已验证；升级为①后由执行 AI 在桌面环境补做 | 第 6、8 节 |
| 声称完成前反思先行 | 本节先于任何"完成/通过"表述；未作通过断言，仅提交研究结论 | 曾存在"未与 A 收敛即撰稿"的偏差 | 已纠正：经 3 轮 relay 磋商，A 盖章同意 ②（并补强 Server 侧 `IsInjectable` 门证据），第 7 节据实改写为"双审一致盖章"，无单方盖棺 | 第 7 节 |

**不足与教训总结**：本审计最大的不确定性是"同机真实 GDI 桌面源 + 全屏前台"下的稳定回授——受禁桌面实验约束只能标 UNVERIFIED，故②的结论建立在"test-pattern 场景 fail-closed + 限幅"的间接证据上，而非对最危险配置的直接实测。教训：不能把"被审计的便捷测试配置碰巧阻断了回授"误当成"产品层面彻底安全"；因此本报告保留明确的升级条件与修复预案，并交由 A 交叉验证判据"缺过滤本身是否应被视为缺陷"，避免单方误判。若 A 主张①，应以"防御性过滤成本低、业界（mstsc）已有先例"为由升级，而非声称已观测到真实危害。
