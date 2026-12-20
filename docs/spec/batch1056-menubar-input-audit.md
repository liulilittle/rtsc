# batch1056 菜单栏鼠标输入转发审计

角色：独立审计 AI（只读产品码 + 本报告；禁止改产品代码/禁止操作 GUI 进程）。
项目：F:\rtsc，Windows C++ RDP 客户端。日期：2026-12-16。

## 结论（先给判定）

**命题「点本地菜单栏/菜单项产生的鼠标事件被错误转发给远端，并由此导致 GUI 退出」——证伪（非缺陷）。**

- 菜单栏是标准 Windows **非客户区**，由 USER32 全权管理；点菜单栏/菜单项的 down/up 由 USER32 与弹出菜单（#32768）模态循环消费，主窗口 `WndProc` **收不到** `WM_LBUTTONDOWN/WM_LBUTTONUP`，因此 `OnNativeMessage` 的鼠标分支不生成 `kMouseButton`，`main.cpp` 的转发段也拿不到这些点击。
- 菜单点击时观察到的退出，真因是**短命 test-pattern 服务端断连 → 传输 Write 失败 → 前端 `Close()`**（不经 WM_CLOSE，故无归因日志）。菜单点击只是时间上巧合，不是因果。
- 连接栏（客户区 overlay）的「本地消费」先例**不能类比**菜单栏：bar 的点击会到达主 WndProc（客户区消息），菜单点击根本不进这条链。
- 正常稳定会话下，点菜单**不会**给远端多发点击；「菜单功能不正常」另有根因（见 §5），与输入转发无关。

证据边界：本判定为**只读源码 + 已有运行日志**得出。菜单命中归属为 Win32 平台确定的标准行为，并有「本客户端未改写非客户区处理」的源码证据支撑；若需升级为运行时铁证，见 §6 红/绿探针步骤（由执行 AI 定点执行，本审计不操作 GUI）。

---

## 1. 题设证据链的核对（先验证前提，再判因果）

### 1.1 退出无 WM_CLOSE 行 —— 确证，且指向前端 `Close()` 而非菜单命令

- `Close()` [READ:src/ui/window_win32.cpp:776-785] 直接 `DestroyWindow(hwnd_)`，**不经过** WM_CLOSE 分支；故 `Close()` 触发的退出**没有** `win32: WM_CLOSE ...` 打印。
- WM_CLOSE 分支 [READ:window_win32.cpp:807-829] 才有逐窗 `:813-818` 的归因 printf。
- 因此「点标题栏 X 有 WM_CLOSE 行、菜单点击退出无 WM_CLOSE 行」只能证明：**菜单点击退出不是 WM_CLOSE 路径**（排除 SC_CLOSE/系统菜单误命中、连接栏 kClose [READ:window_win32.cpp:1248-1250]），与「是否转发鼠标」无直接关系。

### 1.2 最后业务行 `input write failed` —— 确证，来源是断连

- [READ:tools/rtsc_gui/main.cpp:4687-4693]：`SendInput` 失败即打印 `input write failed: %s` → `for (auto& w : windows) w->Close(); break;`。
- [READ:src/client/client.cpp:823-838]：`driver_.SendApplicationPdu` 产线 → `transport.Write` 失败置 `error = "input write failed"` 返回 false；此错误串**唯一**来源是这里。
- 运行日志 [READ:F:\rtsc\evidence\D1\realtest\gui-out2.txt:645]：`input write failed: input write failed`，紧接 `:646` 进程 44.9 s 空转后收尾；`:666 application sends: input=12` 表明全会话确有 12 条输入被发出。
- 这是**传输层写失败**，语义是「对端连接已断」，与菜单是否转发鼠标是两件事。test-pattern server 短命（live=0，见题设/`:620-644` 约 400 fps 正常渲染后突降）与此完全吻合。

### 1.3 因果判定

