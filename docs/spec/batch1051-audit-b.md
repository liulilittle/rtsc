# batch1051 审计B（自底向上·运行时/构建证据）

## 复现（矛盾，UNVERIFIED）
- 本人观测：port3394 PID40460——不点击存活、F11全屏存活(T+14s)、真实鼠标点"查看→全屏"后0.6s报DEAD；port3398 PID4964点全屏亦报DEAD；port3410 PID32784点全屏t=0s报DEAD。截图确认菜单展开、点击坐标命中"全屏(F)"，坐标(427,374)/(491,438)，窗口rect(328,320,1282x1088)。
- 审计A反证（同一陈旧exe，三次均存活20s+）：debug注入uicommand16(fullscreen=true,surface2560×1440)、debug GUI真实点击、no-debug GUI(3401)真实点击(截图确认全屏生效)。
- 关键混淆：父会话证实主代理期间清理残留rtsc_gui，我的3410/3412/3398进程可能被外部kill；同exe下双方观测相反。故"点全屏即退出"标 UNVERIFIED，无法作为确证缺陷。

## 崩溃证据（无）
- 近24h Application Error无rtsc_gui；近1h无新dump/WER；console尾部仅fps无connection lost。[BASH:Get-WinEvent/Get-ChildItem→空]

## 静态退出路径（确证）
- 唯一退出=WM_CLOSE→closed_=true+PostQuitMessage(0)[READ:src/ui/window_win32.cpp:775-785]；来源=连接栏kClose[:1204-1205]。主循环while(!all_closed())[READ:tools/rtsc_gui/main.cpp:3219,3190-3195]。
- 全屏SetFullscreen(true)：SetMenu(nullptr)+WS_POPUP+SetWindowPos(SWP_FRAMECHANGED)[READ:window_win32.cpp:526-546]；WM_SIZE→Resize/WM_WINDOWPOSCHANGED→ApplyDarkFrame[:833-849]；命令经HandleCommand→PushCommand[:1803-1805,1841-1846]→主循环SetFullscreen[main.cpp:4189-4200]。
- Resize有0/超像素守卫[:484-495]，2560×1440未越界；未见除零/越界崩溃路径。

## 根因（UNVERIFIED候选）
- 三路（F11/debug注入/真实点击）汇入同一handler[window_win32.cpp:1803-1805]且审计A全部存活→命令链/SetFullscreen/重绘/WM_SIZE均非退出源。本人报的退出未能排除外部清理污染。不盲改产品码。

## 二进制指纹（关键）
- 运行exe(00:26:46)早于src window_win32.cpp(10:22:59)、obj(10:49:15)、connection_info.cpp(14:43)——有人编译未重链。[BASH:Get-Item mtime]。双方可能测不同二进制态。

## 建议
1. 重建ui-main使exe链接最新obj/SHA256对齐后，各自在新指纹上重跑真实鼠标点击；再定论。
2. WM_CLOSE加归因日志(hwnd/wp/lp+fullscreen_)以便无dump时定位。

## 附加发现（UNVERIFIED）
- 连接信息框裁切/白按钮：审计A报源码已含修复(400/Bs_OWNERDRAW/WM_DRAWITEM)，父代理所见为陈旧exe；未独立复测，仅转述。
