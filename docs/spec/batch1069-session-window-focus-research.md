# Batch1069 会话窗口焦点链路静态研究（session-window-focus-research）

- 角色：explore 子代理，纯只读静态研究；**未改任何产品/测试代码**，未运行 GUI/桌面实验/键鼠注入。
- 基线：工作树为多代理共享未提交态（`git status --short` 显示 `tools/rtsc_gui/main.cpp`、`src/ui/window_win32.cpp` 等在途修改）。**行号随在途改动漂移**，引用同时给出符号名，漂移时按符号复核（同 `docs/spec/input-injection-evidence.md:4-6` 约定）。
- 研究触发：父代理怀疑「从连接对话框重入后新窗口无焦点，物理鼠标点击进了别的窗口」。本报告只查明代码事实，不编造 Windows / mstsc 行为。

---

## 0. 结论速览

**三选一判定：③ 证据不足（需运行时验证）。** 但附带一个**客观结构缺口**（代码事实）：会话窗口创建路径**完全没有显式获取前台/键盘焦点**，且前置的连接对话框被销毁时也没有把前台交还 RTSC。这是与用户报障一致的首要假设，但「无显式聚焦 → 窗口真的无焦点 → 物理点击不进 WndProc」这条因果链的末端依赖 Windows 前台/Z 序/激活规则，静态不可证、且被禁止从实现反推，故不能盖章为①，也不能盖章为②（②要求断言「Windows 自动继承前台、焦点正常」，同为被禁止的微软行为断言）。

- 不是②的反证（代码事实）：项目自身在别处**显式**调用了 `SetForegroundWindow`（error 对话框 `error_dialog_win32.cpp:323-324`），连接对话框自身也对「无焦点」类 bug 做过 `SetFocus(host_)` 修复并留下注释（`connect_dialog_win32.cpp:1041-1044`）——说明作者并未依赖「自动激活」。
- 不是（已证）①的原因：唯一一次「真实物理鼠标」实验是先 `desktop_control focus_window` **强制聚焦**后才点击（`[READ:.opencode/process.md:2099]` / `[READ:docs/spec/live-mouse-diagnosis.md:21]`），从未验证窗口**自主**获得焦点；且鼠标点击通常投递给光标下的窗口（与键盘焦点非同一概念），「焦点→鼠标不达 WndProc」的因果需运行时证据。
- **解决③的最小运行时判据**：正常走「连接对话框→会话窗口」流程、**不做任何 focus 操作**，读 `GetForegroundWindow()==会话 hwnd`、`GetActiveWindow()`、`GetFocus()`，再物理点击一次看 `input_forwarded` 是否自增。该判据同时就是第 3 节红证设计。

---

## 1. 完整焦点链路追查

### 1.1 连接对话框是模态框，且 owner/parent 为 NULL

- 调用点两处，均传 `nullptr` 作为 parent：
  - `[READ:tools/rtsc_gui/main.cpp:1460]` `if (!rtsc::gui::ShowConnectionDialog(nullptr, initial, chosen, &dbg_queue))`（无目标对话框）
  - `[READ:tools/rtsc_gui/main.cpp:1588]` `if (!rtsc::gui::ShowConnectionDialog(nullptr, initial, filled, &dbg_queue))`（凭证修复对话框）
- `ShowConnectionDialog`（`connect_dialog_win32.cpp:1321-1330`）→ `dlg.Create(parent, ...)` → `parent_ = reinterpret_cast<HWND>(parent)` = `nullptr`（`:201`）。
- 窗口以 **NULL owner** 创建：`CreateWindowExW(0, kClassName, kTitle, kStyle, ..., parent_, nullptr, ...)`（`:240-242`）。`kStyle = WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN`（`:504-505`），`exStyle=0`。
- `RunModal()`（`:254-291`）：`if (parent_ != nullptr) EnableWindow(parent_, FALSE);`（`:255`）**被跳过**；`ShowWindow(hwnd_,SW_SHOW); UpdateWindow(hwnd_);`（`:256-257`）；`PeekMessageW` 模态泵（`:259-286`）。模态泵本身无焦点获取。
- 对话框自身的键盘焦点靠 `SetFocus(host_)`（`:1044`，注释 `:1041-1043` 明确记载「the dialog used to appear with no focus, so the first keystroke went nowhere until the operator clicked a control」）——这是**同项目同类型 bug 已修复的代码事实**。