「点菜单时退出」的充分解释：点菜单动作发生的同时（或紧随其前），短命服务端死亡；此后**任意一条到达转发段的输入事件**（例如移向菜单栏途中在客户区产生的 `kMouseMove`、或队列中残留事件）触发 `SendInput` → Write 失败 → `Close()`。菜单点击本身既不产生被转发的 `kMouseButton`（§2），也不制造 Write 失败。二者是**时间相关、非因果**。

---

## 2. Q1：菜单栏鼠标事件是否被错误转发？——证伪（不会到达转发链）

### 2.1 菜单栏是非客户区，由 USER32 管理

- 窗口以 `WS_OVERLAPPEDWINDOW` 创建，菜单作为 `CreateWindowExW(..., menu_)` 的 `hMenu` 参数传入 [READ:window_win32.cpp:375-379]，构建前 `AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, menu_ != nullptr)` 把菜单高度计入**非客户区** [READ:window_win32.cpp:365-376]。
- 全仓 `src/` **无** `WM_NCCALCSIZE`、**无** `DwmExtendFrameIntoClientArea`（[BASH:grep src 两符号 → No files found]）。`ApplyDarkFrame()` [READ:window_win32.cpp:599-617] 只设 DWM 颜色/圆角属性，**不**改写非客户区几何。故菜单栏没有自绘框架把它搬进客户区。
- 结论：菜单栏位于标准非客户区，命中由 USER32 按 `WM_MEASUREITEM` 几何完成 [READ:window_win32.cpp:1720-1742]，代码无手工命中（batch1050-B 已证 `GetMenuString` 无命中）。

### 2.2 菜单点击不进主 WndProc 的鼠标分支

- `OnNativeMessage` 的 `WM_LBUTTONDOWN/UP ...` 分支 [READ:window_win32.cpp:1150-1280] 只处理 **客户区** 鼠标消息（`WM_LBUTTONDOWN` 等是客户区消息；非客户区对应 `WM_NCLBUTTONDOWN`）。
- 全仓 `src/` **无** `WM_NCLBUTTONDOWN`/`WM_NCLBUTTONUP`/`WM_NCMOUSEMOVE` handler（[BASH:grep → No files found]）。点菜单栏产生 `WM_NCLBUTTONDOWN(HTMENU)` → `DefWindowProc` [READ:window_win32.cpp:1471-1474] 进入 USER32 菜单模态循环；随后 down/up 由 USER32 与弹出菜单窗口（#32768）消费，主窗口只收到 `WM_COMMAND/WM_INITMENU/WM_MENUSELECT`，**收不到** `WM_LBUTTONDOWN/UP`。
- 因此：菜单点击 → 不触发 `:1150-1280` → 不 `events_.push_back(kMouseButton)` → `main.cpp:4689` 的转发段根本看不到该点击。**不存在「菜单鼠标被转发远端」。**

### 2.3 与连接栏（bar）处理的区别 —— 先例不可类比

- 连接栏是**客户区自绘 overlay**：其点击以 `WM_MOUSEMOVE`/`WM_LBUTTONDOWN` 到达主 WndProc，命中测试 [READ:window_win32.cpp:1208-1259] 在客户区坐标内完成并 `return true` 消费，故不转发。batch967/972「幽灵释放/本地 chrome 消费」先例针对的正是**客户区**手势（按下 bar、滑出、在客户区释放）。
- 菜单栏在**非客户区**，点击从源头就不进这条链；两者机制不同。给菜单栏套用 bar 的坐标消费逻辑（见 §4）方向错误。

---

## 3. Q2：菜单栏几何 —— 非客户区，窗口层无法也不应靠客户区坐标判断

