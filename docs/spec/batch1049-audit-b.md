# batch1049 审计-B（自底向上·运行时反查）

## 方法
不信结构断言。写真实 win32 窗口探针（链接 build\ui-dbg\rtsc_ui.lib）实测菜单与消息，跑完即删。

## 结论

**B1【确证·P0】勾选记号缺字形，是"点了没反应"的主因。**
菜单勾用 `kMenuTick=L"\u2713"`（window_win32.cpp:1557），由 `MenuFont()`=GetStockObject(DEFAULT_GUI_FONT)（:1656）在 DrawOwnedItem 绘制（:1721）。真实窗口探针对同一 stock 字体实测：
- GetGlyphIndicesW：U+2713=65535 MISSING、U+2714=65535 MISSING；对照 U+221A=284 / U+25CF=445 / U+00D7=104 / U+4E2D=1117 均 PRESENT [BASH:.tmp/menu_probe3_b.exe]
- 像素墨迹：U+2713 仅 1px（空白），U+221A=15 / U+25CF=89 [BASH:.tmp/menu_probe2_b.exe]

即"全屏/智能调整大小/智能卡/当前缩放预设"勾选全不可见。debug 注入只改状态、看不到菜单，故"验证过 handler"与"用户觉得没用"并不矛盾。
红证：把 kMenuTick 换 U+221A→勾列由空白变"√"；恢复 U+2713→复现空白。
影响按可见反馈分级：智能卡切换无任何其它视觉反馈，最严重；缩放/全屏/智能调整另有画面或标题变化，勾选缺失是次要症状。

**B2【已验证·非缺陷】真实点击路由完好。**
PostMessage(WM_COMMAND,id)→PollEvent 全测：1001-1013→cmd1-13、1101→16、1102→15、1103→17、1104→18、1105→21、1106→23、1107→24、1108→25、1109→26，22/22 正确 [BASH:.tmp/menu_probe_b.exe]。纠正 A 的 D3：消息层无缺陷，缺口在可见反馈层（B1）。

**B3【降级·非用户缺陷】保存两项致 UI 冻结不成立。**
main.cpp:4289/4324 已用 ModalReportsAllowed() gate：交互模式弹系统"另存为"（mstsc 同类常规模态），自动化绕过。batch989 的 6963ms 卡死(memory.md:2155)是 debug 场景且已由 gate 修复。帮助/连接信息弹窗为 modeless、每帧泵(help_dialog_win32.cpp:139)，不冻结。

## 不足 / UNVERIFIED
- 未做真实鼠标点开菜单的截图目视（探针验证字形+消息，未截下拉浮层像素）；结论基于字形缺口的确定性证据。
- 未验证系统菜单(BuildSystemMenu)副本的勾列是否同样缺字形（同一 MenuFont/kMenuTick，推断同缺陷，UNVERIFIED）。
- 未验证多屏(multi_window)下事件循环可见反馈：结构判断 handler 在条件门外(main.cpp:4149-4543)，无运行时证据。
- 未改产品代码（审计角色），C0 不适用；探针已删。
