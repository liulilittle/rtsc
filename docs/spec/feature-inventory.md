# RTSC GUI 完整功能清单（feature-inventory）

日期：2026-12-16。只读清点（未改任何产品码/测试/其它文档）。
权威来源：当前工作树源码 + 已有测试 + 已有真实 GUI/真机证据文档。所有条目附 file:line 证据；状态按下列口径标注。

状态口径：
- `TEST`：有自动化用例覆盖（列出测试文件:用例名；源码文本契约用例特别注明）或模型/协议单测。
- `GUI`：有真实 GUI/鼠标/截图证据（本地合成会话或真机，注明文档/证据）。
- `SRC`：仅源码存在、无可执行验证。
- `UNVERIFIED`：已知未验证（含真实主机/真实设备路径）。

> 注意：`tests/test_ui.cpp` / `tests/test_connection_dialog.cpp` 中大量 `window_win32_*`、`gui_*` 用例在无交互桌面时 `SkipTest`（如 test_ui.cpp:388,413,435,503,563,594），或仅做**源码文本契约断言**（如 test_ui.cpp:1904-1956、6304-6357）；下文如实区分。

---

## 1. 菜单命令（window_win32.cpp 构造 → kCmd → main.cpp handler）

菜单 ID 定义：`src/ui/window_win32.cpp:107-118`（kMenuZoomBase=1001，13 个缩放预设 1001..1013；kMenuFullscreen=1101；kMenuSmartSizing=1102；kMenuConnInfo=1103；kMenuSmartCard=1104；kMenuHelp=1105；kMenuSaveScreenshot=1106；kMenuSaveConnectionFile=1107；kMenuWinKey=1108；kMenuDisconnect=1109）。
kCmd 值定义：`include/rtsc/ui/window.h:93-127`（kCmdZoomPresetFirst=1..Last=13，kCmdFit=14，kCmdToggleSmartSizing=15，kCmdToggleFullscreen=16，kCmdConnectionInfo=17，kCmdToggleSmartCard=18，kCmdSendCtrlAltDel=19，kCmdHelp=21，kCmdSendPause=22，kCmdSaveScreenshot=23，kCmdSaveConnectionFile=24，kCmdCycleWinKey=25，kCmdDisconnect=26；唯一性 static_assert 154-157）。
菜单构造：`AppendViewCommands` 1499-1521；`BuildMenus` 1523-1559；`BuildSystemMenu` 1773-1797；`BuildZoomPopup` 1478-1487；`HandleCommand` 1839-1883。
菜单容器：顶级 `连接(&C)`（1537-1538，含 连接信息(&I)... 1532、保存连接文件(&S)... 1533、分隔线 1535、断开(&D) 1536）；顶级 `查看(&V)`（1540-1541）；顶级 `帮助(&H)`（1544-1547，含 关于(&A)... 1545）。系统菜单副本：帮助(H) 1781、缩放 popup 1783、AppendViewCommands 1784、关闭(C)=SC_CLOSE 1786。

| # | 菜单ID | 菜单项/标签 | kCmd | handler 行号(main.cpp) | 实际行为 | 状态 |
|---|---|---|---|---|---|---|
| 1.1 | 1001 | 缩放→50% | kCmdZoomPresetFirst+0=1 | 4242-4246 前不拦截→公共尾部 4612-4616→ApplyZoomInput view.cpp:466-476→set_zoom/fit/pan 4618-4624 | 设置 zoom=0.50, fit=false，重绘/标题/菜单勾 | GUI(batch1054:13 PASS)；TEST(test_view.cpp:1291 `zoom_menu_command_selects_each_preset`, test_ui.cpp:6304) |
| 1.2 | 1002 | 缩放→75% | 2 | 同上 | 同上 zoom=0.75 | SRC/TEST(同上预设循环); GUI 仅抽样 1001/1003/1007 |
| 1.3 | 1003 | 缩放→100% | 3 | 同上 | zoom=1.0, fit=false | GUI(batch1054:14 PASS 效果)；TEST(同上) |
| 1.4 | 1004 | 缩放→125% | 4 | 同上 | zoom=1.25, fit=false | SRC/TEST |
| 1.5 | 1005 | 缩放→150% | 5 | 同上 | zoom=1.50 | SRC/TEST |
| 1.6 | 1006 | 缩放→175% | 6 | 同上 | zoom=1.75 | SRC/TEST |
| 1.7 | 1007 | 缩放→200% | 7 | 同上 | zoom=2.0 | GUI(batch1054:15 PASS)；TEST |
| 1.8 | 1008 | 缩放→250% | 8 | 同上 | zoom=2.5 | SRC/TEST |
| 1.9 | 1009 | 缩放→300% | 9 | 同上 | zoom=3.0 | SRC/TEST |
| 1.10 | 1010 | 缩放→350% | 10 | 同上 | zoom=3.5 | SRC/TEST |
| 1.11 | 1011 | 缩放→400% | 11 | 同上 | zoom=4.0 | SRC/TEST |
| 1.12 | 1012 | 缩放→450% | 12 | 同上 | zoom=4.5 | SRC/TEST |
| 1.13 | 1013 | 缩放→500% | 13 | 同上 | zoom=5.0 | SRC/TEST |
| 1.14 | 1101 | 全屏(F) | kCmdToggleFullscreen=16 | 4242-4246 PostDeferredFullscreenToggle→4741-4747 ApplyDeferredFullscreenToggle 624-632 | 延迟自消息切换所有窗口全屏；菜单勾/标题更新 | GUI(batch1054:11 PASS, evidence/D1/realtest/REPORT.md:13-29)；TEST(test_ui.cpp:431,407,6366,6392,6475) |
| 1.15 | 1102 | 智能调整大小(A) | kCmdToggleSmartSizing=15 | 公共尾部 4614-4616→view.cpp:470,483-490 | 切换 fit；清 pan；标题/菜单勾/fit 同步 | GUI(batch1054:16 PASS)；TEST(test_view.cpp:1247, test_ui.cpp:6336) |
| 1.16 | 1103 | 连接信息(&I)... / 连接信息(C) | kCmdConnectionInfo=17 | 4530-4588；OpenConnectionInfoDialog 4567；非Win32打印 4575-4580 | 打开 modeless 连接信息框（自动化模式打印摘要） | GUI(batch1054:9 PASS, batch1054:28)；TEST(test_ui.cpp:1923 源码契约；test_connection_dialog.cpp:2425) |
| 1.17 | 1104 | 重定向智能卡(D) | kCmdToggleSmartCard=18 | 4492-4529；DisableSmartCard 4499；EnableSmartCard 4508 | 会话内启用/禁用 SCARD 设备；失败报错框 4519 | GUI(真机点击 batch1054:41 PASS)；TEST(test_ui.cpp:4889 源码契约 + test_smartcard_channel.cpp) |
| 1.18 | 1105 | 关于(&A)... / 帮助(H)(系统菜单) | kCmdHelp=21 | 4263-4287；OpenHelpDialog 4273 | 打开 modeless 关于框（帮助内容为空提示，help_dialog_win32.cpp:64-67） | GUI(batch1054:10 PASS)；TEST(test_ui.cpp:2021 源码契约；test_connection_dialog.cpp:2469) |
| 1.19 | 1106 | 保存截图(S)... | kCmdSaveScreenshot=23 | 4317-4359；ShowSaveScreenshotDialog 4335；SaveScreenshotBmp 4342 | 交互弹系统 BMP 另存为框并写 BMP；自动化模式写 exe 目录 | GUI(batch1054:51 PASS)；TEST(test_screenshot_save.cpp:53,75,125,144,156；test_ui.cpp:682 源码契约) |
| 1.20 | 1107 | 保存连接文件(&S)... / (C)... | kCmdSaveConnectionFile=24 | 4360-4491；ShowSaveConnectionFileDialog 4370；BuildSessionRdpFile 4416；WriteRdpFile 4449；写文件 4458 | 交互弹系统 .rdp 另存为框并写当前会话设置（含实时视图/桌面尺寸/bpp/TLS/智能卡） | GUI(batch1054:50 PASS)；TEST(test_connection_dialog.cpp:468,506,763) |
| 1.21 | 1108 | Windows 键应用到: 本地/远程/仅全屏 | kCmdCycleWinKey=25 | 4294-4311 | 循环 WinKeyMode local→remote→fullscreen-only，广播所有窗口并更新标签 | GUI(真机点击 batch1054:42 PASS)；TEST(test_ui.cpp:2821 源码契约；test_view.cpp 1082/1359) |
| 1.22 | 1109 | 断开(&D) | kCmdDisconnect=26 | 4226-4230 | 关闭全部窗口结束会话 | GUI(batch1054:53 PASS)；TEST(test_ui.cpp:4739) |