### 1.2 对话框关闭：直接 DestroyWindow，无 EndDialog，无前台交还

- 关闭路径只有两条，均直接销毁窗口：
  - 确认：`RequestConnect()` → `done_=true; DestroyWindow(hwnd_);`（`:1252-1253`）
  - 取消：`Cancel()` → `cancelled_=true; done_=true; DestroyWindow(hwnd_);`（`:1257-1259`）
  - `WM_CLOSE` 也走 `Cancel()`（`:574-576`）。**全文件无 `EndDialog`**（它是自绘普通窗口，非资源对话框）。
- 模态循环退出后的前台恢复语句：`if (parent_ != nullptr) { EnableWindow(parent_, TRUE); SetForegroundWindow(parent_); }`（`:287-290`）——**因 parent_==nullptr 被整体跳过**。这是链路里唯一一处本可「把前台交还 RTSC」的代码，实际未执行。
- **销毁后焦点落到哪个窗口（owner？桌面？）**：UNVERIFIED。代码事实只能确认「owner/parent 为 NULL、且未显式恢复前台」；销毁后 Windows 具体把前台/焦点交给谁属 OS 行为，禁止从实现反推（逆向工程硬纪律）。

### 1.3 对话框关闭后如何重入到 CreateWindow（main.cpp:1904）

两条路径，最终都到 `CreateWindow`：

- **路径 A（无目标对话框，`:1460`）**：成功后 `chosen.host` 非空 → 用 `ConnectionRequestToArgs` 构造 `args2`，回灌 recognised_options，最后 **`return main(argv2.size(), argv2.data())`**（`:1472-1504`）——这是一次**完整递归重入 main()**。第二次 main 因已有 host 不再弹框，继续下行至 `:1904`。
- **路径 B（凭证修复对话框，`:1588`）**：成功后不递归，就地回填 host/port/user/password/tls/宽度等（`:1592-1690` 区间），同一 main 调用继续下行至 `:1904`。
- 无论哪条路径：**对话框销毁（前台未交还）→ 会话窗口创建之间没有任何焦点管理代码**（`:1504` 与 `:1904` 之间、`:1588` 与 `:1904` 之间均无 SetForegroundWindow/SetFocus/Activate 类调用）。

### 1.4 会话窗口 CreateWindowInternal 路径：ShowWindow/SW_SHOW 后**无任何主动聚焦**

调用链：`CreateWindow`（`window.cpp:58-79`）→ `CreateWin32Window`（`window_win32.cpp:2558-2563`）→ `Win32Window::Start(why)`（`:349`）。

- 窗口类：`WNDCLASSEXW wc{}`（`:351`），`wc.style` 未设置（零），无可激活相关类样式；`RegisterClassExW`（`:359`）。
- 窗口：`CreateWindowExW(0, kClassName, L"RTSC", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, ...)`（`:377-379`）——`exStyle=0`（**无 WS_EX_APPWINDOW，也无 WS_EX_NOACTIVATE**），`style=WS_OVERLAPPEDWINDOW`（标准可激活窗口）。
- 焦点相关：`:409` `ShowWindow(hwnd_, SW_SHOW);`、`:410` `UpdateWindow(hwnd_);`。**此后没有任何 `SetForegroundWindow` / `SetFocus` / `SetActiveWindow` / `BringWindowToTop`**。
- 全仓穷举核验（只读 grep）：
  - `[BASH] GetForegroundWindow in all *.cpp/*.h under src,include,tools → (none)`（并见 `[READ:docs/spec/input-batch12-review-I.md:325]`「全仓无 GetForegroundWindow」）
  - `src/ui` 全目录：唯一的 `SetForegroundWindow` 命中为 0；`window_win32.cpp` 中唯一 `SetWindowPos(..., HWND_TOP, ...)` 在 `:552`，属 `SetFullscreen`（仅 `/f` 启动全屏时走），影响 Z 序不等于激活。
  - 连接/会话路径中 `SetForegroundWindow` 唯一命中：`connect_dialog_win32.cpp:289`（被跳过，见 1.2）。
- `WM_KILLFOCUS`/`WM_ACTIVATE` 处理器（`:830-843`）只在失焦时 `ReleaseHeldKeys/ReleaseHeldButtons`（防远端粘键），**不负责获取焦点**。

