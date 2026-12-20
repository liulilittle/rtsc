# Batch1055 审计 A — 缩放100%退出根因（自顶向下）

只读审计；exe SHA 30D29178…81B9E6。结论：缩放命令链无缺陷、不可能直接退出；唯一退出源 WM_CLOSE；审计B「连接栏关闭键」候选在窗口态被证伪；真根因须运行时归因日志定案（UNVERIFIED）。

## 1 命令链无错位
菜单ID window_win32.cpp:107-118/1478-1486 → HandleCommand :1839-1845(kCmd=1+id-1001) → PushCommand :1885 → PollEvent main.cpp:4163 → ApplyZoomInput view.cpp:466-476。50%=1001→kCmd1→0.50；100%=1003→kCmd3→ZoomPresetZoom(2)=1.00[window.h:40-54]；ClampZoom(1.0)=1.0。两者同分支、`preset>0` 均真，1.0 无退出特例（main.cpp:5217仅printf lossless）。无kCmdQuit；kCmdDisconnect=26[window.h:127]；static_assert防重号[:154-157]。错位/越界/撞号全证伪。

## 2 退出链唯一（B盲区①②）
[BASH grep]产品码PostQuitMessage仅 window_win32.cpp:828，位于WM_CLOSE分支:807-829；无WM_NCDESTROY/ExitProcess退出路径。可达WM_CLOSE：连接栏kClose:1248-1250、SC_CLOSE→DefWindowProc:944-951、前端Close(main.cpp:4204/4692)、WM_QUIT:749。缩放handler只set_zoom/fit/pan+view_dirty[main.cpp:4593-4628]，全程无Close/PostQuitMessage。

## 3 B盲区③——连接栏候选证伪（关键纠正）
点「查看→缩放」须窗口态（全屏SetMenu(nullptr)隐藏菜单栏:540），故bar恒隐藏：SetFullscreen(false)无条件visible_=false[connection_bar.cpp:17-26]、OnMouseMove `if(!fullscreen_)return`[:37]、Tick[:54]、SetPinned仅fullscreen才Show[:28-33]。命中测试:1208要求bar_.visible()，窗口态恒false→关闭键不可能被命中。B主候选不成立。

## 4 根因判定
确证非命令链缺陷。退出必来自WM_CLOSE；窗口态已排除连接栏，剩SC_CLOSE/系统菜单「关闭」误命中或弹层派发栈重入。50%与100%仅zoom值不同、同路径，差异更可能在owner-draw菜单WM_MEASUREITEM几何/点击穿透[:1720-1742]而非映射。定案须读失败stdout的`win32: WM_CLOSE ... wp/lp/fullscreen/bar_visible`[:813-818]：fullscreen=0且bar=0指向SC_CLOSE/重入，行缺失指向前端Close。无此日志前根因标UNVERIFIED。

## 5 最小修复+复测
不改映射。若坐实弹层残留/重入：仿延迟化把缩放视口重建延后一帧、弹层关闭后吞首个残留button；若坐实SC_CLOSE误命中则修owner-draw命中几何。禁WM_COMMAND注入。红/绿：同exe端口3441无--ui-debug-port，Start-Process -RedirectStandard*到文件，截图真实点「查看→缩放→100%」；红=PID退出+stdout含WM_CLOSE行；绿=PID存活、标题「RTSC - zoom 100%」、无WM_CLOSE。执行AI变异：强制残留点击落kClose→红，恢复→绿。

## 7 双审收敛
审计B(ses_d851...)独立复connection_bar.cpp:17-39/:540/:1208后采纳A的反驳，撤销其连接栏/WM_SIZE候选；双方一致盖章：非命令链缺陷、退出必来自WM_CLOSE、剩SC_CLOSE误命中或弹层栈重入、UNVERIFIED待失败stdout归因。双审报告：本文件 + batch1055-zoom-audit-b.md。

## 6 反思
覆盖映射链/退出链/B三盲区/50vs100全程：纠正B连接栏候选，确认无错位。不足：只读，无运行时点击与失败日志，根因UNVERIFIED；变异/编译不适用（仅文档）。教训：owner-draw「hover高亮」与「命令命中」是两条独立路径，退出归因必须落到WM_CLOSE日志wp/lp，不能凭猜测改映射。

证据：[READ:window_win32.cpp:107-118,807-829,944-951,1208-1258,1720-1742,1839-1890 / connection_bar.cpp:17-54 / window.h:40-54,93-127,154-157 / view.cpp:466-476 / main.cpp:4163,4593-4628,5217] [BASH:grep PostQuitMessage全产品码唯一:828]
