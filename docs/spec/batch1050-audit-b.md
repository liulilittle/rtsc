# batch1050 审计-B（真实鼠标点击链路）

## 1 真实点击可行性
- **owner-draw 不妨碍命中**【确证】：菜单命中由 USER 子系统按 WM_MEASUREITEM 几何完成，代码无任何 GetMenuStringW/手工命中（grep `GetMenuString` 无结果）。自绘只管画字/勾（window_win32.cpp:1676-1727）。勾已修为 U+221A（menu_tick_glyph.h:19），墨迹可见。
- **几何取值**：主窗/菜单栏优先 UIA（screenshot elements + click_element）；但本客户端无 WM_GETOBJECT/UIA/MSAA 实现（grep src/ui 无命中），弹出菜单是 #32768 自绘浮层，UIA 子项常不可枚举【UNVERIFIED】——浮层项改按 window 截图 1:1 region 取 rect 坐标点击（禁整屏缩放图，batch1001 教训）。
- **最小可点击启动**：窗口在连接成功后才创建（main.cpp:1858，失败则 :1917 返回无窗口），故必须有 server；无需真实 RDP 主机。交互模式（**不带** --ui-debug-port，否则弹框退化为 printf，main.cpp:1340）：
  `rtsc_server_host --port 3391 --allow-any-credentials --user rtsc --password password --test-pattern --width 1024 --height 768`
  `F:\rtsc\build\ui-main\rtsc_gui.exe 127.0.0.1 3391 "" rtsc password --tls-insecure`
  菜单在窗口创建即存在（:359/:401/:414），与会话状态无关。

## 2 脚本思路（主代理）
先 settle：screenshot find 主窗→focus→window 截图；菜单栏每项：click_element 或坐标点开→region 截图浮层→按 rect 点目标项→判据：标题 `RTSC - zoom N%`/`fit to window`（view.cpp:498-523）、勾列墨迹、弹窗标题/窗口存在、全屏 rect、断开后无窗口。每项后点空白关浮层再下一项。模态「另存为」用 ESC 取消复位。

## 3 缺陷候选
1【候选·gate】带 --ui-debug-port 时关于/连接信息/两保存项肉眼零变化（main.cpp:4221/4289/4324/4515）——非真机缺陷，必须交互启动验。
2【候选】fit 下选缩放预设：画面不变、仅标题+勾变（view.cpp:472-475，无内容时更甚）。
3【候选】智能卡首次点击视 winscard 可用性，失败弹错误框（main.cpp:4460-4479）。
4【确证·非缺陷】F11/ESC/菜单同源 kCmdToggleFullscreen（window_win32.cpp:936-949,1803）；全屏时 SetMenu(nullptr)（:532），菜单消失属设计。
5【候选】两保存项为原生 GetSaveFileNameW 模态（main.cpp:116/143），期间主窗菜单不响应（mstsc 同类）；关闭即恢复。
6【UNVERIFIED】重连态窗口留存时（标题「连接已断开」）菜单项可见反馈未实测。

## 4 最大障碍
交互启动+真实鼠标抢前台（discover.md:1753-1755 三次被用户争用中止）；自绘浮层 UIA 不可枚举需截图坐标兜底；自动化 gate 造成"点了没变化"假象。全程未改产品代码（审计角色），C0 不适用。