### 1.5 「对话框前台→新窗口自动继承前台」是否有合法代码路径

- **代码事实**：无任何一行代码主动把会话窗口置前；也没有任何代码在对话框销毁后恢复前台。因此「自动继承」若成立，完全是 OS 行为，不在本仓源码内。
- **项目内反证（代码事实，非微软行为断言）**：
  - `error_dialog_win32.cpp:323-324`：`ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd);` —— 作者显式置前。
  - `help_dialog_win32.cpp:157`、`connect_dialog_win32.cpp:289`：对话框关闭时显式 `SetForegroundWindow(parent_)` 恢复焦点。
  - `connect_dialog_win32.cpp:1041-1044`：为「无焦点」亲自补 `SetFocus`。
  - 结论：本项目其他顶层窗口**不依赖**自动激活；会话窗口路径是这套惯例里的**孤立缺口**。
- **是否为「合法继承」**：UNVERIFIED（需 0 节运行时判据）。禁止据实现断言 Windows 一定继承或一定不继承。

---

## 2. 三选一判定与证据

| 选项 | 判定 | 理由 |
|---|---|---|
| ① 真结构性缺陷（有明确代码路径使窗口无焦点） | **不成立（当前证据不足盖章）** | 「无显式聚焦」是明确代码事实，但「→窗口真的无焦点→物理点击不进 WndProc」末端依赖 Windows 前台/Z 序/激活规则（UNVERIFIED，禁反推）；且唯一真实鼠标实验是先强制聚焦，未测自主聚焦；鼠标点击一般投递给光标下窗口，与键盘焦点非同概念。 |
| ② 不是缺陷（Windows 自动继承前台，焦点正常） | **不成立** | 要断言「自动继承且正常」必须声明微软行为，被纪律禁止；项目内 error 对话框/对话框 SetFocus 的先例表明作者不依赖自动激活。 |
| ③ 证据不足（需运行时验证） | **✅ 采纳** | 结构缺口客观存在（代码事实），且是首要假设；但决定性因果必须由 0 节运行时判据确认。 |

**证据清单（操作性论断均附 [READ]）：**

- 会话窗口无主动聚焦：`[READ:src/ui/window_win32.cpp:377-379]`（CreateWindowExW，exStyle=0）、`[READ:src/ui/window_win32.cpp:408-410]`（仅 ShowWindow/UpdateWindow）、`[BASH]` 全仓 grep 零 `GetForegroundWindow` / `src/ui` 零 `SetForegroundWindow|SetFocus|SetActiveWindow|BringWindowToTop`。
- 对话框 owner=NULL：`[READ:tools/rtsc_gui/main.cpp:1460]`、`[READ:tools/rtsc_gui/main.cpp:1588]`、`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:201]`、`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:240-242]`。
- 对话框直接 DestroyWindow、无 EndDialog：`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:1252-1253]`、`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:1257-1259]`、`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:574-576]`。
- 前台交还语句被跳过：`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:287-290]`。
- 重入到 CreateWindow：`[READ:tools/rtsc_gui/main.cpp:1504]`（递归 main）、`[READ:tools/rtsc_gui/main.cpp:1588]`→`[READ:tools/rtsc_gui/main.cpp:1904]`。
- 项目内显式聚焦先例：`[READ:tools/rtsc_gui/error_dialog_win32.cpp:323-324]`、`[READ:tools/rtsc_gui/connect_dialog_win32.cpp:1041-1044]`。
- 唯一真实鼠标实验先强制聚焦：`[READ:.opencode/process.md:2099]`、`[READ:docs/spec/live-mouse-diagnosis.md:21]`。

---

## 3. 条件性最小修复方案（若运行时判据把③坐实为①；当前按「防御性加固」提出，不声称修复已确认缺陷）

### 3.1 精确位置与代码形态

**文件**：`src/ui/window_win32.cpp`，`Win32Window::Start`，紧跟 `:409-410` 的 `ShowWindow/UpdateWindow` 之后（符号锚点：`ShowWindow(hwnd_, SW_SHOW)` 后、`ApplyDarkFrame()` 前）。