补充：kCmdFit=14（window.h:95）**无菜单项**，仅 Ctrl+0 触发（view.cpp:452-456,477-482）；kCmdSendCtrlAltDel=19 / kCmdSendPause=22 无菜单项，仅热键/按钮路径（见 §2）。
系统菜单补充项（窗口标题栏右键 / Alt+Space）：标准 还原/移动/大小/最小化/最大化 由 Windows 提供并改写为 owner-draw（BuildSystemMenu 1773-1797，MakeNativeItemsOwnerDrawn 1643-1676；测试 test_ui.cpp:2711,3258）；自定义 帮助(H)/缩放副本/查看副本/关闭(C)（1781-1786）；关闭→SC_CLOSE 由 DefWindowProc 处理→WM_CLOSE（807-829）。状态：系统菜单真实截图 GUI(batch1054:52 PASS, evidence/batch1057-system-menu.jpg)；逐项点击仅结构/截图确认。

菜单总数：22 个命令 ID（13 缩放预设 + 9 单命令 1101-1109）。

---

## 2. 快捷键与输入事件（WM_KEYDOWN/WM_SYSKEYDOWN 及鼠标/剪贴板/拖放）

按键分发主体：`src/ui/window_win32.cpp:953-1056`（WM_KEYDOWN/WM_KEYUP/WM_SYSKEYDOWN/WM_SYSKEYUP）；翻译 `TranslateWin32KeyMessage` 2475-2556；状态/SAS `Win32KeyState::Process` 2402-2455；视图键/滚轮/拖动 `src/client/view.cpp:312-496`。

| # | 按键/事件 | 实现 file:line | 行为 | 状态 |
|---|---|---|---|---|
| 2.1 | Pause/Break | window_win32.cpp:964-974（PushCommand kCmdSendPause:968）；main.cpp:4198-4222→SendPauseKey 4205（client.cpp:914） | 按下沿发一次 Pause 专用 PDU，不转发裸键 | TEST(test_ui.cpp:1666；test_client.cpp:1016 `client_send_sas_and_pause_write_the_expected_pdus`)；真机 UNVERIFIED |
| 2.2 | ESC（全屏时） | window_win32.cpp:980-984 | 消费并切换全屏（不转发远端） | TEST(test_ui.cpp:558)；真机见 batch1054 F11/全屏 GUI |
| 2.3 | F11 | window_win32.cpp:990-994 | 消费并切换全屏（双向） | GUI(evidence/D1/realtest/REPORT.md:22-29,F11幂等)；TEST(test_ui.cpp:589,6416) |
| 2.4 | Alt+Tab | window_win32.cpp:1000-1004 | 按 WinKeyMode/fullscreen 决定本地系统切换或转发远端 | TEST(test_ui.cpp:1176) |
| 2.5 | Win 键（LWIN/RWIN） | window_win32.cpp:1025-1028；Translate 2547-2550 | local 不转发/remote 总转发/fullscreen-only 仅全屏转发 | TEST(test_ui.cpp:1095,1136,1359)；真机 UNVERIFIED |
| 2.6 | Alt+F4 | window_win32.cpp:2509,1054-1055 | 本地关闭窗口，不转发远端 | TEST(test_ui.cpp:1288 关窗释放；翻译路径 778+) |
| 2.7 | Ctrl+Alt+End（SAS） | window_win32.cpp:2409-2441,1043-1045；main.cpp:4198-4222→SendCtrlAltDel 4204（client.cpp:905） | 发 Ctrl+Alt+Del PDU；吞 End 及重复 | TEST(test_ui.cpp:1314,1761,1790；test_client.cpp:1016)；真机 UNVERIFIED |
| 2.8 | AltGr/右 Alt | window_win32.cpp:2491-2504 | 丢弃伪 Ctrl，右 Alt 以 scancode 0x38+extended 转发 | TEST(test_ui.cpp:910,966)；真机 UNVERIFIED |
| 2.9 | NumLock/CapsLock/ScrollLock 状态同步 | window_win32.cpp:1008-1019 | 按键按下生成 kSync 事件通知服务器 | TEST(test_ui.cpp:843 等按键翻译；client 输入编码测试)；真机 UNVERIFIED |
| 2.10 | Ctrl+1..7 缩放预设 | view.cpp:433-465 | ctrl 跟踪 0x1D，数字映射 100/125/150/200/300/400/500% | TEST(test_view.cpp:1303 `zoom_ctrl_digit_presets`)；真机 UNVERIFIED |
| 2.11 | Ctrl+0 fit | view.cpp:452-456 | 置 fit=true 清 pan | TEST(test_view.cpp:1303)；真机 UNVERIFIED |
| 2.12 | Ctrl+滚轮 | window_win32.cpp:1292-1328 发 kMouseWheel→main.cpp:4612-4616（仅 zs.ctrl 分支）；view.cpp:389-431（396 fine step） | 细步缩放 | TEST(test_view.cpp:1132 `zoom_ctrl_wheel_is_fine`)；真机 UNVERIFIED |
| 2.13 | 普通滚轮缩放/平移 | main.cpp:4612-4653；view.cpp:389-431 | 缩放；达上限时变 pan；1:1 溢出时保留为远端滚动 | TEST(test_view.cpp:1113,1149,1162,1178,1823) |
| 2.14 | 左键/中键拖动 pan | view.cpp:321-387；main.cpp:4612-4637 | zoom>1 左键、溢出时中键拖动平移并消费事件 | TEST(test_view.cpp:1639,1723,3387-3775)；真机拖动 UNVERIFIED |
| 2.15 | 鼠标移动 | window_win32.cpp:1074-1149 | kMouseMove 坐标钳>=0；连接栏可见且指针在栏内时消费 | TEST(test_ui.cpp:1405)；真机 UNVERIFIED |
| 2.16 | 鼠标按键 L/R/M/X1/X2 | window_win32.cpp:1150-1281（X 键 1167-1169）；WM_CAPTURECHANGED 1282-1291 | kMouseButton；SetCapture/ReleaseCapture；连接栏点击本地消费 | TEST(test_ui.cpp:1432,1466,1510,1555,1626)；真机 UNVERIFIED |
| 2.17 | 垂直/横向滚轮 | window_win32.cpp:1292-1328（子刻度累积 1300-1306；屏幕坐标转客户区 1314-1325） | kMouseWheel 带坐标/方向 | TEST(test_ui.cpp:1587,1704；test_view.cpp:1036)；真机 UNVERIFIED |
| 2.18 | 失焦/关闭释放按住键与鼠标键 | window_win32.cpp:830-843,819-821,1897-1934 | 合成 key-up/mouse-up，防远端粘键 | TEST(test_ui.cpp:1227,1257,1555) |
| 2.19 | 本地剪贴板变化 | window_win32.cpp:1329-1332；main.cpp:3073-3086 | WM_CLIPBOARDUPDATE→回调→cliprdr.OnLocalClipboardChanged | TEST(test_ui.cpp:1851,1864,1887 绑定；cliprdr 单测 test_cliprdr.cpp)；真机 UNVERIFIED |
| 2.20 | 拖入文件（WM_DROPFILES） | window_win32.cpp:1333-1381；main.cpp:3073-3091 | 序列化 CF_HDROP 写本地剪贴板并通知 cliprdr；写失败弹原生 MessageBox 1369-1376 | TEST(test_ui.cpp:5038；test_drop_files.cpp)；真机 UNVERIFIED |
| 2.21 | 对话框键 | connect_dialog_win32.cpp:265-279（Esc 取消/Enter 连接/IsDialogMessage 导航）；error_dialog_win32.cpp:193-215（Enter/Esc/Space/点击确定） | 模态连接框/错误框键盘确认取消 | TEST(test_connection_dialog.cpp:2174,535)；错误框 TEST(helper 单测)/真机 UNVERIFIED |

快捷键/输入项数：21。

---

## 3. 连接对话框（connect_dialog_win32.cpp 字段/控件）

控件 ID：`tools/rtsc_gui/connect_dialog_win32.cpp:62-83`；几何 117-144；创建 930-1045；两 Tab（免密远控/密码校验）1034-1037，切换可见性 1122-1145；校验模型 `connect_dialog_model.cpp:110-150`；模型字段 `335-434`；请求转换 `connect_dialog_model.cpp:254-293` 与 `mstsc_args.cpp:200-271`；入口 `ShowConnectionDialog` connect_dialog_win32.cpp:1321-1330，调用点 main.cpp:1448（无目标）与 1567（凭据补全）。

