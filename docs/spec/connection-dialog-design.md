# 连接前界面对话框设计稿（深色毛玻璃 / 免密与密码双模式）

- 角色：设计子代理（仅产出本文件，不改产品代码/测试/CMake）。
- 日期：2026-11-22
- 状态：设计稿（待用户拍板开放问题 §7，未进入实现）。
- 语言：中文。

---

## 0. 结论摘要与现状校正

| 问题 | 结论 | 证据 |
|---|---|---|
| 当前是否**完全没有**连接对话框？ | **否**。已存在 Win32 经典连接对话框（`tools/rtsc_gui/connect_dialog_win32.cpp`，588 行）+ 头文件；由 `rtsc::gui::ShowConnectionDialog(void*, const ConnectionRequest&, ConnectionRequest&, PendingCommandQueue*)` 暴露，返回 `bool`（确认=true，取消=false）。 | [READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.h:34-36] [READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.cpp:566-575] |
| 它现在长什么样？ | 经典 Win32 控件：`WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU`、`WS_EX_DLGMODALFRAME`、420x348、系统字体、灰底（`COLOR_BTNFACE+1`）、静态文本标签 + EDIT + 复选框 + 两个按钮。**无页签、无深色、无毛玻璃、无居中图标卡片、无免密模式。** | [READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.cpp:23-24] [READ:...:82] [READ:...:278-279] [READ:...:90-92] [READ:...:327-440] |
| 「免密远控」是否已有语义？ | **无**。协议/凭据层无任何“免密/免校验码”概念；安全层只有 TLS 严格/宽松（`--tls-insecure`）与 CredSSP/标准 RDP 安全。全仓检索 `免密|passwordless|no.?password|校验码|auth.?mode` 在 include/src 命中 0。 | [BASH: Get-ChildItem -Recurse -File include,src | Select-String -Pattern "免密|passwordless|no.?password|免密远控|校验码|auth.?mode" → 无输出] |
| Win32 后端现有绘制能力？ | 仅 GDI：`CreateDIBSection` + `BitBlt` 呈现 RGBA 表面；`WM_NCHITTEST` 命中测试；`WM_PAINT` 画连接条。**无** DWM / `DwmExtendFrameIntoClientArea` / `WS_EX_LAYERED` / `SetLayeredWindowAttributes` / `RoundRect` / Direct2D / DirectComposition（全仓 src/include/tools 检索命中 0；`rtsc_ui` 仅链接 `user32 gdi32`）。 | [READ:F:\rtsc\src\ui\window_win32.cpp:178-189] [READ:...:264-304] [READ:...:389] [READ:...:647-670] [READ:F:\rtsc\CMakeLists.txt:740] [BASH: Select-String Dwm|d2d1|DirectComposition|WS_EX_LAYERED → 无输出] |
| CLI 直连是否保留？ | 保留，且是既有行为：host 为空才进对话框，host 非空直接连。 | [READ:F:\rtsc\tools\rtsc_gui\main.cpp:1233-1305] |
| 测试如何约束对话框？ | 无法链接 `rtsc_gui` 可执行文件，只能**结构性源码守卫**（读源文件找子串 + 顺序断言）。既有同类守卫见 `tests/test_ui.cpp`。 | [READ:F:\rtsc\tests\test_ui.cpp:1700-1717] [READ:...:1748-1779] [READ:...:1781-1811] |

> 校正说明：任务书称“当前没有任何连接前对话框”，与实际不符。实际是**有对话框但样式/能力不达诉求**。本设计按“在既有 `ShowConnectionDialog` 入口上重做”为基线（不新造平行入口，避免两套连接路径），并把“是否保留旧样式”列为 §7 开放问题。

---

## 1. 交互流程

### 1.1 主流程（CLI 参数不全时）