```cpp
ShowWindow(hwnd_, SW_SHOW);
UpdateWindow(hwnd_);
// 前置的连接对话框被销毁后不会把前台交还 RTSC（parent==NULL 时
// RunModal 的 SetForegroundWindow(parent_) 被跳过）。会话窗口必须
// 自己争取前台，否则可能停留在其他窗口后面，物理点击落到别的窗口。
// ShowWindow 不保证激活非前台线程的窗口；best-effort，失败不阻断创建。
SetForegroundWindow(hwnd_);
```

- 最小性：仅增一行（可加 `if (!SetForegroundWindow(hwnd_)) { /* 可选 BringWindowToTop(hwnd_); */ }` 变体），落在单一文件单一函数，不触碰协议/转发链。
- 保留动态配置能力：不新增编译开关、不阉割任何 env/options；`backend` 选择、`/f`、多屏等既有渠道不变。本改动仅 Win32 后端生效，headless/X11/Wayland 不受影响（各自独立 `Start`）。

### 3.2 Windows 焦点锁定规则讨论（机制推演，UNVERIFIED，不作既成事实）

- 已知文档规则（引自已取证文档，非本文反推）：`SetForegroundWindow` 对「后台进程」会被拒；但**由用户启动、处于启动期的应用**通常可获得前台权限；`docs/spec/input-injection-evidence.md:551-555`（D2/D4/D6）与 `:588-592` 记载了前台窗口/单焦点/last-writer-wins 等语义。
- 本场景落点：会话窗口在连接对话框（刚被用户操作过的前台窗口）销毁后**同一线程**紧接着创建，若该线程此刻仍保有前台权限，则即时 `SetForegroundWindow(hwnd_)` 属「前台进程创建/激活窗口」的合法窗口；若前台已被 OS 转交他进程，则调用被拒——此时为 best-effort 无副作用（窗口仍可见、可被点击激活）。
- 若运行时证明被拒且确有需要，再升级为 stronger 变体（`AttachThreadInput` 到前台线程再 `SetForegroundWindow`，或 `BringWindowToTop`+按键模拟），**但均需运行时证据后才引入**，本方案不预置。

### 3.3 多屏 / 另一显示器场景副作用

- `CreateWindowExW` 用 `CW_USEDEFAULT`（`:378`）——窗口落在哪个显示器由 Windows 决定；`SetForegroundWindow` **只改激活、不改位置**，不会改变窗口所在显示器，也不干扰 `SetFullscreen`（`:545-554` 的 `MonitorFromWindow` + `HWND_TOP`）。
- 副作用（需评估）：主动置前会**从用户当前应用抢走焦点**（例如用户在另一屏的 Edge）。但会话窗口创建时刻本就是用户主动发起连接的时刻，抢焦点符合预期；且窗口在哪一屏不应成为「是否置前」的条件——恰恰是窗口在另一屏时，用户更需要它成为前台以便操作。
- 不改变 `input_forwarded` 计数语义、不引入鼠标事件回边（与 batch1067/batch1068 的排除结论兼容：`[READ:docs/spec/batch1067-multimon-input-audit.md:12-14]`、`[READ:docs/spec/batch1068-inject-filter-audit-a.md:5]`）。

### 3.4 红证设计（可证伪）

决定性原则：**这套红证同时就是 0 节③→①/② 的运行时判别器**——若「无修复」基线就显示 `GetForegroundWindow()==hwnd`，则②成立、修复不必要；若基线显示不等于，则①成立、修复有效。

1. **可观测锚点（测试探针，非产品改动）**：在 `Win32Window::Start` 的 `ShowWindow/UpdateWindow` 后一次性输出/写 debug 状态：`GetForegroundWindow()==hwnd_`、`GetActiveWindow()==hwnd_`、`GetFocus()`，并暴露为 debug state 字段（沿用 main.cpp:3303/3468 的快照机制），使 CDP 只读即可判定，无需桌面注入。
2. **绿证（有修复）**：走正常「连接对话框→会话窗口」流程，全程不调用 `focus_window`；断言 `foreground_ok=true`；再物理点击客户区一点，`input_forwarded` 自增。
3. **红证（变异去聚焦）**：临时删掉 3.1 新增的 `SetForegroundWindow(hwnd_)` 一行 → 在同一流程下断言 `foreground_ok` 由真转假（且若同时观察物理点击不达 WndProc / `input_forwarded` 不自增，则坐实①）。
4. **阴性对照（防假测试）**：保留真实鼠标 + `focus_window` 的既有实验（`[READ:.opencode/process.md:2099]`）必须仍为绿（`input_forwarded 0→21`），证明探针本身不破坏转发链。
5. **判定门槛**：红证只有在「基线确实转红」时才有意义；若基线恒绿（OS 自动激活），则判②并**不落地修复**，避免把无关改动强加给用户（最小改动原则，同 batch1068 收口 `[READ:.opencode/process.md:2130]`）。