| # | 控件/字段 | 创建/绘制 file:line | 行为/默认 | 状态 |
|---|---|---|---|---|
| 3.1 | 主机 host | id 63；edit 981-982；plate 760；校验 model:112-118 | 必填，禁 CR/LF/NUL/空格 | TEST(test_connection_dialog.cpp:118,65 等)；真机交互 UNVERIFIED |
| 3.2 | 端口 port | id 64；983-984；plate 761；校验 model:120-127 | 空=3389，1..65535 | TEST(136,65)；真机 UNVERIFIED |
| 3.3 | 域 domain | id 65；985-986；plate 764（仅密码页） | 可选 | TEST(183 共享字段保持)；真机 UNVERIFIED |
| 3.4 | 账号 user | id 66；987-988；plate 762/772；密码页必填 model:129-132 | 免密页可选 | TEST(65,81,99,109)；真机 UNVERIFIED |
| 3.5 | 密码 password | id 67；989-990（ES_PASSWORD）；plate 765（仅密码页） | 密码页必填 model:133-136 | TEST(81,65)；真机 UNVERIFIED |
| 3.6 | 宽度 width | id 68；991-992；plate 766；校验 model:138,143-146 | 可空；200..8192；须与高度成对 | TEST(155,1078)；真机 UNVERIFIED |
| 3.7 | 高度 height | id 69；993-994；plate 767；校验 model:139,143-146 | 同上 | TEST(155)；真机 UNVERIFIED |
| 3.8 | 色深 color | id 70；995-996；plate 768；校验 model:66-85 | 可空；4/8/15/16/24/32 | TEST(155)；真机 UNVERIFIED |
| 3.9 | 忽略 TLS 证书开关 | id 71；998；标签 895-896；checked 状态 1027-1029,1064-1073 | 控制 CertPolicy::kInsecure | TEST(1137,1911,1963,1936)；真机 UNVERIFIED |
| 3.10 | 剪贴板开关 | id 72；999；标签 897-898；三态 1006-1007,1198-1202 | on/off 写入 ConnectionRequest.clipboard | TEST(1164,1401,1537,1936)；真机 UNVERIFIED |
| 3.11 | 音频开关 | id 73；1000；标签 899-900；三态 1009-1010,1203-1207 | 重定向音频 | TEST(1164,1537)；真机 UNVERIFIED |
| 3.12 | 麦克风开关 | id 74；1001；标签 901-902；三态 1012-1013,1208-1212 | RDPEAI | TEST(1401,1537)；真机 UNVERIFIED |
| 3.13 | 摄像头开关 | id 75；1002；标签 903-904；三态 1015-1016,1213-1217 | UVC/URBDRC | TEST(1401,1537)；真机 UNVERIFIED |
| 3.14 | 驱动器开关 | id 76；1003；标签 905-906；三态 1018-1019,1218-1222 | 发出 --drives=ALL/--no-drives（mstsc_args.cpp:244-248） | TEST(1434,1537)；真机 UNVERIFIED |
| 3.15 | 串口开关 | id 77；1004；标签 907-909；三态 1021-1022,1223-1227 | --redirect-com/--no-redirect-com | TEST(1434,1537)；真机 UNVERIFIED |
| 3.16 | 打印机开关 | id 78；1005；标签 910；三态 1024-1025,1228-1232 | --redirect-printers/--no-redirect-printers | TEST(1434,1537)；真机 UNVERIFIED |
| 3.17 | 免密远控 Tab | id 81；1034-1035；绘制 842-863；切换 538-541,1075-1090 | 免密页隐藏密码/域/显示/资源行 | TEST(65,183,254,1583)；真机 UNVERIFIED |
| 3.18 | 密码校验 Tab | id 82；1036-1037；绘制同上 | 显示全部字段 | TEST(254,183)；真机 UNVERIFIED |
| 3.19 | 连接按钮 | id 79；1038；绘制 813-832；WM_COMMAND 530-533→RequestConnect 1235-1254 | 校验；失败显示错误带 781-794；成功写 out 并关窗 | TEST(206,2174,2043)；真机 UNVERIFIED |
| 3.20 | 取消按钮 | id 80；1039；绘制 834-841；534-537→Cancel 1256-1260 | 取消返回 false，main 返回 0 | TEST(244,2174)；真机 UNVERIFIED |

未在对话框 UI 中的项：USB 白名单无复选框/输入框（ApplyField 469-478 注释），仅模型/调试命令支持（`connect_dialog_win32.cpp:469-478`，model 416-423）；对话框 `RunModal` 254-291 为模态循环，`dialog_*` 调试命令 307-387。
对话框字段/控件数：20。

---

## 4. CLI 全部开关（tools/rtsc_gui/main.cpp）

usage()：`tools/rtsc_gui/main.cpp:215-295`；通用参数解析器 `cli_args.cpp`；mstsc 解析 `mstsc_args.cpp`。

### 4.1 `--` 开关（37 项）

