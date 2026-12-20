# Batch1051 审计 A — 全屏菜单项致退出：自顶向下根因审计

## 1 链路（静态，已确证接线正确）
ID1101（window_win32.cpp:101）由 AppendViewCommands 加入查看/系统菜单（:1465、:1737）。点击→WM_COMMAND（:900）→HandleCommand(1101)→PushCommand(kCmdToggleFullscreen)（:1803、:1841），此处**只入队不调用 SetFullscreen**。PollEvent(PeekMessageW,:718)→main.cpp:4138 取事件→分支（:4188-4201）→ToggleFullscreen（window.cpp:91）→各窗 SetFullscreen(true)（:526）→view_dirty=true。

## 2 SetFullscreen(true) 逐步（:526-562）
保存态→SetMenu(nullptr)→SetWindowLongPtrW(WS_POPUP|WS_VISIBLE)→GetMonitorInfoW/SetRect 兜底→SetWindowPos→bar_.SetFullscreen→ApplyDarkFrame（:571，DwmSetWindowAttribute 结果全忽略）。无 PostQuitMessage/DestroyWindow/越界算术。`pinned_==false` 时 bar 不 Show（connection_bar.cpp:17-26、.h:102），故 kClose 不可命中——审计B「静止命中 kClose」**证伪**。

## 3 view_dirty 重绘（main.cpp:4796-4909）
整源 RenderTo+PresentRect（:4847）。Resize（:484-505）有 0/pixels>8192²/宽零三重守卫；PresentRect（:628-641）按 dib 钳制；RecreateBitmap（:2052）逐行拷贝有 kMaxDibBytes 界。2560×1440 远低于上限，实测正常。

## 4 消息对样式切换反应
唯一退出源 WM_CLOSE→PostQuitMessage（:775-785）；kClose→PostMessage(WM_CLOSE)（:1204）。WM_SIZE/:845 只 Resize+ApplyDarkFrame，无关闭逻辑；WS_POPUP 切换不产生 WM_CLOSE。审计B「样式误判关闭」**代码级证伪**。

## 5 运行时对照（关键反证）
本人实测（exe 00:26）：①debug 注入 uicommand16→fullscreen=true、surface=2560×1440、**存活20s+**；②debug GUI(3399) 真实点击→**存活16s+**；③no-debug GUI(3401) 真实点击（截图确认「全屏(F)」物理 (350,312)，点击后窗口变 2560×1440）→**存活16s+，无 dump/事件**。三例与父代理/审计B「点全屏即退出」**矛盾**，退出非此路径必现。审计B：F11 同命令存活。三路汇入同一队列/handler，差异仅在菜单前置阶段。**混淆项**：exe(00:26) 早于 cpp(10:22)/obj(10:49)/connection_info.cpp(14:43)，有人编译未重链，观察可能落不同二进制态。[BASH: mtime]

## 6 结论
- **确证链路完整**：无退出路径；退出非 handler 本身（注入+F11+本人真实点击均存活）。
- **UNVERIFIED**：父代理/审计B的「点击退出」无 dump、本机未复现，根因停在候选（菜单 popup 时序竞态/二进制态不一致），禁止据此盲改。
- **最小修复（待复现后）**：先重链解决陈旧；WM_CLOSE 加来源日志（wp/lp+bar_.visible()）定位；若 kClose 误触加「仅全屏且 bar 可见」门控。
- **复现**：红=无 debug-port 交互启动+真实鼠标点查看→全屏，记 PID 与 0.6/2/16s 存活；绿=同法持续存活且全屏生效。禁 WM_COMMAND 注入（已证无判别力）。

## 7 第二缺陷旁注
父代理所述「360/324、灰白按钮」与源码不符：源码已 `kFullClientHeightBase=400`（connection_info_dialog_win32.cpp:43）、按钮已 `BS_OWNERDRAW`+WM_DRAWITEM 深色绘制（:412、:312），即**源码已含修复**，所见应为陈旧 exe。文本裁剪若仍在，需新二进制复测再判。

## 反思
全程：静态追链→运行时 A/B→交叉验证→发现矛盾→定位二进制混淆。不足：本人仅 1 次点击未复现退出，未穷尽 intermittency，根因停在候选级；教训——多代理共享工作树 exe/obj/src mtime 不一致会使同缺陷得出相反结论，比对前须对齐二进制指纹。未伪造结果。

## 双审收敛（与审计B对齐、主代理核验）
主代理核验 mtime 属实，A/B 结论相反的根因确为**二进制指纹不一致**。双方收敛：所有「点全屏退出」观测均基于旧 exe(00:26)，与源码(10:22)/obj(10:49) 不同态，**必须在统一重建的新 exe 上重测才算数**；旧 exe 上的退出/存活结论均不作为定案依据。第二缺陷同理——源码对话框已修（400/BS_OWNERDRAW 深色），旧 exe 所见灰白按钮/裁剪不成立，须新二进制复测。禁止据旧 exe 现象盲改产品码。
