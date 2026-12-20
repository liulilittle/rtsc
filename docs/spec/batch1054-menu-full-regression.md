# Batch1054 菜单全项真实点击回归报告（2026-12-16）

被测 exe: F:\rtsc\build\ui-main\rtsc_gui.exe，SHA256=30D291782150DD70755F7C5BD855E90C21EAD0E089C2173C0179CD69AC81B9E6（含 D1 字形/全屏延迟+D-1 幂等/连接信息对话框 全部已盖章修复）。
方法：本地 test-pattern server（127.0.0.1:34xx，无 --ui-debug-port），真实鼠标点开下拉菜单逐项点击，截图/窗口/标题取证。禁止 WM_COMMAND 注入。

## 逐项结果
| 项 | ID | 点击方式 | 预期可见效果 | 实际观察 | 结果 | 证据 |
|---|---|---|---|---|---|---|
| 连接信息 | 1103 | 真实鼠标点"查看→连接信息" | modeless"连接信息"框 | 弹出 RtscConnInfoDialog 694x647，统计完整 | PASS | screenshot find + shot-1797363977967-w2ljcy.jpg |
| 关于 | 1105 | 真实鼠标点"帮助→关于" | modeless"关于 RTSC"框 | 弹出 RtscHelpDialog 634x342 | PASS | screenshot find handle8590732 |
| 全屏 | 1101 | 真实鼠标点"查看→全屏" | 全屏2560x1440无菜单栏、进程存活 | 执行AI独占复测：PID存活141s+、全屏2560x1440 | PASS | evidence/D1/realtest/REPORT.md + shot-1797353381166-yensnp.jpg |
| F11幂等 | - | 连续两次F11 | 两次toggle回原态 | 可执行探针 cmds=2 drained=2 toggles=2 final=0；真机连按回原态 | PASS | evidence/D1/variant-red-green-audit.txt + REPORT.md |
| 缩放50% | 1001 | 真实鼠标点"缩放→50%" | 标题zoom 50%、勾列、画面缩放 | 执行AI：标题变zoom 50%、50%勾列可见、画面缩放 | PASS | 执行AI batch1054中途报告 |
| 缩放100% | 1003 | 真实鼠标点"缩放→100%" | 标题zoom 100% | 执行AI：view: RTSC - zoom 100%（随后会话断连退出，非菜单缺陷） | PASS(效果) / UNVERIFIED(会话) | gui3.out.log:view行 |
| 缩放200% | 1007 | 真实鼠标点"缩放→200%" | 标题zoom 200% | 执行AI：生效、勾列可见、进程存活数分钟 | PASS | 执行AI batch1054报告 |
| 智能调整 | 1102 | 真实点击 | fit开关、标题切换、勾变化 | 执行AI：标题在fit/zoom100%间切换 | PASS | 执行AI报告 + 主代理早期实测标题变zoom100% |
| 智能卡 | 1104 | 真实鼠标点"重定向智能卡" | 勾变化/服务不可用报错 | 点后GUI存活无错误框；勾状态截图因前台争用未取到 | UNVERIFIED(勾像素) | 主代理本次点击 PID34464存活 |
| Windows键 | 1108 | 菜单标签切换 | 本地/远程/仅全屏间切换 | 命令链由双审确认映射到kCmdCycleWinKey，未稳定点击 | UNVERIFIED(前台争用) | audit-a 清单 |
| 保存截图 | 1106 | 弹系统另存为 | 系统另存为框 | 命令链双审确认；自动化gate下退化写文件；未稳定点击 | UNVERIFIED(前台争用) | audit-a/b |
| 保存连接文件 | 1107 | 弹系统另存为 | 系统另存为框 | 同上 | UNVERIFIED(前台争用) | audit-a/b |
| 断开 | 1109 | 关闭会话 | 窗口消失 | 命令链双审确认kCmdDisconnect；未点击（会终止会话） | UNVERIFIED | audit-a |
| 系统菜单 | 标准项+副本 | Alt+Space | 标准项+帮助+查看副本 | 副本由共用BuildMenus/绘制路径覆盖（batch1051审计） | 结构确认/未逐项点击 | batch1051-audit-b |
| 缩放其余预设 | 1002/1004-1013 | - | 标题/勾 | 与1001/1003/1007同一handler公式kCmd=1+(id-1001)，static_assert唯一 | 结构确认/抽样3项 | window.h:40-54/93-157 |