```
启动 rtsc_gui（无 host 或凭据缺失）
        │
        ▼
[判定] host 为空 或 (user/password 缺失 且 .rdp 未设 prompt for credentials:i:0)
        │  否 → 直接连接（既有路径，跳过对话框；脚本兼容）
        ▼  是
[前置] 构造 ConnectionRequest initial：host/port/domain/user/password/tls_insecure
        │      （来自 CLI 位置参数或 .rdp full address/username/domain）
        ▼
[显示] ShowConnectionDialog(parent=nullptr, initial, out, dbg_queue)
        │      —— 深色毛玻璃窗口，居中于父/屏幕，模态
        ▼
[页签] 默认页签（待定，见 §7-Q1）
        ├─ 页签A「免密远控」：主机 / 端口 / 账号（+ 可选备注）
        └─ 页签B「密码校验」：主机 / 端口 / 域 / 账号 / 密码 / 忽略TLS / 剪贴板 / 音频 / 宽高 / 色深
        ▼
[填写] 输入校验（实时 + 提交时复校，见 §4）
        ▼
[提交] 点击蓝色主按钮「连接」（或 Enter）
        │
        ├─ 校验失败 → 就地错误提示（§4.3），停留当前页签
        ▼
[关闭] 校验通过 → 收集字段 → 关闭对话框（返回 true）
        ▼
[重入] main 把 ConnectionRequestToArgs(out) 作为位置参数，附带原 recognised_options，
        │      递归调用 main()（既有实现，保证“只有一条连接代码路径”）
        ▼
[会话] 既有 Window/Surface 会话窗口出现（CreateWindow → Present 渲染循环）
```

### 1.2 CLI 参数齐全时跳过对话框

- 判据：`host` 非空，且 `user`/`password` 均非空（或 .rdp 提供）。
- 行为：**不进对话框**，走既有连接路径。这是必须保持的脚本兼容（§7-Q2）。
- 依据：现有 `main.cpp` 仅在 `!have_endpoint` 或凭据缺失时调 `ShowConnectionDialog`；host 齐全时直接构建 driver 连接。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1233-1267] [READ:...:1353-1397]

### 1.3 取消/关闭

- 取消按钮、标题栏关闭、ESC 三者等价 → 返回 `false`，main `return 0`（非错误）。[READ:F:\rtsc\tools\rtsc_gui\main.cpp:1263-1266]
- 密码字段不持久化、不落盘、不入日志（既有头文件约定）。[READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.h:9-11]

---

## 2. 布局规格

### 2.1 尺寸与几何（逻辑像素 @96DPI，随 DPI 缩放）

| 项 | 值 | 说明 |
|---|---|---|
| 窗口内容尺寸 | 480 × 520（固定，最大化禁用） | 两页签共用同一外框；高度容纳页签内容最多者 |
| 窗口圆角 | 12 px（DWM 圆角） | Windows 11 用 `DWMWA_WINDOW_CORNER_PREFERENCE=DWMWCP_ROUND`；Windows 10 回退无圆角/方形 |
| 外边距 | 24 px | 卡片与窗口边缘 |
| 图标卡片 | 80 × 80，居中，距顶 28 px | 圆角 16 px；放置产品图标（可后续替换） |
| 标题 | 「连接到远程电脑」，16 px，Semibold | 卡片下方 16 px |
| 副标题 | 「选择校验方式并填写目标主机」，12 px，次要色 | 标题下方 6 px |
| 页签条 | 高 40 px，左右各一，等宽 | 下划线指示当前页签；选中主色描边 |
| 输入框 | 高 40 px，圆角 8 px | 聚焦时 2px 主色描边 |
| 主按钮 | 高 44 px，圆角 10 px，通栏 | 「连接」 |
| 次按钮 | 文字按钮，高 32 px | 「取消」 |
| 错误条 | 高自适应，圆角 8 px | 主按钮上方 |

### 2.2 深色毛玻璃实现路线（Windows）

需求“深色毛玻璃”= 半透明 + 背景模糊。两条候选路线：

| 路线 | 机制 | 优点 | 代价/风险 | 结论 |
|---|---|---|---|---|
| **A. DWM 背面模糊（推荐主路径）** | `DwmExtendFrameIntoClientArea(hWnd, &margins=-1)` 扩展 DWM 框架；`DwmEnableBlurBehindWindow` 或 `DWMWA_SYSTEMBACKDROP_TYPE`（Win11 `DWMSBT_TRANSIENT`≈Acrylic / `DWMSBT_MICA`） | 系统合成、成本低、与 DWM 圆角天然一致；Win11 上 Acrylic/Mica 一句属性即可 | Win10 无 Mica；`DWMWA_SYSTEMBACKDROP_TYPE` 仅 Win11 22621+；需 `dwmapi.lib` | **主路径** |
| **B. DirectComposition / D2D 自绘** | `dcomp` + `d2d1` 建视觉树，背景采集/模糊自行实现 | 可精确控制模糊与控件动画；不依赖系统主题 | 实现量大；模糊需 Direct2D 效果或自行取背景；需引入 `dcomp.lib`/`d2d1.lib` | **回退/增强**，仅当 A 不满足视觉时启用 |