---

## 4. 已有取证文档中「前台争用导致点击假象」的结论（逐条 file:line）

- `[READ:docs/spec/live-mouse-diagnosis.md:19-22]`：合成 PostMessage「绕过焦点」(+4)、debug 注入「走 CDP 队列，与用户物理鼠标不同源」、真实鼠标「我强制聚焦了窗口」(+21)、取证前台是 Edge（推测用户点击进了 Edge）。
- `[READ:docs/spec/live-mouse-diagnosis.md:27-29]`：**关键逻辑漏洞**——所有实验都在「窗口已收到消息」前提下证明转发；用户问题可能在更前面一环（物理点击是否进 RTSC 窗口），「链路通」不能否定报障。
- `[READ:docs/spec/live-mouse-diagnosis.md:36-41]`：最小确认动作（拖主屏/确保前台/点标题栏聚焦/点远端明确目标）；分支「好了=焦点/副屏窗口状态问题，改进方向=窗口创建时主动置前聚焦」，与本方案方向一致。
- `[READ:docs/spec/batch1054-menu-full-regression.md:37]`：「共享桌面前台被用户/其它窗口持续争用时，裸坐标点击会落到错误窗口造成假象；必须 window 参数聚焦+校验，且区分『菜单本身无效果』与『环境会话断连/焦点争用』」。
- `[READ:docs/spec/batch1054-menu-full-regression.md:17-20]`：智能卡勾像素、WinKey、保存截图/连接文件均因「前台争用」标 UNVERIFIED（非缺陷）。
- `[READ:.opencode/process.md:2090]`：取证时前台是 Edge(PID75256)、RTSC(PID76668) 非前台——物理点击未进 RTSC WndProc 的强证据。
- `[READ:.opencode/process.md:2100]`：父代理定案「窗口焦点/双显示器使用问题，不是 RTSC 输入编码缺陷」。
- `[READ:.opencode/process.md:2134-2135]`：诚实纠正——强制聚焦/绕过焦点的实验不能否定焦点类报障，需在用户真实条件下验证。
- 关联旁支（均与本文判定隔离）：副屏事件风暴=测试工具副作用 `[READ:docs/spec/batch1067-multimon-input-audit.md:12-14]`；同机注入回授=仅理论风险 `[READ:docs/spec/batch1068-inject-filter-audit-a.md:5,84]`。

---

## 5. UNVERIFIED 汇总（禁止当结论用）

1. 连接对话框 `DestroyWindow` 后前台/键盘焦点究竟落到哪个窗口（owner/NULL/桌面/其他进程）——OS 行为，无运行时取证。
2. 会话窗口 `ShowWindow(SW_SHOW)` 后是否自动成为前台/激活窗口——OS 行为，唯一真实实验先强制聚焦，未测自主聚焦。
3. 「无显式聚焦」是否实际导致物理鼠标点击不进 RTSC WndProc ——需 3.4 红证/绿证。
4. `SetForegroundWindow(hwnd_)` 在该时点是否会被 Windows 前台锁定拒绝——需运行时。
5. 用户「窗口经常在另一显示器」的窗口实际位置/Z 序，以及是否被 Edge 等窗口覆盖——未取证。
6. 路径 A 的递归 `main()` 与路径 B 的直线继续，在「前台是否保留」上是否存在差异——静态无法区分，需分别运行时取证。

---

## 6. 交付与边界

- 本报告为纯静态研究；3 节方案是**条件性防御加固提案**，不构成本轮改码授权。
- 未改产品代码、未跑桌面实验；所有操作性论断附 [READ:路径:行]，所有 OS/微软行为相关结论均标 UNVERIFIED 或未作断言。
- 建议父代理：先按 0 节/3.4 做一次「不强制聚焦」的运行时判别，再决定是落地 3.1 修复（①）还是判定为②（无需改动）；在此之前不要仅凭「链路通」收口用户报障。