| # | 开关 | usage 行 | 解析分支行号 | 备注/状态 |
|---|---|---|---|---|
| 4.1.1 | `--rdp-file <path>`（及 `=` 形式） | 221-223 | 预解析 791-826；跳过 852-856 | 读 .rdp 默认值；TEST(test_rdp_file.cpp)；SRC/GUI UNVERIFIED 真实 .rdp 交互 |
| 4.1.2 | `--save-rdp <path>`（及 `=`） | 224 | 857-872；写文件 1799-1873 | 写 .rdp 退出 0；TEST(test_connection_dialog.cpp:763,468,506) |
| 4.1.3 | `--redirect-com` | 225-227 | 883-888 | 串口重定向开；TEST(test_mstsc_args.cpp, test_drive_enum/rdpdr) |
| 4.1.4 | `--no-redirect-com` | 225-227 | 889-894 | 显式关；TEST(test_connection_dialog.cpp:983,1009) |
| 4.1.5 | `--redirect-printers` | 228-229 | 895-900 | 打印机开；TEST同上 |
| 4.1.6 | `--no-redirect-printers` | 228-229 | 901-906 | 显式关；TEST同上 |
| 4.1.7 | `--save-credential` | 230-232 | 873-877；保存 1527-1535 | Windows Credential Manager TERMSRV/host；UNVERIFIED 真凭据库 |
| 4.1.8 | `--use-credential` | 230-232 | 878-882；加载 1516-1526 | 补 user/password；UNVERIFIED |
| 4.1.9 | `--rdp` | 233 | 1089-1093；MakeDriver 395-405 | PROTOCOL_RDP+加密方法；TEST(test_client/gui_send 标准安全) |
| 4.1.10 | `--input-probe` | 234-235 | 1094-1098；注入 3092-3103 | 自动化队列一键一鼠标；SRC |
| 4.1.11 | `--bpp=N` / `--bpp N` | 245 | 1112-1134；ParseBpp cli_args.cpp:37-65 | 4/8/15/16/24/32；TEST(test_cli_args.cpp:36；test_connection_dialog.cpp:882) |
| 4.1.12 | `--disp` | 246-248 | 1142-1146；DISP 2786-2801 | 动态显示调整；TEST(test_display_control_client.cpp)；真机 UNVERIFIED |
| 4.1.13 | `--microphone[=true/false]` / 裸 `--microphone` | 249-252 | 980-996 | 麦克风 RDPEAI；`--no-microphone` **未解析**（见 §7 偏差）；TEST(test_mstsc_args.cpp:481,532) |
| 4.1.14 | `--camera[=true/false]` / 裸 `--camera` | 253-255 | 1002-1018 | 摄像头 UVC；`--no-camera` **未解析**；TEST(test_mstsc_args.cpp:509,532) |
| 4.1.15 | `--record-microphone` | 256-258 | 997-1001；录制 2543-2553 | WAV 记录；TEST(test_connection_dialog.cpp:834,868；test_wav_recorder.cpp)；真机 UNVERIFIED |
| 4.1.16 | `--shell <cmd>` | 263-264 | 1172-1177；MakeDriver creds 440 | alternate shell；TEST(4370 .rdp shell) |
| 4.1.17 | `--shell-wd <dir>` | 265 | 1178-1183；creds 441 | 工作目录 |
| 4.1.18 | `--bitmap-cache-dir=<dir>` / 空格形式 | 266-267 | 1135-1141；MakeDriver 1988 | 持久位图缓存目录；TEST(usage:983) |
| 4.1.19 | `--rail` | 268-269 | 1161-1168；rail 2564-2595 | RemoteApp；TEST(test_rail_client.cpp)；真实 RemoteApp UNVERIFIED |
| 4.1.20 | `--drives=<spec>` / 裸 `--drives` | 270-271 | 911-920；驱动枚举 2182-2254 | 规格 c/c,d/*；TEST(test_drive_enum/test_rdpdr) |
| 4.1.21 | `--no-drives` | 270-271 | 921-926 | 清请求；TEST(test_connection_dialog.cpp:1814 等) |
| 4.1.22 | `--usb-spec=<spec>` / 裸 `--usb-spec` | 272-274 | 927-935；生效 1951-1966 | ALL/VID:PID；TEST(test_usb_spec.cpp, test_mstsc_args.cpp:392) |
| 4.1.23 | `--no-usb` | 272-274 | 936-941 | 清请求；TEST(test_connection_dialog.cpp:1793) |
| 4.1.24 | `--relay=host:port` | 275-276 | 1227-1232；CreateSessionTransport 585-598 | 中继；错误串却写 `--relay / RTSC_RELAY`（590）但**无 RTSC_RELAY env 读取**（见 §7）；TEST(test_relay/test_relay_client) |
| 4.1.25 | `--ui-debug-port=N` / 空格 | 277 | 1102-1111；启动 1343-1352 | loopback 调试端口；TEST(test_ui_debug.cpp, test_gui_debug_host.cpp) |
| 4.1.26 | `--clipboard[=true/false]` / `--no-clipboard` | 278 | 942-960 | 只接受 `=true/false` 或 `--no-clipboard`；裸 `--clipboard` 被拒（实测 EXIT=2）；TEST(test_ui.cpp:4306；test_cli_args/mstsc) |
| 4.1.27 | `--no-clipboard` | 278 | 942-960 | 关闭；TEST(test_mstsc_args.cpp:137) |
| 4.1.28 | `--audio[=true/false]` / 裸 `--audio`？ | 279-280 | 961-979 | 仅 `=true/false` 或 `--no-audio`；裸 `--audio` 被拒（实测 EXIT=2）；TEST(同上) |
| 4.1.29 | `--no-audio` | 279-280 | 961-979 | 关闭；TEST(test_mstsc_args.cpp:137) |
| 4.1.30 | `--gateway=host:port`（env RTSC_GATEWAY 回退） | 283-284 | 1221-1226；env 1243-1253；传输 511-569,599-603 | RD Gateway；校验 1257-1262；TEST(test_gateway.cpp)；真网关 UNVERIFIED |
| 4.1.31 | `--tls-insecure` | 286-287 | 1205-1209；MakeDriver 449-451 | 内部 TLS/CredSSP 降级；TEST(test_connection_dialog.cpp:448 等) |
| 4.1.32 | `--gateway-insecure` | 286-287 | 1210-1214；540-545 | 网关 TLS 降级 |
| 4.1.33 | `--gateway-trust=<64hex>` | 287 | 1215-1220；校验/解码 1263-1279；SPKI 548-553 | 网关 SPKI pin；TEST(test_mstsc_args/test_gateway) |
| 4.1.34 | `--frames N` | 288-289 | 1184-1192；循环界限 5025 | 自动化帧数；TEST(test_connection_dialog.cpp:882,4438) |
| 4.1.35 | `--seconds N` | 288-289 | 1193-1201；循环界限 5026-5029 | 自动化秒数；TEST(同上) |
| 4.1.36 | `--help` / `-h` / `/?` | usage | 1019-1023；ClassifyCliSpecial mstsc_args.cpp:33-41 | 打印 usage 返回 0；本清点实测 `--help` 输出 75 行 EXIT=0；TEST(test_mstsc_args.cpp:77) |
| 4.1.37 | `--version` / `-V` | usage | 1024-1027 | 打印版本返回 0；本清点实测 `rtsc_gui 0.1.0` EXIT=0；TEST(test_mstsc_args.cpp:77) |

（未识别 `--` 开关被拒：1237-1240；实测 `--no-camera`/`--no-microphone`/`--clipboard`/`--audio` 均 `unsupported option` EXIT=2。）

### 4.2 mstsc `/` 开关（7 项支持 + 3 项拒绝）

| # | 开关 | usage 行 | 解析行号 | 状态 |
|---|---|---|---|---|
| 4.2.1 | `/v:host[:port]` | 259-260 | 1032-1042；ParseMstscEndpoint mstsc_args.cpp:43-82 | TEST(test_mstsc_args.cpp:14-43)；真机 UNVERIFIED |
| 4.2.2 | `/w:N` | 259-260 | 1043-1050 | 维度 1..65535；TEST(test_mstsc_args.cpp:57/67) |
| 4.2.3 | `/h:N` | 259-260 | 1051-1058 | 同上 |
| 4.2.4 | `/f` | 259-260 | 1059-1063；启动全屏 1736-1737,1899-1905 | TEST(mstsc_args/connection_dialog gui_usage) |
| 4.2.5 | `/span` | 259-260 | 1064-1068；span_requested 1719-1721 | 与 /multimon 互斥 1280-1283 |
| 4.2.6 | `/multimon` | 259-260 | 1069-1073；multimon 1722-1734 | TEST(test_multimon.cpp) |
| 4.2.7 | `/admin` | 260 | 1074-1078；admin_session 358 | 控制台会话 |
| 4.2.8 | `/public` `/edit` `/migrate` | 261-262 | 1079-1084 | 明确拒绝 EXIT=2；SRC |

### 4.3 位置参数（13 项）

usage 218-220,236-244,281-282；解析：host `1286-1287`；port `1288-1292`（ParseTargetPort cli_args.cpp:63-90）；domain `1503-1504`；user `1505-1506`；password `1507`；width `1649-1661`；height `1662-1674`；backend `1675`（CreateWindow window.cpp:58-89 支持 headless/win32/x11/wayland）；zoom `1688-1690`；fit `1691-1703`；viewport_w `1704-1708`；viewport_h `1709-1713`；multimon `1722-1734`。
测试：test_cli_args.cpp:20-116（zoom/bpp/port/dimension/long/optional_dim）、test_connection_dialog.cpp:882,897,912,943,983（usage 覆盖）、test_ui.cpp:4438。真实多后端仅 win32/headless；x11/wayland 仅构建条件。

| # | 位置参数 | usage 行 | 解析行号 | 状态 |
|---|---|---|---|---|
| 4.3.1 | host | 218 | 1286-1287,1296-1298 | SRC/TEST(ResolveEndpoint)；真机 GUI(batch1058) |
| 4.3.2 | port | 218 | 1288-1294 | TEST(test_cli_args.cpp:48,116) |
| 4.3.3 | domain | 218 | 1503-1504 | SRC；真机 batch1058 需 domain |
| 4.3.4 | user | 218 | 1505-1506 | SRC；真机 GUI(batch1054) |
| 4.3.5 | password | 218 | 1507 | SRC；真机 GUI(batch1054) |
| 4.3.6 | width | 236-240 | 1649-1661；ParseDimensionArg cli_args.cpp:107-133 | TEST(test_cli_args.cpp:98) |
| 4.3.7 | height | 236-240 | 1662-1674 | TEST(test_cli_args.cpp:98) |
| 4.3.8 | backend | 241 | 1675；window.cpp:58-89 | TEST(test_ui.cpp:369,1816,1834)；真机 win32 GUI |
| 4.3.9 | zoom | 242-243 | 1688-1690；ParseZoom cli_args.cpp:17-34 | TEST(test_cli_args.cpp:20) |
| 4.3.10 | fit | 242-243 | 1691-1703；ParseOptionalDim cli_args.cpp:158-185 | TEST(test_cli_args.cpp:86) |
| 4.3.11 | viewport_w | 244 | 1704-1708 | TEST(test_view_size_tracker.cpp) |
| 4.3.12 | viewport_h | 244 | 1709-1713 | TEST(test_view_size_tracker.cpp) |
| 4.3.13 | multimon（位置参数形式） | 281-282 | 1722-1734 | TEST(test_multimon.cpp) |

### 4.4 环境变量（动态配置，14 项）

| # | 变量 | file:line | 作用/状态 |
|---|---|---|---|
| E1 | RTSC_ENABLE_GFX | main.cpp:304-331,410-411 | opt-in RDPGFX；SRC/test_ui:4328 附近？UNVERIFIED 真机 |
| E2 | RTSC_GFX_ACCEPT_UNKNOWN | 2876-2913 | 接受未知 DVC；SRC |
| E3 | RTSC_GFX_MINIMAL | 2915-2942 | 最小 capset；SRC |
| E4 | RTSC_GFX_V10_FLAGS | 2944-2972 | V10 flags；SRC |
| E5 | RTSC_DVC_TRACE | 2630-2654 | DVC hex trace；SRC |
| E6 | RTSC_PDU_REJECT_TRACE | 1992-2029 | 拒绝 PDU dump；SRC |
| E7 | RTSC_GATEWAY | 1243-1253 | 网关地址回退；TEST(test_gateway) |
| E8 | RTSC_REDIRECT_USB | 1945-1966 | USB 白名单；TEST(test_usb_spec.cpp) |
| E9 | RTSC_REDIRECT_DRIVES | 1757-1822,2189-2217 | 盘符；TEST(test_drive_enum.cpp) |
| E10 | RTSC_REDIRECT_COM | 1757-1773 | 串口；SRC |
| E11 | RTSC_REDIRECT_PRINTERS | 1774-1798 | 打印机；SRC |
| E12 | RTSC_REDIRECT_SMARTCARD | 2336-2391 | 智能卡；TEST(test_smartcard*) |
| E13 | RTSC_CLIPBOARD_DIR | 4038-4124 | 剪贴板文件下载目录；SRC |
| E14 | RTSC_RENDER | window_win32.cpp:463-478；window_win32_d2d.cpp:55- | `d2d` 启用 Direct2D；TEST(test_d2d_render_path.cpp, test_present_path.cpp) |

CLI 条目数：37 + 7 + 13 = 57（另有 3 拒绝开关、14 环境变量）。

---

## 5. 虚拟通道与重定向功能开关

静态通道声明：`BuildStaticChannelNames` `tools/rtsc_gui/mstsc_args.cpp:124-146`（rdpdr 131 恒有；cliprdr 132；rdpsnd 133；rail 134；drdynvc 143-144）；调用 `main.cpp:420-431` 并打印 `static channels:`；DVC 传输门控 `NeedsDynamicChannelTransport` `mstsc_args.cpp:148-159`，调用 `main.cpp:2611-2614`。

| # | 功能/通道 | 声明点 file:line | 门控条件 file:line | 实际接入/行为 | 状态 |
|---|---|---|---|---|---|
| 5.1 | rdpdr 静态通道 | mstsc_args.cpp:131 | 恒声明 | 主客户端注册/重新绑定 2438-2449；RdpdrClient 2324-2334；drives 2182-2254；serial 2261-2285；printers 2292-2319 | TEST(test_rdpdr_client/test_rdpdr/test_server_rdpdr_e2e)；真机设备重定向 UNVERIFIED |
| 5.2 | cliprdr 静态通道 | mstsc_args.cpp:132 | clipboard_redirect（1741-1745）：`--no-clipboard` 或 .rdp redirectclipboard=0 或对话框关 | CliprdrClient 2161-2176；Start 2463；绑定 3073-3086；文件剪贴 EnableFileClip 2171；远端文件列表/下载 4034-4181 | TEST(test_cliprdr.cpp/test_server_cliprdr_e2e/test_ui:4758)；真实主机双向剪贴/文件 UNVERIFIED |
| 5.3 | rdpsnd 静态通道 | mstsc_args.cpp:133 | audio_redirect（1746-1749） | RdpsndClient 2173-2176；音频输出链 2081-2106（WASAPI→waveOut→Null）；保活 2455-2458 | TEST(test_rdpsnd_client.cpp/test_wasapi_render.cpp/test_server_rdpsnd_e2e)；真实出声 UNVERIFIED |
| 5.4 | rail 静态通道 | mstsc_args.cpp:134 | rail_mode：`--rail` 1161-1168 或 .rdp remoteapplicationmode 1153-1160 | SetRailSender 2141-2144；StartRailChannel 2564-2595；LaunchRemoteApp 2586-2593 | TEST(test_rail_client.cpp)；真实 RemoteApp UNVERIFIED |
| 5.5 | drdynvc 静态通道 | mstsc_args.cpp:143-144 | usb_gate || disp || gfx || microphone || camera（420-423,2611-2614） | DrdynvcClient 2605-2684；RTSC_DVC_TRACE 2636-2654 | TEST(test_drdynvc.cpp/test_gui_send:327)；真机通道 UNVERIFIED |
| 5.6 | RDPGFX | MakeDriver 410-411（DYNVC_GFX flag），422 graphics= | RTSC_ENABLE_GFX 304-331（默认关）且 drdynvc | RdpGfxClient 2696-2784，回调入 GraphicsPipeline；Start 2779 | TEST(test_rdpgfx_client.cpp/test_gui_send:415)；真机 CAPS_CONFIRM 未确认（main.cpp:297-303），UNVERIFIED |
| 5.7 | Display Control | 静态在 drdynvc 门控；2788-2801 | `--disp` 1142-1146 或 .rdp dynamic_resolution 1149-1152 | DisplayControlClient 2792-2799；窗口尺寸变化 4792-4807；桌面尺寸跟随 4757-4780 | TEST(test_display_control_client.cpp)；真机 UNVERIFIED |
| 5.8 | RDPEAI 麦克风 | drdynvc 静态门控 421,2613；通道名 `kAudioInputChannelName="drdynvc"` mstsc_args.h:82 | microphone_switch：`--microphone`/env?（仅 CLI/对话框，1970/2481） | WASAPI 采集桥 2480-2548；InstallAudioInput/StartAudioInput 2546-2548（client.cpp:99-158）；PumpAudioInput 3543 | TEST(test_rdpei_client.cpp/test_client.cpp:1203,1272,1416/test_wasapi_capture.cpp)；真机采集 UNVERIFIED |
| 5.9 | URBDRC USB | drdynvc 门控 2612,2850 | UsbGateEnabled(usb_spec)||camera_switch；spec 来自 `--usb-spec`/`--no-usb`/RTSC_REDIRECT_USB/.rdp devicestoredirect 1951-1977 | RdpUsbClient 2845-2873；热插拔 reconcile 3964-4032（usb_reconcile） | TEST(test_rdpusb.cpp/test_usb_reconcile.cpp/test_gui_send:327)；真机 USB UNVERIFIED |
| 5.10 | 摄像头（UVC） | camera_switch 1002-1018；dialog 74 | camera_only 1970；门控 2612,2850 | IsCameraDevice 过滤 3970-3981；经 URBDRC 共享 | TEST(test_mstsc_args.cpp:509)；真机摄像头 UNVERIFIED |
| 5.11 | 智能卡（SCARD over rdpdr） | 无单独静态通道 | 默认开启：.rdp redirectsmartcards 或 env RTSC_REDIRECT_SMARTCARD=0 可关 2344-2365；菜单切换 4492-4529 | MakeSmartCardBackend 2367；EnableSmartCard/SetAsyncSmartCard 2369-2374 | TEST(test_smartcard_channel.cpp)；真机真实读卡器 UNVERIFIED；菜单勾选 GUI(batch1054:41) |
| 5.12 | 驱动器重定向 | rdpdr 设备 2212-2216 | `--drives` 优先级 > RTSC_REDIRECT_DRIVES > .rdp drivestoredirect 2192-2210 | HostFileSystem 2182；devices 给 RdpdrClient 2324 | TEST(test_drive_enum.cpp/test_rdpdr_client)；真机读写 UNVERIFIED |
| 5.13 | 串口重定向 | 2263-2285 | redirect_com_flag 或 env 或 .rdp 1757-1773 | EnumerateSerialPorts + Win32SerialBackend + EnableSerial 2329-2331 | TEST(test_rdpdr_client)；真机 COM UNVERIFIED |
| 5.14 | 打印机重定向 | 2294-2319 | 默认开（无 env/无.rdp时 true 1791-1793），可用开关/env/.rdp 关 | EnumeratePrinters + Win32PrinterBackend + EnablePrinter 2332-2334 | TEST(test_rdpdr_client)；真机打印 UNVERIFIED |
| 5.15 | 剪贴板文件传输/拖放 | cliprdr file clip | EnableFileClip 2171；拖放 3073-3110；请求/下载 4034-4181 | CF_HDROP provider、远端文件下载到 RTSC_CLIPBOARD_DIR | TEST(test_cliprdr.cpp/test_drop_files.cpp)；真机文件复制 UNVERIFIED |
| 5.16 | 音频输出管线 | 2081-2106 | audio_redirect 1746-1749 | WASAPI→waveOut→NullAudioSink | TEST(test_wasapi_render.cpp)；真机 UNVERIFIED |
| 5.17 | 麦克风 WAV 录制 | 2543-2553 | `--record-microphone` 997-1001 | WavRecorder | TEST(test_wav_recorder.cpp/test_connection_dialog.cpp:834,868)；真机 UNVERIFIED |
| 5.18 | 动态通道调试接受器 | 2883-2913 | RTSC_GFX_ACCEPT_UNKNOWN | GfxAcceptUnknownListener 挂 drdynvc | SRC |
| 5.19 | 安全 TLS/网关/relay 传输 | CreateSessionTransport 579-605 | `--relay`/`--gateway`/直连 | relay/gateway/direct 三选一 | TEST(test_tls/test_gateway/test_relay)；真机 24bpp 直连 GUI(batch1058)；网关/relay 真机 UNVERIFIED |

虚拟通道/重定向项数：19。

---

## 6. 窗口/系统菜单/连接栏/缩放/多显示器/全屏

| # | 功能 | file:line | 行为 | 状态 |
|---|---|---|---|---|
| 6.1 | 顶级菜单栏（连接/查看/帮助） | window_win32.cpp:1523-1559 | owner-draw 菜单条 + 暗色主题 1619-1626 | GUI(batch1054 点击)；TEST(test_ui.cpp:2410,2582 源码/绘制测试) |
| 6.2 | 菜单状态同步（缩放百分比/勾/智能卡/智能调整/WinKey标签） | UpdateMenuState 1800-1837；AppendViewCommands 1499-1521；main.cpp:4648-4650 | 菜单栏与系统菜单两份副本同步 | TEST(test_ui.cpp:2821,2884 源码契约) |
| 6.3 | 菜单 owner-draw 与勾符号 | DrawOwnedItem 1744-1771；menu_tick_glyph.h:19；kMenuTickGlyph | 暗色条、高亮、勾 | TEST(test_ui.cpp:2517,2582,2884,6202；menu_tick_glyph_exists 6168) |
| 6.4 | 系统菜单自定义块 | BuildSystemMenu 1773-1797；WM_CONTEXTMENU 915-943 | 标题栏右键/Alt+Space 弹出真实系统菜单+自定义项 | GUI(evidence/batch1057-system-menu.jpg；batch1054:52)；TEST(test_ui.cpp:2711) |
| 6.5 | 系统菜单标准项 owner-draw | MakeNativeItemsOwnerDrawn 1643-1676；WM_MEASUREITEM/DRAWITEM 799-806 | 让系统原生命令在暗色主题可读 | TEST(test_ui.cpp:2711,2761 源码契约) |
| 6.6 | 系统菜单关闭项 | 1786；WM_COMMAND/SYSCOMMAND 944-951；WM_CLOSE 807-829 | SC_CLOSE→关闭会话 | GUI(标题栏X/batch1054:26)；TEST(test_ui.cpp:4687) |
| 6.7 | 全屏切换（无边框、去菜单、占当前显示器） | SetFullscreen 534-570；ToggleFullscreen window.cpp:91-101；入口 1823-1824 | 保存/恢复 rect+style | GUI(evidence/D1/realtest/REPORT.md:13-29)；TEST(test_ui.cpp:407,431) |
| 6.8 | 全屏延迟自消息/连点幂等 | kDeferredFullscreenToggle 103；OnNativeMessage 796-798；PumpFullscreenToggleRequest 588-592；main.cpp:616-632,4741-4747 | N 次请求 N 次 toggle；避免 popup 栈内重入 | GUI(F11 连按回原态 evidence/D1/realtest)；TEST(test_ui.cpp:6366,6392,6475,6498)+可执行探针 evidence/D1/fs_idempotence_probe.cpp |
| 6.9 | 连接栏显示/揭示/自动隐藏/悬停 | connection_bar.cpp:9-67,122-125；配置 connection_bar.h:28-40；WM_MOUSEMOVE 1093-1108；PollEvent Tick 760-769；WM_MOUSELEAVE 1057-1073 | 全屏顶边揭示、3s 自动隐藏、hover 保持、pin | TEST(test_ui.cpp:2279,4919-5030,5361-5950)；真机 GUI UNVERIFIED（仅测试层） |
| 6.10 | 连接栏按钮（pin/restore/minimize/close） | HitTest 1228-1256；绘制 2077-2083；glyphs connection_bar_glyphs.h:20-31；ButtonRectFor connection_bar.cpp:69-106 | 点击本地消费不转发；restore 发 kCmdToggleFullscreen；close 发 WM_CLOSE | TEST(test_ui.cpp:454,498,3947,6072,6133)；真机 UI 按钮点击 UNVERIFIED |
| 6.11 | 连接栏占用/拖拽事件归属 | WM_MOUSEMOVE 1109-1138；WM_LBUTTONDOWN 1182-1259；ReleaseHeldButtons 1916-1934 | 连接栏按下不转发，拖拽释放平衡 | TEST(test_ui.cpp:5647,5747) |
| 6.12 | 连接栏 DPI 缩放 | window_win32.cpp:844-876（WM_DPICHANGED）；2596-2603 DpiScaledBarConfig；CreateBarFont 2003-2017 | 仅 chrome 随 DPI，远端画面保持 1:1 | TEST(test_ui.cpp:630,3166,5188) |
| 6.13 | 缩放预设/标题/菜单勾更新 | BuildZoomPopup 1478-1487；view.cpp:466-476；main.cpp:4617-4652 | zoom/fit/pan 写回 graphics；所有窗口标题/菜单同步 | GUI(batch1054:13-16)；TEST(test_view.cpp:1228,1291,1347；test_ui.cpp:6304) |
| 6.14 | 智能调整大小（fit/smart sizing） | view.cpp:382-390,470-490；main.cpp:1696-1703；显示 4648-4650 | 默认 fit=true（CLI），切换清 pan | GUI(batch1054:16)；TEST(test_view.cpp:1418,1488,1260) |
| 6.15 | 平移 pan（拖动/滚轮/变换钳制） | view.cpp:289-387,400-431；main.cpp:4620-4636 | 桌面超出视口可 pan；变换结果回写 | TEST(test_view.cpp:1639,1723,1823,3387-3775)；真机拖动 UNVERIFIED |
| 6.16 | 多显示器（/multimon 每屏一窗；/span 单窗合并） | main.cpp:2996-3048（重建每显示器窗口）；3029-3037；4654-4686 坐标映射；4888-4902 多窗渲染；1719-1734 | 每窗口 1:1，映射到虚拟桌面坐标 | TEST(test_multimon.cpp；test_ui.cpp:3972,2248)；真机多屏 UNVERIFIED |
| 6.17 | 强制 viewport | main.cpp:1704-1713；1891-1898；ShouldAdoptDesktopSize 4767-4772 | 固定窗口表面尺寸 | TEST(test_view_size_tracker.cpp)；SRC |
| 6.18 | 窗口尺寸跟随服务器桌面/显示器布局 | main.cpp:2974-3058；4757-4780；client desktop 变化 | deactivation/reactivation 后调整 | TEST(test_multimon/test_display_control)；真机 24bpp 会话 GUI(batch1058) |
| 6.19 | 窗口标题状态 | view.cpp:505-549；main.cpp:2061-2064（连接中）、3107-3109（已连）、3723-3727、3648-3659（断开） | 端点/zoom/连接状态 | TEST(test_view.cpp:1347；test_connection_dialog.cpp:795,814,2150,1051)；真机标题 batch1054 |
| 6.20 | 暗色窗口框/圆角/DWM属性 | ApplyDarkFrame 599-617；win32_frame_theme.h:15；window_win32.cpp:2565-2569 | 暗色标题栏/文字/边框，最大化或全屏去圆角 | TEST(test_ui.cpp:2918,2928,2968,3060) |
| 6.21 | 窗口图标 | MakeWindowIcon 252-296；PaintWindowIconPixels 181-250；设置 387-405 | 运行时绘制 16/32 像素图标 | TEST(test_ui.cpp:6221) |
| 6.22 | 本地光标隐藏（远端指针已画时） | WM_SETCURSOR 895-913；HideLocalCursorForHit 2571-2584；main.cpp:4885-4887 | 客户区隐藏系统箭头，连接栏保留 | TEST(test_ui.cpp:3012,3025,5969,5987) |
| 6.23 | Direct2D 呈现器 opt-in 与 GDI 回退 | Start 463-478；PresentRect 656-744；EndFrame 639-654；WM_PAINT 1382-1451；window_win32_d2d.cpp:55 | RTSC_RENDER=d2d；失败回退 DIB | TEST(test_d2d_render_path.cpp, test_present_path.cpp；test_ui.cpp:3749,3800,3848,5251) |
| 6.24 | 双缓冲/GDI 资源与 DIB 重建 | RecreateBitmap 2096-2190；PresentRect 697-743；Destroy 1936-1997 | 直接写 DIB、按脏矩形 Invalidate | TEST(test_ui.cpp:3366-3910,5100-5159,3695) |
| 6.25 | 连接状态机/自动重连/退避与终态 | main.cpp:3589-3940（Pump/结束/重连）；3646-3669 0x112F 终态守卫；3780-3940 Reconnect；服务器/网关日志；message pump 3365-3466 | 断线退避重连、收到终态错误不再重试、弹窗+标题 | TEST(test_ui.cpp:6545；test_connection_dialog.cpp:1658；test_view ReconnectSchedule)；真机 32bpp→0x112F 不重试 GUI(batch1059/batch1054:80-87) |

窗口/系统菜单/Chrome 项数：25。

---

## 7. 对话框与其余 UI 入口

| # | 对话框/入口 | 定义 file:line | 打开入口 file:line | 行为/要点 | 状态 |
|---|---|---|---|---|---|
| 7.1 | 连接对话框（无目标启动） | connect_dialog_win32.cpp:186-1330（ShowConnectionDialog 1321-1330） | main.cpp:1390-1489（无 endpoint 分支，1448 调用；成功后重入 main 1485） | Win32 模态，含 20 字段/控件（§3），调试命令支持 | TEST(test_connection_dialog.cpp 多例)；真机交互 UNVERIFIED |
| 7.2 | 凭据补全复用连接对话框 | main.cpp:1538-1647 | 1567 调用；缺失 user/password 且允许提示 | 回填 host/port/domain/user/pass/显示/资源开关 | TEST(test_connection_dialog.cpp:1216,1629,1737,1814)；真机 UNVERIFIED |
| 7.3 | 连接信息对话框 | connection_info_dialog_win32.cpp:51-536；Open 494-505 | main.cpp:4530-4588（4567）；modeless pump 3249-3254 | 字段 389-410，值 429-443，1000ms 刷新 231-235，显示/隐藏详细信息 280-307，确定 276-279 | GUI(batch1054:9 PASS)；TEST(test_ui.cpp:1923,1958,1988；test_connection_dialog.cpp:2131,2304,2331,2382,2425,2552-2648) |
| 7.4 | 帮助/关于对话框 | help_dialog_win32.cpp:21-474；Open 435-446 | main.cpp:4263-4287（4273）；modeless pump 3255-3259 | 文本 64-67,358-364；确定按钮 203-207,209-220；DPI 222-246 | GUI(batch1054:10 PASS)；TEST(test_ui.cpp:2021；test_connection_dialog.cpp:2199,2236,2469,2552-2580) |
| 7.5 | 错误/失败提示对话框（暗色自绘，modeless） | error_dialog_win32.cpp:26-360（ReportFailure 239-245, ShowThemedMessage 247-262, Open 264-327, Pump 329-338, PumpOpenErrorDialogs 354-360） | main.cpp:3265 每帧 pump；SetModalReportsAllowed 1365；调用点：808,1394,1638,1839,1853,1865,3126,3661,3714,3812,3839,3934,4213,4350,4453,4465,4477,4519 | 打印 stdout；模态允许时显示非模态错误框，最多一个；按键/点击关闭 193-215 | TEST(test_connection_dialog.cpp:2514,3016-3190,2060 等；test_ui.cpp:2060,4620,4645)；真实错误框目视 UNVERIFIED |
| 7.6 | 截图“另存为”对话框 | main.cpp:140-156；SaveScreenshotBmp 4342；default name/DefaultSavePath screenshot_save.h | kCmdSaveScreenshot 4317-4359（4335/4338） | 系统 GetSaveFileNameW BMP；取消不做事；自动化写 exe 目录 | GUI(batch1054:51 PASS 弹窗)；TEST(test_screenshot_save.cpp:53-156；test_connection_dialog.cpp:690) |
| 7.7 | 连接文件“另存为”对话框 | main.cpp:159-176；BuildSessionRdpFile 4416；WriteRdpFile 4449 | kCmdSaveConnectionFile 4360-4491（4370/4373） | 系统 GetSaveFileNameW .rdp；写实时会话设置 | GUI(batch1054:50 PASS)；TEST(test_connection_dialog.cpp:468,506,763；test_rdp_file.cpp) |
| 7.8 | 证书信任提示（无独立对话框） | main.cpp:1366-1384 ConnectionFailureDetail；connect_dialog checkbox 998；`--tls-insecure` 1205-1209 | 证书拒绝时错误文本提示勾选“忽略 TLS 证书”或 --tls-insecure | 无 mstsc 式证书确认弹窗，仅复选框/开关 | SRC/TEST(test_ui.cpp:6518)；真机自签名证书交互 UNVERIFIED |
| 7.9 | 原生 MessageBox（拖放写剪贴板失败） | window_win32.cpp:1369-1376 | WM_DROPFILES 写 CF_HDROP 失败分支 | 唯一未走暗色错误框的 MessageBoxW | TEST(test_ui.cpp:5038)；真机 UNVERIFIED |
| 7.10 | 资源缺失提示框（声音/串口/打印机/USB/驱动器） | main.cpp:3114-3141（ReportFailure 3126）；文案 mstsc_args.cpp:298-315 | 会话启动后检查 | 汇总缺失资源 | TEST(test_mstsc_args.cpp:587；test_connection_dialog.cpp:1680,1704)；真机 UNVERIFIED |
| 7.11 | 连接失败/断线/重连失败/输入写失败提示 | main.cpp:3646-3934,4198-4222 | ReportFailure 多处（同 7.5 列表） | 同 7.5 错误框 + 标题更新 | TEST(test_connection_dialog.cpp:602,633,1013,1658,1763；test_ui.cpp:4620,4645,6518)；真机 24bpp/0x112F 结束流程 GUI(batch1059) |

对话框/入口项数：11（其中 7.5/7.11 为同一错误框的不同入口，已分列）。

---

## 8. 清点发现的源码级偏差/风险（仅记录，未修改）

1. **`--no-camera` / `--no-microphone` 被对话框路径发出但 CLI 解析器拒绝**：`mstsc_args.cpp:231-240` 在 ConnectionRequest 对应代码 2 时输出 `--no-microphone` / `--no-camera`；但 `main.cpp:980-1018` 只识别 `--microphone`/`--camera`，未知 `--` 分支 `main.cpp:1237-1240` 拒绝。实测 `build\ui-main\rtsc_gui.exe --no-camera` 与 `--no-microphone` 均输出 `unsupported option` EXIT=2。影响：对话框设置“关麦克风/关摄像头”后重入 main 会失败。
2. **断言的 usage 与解析器不一致（裸 `--clipboard`/`--audio`）**：usage 278-279 写 `--clipboard[=true|false]` / `--audio[=true|false]` 暗示裸开关可接受，但解析分支 942-979 只接受 `=` 值或 `--no-clipboard`/`--no-audio`；实测裸 `--clipboard`/`--audio` 输出 `unsupported option` EXIT=2。
3. **`RTSC_RELAY` 环境变量未实现**：`main.cpp:590` 错误文案写 `--relay / RTSC_RELAY must be host:port`，但全文件无 `RTSC_RELAY` 的 `_dupenv_s/getenv` 读取（对比 `RTSC_GATEWAY` 1243-1253）。
4. **连接对话框 USB 无 UI 控件**：`connect_dialog_win32.cpp:469-478` 明确 USB 白名单没有复选框/文本框，仅调试模型路径。
5. **连接对话框 `kConnecting/kFailed/kConnected` 状态仅模型/调试层**：`connect_dialog_win32.cpp:1235-1254` 确认后立即 DestroyWindow 返回请求，真正连接在主循环完成。

---

## 9. 高风险未验证核心功能排序

（优先依据“真实主机/真实交互/无运行时证据”，并区分已有本地测试）

1. **远程桌面会话输入转发（鼠标移动/按键/滚轮/按钮，缩放后坐标映射）**：有协议/UI 单测（test_client.cpp 输入编码、test_ui.cpp 按键/鼠标注入测试），但**无真实远端桌面落点/点击成功证据**；真机仅见连接、日志 `application sends: input=...`、batch1058 24bpp 截图；D1 真机日志 frames=1。UNVERIFIED。
2. **画面渲染在真实主机的持续正确性**：真机 32bpp 触发服务端 0x112F 图形子系统错误（batch1058/1059），仅 24bpp 单张截图与 17s 稳定日志；交互式持续刷新/拖动/光标合成未验证；本地合成会话 D1 有帧日志与截图证据。部分 GUI/部分 UNVERIFIED。
3. **剪贴板双向同步与文件剪贴/拖放端到端**：协议与 UI 绑定/下载路径有单测，真实主机双向复制文本/图片/文件无证据（D1 日志仅 cliprdr 5 chunks）。UNVERIFIED。
4. **音频输出（rdpsnd → WASAPI/waveOut）与麦克风采集（RDPEAI/WASAPI）真实设备出声/采集**：仅单测与协议测试，无真实声卡/话筒端到端证据；--record-microphone WAV 真机未验证。UNVERIFIED。
5. **缩放/拖动 pan 的真实交互**：view.cpp 大量几何单测，菜单缩放有真实点击标题生效（50/100/200%）；但 1:1 溢出拖动 pan、滚轮平移在真实桌面/真实点击拖拽无证据；其余缩放预设 1002/1004-1013 仅结构测试（同一 handler 公式）。UNVERIFIED（核心交互）。
6. **连接对话框真实交互完整链路**：字段/开关/校验/Tab 由模型单测+源码契约覆盖，无真实启动无目标、手工输入并连接成功的 GUI 证据；且存在 §8.1 对话框→CLI 回传 `--no-camera/--no-microphone` 被拒的路径缺陷。UNVERIFIED + 已知风险。
7. **设备重定向真实端到端**：驱动器读写、打印机 RAW 作业、串口 COM、智能卡真实读卡器、URBDRC USB 设备、摄像头 UVC 均只有协议/客户端单测或日志计数，无真实设备完成端到端验证（智能卡菜单切换有真机勾选证据，但无读卡器操作）。UNVERIFIED。
8. **Display Control 动态调整大小**：客户端通道单测 + 管线，但真实服务器重协商桌面大小（reactivation）与窗口跟随未在真机验证。UNVERIFIED。
9. **RDPGFX（RTSC_ENABLE_GFX）**：默认关闭；真机 CAPS_CONFIRM 未确认（main.cpp:297-303 历史实测黑屏），仅单测/合成会话 `gui_send_rdpgfx_hookup_lands_pixels`。UNVERIFIED（高风险 opt-in）。
10. **RAIL / RemoteApp**：仅单测 rail_client，真实发布应用启动（Exec PDU）未验证。UNVERIFIED。
11. **会话内快捷键**：Ctrl+1..7、Ctrl+0、Ctrl+滚轮、Ctrl+Alt+End、Pause、Win 键/Alt+Tab 路由策略在真实远端行为未验证（F11/ESC 有真机/本地证据）。UNVERIFIED。
12. **暗色错误/失败提示框真实目视与自动化门控**：有大量布局单测与 modeless 契约测试，真实 GUI 目视未记录（modal-dialog-audit.md 历史问题与修复后未补真实截图）。UNVERIFIED。
13. **系统菜单标准项逐项点击、其余缩放预设**：仅有 system-menu 截图与共用 handler 结构确认。UNVERIFIED/结构确认。
14. **网关/relay/TLS 自签名真实环境路径**：网关有大量单测（test_gateway 173KB），真机仅直连；`--gateway`/`--relay`、SPKI pin 未在真实网关验证。UNVERIFIED。
15. **多显示器 /multimon 每屏一窗与 span 真机**：有 test_multimon.cpp 与坐标单测，真实多显示器布局未验证。UNVERIFIED。

---

## 10. 统计

- 菜单命令：22（ID 1001-1013, 1101-1109）
- 快捷键/输入事件：21
- 连接对话框字段/控件：20
- CLI 开关/参数：72（37 个 `--` 开关 + 8 个 mstsc `/` 条目=7 支持+1 条拒绝(/public /edit /migrate) + 13 个位置参数 + 14 个环境变量）
- 虚拟通道/重定向功能：19
- 窗口/系统菜单/Chrome：25
- 对话框/入口：11
- **功能条目合计：190**（编号表行合计 163（22+21+20+37+8+19+25+11），另含未单列编号表的 13 位置参数 + 14 环境变量 = 190）

证据来源清单（文档级）：
- `docs/spec/batch1054-menu-full-regression.md:1-87`（菜单真实点击回归、batch1055/1057/1058/1059）
- `evidence/D1/realtest/REPORT.md:1-34`（全屏真实点击 + F11 幂等）
- `docs/spec/real-host-regression.md:1-28`（真机连接建立与 W5 未验证项）
- `docs/spec/modal-dialog-audit.md:1-...`（模态对话框历史与修复）
- `evidence/batch1057-system-menu.jpg`, `evidence/batch1057-saveas-connection.rdp.jpg`, `evidence/batch1057-saveas-screenshot.bmp.jpg`, `evidence/batch1058-realhost-24bpp-stable.jpg`
- 测试文件：`tests/test_ui.cpp`, `tests/test_connection_dialog.cpp`, `tests/test_view.cpp`, `tests/test_cli_args.cpp`, `tests/test_mstsc_args.cpp`, `tests/test_screenshot_save.cpp`, `tests/test_client.cpp`, `tests/test_gui_send.cpp`, `tests/test_cliprdr.cpp`, `tests/test_rdpsnd_client.cpp`, `tests/test_rdpusb.cpp`, `tests/test_rdpei_client.cpp`, `tests/test_rdpgfx_client.cpp`, `tests/test_display_control_client.cpp`, `tests/test_rail_client.cpp`, `tests/test_smartcard_channel.cpp`, `tests/test_wav_recorder.cpp`, `tests/test_wasapi_render.cpp`, `tests/test_wasapi_capture.cpp`, `tests/test_multimon.cpp`, `tests/test_gateway.cpp`, `tests/test_rdp_file.cpp`, `tests/test_drdynvc.cpp`, `tests/test_rdpdr_client.cpp`, `tests/test_server_*_e2e.cpp`
- 本清点实测：`build\ui-main\rtsc_gui.exe --help` EXIT=0（75 行）；`--version` 输出 `rtsc_gui 0.1.0` EXIT=0；`--no-camera`/`--no-microphone`/`--clipboard`/`--audio` 均 `unsupported option` EXIT=2。


---

## 11. 本轮（Batch1060-1062）状态更新（2026-12-16）

对 §9 的 15 项高风险逐项更新。**判定口径**：[端到端证据]=有真实运行命令输出；[协议层]=仅单测覆盖，无真实设备/远端；[UNVERIFIED]=无可执行证据，已说明验证路径。禁止把后者标 PASS。

| # | 功能 | 本轮后状态 | 证据/缺口 |
|---|---|---|---|
| 1 | 远程输入转发(鼠标/键盘) | **端到端证据** | test-pattern --allow-input 注入4事件→server input_injected 0→871、GUI input_forwarded 0→1499；此前0是读太早的时序假象 |
| 2 | 真机持续渲染/32bpp | **端到端证据+缺陷已修** | Batch1061:默认32bpp原触发0x112F,根因capabilities.cpp:798 NSCodec fAllowDynamicFidelity=1,修为{0,1,7}后真机32bpp 0×112F/non-black=1307435/orders>0;双验证盖章;24/16bpp回归 |
| 3 | 剪贴板双向/文件剪贴/拖放 | 协议层绿 / 真机UNVERIFIED | rtsc_server_cliprdr_e2e_tests 3/29(双向round_trip);真机复制粘贴需远端配合 |
| 4 | 音频输出/麦克风采集 | 协议层绿 / 真实设备UNVERIFIED | rdpsnd/RDPEAI协议单测;需本机扬声器/麦克风设备,无端到端录音证据 |
| 5 | 缩放/拖动pan | **端到端证据** | debug注入local拖动→pan (0,0)→(-200,-100),精确对应位移;zoom=2生效 |
| 6 | 连接对话框完整交互 | 模型/源码契约 / 真实点击部分 | CLI开关缺陷已修(--no-*被接受);真实Win32逐字段点击仍UNVERIFIED |
| 7 | 设备重定向端到端 | 协议/模拟层 / 真实硬件UNVERIFIED | 驱动/打印/串口/智能卡读卡器/USB/UVC摄像头需真实硬件 |
| 8 | Display Control动态大小 | 协议层 / 真机UNVERIFIED | 合成server不实现DISP,真server交互未测 |
| 9 | RDPGFX | 源码(opt-in) / 真机UNVERIFIED | 默认关,RTSC_ENABLE_GFX=1时Confirm=0黑屏(旁支现象),非主路径 |
| 10 | RAIL/RemoteApp | 源码 / 真实发布应用UNVERIFIED | rail_client有实现,无真实RemoteApp会话 |
| 11 | 会话内快捷键 | 部分端到端 / 其余远端UNVERIFIED | F11/ESC真机点击;Ctrl+wheel端到端zoom1.0→1.025;Ctrl+1/2/4/7/0缩放预设端到端zoom=1.0/1.25/2.0/5.0+fit=true(debug3506本轮);Ctrl+Alt+End/Pause/Win键单测覆盖,远端行为未测 |
| 12 | 错误/失败提示框目视 | 结构/modeless / 目视UNVERIFIED | 三对话框已modeless+契约测试,真实观感未截图 |
| 13 | 系统菜单标准项逐项 | 部分 | Alt+Space弹出+截图(evidence/batch1057-system-menu.jpg);标准项逐项点击仍UNVERIFIED |
| 14 | 网关/relay/TLS自签 | 协议层绿 / 真实环境UNVERIFIED | test_gateway覆盖,无真实网关/relay部署 |
| 15 | 多显示器/multimon | 单测绿 / 真实多屏UNVERIFIED | test_multimon.cpp逐单测,无真实显示器 |

**结论**：本轮把 4 项从 UNVERIFIED 转为端到端证据(输入转发/32bpp渲染/缩放pan/CLI开关缺陷修复)。其余 11 项缺口明确分为"需远端配合"(3/6/8/10/11/13)与"需真实硬件/环境"(4/7/9/12/14/15),非代码缺陷已证伪的部分不虚报,未验证部分不冒充PASS。