- 用户已明确授权 D2D 兜底（“GDI 实现不了就用 D2D”）。设计结论：**A 为默认，B 为可选增强**；二者都不破坏非 Windows 后端（§3.2）。
- 关键约束：现有 `rtsc_ui` 只链接 `user32 gdi32` [READ:F:\rtsc\CMakeLists.txt:740]，且 `window_win32.cpp` 无 DWM 调用。**对话框属于 `rtsc_gui` 可执行文件层**（§3.1），故只需给 `rtsc_gui` 增链接 `dwmapi`（Win11 增强时再加 `dcomp d2d1`），**不触碰 `rtsc_ui` 的库依赖**，避免污染 X11/Wayland 构建。
- 半透明背景下文字可读性：输入区加 60% 不透明深色填充（`#1F1F1F @ 200/255`），卡片 75% 不透明。

### 2.3 色值（深色主题）

| 用途 | 色值 | 说明 |
|---|---|---|
| 窗口/卡片底 | `#1F1F1F`，alpha 200–220 / 255 | 毛玻璃上叠加层 |
| 输入框底 | `#2A2A2A` | 未聚焦 |
| 输入框描边 | `#3A3A3A`；聚焦 `#2F6FED` | |
| **主按钮（蓝）** | 正常 `#2F6FED`，悬停 `#3B7BFF`，按下 `#2559C4`，禁用 `#3A4A63` | 文字 `#FFFFFF` |
| 主文本 | `#F5F5F5` | |
| 次要文本 | `#A0A0A0` | 标签/副标题 |
| 错误底/描边 | `#3A1F1F` / `#7A2E2E` | 文字 `#FF8A8A` |
| 页签选中下划线 | `#2F6FED` | |
| 成功/连接中指示 | `#3B7BFF`（spinner） | |

> 色值为设计约定；“蓝色主按钮”以 `#2F6FED` 为基线，最终可由用户微调（§7-Q5）。

### 2.4 居中图标卡片

- 80×80 圆角矩形，内部居中放置矢量图标（建议 48×48 远程桌面/显示器图形）。
- 卡片底 `#2A2A2A` + 1px 描边 `#3A3A3A`，与窗口水平居中。
- 无障碍：卡片 `role=image`，`aria-label="RTSC 远程桌面"`。

### 2.5 两页签切换

| 页签 | 字段 | 说明 |
|---|---|---|
| **免密远控** | 主机、端口、账号（+ 可选“备注/连接码”字段，语义见 §7-Q3） | 不收集密码 |
| **密码校验** | 主机、端口、域、账号、密码、忽略TLS证书、剪贴板、音频、宽度、高度、色深 | 与既有对话框字段对齐 |

- 切换行为：主机/端口为**共享字段**（两页签同值）；切换时不清空；页签切换不触发连接。
- 默认页签：待拍板（§7-Q1）。
- 页签内容区高度不足时，页签 B 内部纵向滚动（自定义绘制，非系统控件）。

---

## 3. 与既有 Window/Surface 抽象的契合

### 3.1 形态选择：独立窗口类 vs `window_win32` 内绘制态

| 方案 | 描述 | 取舍 |
|---|---|---|
| **方案一：独立 Win32 对话框窗口类（推荐）** | 在 `tools/rtsc_gui/` 新增对话框源文件（如 `connect_dialog_dark_win32.cpp/.h`），自持 HWND + 自绘（DWM/D2D）；对 `rtsc_gui` main 暴露与现在同形的 `ShowConnectionDialog(...)`（增强签名，见 §3.3） | ✅ 不侵入 `rtsc_ui`；✅ 非 Windows 编译零影响；✅ 毛玻璃/D2D 资源生命周期限于对话框；✅ 与既有 `connect_dialog_win32` 同层，符合“GUI 工具层不入库”的既有分层（`rtsc_gui` 的 dialog 本就是 Win32-only helper）[READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.h:1-11] |
| 方案二：`window_win32` 内绘制态 | 把对话框做成会话窗口的一个模态状态 | ❌ 会让 `rtsc_ui` 依赖 DWM/D2D/复杂命中测试；❌ 破坏 headless/X11/Wayland 后端编译；❌ 会话窗口与连接前 UI 生命周期不同，强耦合 |