- 创建：`BuildMenus()` 先建 `menu_` [READ:window_win32.cpp:1523-1559]，`AdjustWindowRect(..., menu_ != nullptr)` 计入菜单高度 [READ:window_win32.cpp:376]，`SetMenu(hwnd_, menu_)` 挂到非客户区 [READ:window_win32.cpp:377-379, 557-559]。
- 全屏：`SetFullscreen(true)` `SetMenu(hwnd_, nullptr)` 隐藏菜单 [READ:window_win32.cpp:534-541]；窗口态恢复 [READ:window_win32.cpp:555-560]。
- owner-draw 只影响绘制（`WM_MEASUREITEM`/`WM_DRAWITEM` [READ:window_win32.cpp:799-806, 1720-1794]），**不改变命中归属**——batch1050-B 已确证命中由 USER32 完成。
- 能否用 `WM_NCHITTEST`/`by < menu_height` 判断？**技术上**非客户区命中会返回 `HTMENU`，但本客户端未处理 `WM_NCHITTEST`，且客户区 lParam 的 `y=0` 已是远端画面顶行（连接栏窗口态 `bar_.visible()` 恒 false，batch1055 已证）。若在客户区用 `by < menu_h` 吞事件，会**误吞远端桌面顶部的真实点击**，引入新缺陷。故该方案方向错误，不应采纳。

---

## 4. Q3：真实稳定会话下的影响 —— 无多余远端点击；不是「菜单功能不正常」的成因

- 正常稳定会话中，点菜单不生成被转发的 `kMouseButton`（§2），远端**收不到**来自本地菜单的点击，不会误点远端桌面/按钮。
- 用户在客户区移动鼠标去够菜单栏时产生的 `kMouseMove` 会被转发（`:1141-1148`）——这是**正常的远端指针移动**，不是缺陷；只有在传输已断时才因 Write 失败间接触发退出，而那是断连问题。
- 「菜单栏里面的功能很多没法用、不正常」的已知真因（均非输入转发）：
  - 连接未真正建立（TLS 证书警告卡在验证，从未进入有菜单的会话）[READ:.opencode/discover.md:1669-1670]；
  - UI 线程被 `PumpDrain` 网络解码饿死，菜单事件排队不处理 [READ:.opencode/discover.md:1728-1731]；
  - 模态对话框独占主线程 [READ:.opencode/discover.md:1760-1761]、[READ:docs/spec/modal-dialog-audit.md:27-54]；
  - `ApplyZoomInput` 曾静默 no-op 回归（已修）[READ:.opencode/discover.md:1665-1666]；
  - `--ui-debug-port` 下弹框退化为 printf 的 gate 假象 [READ:docs/spec/batch1050-audit-a.md:24-25]。
- 结论：题设命题不是「菜单功能不正常」的成因，也不是这些退出的成因。

---

## 5. Q4：若判定缺陷的最小修复 —— 不适用（命题证伪）

不修改 `window_win32.cpp` 鼠标分支、不修改 `main.cpp` 转发段。任何「按坐标吞菜单栏鼠标事件」的改动都会误伤远端客户区顶部点击，属引入新缺陷：

- 窗口态客户区顶部是远端画面，`bar_.visible()` 恒 false（batch1055 已证），`by < menu_h` 无法区分非客户区菜单点击（本就收不到）与远端顶部真实点击（必须转发）。
- 全屏态菜单栏已 `SetMenu(nullptr)` 隐藏 [READ:window_win32.cpp:540]，无菜单可吞。
- 连接栏 `bar_.visible()` 与客户区拖拽语义（batch972 的 `bar_held_buttons_`/`held_buttons_` 掩码）必须保持原样 [READ:window_win32.cpp:1182-1224]。

**可选的独立健壮性改进（非本命题、需另案评估）**：`main.cpp:4692` 的单条输入 Write 失败即关闭**所有**窗口，语义激进；在真实稳定会话中若偶发瞬时写失败会整体退出。是否改为「仅断连可见提示/重试」属产品决策，不在本审计范围，且与菜单无关。

---

## 6. Q5：非缺陷的确证要求 + 红/绿复测步骤

