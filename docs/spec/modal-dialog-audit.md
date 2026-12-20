# 模态对话框完整排查（modal-dialog-audit）

日期:2026-12-14。目标:修复菜单功能不正常与窗口频繁卡死无响应。

## 背景

用户报告"窗口频繁卡死无响应""菜单功能不正常"。根因是模态对话框独占主线程:
打开期间渲染/网络泵/自动化命令全停,主窗口表现为冻结。

已修复(Batch1042/Batch1044):
- 连接信息对话框 → Open/Pump/Close modeless
- 帮助对话框 → Open/Pump/Close modeless

## 排查结果:三个模态阻塞点

| # | 对话框 | 文件:行 | 模态判定 | 状态 |
|---|--------|---------|---------|------|
| 1 | 连接信息 | connection_info_dialog_win32.cpp RunModal | `while(!done_){PeekMessage...}` + 曾 EnableWindow(FALSE) | 已修复(1042) |
| 2 | 帮助 | help_dialog_win32.cpp RunModal | `while(!done_){PeekMessage...;Sleep(10)}` | 已修复(1044) |
| 3 | 错误/失败 (ReportFailure) | error_dialog_win32.cpp:296 | `while(!st.done && GetMessageW(...))` 独占主线程 | **未修复** |

## 阻塞点 3:error 对话框

- 实现:`ShowThemedMessage` 创建 RtscErrorDialog(POPUP+TOPMOST),`WM_LBUTTONUP/WM_KEYDOWN/WM_CLOSE` 置 `st.done`,然后
  `while(!st.done && GetMessageW(&msg,...) > 0)` 独占主线程直到用户点按钮。
- `ModalReportsAllowed()` gate:自动化模式不弹框("if (!g_modal_allowed) return;"),交互模式真实阻塞。
- ReportFailure 19 个调用点全在主线程([READ:tools/rtsc_gui/main.cpp:783,1362,1369,1613,1814,1828,1840,3101,3660,3746,3773,3868,4147,4288,4391,4403,4415,4457])。
  其中活跃会话期间可达的有:
  - 4147 input write failed(连接后输入写失败)
  - 4288 screenshot not saved
  - 4391/4403/4415 connection file not saved
  - 4457 smart card redirection(切换智能卡失败)
  - 3101 resources unavailable
  - 3660/3868 connection lost(会话已断,弹框合理)

## 修复方案选项(需用户决定)

### 方案 A:modeless 化(推荐,延续 1042/1044 模式)
把 ShowThemedMessage 拆成 OpenErrorDialog/PumpErrorDialog/CloseErrorDialog,主循环顶部 pump,
与 help/conninfo 相同。收益:任何失败弹框都不冻结会话。风险:多个失败框可能叠加(需限制一次一个);
"等待用户确认"语义弱化为"异步展示",用户可能错过确认。

### 方案 B:toast/通知条(语义改变最大)
失败改为会话中的非阻塞提示条(如连接栏下方),不弹独立窗口。收益:完全不阻塞+现代观感。
风险:违背 mstsc 的模态错误框惯例;用户可能看不到;逆向工程纪律禁止脱离二进制证据自行发明 UIToast。

### 方案 C:保持模态(理由:连接已断/致命错误时阻塞是合理语义)
仅在"会话已断/即将退出"场景弹框(连接失败、重连失败),活跃会话内失败改为打印+状态栏。
收益:保留确认语义,活跃会话不冻结。风险:需要区分"致命/可恢复"两类错误,调用点语义拆分。

## 建议

推荐方案 A(与已完成的 conninfo/help 一致,最小心智负担),限制一次一个错误框。
或方案 C(最小语义改变,只在致命错误弹框)。请用户裁决后再执行。