**结论：方案一**。理由：`Window`/`Surface` 抽象服务于**会话窗口**（渲染远程桌面、转发输入），而连接前对话框是**纯本地 UI**，不需要 Surface/输入事件队列；把它塞进 `Window` 会污染平台无关抽象并拖累其它后端。对话框通过既有 `ConnectionRequest` 结构与 main 解耦，这正是现有代码已采用的模式（“对话框只收集字段，转成 CLI 参数”）。[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.h:78-103]

### 3.2 各后端降级策略（不允许破坏现有后端编译）

| 后端 | 行为 | 说明 |
|---|---|---|
| Win32 | 完整深色毛玻璃（DWM 主路径，D2D 可选增强） | 唯一有 UI 的后端 |
| X11（`RTSC_UI_X11`） | 回退到既有经典 Win32 对话框？**否**——X11 上 `ShowConnectionDialog` 现返回 `false`（stub），行为保持：不弹对话框，走 usage/报错 | [READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.cpp:579-586] 编译不受影响（`#if defined(_WIN32)` 包裹） |
| Wayland（`RTSC_UI_WAYLAND`） | 同上，stub 返回 `false` | 同上 |
| headless | stub 返回 `false` | 同上；测试/CI 行为不变 |

- **硬约束**：新对话框代码必须整体位于 `#if defined(_WIN32)` 内（或独立文件仅在 Windows 目标编译），stub 分支保留原签名，确保 `RTSC_UI_X11`/`RTSC_UI_WAYLAND`/非 Windows 工具链**零改动编译通过**。
- CMake：`rtsc_gui` 目标按需加 `dwmapi`（及可选 `dcomp d2d1`），不改 `rtsc_ui` 的链接项。[READ:F:\rtsc\CMakeLists.txt:808-819]

### 3.3 接口与状态可见性

- 现有 `ShowConnectionDialog` 返回 `bool`，`out` 仅在确认时填充；取消时 `out` 不动。**连接中/失败态需要把状态暴露给 main/调试通道**，故建议扩展接口（见 §4），但保持向后兼容：
  - 保留 `bool ShowConnectionDialog(void*, const ConnectionRequest&, ConnectionRequest&, PendingCommandQueue*)`；
  - 增加可选 `DialogStatus* status = nullptr` 出参（或回调），用于报告 `connecting/failed` 及错误串。
- 既有调试通道 `dialog_set_field` / `dialog_click` / `dialog_state` 必须在新对话框上继续可用（否则 CDP 自动化回归）。[READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.cpp:136-204]
  - `dialog_state` 现返回 `host/domain/user/tls_insecure/clipboard/audio`；新设计需追加 `mode`（免密/密码）、`port`、`tab`、`error`。
  - `dialog_click` 现仅 `connect`/`cancel`；建议追加 `tab`（切换页签）与 `retry`。

---

## 4. 状态机

### 4.1 状态枚举

| 状态 | 含义 |
|---|---|
| `kOpen` | 对话框已显示，等待输入 |
| `kValidating` | 点击连接后本地校验中（瞬时） |
| `kInvalid` | 校验失败，显示错误，停留当前页签 |
| `kConnecting` | 已关闭/即将关闭对话框，正在发起连接（异步） |
| `kFailed` | 连接失败（网络/认证/协议），可重试 |
| `kConnected` | 连接成功，进入既有会话窗口（终态，对话框销毁） |
| `kCancelled` | 用户取消（取消/关闭/ESC），终态 |

### 4.2 转移表

| 当前 | 事件 | 下一状态 | 动作 |
|---|---|---|---|
| kOpen | 输入变化 | kOpen | 实时校验（见 §4.3），清除本字段错误 |
| kOpen | 点击「连接」 | kValidating | 禁用按钮、显示 spinner |
| kValidating | 校验通过 | kConnecting | 收集字段、关闭对话框、main 重入连接 |
| kValidating | 校验失败 | kInvalid | 就地错误条 + 字段描红 |
| kInvalid | 修改输入 | kOpen | 重新校验 |
| kInvalid | 点击「连接」 | kValidating | 重新校验 |
| kConnecting | 连接成功 | kConnected | 进入会话窗口 |
| kConnecting | 连接失败 | kFailed | 显示错误 + 「重试」 |
| kFailed | 点击「重试」 | kConnecting | 重新发起（不清空字段） |
| kFailed | 点击「取消/关闭」 | kCancelled | 返回 false |
| kOpen | 点击「取消」 | kCancelled | 返回 false |
| kOpen | 标题栏关闭 | kCancelled | 返回 false |
| kOpen | ESC | kCancelled | 返回 false |
| kConnecting | ESC | kCancelled | 中止连接并返回 false（需可取消的连接句柄，见 §7-Q4） |