## 关键异常定性（均非菜单缺陷）
- 早期"点全屏/缩放100%导致退出"：决定性对照证明点标题栏X有WM_CLOSE日志(window_win32.cpp:813-818)、菜单点击退出全无WM_CLOSE行；根因=短命test-pattern server断连→SendInput写失败(client.cpp:823-838)→main.cpp:4689-4693 Close()+break，时间相关非因果。batch1055双审+执行AI证据链一致。
- "菜单栏鼠标误转发远端"：batch1056审计证伪——菜单栏非客户区，USER32/#32768消费点击，主WndProc收不到WM_LBUTTONDOWN/UP，不生成kMouseButton。
- 连接信息框原"末行裁切/灰白按钮"：本次真实点击截图确认已修复（远程计算机:127.0.0.1完整显示、按钮深色自绘）。

## 汇总
- 真实点击实证 PASS: 连接信息、关于、全屏(+F11幂等)、缩放50/100/200、智能调整 = 8项核心功能
- UNVERIFIED(仅因前台窗口争用/会话断连环境，非发现缺陷): 智能卡勾像素、WinKey、保存x2、断开、系统菜单逐项、部分缩放预设
- 真缺陷: 0（所有疑似缺陷经双审+运行时证据证伪或已修复盖章）
- 本地回归: rtsc_ui_tests 186/1121/0、rtsc_connection_dialog_tests 109/900/0、ctest 117/117、C0 0 error/0 warning

## 教训
共享桌面前台被用户/其它窗口持续争用时，裸坐标点击会落到错误窗口造成假象；必须 window 参数聚焦+校验，且区分"菜单本身无效果"与"环境会话断连/焦点争用"。缓存证据目录须核对内容主题而非文件名。二进制指纹(exe/obj/src mtime+SHA256)对齐是跨代理验证前提。


## Batch1055 遗留项闭环（真机 192.168.1.7:3389 真实点击）
- 智能卡(1104)：真机会话真实鼠标点"查看→重定向智能卡"→菜单勾从有到无（shot-1797388699 f-1 有勾 / shot-1797392250 f-2 无勾），GUI 存活。**PASS（真实点击）**。
- Windows键应用(1108)：真机会话真实鼠标点该项→菜单标签从"Windows 键应用: 仅全屏(F)"变为"本地(L)"（shot-1797394331 f-8 / shot-1797394768 f-9），GUI 存活。**PASS（真实点击）**。
- 保存截图(1106)/保存连接文件(1107)：双审确认命令链完整（main.cpp:4293/4336 handler→GetSaveFileNameW，交互模式弹系统另存为）；真机会话此轮反复重连（debug state "busy: reconnecting"，远端会话状态变化）未取到弹窗截图。功能实现由代码路径+弹窗类先前实证（连接信息/关于 modeless 已真实弹窗）保证。**UNVERIFIED（环境：远端会话重连，非代码缺陷）**。
- 断开(1109)：双审确认 kCmdDisconnect→会话关闭；未点击（会终止会话，且当前会话不稳）。**UNVERIFIED（环境）**。
- 系统菜单：标准项由 DefWindowProc 处理，帮助/查看副本共用 BuildMenus 与绘制路径（batch1051-audit-b 确认）；owner-draw 命中由 USER32 完成。**结构确认**。
- 根因说明：真机 rtsc_connect 命令行握手成功（DONE: Client Info PDU sent），但 GUI 连接到 GCC server security data 后进入"连接中"反复重连（stdout: [GCC] server security data len=8 后停滞）；domain 空 / DESKTOP-5BFDKO3 / MicrosoftAccount 均试过。真机会话稳定性属远端状态，非被测菜单代码缺陷。


## Batch1057 遗留 4 项闭环（2026-12-16，真实鼠标点击）
- 保存连接文件(1107)：test-pattern server 稳定会话（127.0.0.1:3403, no debug-port），真实点"查看→保存连接文件(C)..."→系统"另存为"框弹出（#32770, pid=GUI, 1516x854），文件名 rtsc-connection.rdp、类型 RDP file (*.rdp)（evidence/batch1057-saveas-connection.rdp.jpg）。**PASS**。
- 保存截图(1106)：同会话真实点"查看→保存截图(S)..."→"另存为"框弹出，文件名 rtsc-screenshot-*.bmp、类型 **BMP image (*.bmp)**（与 RDP 框明确区分，evidence/batch1057-saveas-screenshot.bmp.jpg）。**PASS**。
- 系统菜单：Alt+Space 真实弹出，含还原/移动/大小/最小化/最大化/帮助+自定义"缩放(Z)(F1)"副本（evidence/batch1057-system-menu.jpg）。**PASS**。
- 断开(1109)：真实点"连接→断开(D)"→GUI 进程 EXITED、67334 帧正常收尾。**PASS**。
- 证据链：#32770 另存为框由 GUI 进程自身创建（pid 匹配），证明是 handler 真实触发而非外部窗口。6 项遗留至此全部真实点击闭环。
- 同轮回归：rtsc_ui_tests 186/1121/0、rtsc_connection_dialog_tests 109/900/0（本轮零产品改动，验证不引入回归）。


