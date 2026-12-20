# Batch1050 审计 A — 全量菜单项预期可见效果清单

映射证据：ID 定义 window_win32.cpp:99-110；三菜单构建 :1487-1504、:1455-1477；系统菜单副本 :1729-1743；命令分发 :1795-1839、main.cpp:4149-4543。

## 菜单树（ID / 标签 / kCmd）
连接(&C)[3]：1103 连接信息(&I)→17；1107 保存连接文件(&S)→24；1109 断开(&D)→26。
查看(&V)：缩放(Z)(N%) 弹出含 1001–1013（50%…500%，13 项，window.h:39-64）→kCmd1..13；1101 全屏(F)→16；1102 智能调整大小(A)→15；1103 连接信息(C)→17；1106 保存截图(S)→23；1107 保存连接文件(C)→24；1104 重定向智能卡(D)→18；1108 Windows键应用→25。
帮助(&H)：1105 关于(A)→21。
系统菜单副本(:1733-1742)：标准项(还原/移动/大小/最小化/最大化→DefWindowProc)+1105 帮助(H)+1001–1013+7 条查看命令+SC_CLOSE 关闭(C)。
无菜单项：kCmdFit(14)/SendCtrlAltDel(19)/SendPause(22) 仅热键(Ctrl+0/Ctrl+Alt+End/Pause)。

## 逐项可见效果 / 依赖 / 验证（真实鼠标点击后）
- 1001–1013 缩放：标题变「RTSC - zoom N%」(view.cpp:498-503)、缩放标签「缩放(Z)(N%)」改字、对应预设勾列出现 U+221A 墨迹(:1721,menu_tick_glyph.h:19)、画面按比例缩放。画面缩放需真实桌面内容；标题/勾无内容也可见。简单模式(:4557)生效；/multimon 下无缩放。
- 1101 全屏：窗口变无边框铺满、菜单栏消失、连接栏显现；勾列变化(:1772-1774)。本地窗口态即可验；F11/ESC 同命令(:936-949)。
- 1102 智能调整：fit 开关→标题「fit to window」、勾列变化。画面缩放需内容。
- 1103 连接信息：交互弹 modeless「连接信息」框(main.cpp:4515-4525,connection_info_dialog_win32.cpp:27)→截图看标题+统计+确定关闭；统计值需活跃会话。**自动化门下仅 printf(:4529-4535)，无可见框**。
- 1106 保存截图：交互弹「另存为」(BMP 过滤,:4286-4292)→看模态框、选路径落盘。**门下仅写文件+printf，无可见框**。
- 1107 保存连接文件：同上 RDP 过滤(:4323-4329)；**门下仅写 .rdp**。
- 1104 智能卡：勾变化；启用需 winscard.dll+读卡器，失败弹错误框(:4460-4479)。远端读卡器可见需真实主机。初始 true，首次点击变 false(勾消失)。
- 1108 Windows键：菜单标签切「本地/远程/仅全屏」(:114-118)，无弹框；远端转发效果需真实会话。
- 1105 关于：交互弹 modeless「关于 RTSC」(:4227-4231,help_dialog_win32.cpp:22)；**门下仅 printf(:4233-4236)**。
- 1109 断开：关闭会话全部窗口→窗口消失(:4177-4181)。需已连接窗口存在。

## 自动化 gate 退化（「点了没变化」最高风险）
main.cpp:1340 `SetModalReportsAllowed(ui_debug_port==0)`。带 `--ui-debug-port` 时帮助/连接信息/保存截图/保存连接文件全部退化为 printf 或写文件，**肉眼零变化**，绝不能据此判缺陷；必须用无 debug-port 的交互启动验证。次风险：fit 模式/无内容下缩放预设画面不变（仅标题+勾变）；智能卡服务缺失时启用仅报错。

## UNVERIFIED（合成/无真实 RDP 主机，转记非缺陷）
缩放/智能调整的画面缩放效果；智能卡读卡器热插拔与远端识别；WinKey/SAS/Pause 远端效果；连接信息统计实值。

## 真实点击验证步骤（已吸收审计B交叉核验）
无需真机：本地 server `F:\rtsc\build\ui-main\rtsc_server_host.exe --port 3391 --allow-any-credentials --user rtsc --password password --test-pattern`；客户端 `rtsc_gui.exe 127.0.0.1 3391 "" rtsc password --tls-insecure`（**不带** --ui-debug-port）。窗口在 CreateWindow 成功后才建(main.cpp:1858)，连接失败会提前 return(:1917)。命中由 USER 按 WM_MEASUREITEM 几何完成、无手工命中(window_win32.cpp:1676-1727)，勾为 U+221A(menu_tick_glyph.h:19)。

**⑤更正**：菜单 popup 是 #32768 自绘浮层，src/ui 与 tools 全仓无 UIA/MSAA 实现（[BASH] grep UIAutomation/IUIAutomation/AccessibleObjectFromWindow/IAccessible/#32768 两目录均 No files found），故 `screenshot elements` 无法枚举菜单子项 → 原步骤「elements 取菜单项 rect」应作废，改**截图坐标兜底**：`screenshot action=window` 取栏大致位置→`desktop_control mouse_click` 按截图 rect 换算出坐标准点→逐项 `screenshot` 看效果。F11/ESC/菜单同源 kCmdToggleFullscreen(:936-949/1803)，全屏 SetMenu(nullptr)(:532)属设计非缺陷。判据：标题文字、勾列墨迹、弹框标题「连接信息/关于 RTSC」/另存为框、全屏 rect、断开后无窗口。