### 4.3 输入校验规则

| 字段 | 规则 | 错误文案（示例） |
|---|---|---|
| 主机 | 必填；非空；允许 `host` / `host:port` / `[ipv6]:port`；端口 1..65535；拒绝 CR/LF/NUL/空格 | “请输入主机地址” |
| 端口 | 选填；留空=3389；数字 1..65535 | “端口需在 1–65535 之间” |
| 账号 | 密码模式必填；免密模式必填（若服务端要求） | “请输入账号” |
| 域 | 选填 | — |
| 密码 | 密码模式必填 | “请输入密码” |
| 宽/高 | 选填；若填，200..8192 | “宽度需在 200–8192 之间” |
| 色深 | 选填；4/8/15/16/24/32 | “色深不支持” |
| 免密模式“连接码/备注” | 语义待定（§7-Q3） | — |

- 既有解析语义可复用：`ResolveEndpoint`、`ParseMstscEndpoint`、`ParseDimension`（200..8192）、`ParseColorDepth`。[READ:F:\rtsc\tools\rtsc_gui\mstsc_args.cpp:73-...] [READ:F:\rtsc\tools\rtsc_gui\connect_dialog_win32.cpp:496-525]

### 4.4 错误提示呈现

- 就地错误条（主按钮上方），红色描边 + 图标 + 单行文案；同时字段级描红。
- 连接失败（`kFailed`）：错误条显示原因（网络不可达/认证失败/协议错误），提供「重试」「取消」；不清空已填字段。
- 不弹窗（避免模态套模态）；错误条随内容自适应高度。

---

## 5. 验收判据（Given-When-Then，供后续 TDD 红证）

> 说明：因 `rtsc_gui` 不可链接进测试套件，行为判据分两类——(A) 可链接的纯函数/状态机单测；(B) 结构性源码守卫（读文件断言）。每条给出 Given/When/Then。

### A. 可链接判据（新增纯函数，位于 `tools/rtsc_gui` 且可被 `rtsc_mstsc_args_tests` 之类目标编译）

| # | Given | When | Then |
|---|---|---|---|
| A1 | `ConnectionRequest{mode=免密}` | 调用校验函数 | 主机/账号必填校验通过；密码字段被忽略 |
| A2 | `ConnectionRequest{mode=密码, password=""}` | 调用校验函数 | 返回“密码必填”错误 |
| A3 | `ConnectionRequest{host="a b"}` | 调用校验函数 | 返回“主机含非法字符”错误 |
| A4 | `ConnectionRequest{host="h", port=70000}` | 调用校验函数 | 返回“端口越界”错误 |
| A5 | `ConnectionRequest{host="h", user="u", password="p", mode=密码}` | `ConnectionRequestToArgs` | 输出 5 个位置槽 + 可选开关，顺序不变 |
| A6 | `mode=免密` 的 request | `ConnectionRequestToArgs` | **不产生** `--password` 位置槽语义（密码槽为空串或省略，见 §7-Q3） |
| A7 | 校验状态机 | 输入由非法改为合法 | 状态从 `kInvalid`→`kOpen`，错误条清除 |
| A8 | 连接失败回调 | 注入失败 | 状态进入 `kFailed`，错误串非空，字段保留 |
| A9 | 取消/ESC/关闭三事件 | 任一发生 | 返回 `false`，`out` 不被修改 |
| A10 | CLI 参数齐全 | main 流程 | 不调用 `ShowConnectionDialog`（源码守卫/计数） |

### B. 结构性源码守卫（与既有 `test_ui.cpp` 同风格）