### 6.1 已有确证（源码 + 运行日志）
- 菜单栏非客户区、未改写非客户区几何 [READ:window_win32.cpp:365-379, 599-617]；grep 无 `WM_NCCALCSIZE`/`DwmExtendFrameIntoClientArea`/`WM_NCLBUTTON*`。
- 主 WndProc 无菜单点击鼠标 handler，MSG 分发直接落 DefWindowProc [READ:window_win32.cpp:1150-1280, 1460-1474]。
- 退出真因日志 [READ:evidence/D1/realtest/gui-out2.txt:645-646] + 代码路径 [READ:main.cpp:4687-4693 / client.cpp:823-838 / window_win32.cpp:776-785]。

### 6.2 建议升级为运行时铁证的红/绿探针（由执行 AI 定点执行；本审计不碰 GUI）
- **探针 A（菜单点击不产生 kMouseButton）**：在 `OnNativeMessage` 的 `WM_LBUTTONDOWN/UP` 入口与 `:1279 events_.push_back` 后各加一次性计数打印（临时 instrumentation，非产品改动）。窗口态真实鼠标点「查看→缩放→100%」，断言：菜单 down/up 期间 `kMouseButton` 计数**不增加**，且 `WM_COMMAND(kCmd3)` 增加 → 证明菜单点击未进转发链（绿）。红证（对照组）：在客户区点一下，应见 `kMouseButton` 增加（证明探针本身有效）。
- **探针 B（退出来自断连 Write 失败，非菜单转发）**：同一 exe、端口 3441、无 `--ui-debug-port`，`Start-Process -RedirectStandardOutput` 落文件；分别点「查看→缩放→100%」与「连接信息(C)」并配存活对照 [READ:.opencode/discover.md:1811]。绿判据：PID 存活、stdout 无 `input write failed`、无 WM_CLOSE 行、标题变 `RTSC - zoom 100%`。红证：主动 kill server 制造断连后再点任意菜单，应稳定复现 `input write failed` + 退出（证明退出由断连驱动，与菜单项无关）。
- **变异闭环（第 16 条）**：把 `SendInput` 失败分支的 `w->Close()` 临时替换为仅计数（红：断连后进程存活、计数+1）；恢复为 `Close()`（绿：退出）——证明「退出由 Write 失败路径驱动」可证伪，非假测试。
- 禁止用 `WM_COMMAND` 注入代替真实鼠标（batch1055 教训）；禁止整屏缩放截图取坐标（batch1001 教训）；popup 项用窗口级 region 1:1 坐标。

---

## 7. 与双审的交叉核验状态

- 已向组内审计 AI（ses_d852dc02cffe5zp6s76EmSoOWj）relay 初判，请其独立复核三点：①菜单栏确为非客户区/USER32+#32768 拦截、主 WndProc 收不到菜单 down/up（owner-draw/自绘 frame 是否有反例）；②「无 WM_CLOSE + input write failed」是否确为断连所致而非菜单转发；③是否残留 ghost-release 之类真实缺陷。
- 待其回复后据实证修订本报告并双审盖章，再 relay parent。

## 8. 证据索引（汇总）

[READ:window_win32.cpp:365-379,534-560,599-617,776-785,792-829,944-951,1074-1148,1150-1280,1460-1474,1499-1559,1720-1794]
[READ:tools/rtsc_gui/main.cpp:4687-4704]
[READ:src/client/client.cpp:823-838]
[READ:evidence/D1/realtest/gui-out2.txt:620-666]
[READ:docs/spec/batch1050-audit-a.md, batch1050-audit-b.md, batch1055-zoom-audit-a.md, batch1055-zoom-audit-b.md, modal-dialog-audit.md]
[READ:.opencode/discover.md:1665-1671,1728-1731,1760-1761,1804-1811]
[BASH:grep src `WM_NCCALCSIZE`/`DwmExtendFrameIntoClientArea`/`WM_NCLBUTTON*` → No files found]