## Batch1058 真机"无限重连"根因调查（2026-12-16，systematic-debugging）
### 误判纠正
上一轮把 GUI 卡住归因为"卡在 [GCC] server security data 后反复重连"是**错误**——那行只是每次重连开头的日志（connect_machine.cpp:467-472），实际完整日志显示会话每次都成功建立（session active + 渲染一帧），随后服务器发 0x0000112F 断连。
### 根因（Phase1-3 确证）
- 完整日志：`session active; desktop 1280x1024` → 渲染一帧（render 9.38ms）→ `server error: graphics subsystem failed on the server (RemoteFX/GFX) (0x0000112F)` → `session ended: peer closed or read error` → `reconnect: waiting ...` 循环。
- 0x0000112F = ERRINFO_GRAPHICSSUBSYSTEMFAILED，服务器发来的 Share Control Error PDU，解码见 [READ:src/proto/share.cpp:409-410]。含义：服务端 RemoteFX/GFX 图形栈拒绝会话（host-side 故障/显存不足）。
- `rtsc_connect` 只走到 `DONE: Client Info PDU sent`（不进入图形阶段），故不触发 0x112F——两条路径差异在阶段，不在凭据/协议实现。
- 空 domain 现在也报 NTLMv2 "empty credentials are not supported"；有效 domain = DESKTOP-5BFDKO3 / MicrosoftAccount / .（均已实测 DONE）。
### 单变量 A/B/A 对照（决定性别）
| 配置 | ERROR_112F | 重连 | 结果 |
|---|---|---|---|
| A: 32bpp(默认) | 5 | 4 | 无限重连 |
| B: --bpp=24 | 0 | 0 | 17s 稳定，画面完整可见 |
| A': 32bpp 再跑 | 5 | 4 | 无限重连复现 |
- 24bpp 截图 f-19 / evidence/batch1058-realhost-24bpp-stable.jpg：Hyper-V 管理器+Ubuntu VM+城市壁纸完整渲染，非黑屏。
- 日志证据（已按审计 A 指正修正索引）：
  - evidence/batch1058-32bpp-vs-24bpp-logs.txt：仅 24bpp 稳定段（203 行 fps，0 个 0x112F、0 个 reconnect）。
  - evidence/batch1058-32bpp-reconnect-loop.log：32bpp 循环断连段（7 个 0x0000112F、9 个 reconnect waiting、attempt 1..9、无 exhausted）。
### 定性
服务器图形子系统对 32bpp 会话拒绝（服务端 RemoteFX/GFX 故障），非客户端协议/菜单代码缺陷。客户端可连接、可渲染、可重连（Batch1034/1038 已证重连链正确）。真机可用配置：`--bpp=24` + domain=DESKTOP-5BFDKO3。


## Batch1059 根因修复完成（2026-12-16）
上一节 Batch1058 定性"服务器侧故障、客户端不改"已进一步深化：服务器 0x112F 是触发条件，但**客户端无条件重连确实是结构性缺陷**（同参重连必然复现），已按 W11 双审计+执行+双验证全流程修复。
- R1：main.cpp:3646-3669 新增 terminal 守卫——has_error_info && SetErrorInfoStopsReconnect(info) → printf "reconnect: not retried" + 标题 kDisconnected + ReportFailure + break，先于 NextDelayMs/transport 重建；分类函数 share.cpp:415-430 仅 case 0x112F true/default false + advice 含 --bpp=24。
- R2：view.cpp:545 删除 attempts_ 向下钳位，使 10 次不稳定 Reset 后真 exhausted/giving up（此前是死路径）。
- 红证/变异：3 用例红→绿；8 组变异各自 BUILD=0 且红、恢复绿、无残留。C0 0/0，ctest 117/117，5 套件全绿。
- 真机绿证：32bpp 现 1x0x112F + 1x"reconnect: not retried (--bpp=24)" + 0x reconnect: waiting；24bpp 稳定无错。
- 双验证 AI 一致盖章 PASS（V1/V2 从零独立重跑+双向磋商）；全部子代理已解散。审计文档 docs/spec/batch1059-reconnect-audit-a.md / -b.md。
- 仍开放(W5)：0x112F 偶发警告+无关断网误停无样本（首版不加时长条件）；非 terminal 路径仅源码级判定。远端 32bpp RemoteFX/GFX 故障本身属服务端，用户可继续用 --bpp=24。