| # | Given | When | Then |
|---|---|---|---|
| B1 | `connect_dialog_win32.cpp`（或新文件） | 读源文件 | 出现 `DwmExtendFrameIntoClientArea` 或 `DWMWA_SYSTEMBACKDROP_TYPE` 或 D2D/DirectComposition 调用（毛玻璃证据） |
| B2 | 新对话框源文件 | 读源文件 | 被 `#if defined(_WIN32)` 包裹；非 Windows 分支保留 stub 返回 `false` |
| B3 | `main.cpp` | 读源文件 | `ShowConnectionDialog` 调用点仍位于 `host.empty()`/凭据缺失分支内（CLI 直连优先） |
| B4 | `main.cpp` | 读源文件 | 确认后仍走 `ConnectionRequestToArgs` + 递归 main（单一连接路径） |
| B5 | 新对话框 `dialog_state` 处理 | 读源文件 | 返回体包含 `mode`/`tab` 字段 |
| B6 | 新对话框 | 读源文件 | `dialog_click` 接受 `connect`/`cancel`，并接受页签切换操作 |
| B7 | `CMakeLists.txt` | 读源文件 | `rtsc_gui` 链接 `dwmapi`（若用 DWM）；`rtsc_ui` 仍只 `user32 gdi32` |

### C. 红证方法（后续实现阶段）

- 对 A 类：先写断言“免密模式忽略密码必填”“CLI 齐全跳过对话框”等，运行应为**红**（现状不满足），再最小实现转绿。
- 对 B 类：先写守卫断言，现状应为**红**（无毛玻璃/无 mode 字段），实现后转绿。
- 变异测试：实现后改坏关键判定（如把 `mode==免密` 分支删除），对应用例必须全红；恢复后全绿。

---

## 6. 风险

| # | 风险 | 影响 | 缓解 |
|---|---|---|---|
| R1 | 毛玻璃 API 版本差异（Win10 无 Mica/`DWMWA_SYSTEMBACKDROP_TYPE`） | Win10 上无模糊 | 运行时探测版本，回退 DWM 模糊或纯色半透明；不崩溃 |
| R2 | 自绘控件（D2D）工作量大，延期 | 视觉不达标 | 分层交付：先 DWM 半透明 + 系统控件换色（快速达标），再 D2D 精修 |
| R3 | 连接“连接中/失败”需异步，与现有同步递归 main 冲突 | 状态机难落 | 明确：对话框只负责收集；连接态由 main 持有，通过出参/回调报告；不在对话框内跑网络 |
| R4 | 免密语义在协议层不存在 | “免密远控”可能只是 UX 叫法 | 见 §7-Q3，必须用户拍板 |
| R5 | 扩展 `ShowConnectionDialog` 签名影响既有调用点 | 编译回归 | 新参数给默认值；保持旧调用可编译 |
| R6 | 非 Windows 后端误编译新代码 | 破坏 X11/Wayland 构建 | 严格 `#if _WIN32` + 保留 stub；CI 三后端编译验证 |
| R7 | 调试通道字段扩展破坏既有 CDP 客户端 | 自动化回归 | 只增字段不改既有字段语义；保留 `dialog_click` 旧按钮名 |

---

## 7. 开放问题（必须由用户拍板）

- **Q1 默认页签**：默认打开「免密远控」还是「密码校验」？（影响主流程与 §2.5）
- **Q2 是否保留 CLI 直连**：参数齐全时跳过对话框（推荐保留，脚本兼容）还是始终先弹对话框确认？
- **Q3 「免密远控」的真实语义**：
  - (a) 仅 UX 叫法，实际仍是标准 RDP 账号/密码，只是把密码放到另一页签？
  - (b) 需要“连接码/验证码”类一次性凭据（协议层当前**无**此概念，需新增）？
  - (c) 依赖 Windows 凭据管理器（`--use-credential`）实现“免手输密码”？
  - 该选择决定是否需要协议层改动，**必须澄清**。
- **Q4 连接中是否允许 ESC 取消**：需要可中止的连接句柄；若暂不做，则连接中 ESC 忽略并提示“连接中”。
- **Q5 蓝色主按钮具体色值**：`#2F6FED` 是否采用？是否随系统主题/强调色？
- **Q6 旧经典对话框去留**：新深色对话框是**替换** `connect_dialog_win32.cpp`，还是**并存**（如 `--classic-dialog` 开关）？替换更简洁，并存更稳。
- **Q7 是否引入 D2D 增强**：默认 DWM 路线是否足够？是否需要 Direct2D 自绘（成本更高）？

---

## 8. 交付与边界

- 本文件为唯一交付物；未创建其它文件，未改产品代码/测试/CMake（任务约束）。
- 本文档不含实现；所有“可测判据”需在实现阶段先红后绿。
- 证据标注：`[READ:路径:行]` / `[BASH:命令:输出]` 已随文给出；未能验证项已在 §7 列为开放问题。
