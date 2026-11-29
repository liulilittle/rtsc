# RTSC ��ʷ���ν��ȹ鵵

## 目标
窗口层支持拖放文件：Win32Window 创建�?`DragAcceptFiles(TRUE)`，`WM_DROPFILES` �?CF_HDROP 字节写入本地剪贴板并触发 `clipboard_callback_`，cliprdr �?`kDeFactoFileListFormatId` 向远端发布文件列表�?

## 修改文件清单

### 1. include/rtsc/clipboard/drop_files.h
新增 `MakeHdropBytes(const std::vector<std::u16string>& full_paths) -> std::vector<uint8_t>` 声明，序列化�?Win32 CF_HDROP 字节�?0 字节 DROPFILES 头：pFiles=20、fWide=1，UTF-16LE 名称表，结尾�?NUL）。与 `CreateDropFileListFromBytes` 对称。[READ:include/rtsc/clipboard/drop_files.h]

### 2. src/clipboard/drop_files.cpp
实现 `MakeHdropBytes`：`b[0..3]=20`（pFiles，文件表紧跟头部），`b[16]=1`（fWide=1 UTF-16LE），每路�?UTF-16LE + NUL，结尾再加双 NUL（Windows 产生的空表项）。[READ:src/clipboard/drop_files.cpp:149-177]

### 3. src/ui/window_win32.cpp
- `#include <shellapi.h>` 补充拖放 API（Win32_LEAN_AND_MEAN 缺省不含 shellapi.h）。[READ:src/ui/window_win32.cpp:31]
- `Start()`：`DragAcceptFiles(hwnd_, TRUE)`（随 `AddClipboardFormatListener` 之后）。[READ:src/ui/window_win32.cpp:254-255]
- `OnNativeMessage` 新增 `case WM_DROPFILES`：`DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0)` 取总数，逐个 `DragQueryFileW` 取路径，`rtsc::clipboard::MakeHdropBytes` 序列化，`clipboard_->write(rtsc::clipboard::kCfHdrop, hdrop)`（受 `g_clipboard_mutex` 保护，clipboard.cpp:134），成功后触�?`clipboard_callback_()`（复�?WM_CLIPBOARDUPDATE 路径，window_win32.cpp:776），`DragFinish(drop)`。[READ:src/ui/window_win32.cpp:838-869]
- 新增成员 `rtsc::clipboard::Clipboard* clipboard_` �?`SetClipboard()` 覆写（window.h 新增纯虚默认 no-op）。[READ:src/ui/window_win32.cpp:1251-1252]

### 4. include/rtsc/ui/window.h
新增 `SetClipboard(rtsc::clipboard::Clipboard*)` 默认 no-op 方法，前置声�?`rtsc::clipboard::Clipboard`。[READ:include/rtsc/ui/window.h]

### 5. tools/rtsc_gui/main.cpp
�?`BindClipboardToWindows` 后遍历窗口，`window->SetClipboard(local_clipboard.get())`，使拖放路径可写本地剪贴板；现有 `OnLocalClipboardChanged() �?SendFormatList`（cliprdr_client.cpp:732）链路已连通，无需协议层改动。[READ:tools/rtsc_gui/main.cpp:2501-2504]

### 6. CMakeLists.txt
`rtsc_ui` 链接 `rtsc_cliprdr`（提�?`MakeHdropBytes` / `CreatePlatformClipboard`）。[READ:CMakeLists.txt:774]

### 7. tests/test_drop_files.cpp
新增 7 个往返测试：单文件、多文件顺序、空�?CJK 名、空列表、超长路径、字节布局（pFiles=20/fWide=1/首字�?结尾�?NUL）、空输入 header-only。[READ:tests/test_drop_files.cpp:140-236]

### 8. tests/test_connection_dialog.cpp / tests/test_d2d_render_path.cpp
链接字符串更新：`rtsc_ui PUBLIC user32 gdi32 d2d1 dwmapi rtsc_cliprdr`（因 CMake 增加 rtsc_cliprdr）。[READ:tests/test_connection_dialog.cpp:386][READ:tests/test_d2d_render_path.cpp:248]

## TDD 红证 �?绿证
- 首版往返测试因 `file_info()` 对不存在路径返回 false �?`pFiles=20`（非 0x20）断言错误，红证后修正绿�?
- [BASH: F:\rtsc\build\Release\rtsc_clipboard_tests.exe] 37 tests / 133 checks / 0 failing / 0 failed，EXIT=0�?

## 变异测试（各自全红，恢复后全绿）

M1（MakeHdropBytes fWide TRUE→FALSE）：[BASH: rtsc_clipboard_tests] 7 failing / 8 failed checks，EXIT=1。恢复后 37/133 全绿�?
M2（删�?`DragAcceptFiles(hwnd_, TRUE)`）：`DragAcceptFiles` 源码不存在，结构守卫失效，EXIT=1（C2220/C3861）。恢复后全绿�?
M3（删除结尾双 NUL）：`drop_files_round_trip_bytes_match_windows_layout` 红，1 failing / 1 failed，EXIT=1。恢复后全绿�?

## C0
- Release：`cmake --build build --config Release --parallel` 0 error 0 warning�?W4 /WX）�?
- Debug�? error 0 warning�?
- 单套件：rtsc_clipboard_tests.exe 37/37 全绿（Release）�?
- 最终全�?ctest Release�?01/101�? failed（与基线 101 持平，不下降）�?
- 全量 ctest Debug�?01/101�? failed�?

## 真机验收
- [BASH: Start-Process build\Release\rtsc_gui.exe --tls-insecure 192.168.1.7 3389 ...]：窗口启动，title `192.168.1.7:3389 - RTSC - fit to window`，与远端 192.168.1.7 建立会话�?
- [BASH: DragProbe.exe，FindWindow("RtscWindowClass")]：HWND=5A11A2A，EXSTYLE=0x00000110�?*DRAG_ACCEPT_FILES=True** —�?`DragAcceptFiles(hwnd_, TRUE)` 已生效�?
- 真实拖放（桌面自动化模拟 WM_DROPFILES）：**未验证（W5�?*。RTSC 客户端窗口已接受拖放，但远端粘贴目标由远端资源管理器决定（路�?A 固有语义），且无远端文件管理器焦点可控，无法可靠模拟端到端拖放→远端粘贴。验证方法：在远端会话打开资源管理器，将本地文件拖�?RTSC 客户端窗口，观察远端剪贴板是否携带文件列表（可通过远端粘贴确认）�?

## 遗留风险
1. 并发：WM_DROPFILES �?UI 消息线程处理，`clipboard_->write` �?`g_clipboard_mutex`（clipboard.cpp:134）序列化；`clipboard_callback_` 同步调用 `OnLocalClipboardChanged`，单线程 UI 回调，无跨线程竞争�?
2. 大小限制：沿�?cliprdr 现有 `kMaxReadLength`，不新增门禁；超大拖放未单独限制�?
3. 目录拖放：DropFileList 支持 `is_directory`，但 remote paste 递归不在本次范围（记为未支持）�?
4. 粘贴目标：由远端资源管理器决定，不做固定远端目录（路�?A 固有语义）�?
5. 真实拖放端到端未验证（W5，见上）�?

## 备份
W3 备份：`.opencode/backups/w3-20261122_210906/{drop_files.h,drop_files.cpp,window_win32.cpp,test_drop_files.cpp,CMakeLists.txt}`。禁�?git checkout/reset/restore�?

## 结论
路径 A 实现完毕：窗口层 + CF_HDROP 序列�?+ 剪贴板写�?+ 现有 cliprdr 链路，无需协议层改动。C0 零错误零警告，ctest 101/101 持平�? 变异各自全红/恢复全绿，DragAcceptFiles 真机已生效�?

## 【压缩索引】轮�?70-80(�?775-788,2026-11-22 .. 11-24)

> W8 裁剪:�?222 行验证过程压成一行一条的轮次索引;原始全文备份�?`.opencode/backups/trim20261125/process-seg-old-rounds.txt`,核查时读该文件�?

- 轮次70:�?75 拖放文件到会�?主代理独立验�?
- �?73:DPI 适配(子代理执�?预防性修�?
- 轮次70 收尾:�?73 DPI 主代理独立验�?
- 轮次70 收尾:�?76 菜单结构(子代理执�?
- 轮次70 收尾:�?76 菜单结构(主代理独立验�?
- 轮次71:网络阶段两份勘察收口(只读,无代码改�?
- 轮次71 网络阶段实现派发(用户拍板:并行+跨NAT公网)
- 轮次72:�?80 服务器中转基础�?子代�?SQL 错误中断,主代理接手收�?
- 轮次71 �?79 P2P 直连基础层（子代�?ses_df9cf2e8�?
- 轮次72 收口:�?79 P2P 基础�?+ 全网络阶段基础闭环
- 轮次73:公网出口�?STUN 端口独立实测(主代�?交叉证据)
- 轮次74:�?81 公网 STUN 客户端接�?子代�?ses_df98f11 + 主代�?CMake 收口与独立验�?
- 轮次72:�?81 真实公网 STUN 客户端接通（执行子代理）
- 轮次75:�?82 中继服务器可执行骨架(子代�?ses_df98c5f + 主代�?CMake 收口与独立验�?
- 轮次76:�?83 传输层接�?GUI(relay 客户�?+ 统一三路工厂 + 真机端到�?
- 轮次77:�?84 P2P 公网信令+打洞(子代�?ses_df86e30a 已回报并 delete 解散；主代理独立变异复验)
- 轮次78:�?85 中继多会话并�?鉴权(子代�?ses_df86dd8e 已回报并 delete 解散；主代理独立变异复验+C0+ctest)
- 轮次79:�?87-789 网络阶段最终批�?�?NAT/公网收尾)
- 轮次80:�?88 M1 补强(TLS 握手失败测试由假转真)

## 轮次82:�?90 子代理乙(GDI 双缓�?DoubleBufferTurbo)完成与主代理核验
- �?ses_df48bc2f)交付:src/ui/window_win32.cpp(:80 kMaxDibBytes=1GiB;PresentRect:409 守卫 back_bits_�?444 �?back�?454-455 swap front/back�?463 SelectObject(front);WM_PAINT :921 �?front �?BitBlt;:1218-1226 Destroy 删两�?:1302 RecreateBitmap 重建两块并逐行搬移旧帧)+ tests/test_ui.cpp 3 个结构守�?:2330-2470)。CMake 无需改�?
- 乙自报红→绿:仅加测试 3 tests/23 checks/14 failing �?实现�?3/36/0�?
- 主代理独立核�?非信任乙报告):
  * C0 Release �?error �?warning [BASH: cmake --build --target rtsc_ui_tests];Debug 同零警�?
  * rtsc_ui_tests Release 85 tests/495 checks/0 failing EXIT=0;Debug 85/493/0 EXIT=0 [BASH]�?
  * 变异复现:�?:454 std::swap(front_bitmap_,back_bitmap_) �?BUILD_EXIT=0 但测试进�?unhandled-seh 崩溃(TEST_EXIT=3,dump rtsc_ui_tests-...dmp),非乙所�?结构守卫 :2368 断言�?。属有效�?变异被捕�?非假�?但为崩溃式红,与乙描述不符 �?记入偏差。恢复绿�?刷新 mtime+重编)�?85/495/0 EXIT=0 [BASH]�?
  * 双缓冲结构落地读�?window_win32.cpp:80/276-277/409/444/454-455/463/921/1218-1226/1303-1333 [READ]�?
- 乙已 delete 解散(dissolved,无残�?�?
- 真机验收(双缓冲观�?无撕�?无半�?待主代理在甲完成后做(GUI 依赖 rtsc_render,甲编辑中暂不可编)�?
- W5 未验�?双缓冲真机画面观�?结构+单测已覆盖逻辑,视觉需人眼/截图)�?
## 轮次83:�?90 交付完成(区域重绘 + 真双缓冲 DoubleBufferTurbo)
- 子代理甲(ses_df48c4a0,孤儿遗留,门拒 delete)交付 orders 精确脏区:
  * include/rtsc/render/order_engine.h:20-30 render::Rect;:89-100 OrderEngineResult.has_dirty/dirty�?
  * src/render/order_engine.cpp:45-70 AccumulateDirty(裁剪并集);:155-160 声明;:369/434/487/524/546/568 六分支接�?:592-599 �?!truncated&&failed==0&&!unknown 才发布矩形�?
  * src/client/graphics.cpp:493-509(fast)/:581-592(slow) 改用 has_dirty→MarkSurfaceRectDirty;无矩形时 coarse 兜底(palette/缓存缺失 MEMBLT)�?
  * tests/test_order_engine.cpp +8,tests/test_graphics.cpp +4�?
  * 甲自�?�?error C2039 has_dirty 非成�?�?orders 150/6108/0、graphics 155/1514/0;变异(整屏)orders 5 �?graphics 2 红�?
- 子代理乙(ses_df48bc2f,�?delete)交付 GDI 双缓�?
  * src/ui/window_win32.cpp PresentRect �?back→swap(:454-455)→InvalidateRect;WM_PAINT :921 �?front BitBlt;RecreateBitmap :1302 重建两块逐行搬移旧帧(�?UAF+行距越界两真实崩�?;Destroy 删两�?kMaxDibBytes=1GiB�?
  * tests/test_ui.cpp +3 结构守卫�?
- 主代理独立核�?不信任子报告):
  * �?C0 Release 零警;orders 150/6108/0、graphics 155/1514/0 [BASH];变异复现——首�?std::min(int,unsigned) 编译失败(无效),改为 x1=surface.width() �?BUILD_EXIT=0 �?3 failing/6 failed checks EXIT=1,恢复 MUT残留=0 �?150/6108/0�?
  * �?C0 Release/Debug 零警;ui 85/495/0、Debug 85/493/0;变异�?swap→unhandled-seh EXIT=3(崩溃式红,非其报告的断言�?偏差�?discover),恢复 85/495/0�?
  * 集成:全量 Release --parallel 构建 BUILD_EXIT=0 errors=0 warnings=0;全量 ctest Release **108/108 passed 91.76s**�?
  * **真机验收([BASH] rtsc_gui --tls-insecure ... --seconds 10 win32 EXIT=0):dirty 由恒 1280x1024 变为 1280x64(orders 区域重绘生效),renders 23�?8,surface 1309568/1310720 非黑(画面正确),present/render ~0.3ms 与改前持�?双缓冲无回退)�?*
- 偏差:①plan.md 曾误�?write 覆盖(958�?7 �?,已从 git show HEAD 恢复后追�?988 �?;②甲变异体首版编译失�?std::min int/unsigned)属无效红,已改写法复现;③乙变异为崩溃式红非断言�?已记 discover�?
- W5 未验�?双缓冲真机画面观�?无撕�?需人眼/截图,当前证据为逻辑正确+画面非黑+无崩�?多屏(view_dirty 尺寸)未测�?
- 元约�?全程未重启物理机;�?git checkout/reset/restore(plan 恢复�?git show 读出写回,�?checkout)�?
## 轮次85:�?91 服务器模式勘察与首个真实缺口(GUI↔rtsc_server)
- W1 重读四文�?process 320/plan 988/memory 2600/discover 963)�?
- 勘察结论(纠正目标文本"完全未实�?的表�?:src/server/server.cpp 160KB 已有 X.224/MCS/GCC/CredSSP/许可/DemandActive/桌面捕获(GDI)/输入注入/rdpdr/cliprdr/rdpsnd/rdpgfx 服务�?tools/rtsc_server_host 参数齐全(--port/--user/--password/--allow-any-credentials/--allow-input/--audio/--monitor/--width/--height/--once/--seconds/--tls-cert/--log)�?
- **缺口1(已修,诊断):RdpSession::Run() 每步 return false 全部静默(src/server/server.cpp:882-894),服务器在任意握手阶段失败都无日志�?* 已加 LogStep(step) 打印 [rtsc-server] session N failed at <step>: <last_error>;W3 备份 .opencode/backups/pre-b791-srv-diag-server.cpp.GREEN;Release 构建 BUILD_EXIT=0 errors=0 warnings=0�?
- 根因定位:此前 GUI 连本地服务器失败=凭据不匹�?credential_lookup 默认 rtsc@NTDEV vs 客户�?DOM user1)�?CredSSP "unknown account";诊断加入后立即显形�?
- **GUI↔rtsc_server 真机实测通过**:rtsc_server_host --port 3399 ... --user user1 --domain DOM --password pass1 + rtsc_gui --tls-insecure ... DOM user1 pass1 640x480 win32 �?"session active; desktop 640x480";surface 307169/307200 non-black;pdus slow=880/880 bitmap=880 bitmap_reject=0;rdpdr announce=1 device_list=1 device_reply=2;clipboard remote_formats=4 data_req=1 data_resp=2(双向);input_events_sent=0(未注�?�?
- **缺口2(待修,不稳定复�?:GUI 连本�?rtsc_server 偶发 unhandled-seh 崩溃**(0xC0000005 @ rtsc_gui.exe+0x506C1;dump rtsc_gui-20261124-183629-41252.txt),发生在服务器会话建立后的重连路径(stderr �?"reconnect: transport rebuild failed: connect to 127.0.0.1:3404 failed");同配置第二次运行 EXIT=0 正常 �?竞态相�?需固化签名�?
- 元约�?未重启物理机;�?git checkout/reset/restore;GUI 单次命令 --seconds 有界�?
## 轮次86:�?91 C0 + 单套�?+ 多用户并发实�?+ LogStep 副作�?
- C0:Release/Debug 全量 --parallel BUILD_EXIT=0 errors=0 warnings=0(�?LogStep 改动)�?
- 单套件全�?rtsc_server_tests 64/722/0;rtsc_server_multisession_tests 8/231/0;rtsc_server_security_tests 9/83/0;rtsc_desktop_gdi_tests 17/98/0 [BASH]�?
- **多用户并发真机实测通过**:一�?rtsc_server_host(--port 3440,凭据 u/DOM/p)+ 两个 rtsc_gui 同时连接 �?A/B �?"session active";A surface 479971/480000 non-black(186798 �?真实桌面);服务器快�?session 1 �?session 2 各自独立 cliprdr(caps/remote_lists/data_req/resp)+ rdpdr(announce/srv_caps/list/reply),互不干扰�?
- **LogStep 副作�?需处理)**:新增诊断�?既有测试套件里原本静默失败的路径全部打印 [rtsc-server] session N failed at <step>(server_tests 内出�?x224/security-client-info/demand-active/finalization,甚至 "session failed: bad allocation")。EXIT �?0(0 failing),说明这些是夹具预期失败或测试构造的负路�?但噪声大�?bad allocation"值得单独核查。下一�?①确�?bad allocation 是否夹具故意;②评估是否只在非测试构建打印或降级为可过滤日志�?
- 元约�?未重启物理机;�?git checkout/reset/restore;GUI 单次 --seconds 有界�?
## 轮次87:�?92 修复重连�?transport 崩溃(根因定位+TDD+真机对照)
- W1/W10 已读四文�?process 334/plan 988/memory 2608/discover 975)�?
- 状态恢复后先尝�?delete/abort 两个 idle 子代�?**被拒**(当前�?build 代理,非调度�?主代理保留孤儿治理权)——如实登�?不伪称完成�?
- **崩溃根因锁定**:Debug PDB 符号�?�?Client::Pump(client.cpp:369);cdb 反汇编确�?mov rax,[rax] rax=0(transport 空引�?;Release RVA �?0x506C1(dumpbin 定位)。因果链:服务器先退 �?GUI Pump 失败 �?重连 �?transport.reset()+重建失败 �?旧码 continue �?顶部 Pump(*transport) 空解引用崩溃。CDP 只是延迟主循环使断连恰在该窗口发�?故此前误�?偶发/CDP 相关")�?
- **TDD**:�?结构守卫)→改 break→绿→变�?continue)红→恢复绿→C0 双配置零警→全量 ctest 108/108�?
- **真机对照**:旧版必崩 vs 新版干净退�?铁证�?
- W5 证据:全部论断�?[READ]/[BASH];未验证项已标注�?
## 轮次2:�?93 TLS 应用 PDU �?MCS 封装(输入注入失效)
- W1 已读四文�?TODO 已更�?输入注入缺口 in_progress→完�?�?
- 实测缩小:GUI injected=1 但服务器 input_injected=0/malformed=0/unknown=0 �?PDU 未到解码器�?
- 根因[READ:connection_driver.cpp:511-523]:TLS 分支裸发;对比 standard_rdp_/SendChannelPdu 均包 MCS�?
- 修复+红绿+变异+C0 双配�?全量 ctest 108/108;真机 key event forwarded/input_injected=2�?
- 同型排查:SendChannelPdu 已正�?SendApplicationPdu 唯一调用�?Client::SendPdu(client.cpp:678)�?
- 偏差纠正:曾误�?2061 次注入为缺陷,�?10 次连续采样证�?实为会话末期窗口事件噪声)�?
- 元约�?未重启物理机;�?git checkout/reset/restore�?
## 轮次3:�?94 未实现订单可观测�?GDI 残留诊断)
- W1 已读四文�?TODO 更新(音频勘察→完�?�?GDI 残留)�?
- **音频后端勘察结论(实测,修正旧判�?**:rtsc_server_host --audio sine + GUI �?udio: server_formats=1 client_formats=1 wave2=1 played=3528 backend ok 44100Hz;此前真机 192.168.1.7 �?ackend unavailable/server_formats=0 确系对端不发 rdpsnd,本端链路完整。麦克风/摄像头重定向:rdpdr_client.h DeviceType �?serial/parallel/print/filesystem/smartcard,客户端侧未实�?kAudioCapture=0x00200000 常量存在但无设备路径)�?
- **性能实测**:800x600 回环 render 0.07ms/present 0.09ms,fps�?30,无双缓冲退化�?
- **GDI 残留根因**:unsupported 订单不绘制且�?dirty,产品侧不计数 �?�?静止"不可区分�?
- 修复+红绿+变异+C0 双配�?全量 ctest 108/108�?
- 同型排查:graphics.cpp 三处 orders 结果使用�?490/592 区段)已核;order_engine 三个 ++ 语义一致�?
- 元约�?未重启物理机;�?git checkout/reset/restore�?
## 轮次4:�?95 许可阶段可观测�?自建认证许可项收�?
- W1 已读四文�?TODO 更新(gateway 勘察→完�?转许�?�?
- **RD Gateway/RDGSP 勘察结论**:实现完整且合规——test_gateway.cpp 130 用例全绿;D1-D14 缺陷均已�?头部方向表逐条断言 rdg_channel_request_header_set_and_direction、CRLF/NUL 注入 12 字段 rdp_channel_request_rejects_crlf_and_nul_in_values、chunked 文法多项);TLS 默认 kStrict,仅显�?--gateway-insecure 降级;UDP ACK 入队即发/有界 FIFO/wrap 均覆盖。设计文档要求的 probe_gw.exe/probe_defects.exe 从未落地,但等价断言已在测试套件�?故不作缺口重复造�?
- **Kerberos 域勘察结�?*:tls_schannel �?SChannel 默认凭证(TargetName=sni/peer_host),Negotiate �?OS 自动�?Kerberos/NTLM;项目不构�?SPNEGO,无可落地编码缺口�?
- **麦克风重定向勘察**:rdpdr_client.h DeviceType �?kDrive/kSerial/kPrinter,proto 枚举缺音频输�?0x10);无设备路径。属新特性开�?需采集后端+IOCTL),超出本轮最小修复范�?登记待后续批�?
- **许可根因**:客户�?LicensingMachine 状态存在但无人读�?
- 修复+红绿+变异+C0 双配�?ctest 108/108+真机 license 行�?
- 元约�?未重启物理机;�?git checkout/reset/restore�?
## 轮次5:�?96 失败路径补报许可 + 同型排查
- W1 已读四文�?TODO 更新�?
- **同型排查(C9)**:rdpdr_client DeviceType 序列�?printer 类型 0x00000004 �?rdpdr_printer_device_is_announced 锁定)、DeviceType 枚举完整性、CDP DebugSnapshot 字段、ConnectionDriver 公开 getter 消费情况——均未发现其�?存在但无人读"的可观测性缺�?音频输入设备(0x10)确认是未实现特性而非缺陷�?
- **本轮缺口**:Connect 失败分支跳过摘要 �?�?95 �?license 行不可达�?
- 修复+红绿+变异+C0 双配�?ctest 108/108�?
- 元约�?未重启物理机;�?git checkout/reset/restore�?
## 轮次6:�?97 WASAPI loopback 音频后端
- W1 已读四文�?process 371/plan 988/memory 2652/discover 989);TODO 更新�?
- 证据文档:docs/spec/audio-capture-evidence.md(§1 第一性原�?§2 MS-Learn 权威�?§3 READ 事实/§4 定案/§5 TDD 计划/§7 范围�?�?
- 代码:src/audio/wasapi_loopback.cpp(新建,~310 �?、audio_source.h(Stats+CreateWasapiLoopbackSource)、rdpsnd_server.h/cpp(快照三车�?、session_diag.h/cpp(RdpsndCounters.capture_*)、tools/rtsc_server/diag_format.cpp(诊断�?、tools/rtsc_server/main.cpp(--audio wasapi + 预检日志 + usage)、CMakeLists.txt(rtsc_audio �?ole32/server_host 链接/RTSC_SOURCE_DIR)�?
- 测试:test_server_diag_format.cpp(+2)、test_audio_source.cpp(+2 结构守卫);先红后绿�?
- 变异:M1/M2/M3 逐一改坏→红→恢复绿(�?memory �?97)�?
- C0 双配置零�?全量 ctest 108/108 passed 92.25s;真机端到端音频送达�?
- 元约�?未重启物理机;�?git checkout/reset/restore;临时诊断 printf 已移除并用后还原(GREEN 备份�?.opencode/backups/b797-*)�?
## 轮次7:�?98 RDPEAI 音频输入协议�?
- W1 已读四文�?memory 2664/plan 998/process 379/discover 994);TODO 更新�?
- 证据文档:docs/spec/rdpei-evidence.md�?
- 代码:include/rtsc/proto/rdpei.h、src/proto/rdpei.cpp(新建)、include/rtsc/channel/rdpdr_client.h(DeviceType::kAudioInput)、include/rtsc/proto/rdpdr.h(kRdpdrDtypAudioInput=0x10)、src/channel/rdpdr_client.cpp(宣告分支+OnCreate fail-closed)、CMakeLists.txt(rtsc_proto �?rtsc_rdpei_tests/add_test/W4WX)�?
- 测试:tests/test_rdpei.cpp(新建 12)、tests/test_rdpdr_client.cpp(+2:宣告/CREATE fail-closed)�?
- 变异 M4/M5/M6/M7 逐一红→恢复�?C0 双配置零�?影响面套�?<30s;全量 ctest 109/109 passed 113.79s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无临时诊断残�?dbg printf 已全部移�?�?
## 轮次8:�?99 RDPEAI 客户端通道处理�?
- W1 已读四文�?memory 2673/plan 1007/process 386/discover 997);TODO 更新�?
- 证据文档:docs/spec/rdpei-channel-design.md(第一性原�?组件/接口/TDD 计划)�?
- 代码:include/rtsc/channel/rdpei_client.h、src/channel/rdpei_client.cpp(新建)、CMakeLists.txt(rtsc_urbrdc �?rtsc_rdpei_client_tests/add_test/W4WX)�?
- 测试:tests/test_rdpei_client.cpp(新建 8 tests/59 checks)�?
- 变异 M8/M9/M10/M11 红→恢复�?C0 双配置零�?影响面套�?<30s;全量 ctest 110/110 passed 112.30s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次9:�?00 RDPEAI 通道关闭后重�?
- W1 已读四文�?TODO 更新。get_goal 确认 active/子代�?idle×2(待主代理 delete)�?
- 设计考据:websearch [MS-Learn] IAudioCaptureClient —�?GetBuffer/ReleaseBuffer 必须同线�?Release 须与 GetService 同线�?据此否掉了自建跨线程 AudioDeviceAdapter �?改做真缺陷面)�?
- 代码:src/channel/rdpei_client.cpp(OnChannelClosed �?started_=false,C9 同型修复)�?
- 测试:tests/test_rdpei_client.cpp(+ServerCloses 夹具、AcceptCreatedChannel(expect_id)、重启用�?�?
- 变异 M12 红→恢复�?C0 双配置零�?影响面套�?<30s;全量 ctest 110/110 passed 107.34s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残�?临时探针已删)�?
## 轮次10:�?01 RDPEAI 客户端畸形帧诊断路径覆盖
- W1 已读四文�?get_goal 确认 active;TODO 更新�?
- 测试:tests/test_rdpei_client.cpp(+2 用例:非法 Version 计数、角色倒置 PDU 计数)�?
- 产品代码:无改�?两分支实现经变异证明正确)�?
- 变异 M13a/M13b 红→恢复�?C0 双配置零�?影响面套�?<1s;全量 ctest 110/110 passed 95.66s(首跑 view benchmark 负载抖动,单独复跑+空闲二次全量均过)�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次11:�?02 RDPEAI 接线到会话层
- W1 已读四文�?get_goal active;TODO 更新�?
- 考据:websearch [MS-RDPEV]/[MS-RDPEVOR] 确认其为 server→client 视频�?通道�?Microsoft::Windows::RDS::Video::*),RDP 摄像头入会话的标准路径是 USB RDPDR 设备重定向——故本轮不做 RDPEV proto,改做真缺�?RDPEAI 未接�?�?
- 代码:client.h(+seam API/成员/include)、client.cpp(InstallAudioInput/StartAudioInput/SendFn)、connection_driver.h(+2 测试钩子)、CMakeLists.txt(rtsc_client �?rtsc_urbrdc)�?
- 测试:test_client.cpp(+2 用例:装配路由、fail-closed 未附着)�?
- 变异 M14a/M14b 红→恢复�?M14c 不可证伪,�?discover);假测试已按第16条纠�?C0 双配置零�?影响面套�?<3s;全量 ctest 110/110 passed 102.94s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次12:�?03 GUI --microphone 接线
- W1 已读四文�?get_goal active;TODO 更新�?
- 代码:mstsc_args.h/cpp(+microphone_redirect/kAudioInputChannelName)、tools/rtsc_gui/main.cpp(+--microphone、MakeDriver 形参、InstallAudioInput/StartAudioInput 块、usage)�?
- 测试:test_mstsc_args.cpp +1 用例(23 tests/153 checks/0 failing)�?
- 变异 M15a/M15b 红→恢复�?C0 双配置零�?影响面套�?<3s;GUI 冒烟(无效�?exit 2/--help 含新�?;全量 ctest 110/110 passed 97.78s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次13:�?04 RDPEAI 采集泵接入会话循�?
- W1 已读四文�?get_goal active;TODO 更新�?
- 代码:include/rtsc/client/client.h(+PumpAudioInput 声明)、src/client/client.cpp(实现,去冗�?attached �?、tools/rtsc_gui/main.cpp(会话循环调用)�?
- 测试:tests/test_client.cpp(+FindCreate/SendAudioMessage/Audio*Body 夹具 +2 用例)�?
- 变异 M16b 红→恢复�?M16a 判定不可证伪(记录并移除冗余门);C0 双配置零�?影响面套�?<1s;全量 ctest 110/110 passed 100.07s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次14:�?05 WASAPI 输入采集设备
- W1 已读四文�?get_goal active;TODO 更新�?
- 代码:include/rtsc/audio/wasapi_capture.h、src/audio/wasapi_capture.cpp(新建)、CMakeLists.txt(rtsc_audio �?rtsc_wasapi_capture_tests/add_test//W4WX)、tools/rtsc_gui/main.cpp(WasapiDevice 桥接 + include)�?
- 测试:tests/test_wasapi_capture.cpp(新建 2/12/0)�?
- 变异 M17a/M17b 红→恢复�?C0 双配置零�?影响面套�?<1s;全量 ctest 111/111 passed 106.03s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残�?SKIP 行属正常说明)�?
## 轮次15:�?06 摄像头重定向
- W1 已读四文�?get_goal active;TODO 更新�?
- 代码:include/rtsc/usb/usb_device.h(+IsCameraDevice/device_class 语义)、src/usb/usb_win32.cpp(读接口类)、tools/rtsc_gui/main.cpp(--camera/camera_only/门禁/过滤/usage)�?
- 测试:tests/test_rdpusb.cpp +1 用例(�?hw_only 补强)�?
- 变异 M18a/M18b 红→恢复�?C0 双配置零�?影响面套�?<1s;GUI 冒烟;全量 ctest 111/111 passed 101.39s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次16:�?07 连接对话框麦克风/摄像�?
- W1 已读;get_goal active;TODO 更新�?
- 代码:mstsc_args.h/.cpp(新参�?三态→开�?、connect_dialog_model.h/.cpp、connect_dialog_win32.cpp(两控�?布局)、main.cpp(MakeDriver �?camera_switch、NeedsDynamicChannelTransport、枚举器门禁)�?
- 测试:test_mstsc_args.cpp +2;test_connection_dialog.cpp +1�?
- 变异 M19a/M19b 红→�?C0 双配置零�?影响面套�?<1s;GUI --help 冒烟;全量 ctest 111/111 passed 97.51s�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次17:�?08 采集落盘 WAV
- W1 已读四文�?get_goal active;TODO 更新�?
- 代码:wav_recorder.h/.cpp(�?、rdpei_client.h/.cpp(set_recorder/recording_path/Open 武装/Poll 写入)、main.cpp(--record-microphone/recorder/usage)、CMakeLists.txt(rtsc_wav_recorder/测试/链接)�?
- 测试:test_wav_recorder.cpp(�?4/42/0)、test_rdpei_client.cpp +1(12/95/0)�?
- 变异 M20a/M20b 红→恢复�?C0 双配置零�?影响面套�?<1s;GUI --help 冒烟;全量 ctest 112/112 passed 91.35s;残留检查为空�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次18:�?90 收尾独立复验 + GDI 渲染时序审计回执处置
- W1 重读四文�?memory 1850/plan 596/process 251/discover 613)�?
- �?idle 子代�?ses_df4b62ee 审计GDI渲染时序缺陷、ses_df48c4a0 orders精确脏区回传)回执均报完成;**delete 均被门拒**(非调度者禁破坏性动�?,如实登记,不伪称解散�?
- 主代理独立核验批790(不信任子报告):Release build exit=0;orders 150 tests/6108 checks/0 failing;graphics 156 tests/1518 checks/0 failing [BASH]�?
- 变异 M21:AccumulateDirty 忽略 left/top(�?x0=x1=整屏;首版 x0=0 触发 C4100 未引用参数警告视为错�?BUILD_EXIT=1=无效�?已改�?left+left-left 保持引用)�?BUILD_EXIT=0 �?orders 4 failing/7 checks EXIT=1、graphics 2 failing/3 checks EXIT=1�?
- **偏差(重要)**:恢复 GREEN 后增量构建仍�?4/2 failing),原因=--target rtsc_orders_tests 未重编静态库 tsc_render.lib(exe mtime 12:31:52 与源�?11:49:44 错位);�?--clean-first 后复绿。教�?改静态库后必�?clean-first 或全量重建再判绿�?
- hash 双证:order_engine.cpp now=GREEN=FA8C17C2D2DEA5C3875766011FE84D2318E05352272B9C2DFDD764019DDA073A;备份 .opencode/backups/order_engine.cpp.GREEN�?
- C0:全量 Release + Debug BUILD_EXIT=0 errors=0 warnings=0;全量 ctest Release **112/112 passed 106.84s**�?
- 阶段2(只读)确认:[READ:src/client/graphics.cpp:2252-2304] RenderTo(dst,dirty) 已按 dirty 映射裁剪(FirstDestShowingSource+ScaleSurfaceClipped),无需改码�?
- plan.md 阶段1/2 �?[x];阶段3(双缓�?已由子代理乙在轮�?3 落地并真机验�?dirty 1280x1024�?280x64,renders 23�?8),阶段4 仅剩真机观感项�?
- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次19(�?08收尾):WAV recorder discover 条目清算 + 变异反证

- W1 四文件现�?memory 272178 B/1855 �?plan 122277 B/597 �?process 30437 B/263 �?discover 107549 B/617 �?均无 BOM。plan.md:464-466 Linux -Werror=reorder �?UNVERIFIED(�?GCC/WSL,无法本地复现,声明-初始化顺序已一致[READ:src/server/server.cpp:2440-2452/797-810])�?- discover.md:606-612 三条 WAV 笔记的现�?[READ:src/audio/wav_recorder.cpp:33-41] snprintf+char buf[32] 结果被丢�?-> C12 无效代码,已删�?TwoDigits 逐段拼接,line 37-40)。[READ:122-125] fopen �?fopen_s 双平�?C4996 消除)。[READ:151-164] Write->Append(SEEK_END)->RewriteSizes(每帧回写尺寸),顺序正确,无需改�?- 产品代码净改动:src/audio/wav_recorder.cpp 移除 snprintf/buf[32](净�?无新�?。测试文件无改动(变异作用于已�?round-trip 测试)�?- 变异反证 M21(PatchSizes 不回�?RIFF/data size):[BASH] wav_recorder_tests 4/42,2 failing/4 checks,exit=1;[BASH] 恢复 GREEN(hash 210094AA692B...E6B66,�?.opencode/backups/wav_recorder.cpp.GREEN 一�?�?4/42/0,rtsc_rdpei_client_tests 12/95/0。有效红成立�?- C0:全量 Release + Debug BUILD_EXIT=0 errors=0 warnings=0;ctest Release **112/112 passed 104.40s**�?- W5:上述论断均附 [READ]/[BASH];�?没问�?/"应该可以"表述�?- 元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?# 轮次20(计划修正):关闭 plan.md 中‘已落地但未�?[x]’的两项
W1 四文�?memory 273125 B/1860 �?plan 191274 B/1069 �?process 31861 B/272 �?discover 108344 B/621 �?均无 BOM�?
plan.md:141 RD Gateway [x]: src/proto/gateway.cpp + src/net/gateway_transport.cpp 全联接入；test_gateway_tests 130 tests/1266 checks/0 failing [BASH:.\build\Release\rtsc_gateway_tests.exe]；process.md:162 勘察结论实现完整且合规�?
plan.md:398 注入器骨�?P-3 [x]: desktop_input.h:166-209 桌面输入注入 seam；desktop_input_win32.cpp 1004 �?Win32 SendInput 后端（单 worker，令牌桶，硬上限 1024，释放不丢）；server.cpp:2436/967/1022-1053/1086/2736 接线；ctest Release 112/112 passed。真�?UNVERIFIED（UIPI/多会�?SAS/Pause/多屏）保留，不阻塞�?
产品代码净改动：无（仅 plan.md 批注）。无需编译测试；全�?ctest Release 112/112 作为回归基准�?
元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?# 轮次22(�?90):区域重绘+真双缓冲收尾，全部已落地并标 [x]

- 审计 plan.md:90-115 (GDI orders / ROP3 / Brush / PatBlt / ScrBlt / OrderEngine):阶段1-4 代码均已落地，plan.md 已全部标 [x]�?
- 阶段1 OrderEngine 回传精确脏区:DSTBLT/MEMBLT/MEM3BLT/PATBLT/SCRBLT/OPAQUERECT 均经 AccumulateDirty 并集�?OrderEngineResult.dirty；kNoOp/unsupported/未知类型不并入；truncated/failed/unknown_order_type �?has_dirty=false�?
- 阶段2 RenderTo: [READ:src/client/graphics.cpp:2252-2304] 已按 dirty 裁剪(FirstDestShowingSource+ScaleSurfaceClipped)，无需改码�?
- 阶段3 真双缓冲: window_win32.cpp PresentRect �?back_bits_→swap front/back→SelectObject+InvalidateRect 仅无效化脏区；D2D 路径不变；无额外 git 动作�?
- 阶段4 C0+全量: build Release+Debug 0 err 0 warn；rtsc_graphics_tests 156/1518/0；rtsc_orders_tests 150/6108/0；rtsc_client_tests 57/330/0；rtsc_multimon_tests 39/190/0；rtsc_ui_tests 85/495/0；rtsc_server_tests 64/723/0 [BASH: �?exe --gtest_filter='*']�?
- W8:下一轮裁�?memory.md/discover.md 过期条目（WAV recorder 已清算，desktop_input 覆盖密度极高无需新条目）�?
元约�?未重启物理机;�?git checkout/reset/restore;无诊断残留�?
## 轮次23(�?09):连接对话框两处真�?UI 缺陷（用户反�?�?�?

- W1 已读四文�?get_goal active;TODO 更新。前序批790 收尾记录见上�?
- **实测取证**:启动 rtsc_gui(无参�?弹连接对话框，screenshot 实测 482x595（[BASH] screenshot list �?RtscConnectDialog rect 482x595）�?
- **缺陷1（丑/死空白）**:无密码页只到 hint 第二�?y 318+h20=338)，但"连接"按钮固定 kConnectBox y=452、窗口固�?kClientHeight=556 �?中间 114px 空白带�?
  修复:新增 model 层纯函数 DialogContentBottom/ComputeDialogLayout(connect_dialog_model.h/.cpp)；Win32 前端 ResizeToTab() 按标签页重排按钮�?SetWindowPos 调整窗口高度；SwitchTab/Create 均调用�?
  实测复验:无密码页 595�?63px；密码页 541px（内容更多）[BASH screenshot find �?rect 482x463 / 482x541]�?
- **缺陷2（错误提示不可读�?*:校验失败时错误条�?button_top-6 �?content+4 之间的空隙，无密码页�?8px �?�?错误文字被裁成一条细�?截图实证)�?
  修复:新增 DialogLayoutWithError + kDialogErrorGap/kDialogErrorStripHeight；RequestConnect 失败分支�?ResizeToTab() 预留错误带；PaintContent 用固�?26px 条高�?
  实测复验:高度 463�?95(+32)，截图确�?请输入主机地址"完整可读�?
- **测试**:tests/test_connection_dialog.cpp +2（layout_follows_the_last_row / error_strip_has_room_to_be_read�?1 结构守卫(source_applies_the_tab_layout)。connection_dialog_tests 21�?*24 tests/143 checks/0 failing**�?
- **变异反证**:M1 无密码页底边�?394+22（同密码页）�?3 断言 RED(416�?38/434�?56/同高)；M2 DialogLayoutWithError 去掉错误�?�?2 断言 RED；均恢复 GREEN（含 --clean-first 规避静态库增量未重编）�?
- 排查记录:真机回环 640x480 全黑经查是锁屏导�?GDI 捕获黑屏（环境因素）�?-test-pattern �?64x48 �?3072/3072 非黑 2853 色，客户端解码正常；早前"64x48 全黑"�?--frames 2 过早退出，非缺陷�?
- C0:Release+Debug 全量 BUILD_EXIT=0 errors=0 warnings=0；影响面 rtsc_connection_dialog_tests 24/143/0、mstsc_args 25/163/0、ui 85/495/0、gui_debug 70/280/0、gui_send 4/68/0、client 57/330/0、graphics 156/1518/0、server 64/722/0�?
- 元约�?未重启物理机;�?git checkout/reset/restore;临时脚本与日志已清理�?

## 轮次24(�?10):缺凭据对话框资源三态被丢弃(真实功能 BUG)

- W1 已读四文�?get_goal active。任务延�?功能一�?BUG"排查�?- **缺陷定位(读码追踪数据�?**:main.cpp 有两处对话框入口:无目标路�?1357)�?ConnectionRequestToArgs 重入解析,资源三态完�?缺凭据路�?1482-1522)直接回填主变�?只读�?host/port/domain/user/password/tls_insecure,**丢弃 clipboard/audio/microphone/camera 四�?*。用户在缺凭据对话框勾选摄像头/麦克�?剪贴�?音频,点连接后 channel 广播仍只看命令行/.rdp 默认 -> 资源重定向静默失效�?- **修复(最小改�?可测纯函�?**:mstsc_args.h/.cpp 新增 ApplyDialogToggle(int, bool)(0=保留当前,1/2=双向覆盖);main.cpp 引入 dialog_clipboard/audio/microphone/camera 四态变�?回填块读�?filled.*,clipboard_redirect/audio_redirect 声明处经 ApplyDialogToggle 合并,microphone_switch/camera_switch 回填块内即时合并�?- **TDD 红证**:test_mstsc_args.cpp 新增 mstsc_dialog_toggle_merges_into_the_redirect_flag 六断言(0*true/false�?*false/true�?*true/false);test_connection_dialog.cpp 新增 connection_dialog_credential_repair_merges_resource_toggles 结构守卫(dialog_* 赋�?+ 四处 ApplyDialogToggle 消费 + 纯函数存�?�?- **变异反证**:MUT1 �?explicit-off 分支 -> ApplyDialogToggle(2,true) FAIL;MUT2 �?explicit-on 分支 -> ApplyDialogToggle(1,false) FAIL;MUT3 �?main.cpp �?microphone 合并�?-> 结构守卫 FAIL;均恢�?GREEN�?- **排坑记录**:main.cpp �?CRLF!结构守卫�?'\n' 跨行匹配 4 FAIL -> 改单行断言;C10-影响�?rtsc_mstsc_args_tests 26/169/0、rtsc_connection_dialog_tests 25/153/0、rtsc_ui_tests 85/495/0�?- C0:Release+Debug 全量 0 error 0 warning�?- W8:memory.md 压缩�?80-589(-96 �?原文备份 memory-seg-580-589.txt);本轮判据沉淀�?memory.md�?- 元约�?未暂停目�?�?git checkout/reset/restore;临时 GREEN 备份�?.opencode/backups/*.GREEN�?
## 轮次25(�?11):无目标重入路�?recognise_options �? toggle 拆槽错位

- W1 已读四文�?get_goal active。延�?功能一�?BUG"排查�?- **缺陷定位(读码追踪数据�?**:无目标启动经对话框确认后重入 main;`recognised_options` �?`--clipboard=true` 等带 `=` �?toggle 记住拆成裸名+值两�?`remember_option("--clipboard")` + `remember_option("true")`)。重入解析第二遍�?�?`--clipboard` 不匹�?`--clipboard=` 也不匹配 `--no-clipboard`,落到 `args.emplace_back(a)` 位置参数,�?`[host port domain user password ...]` 槽里挤占 width/height 位置,ParseDimensionArg �?非法宽度 --clipboard"直接 return 2�?*�?`=` �?toggle 与分离式(`--bpp 32`)行为不对�?*,分离式重入用 `argv[++i]` 正常取回�?仅带 `=` 式损坏�?- **修复**:4 �?--clipboard= / --audio= / --microphone / --camera)�?remember 改为 `remember_option(a)`(记住完整原始 argv token);clipboard 加注释解释为何不能拆槽。重入后 `--clipboard=true` 原样匹配 `--clipboard=` 分支 �?ParseToggleValue 正常�?- **TDD 红证**:test_connection_dialog.cpp 新增 `connection_dialog_toggle_options_survive_reentry` 结构守卫:①断言 4 个裸�?`remember_option("--xxx");` 拆分形式必须缺席;②各 `--xxx=` 分支附近必须能找�?`remember_option(a);`。未修复代码 �?4 FAIL�?- **变异反证**:MUT(camera 分支回退拆槽) �?结构守卫 1 �?恢复 GREEN(26/165/0)�?- **排坑记录**:①main.cpp �?CRLF,�?camera 分支(LF)+前三个分�?CRLF)行尾混存,Python 替换必须分别处理;②PowerShell 内联 python 三引号转义失败多�?改为独立脚本文件;③结构守卫的 `std::strlen` 需 include <cstring>�?- C0:Release+Debug 全量 0 error 0 warning;影响�?rtsc_connection_dialog_tests 26/165/0、rtsc_mstsc_args_tests 26/169/0、rtsc_ui_tests 85/495/0�?- 元约�?未暂停目�?�?git checkout/reset/restore;临时备份 .opencode/backups/main.cpp.GREEN�?
## 轮次26(�?12):连接对话�?debug 通道 JSON 转义解析缺陷

- W1 已读四文�?get_goal active。此轮从 G4b 激励换向到可定案缺�?审计连接对话�?debug 通道�?- **缺陷定位**:connect_dialog_win32.cpp �?ExtractString(手写 JSON 字段解析)找下一个裸 `"` 即结�?不处理转义。JsonEscape 输出 `\"`/`\\`,�?ExtractString �?`a\"b` 截断�?`a\`(把转义引号当结束�?,且不 unescape `\\`/`\uXXXX`。debug 通道 `dialog_set_field`/`dialog_click` 无法�?读含引号或反斜杠的值——往返损坏�?- **修复**:新增纯函�?`rtsc::gui::JsonExtractString(body, name)`(connect_dialog_model.h/.cpp):key 边界匹配(前驱�?`{`/`,`)+ `\"`/`\\`/`\/`/`\n`/`\r`/`\t`/`\b`/`\f`/`\uXXXX`(UTF-8)完整 unescape;未闭合串返回�?与旧 ExtractString 语义一�?。connect_dialog_win32.cpp �?ExtractString 改为薄委托�?- **TDD 红证**:test_connection_dialog.cpp 新增 connection_dialog_json_extract_handles_escaped_quotes(值含 `"`/`\`/相邻转义/缺失成员/畸形)。首版实现未闭合返回"已收�? -> 畸形断言�?1 �?修正为返回空后绿 27/170/0�?- **变异反证**:MUT(`&& false` 使转义分支不可达) -> 3 断言�?值含转义全挂);恢复 GREEN(touch 时间戳强制重�? -> 27/170/0。有效红成立�?- **排坑记录**:①`&& false` 变异�?/WX �?*没有**触发 C4127,但运行态不可达 -> 测试�?这次是好的利�?;②Copy-Item 恢复 GREEN 后必 touch 源时间戳,否则 MSBuild 跳过重编跑旧变异二进�?记忆已记,再次命中);③PowerShell 内联 python 反斜杠转义多次爆�?一律独立脚本�?- C0:Release+Debug 全量 0 error 0 warning;影响�?connection_dialog 27/170/0、mstsc_args 26/169/0、ui 85/495/0、gui_debug 70/280/0、gui_send 4/68/0�?- 元约�?未重启物理机;�?git checkout/reset/restore;备份 .opencode/backups/*.pren812-* �?connect_dialog_model.cpp.GREEN�?
## 轮次27(�?13):�?12 引入的回归——JSON 解析不容�?key 前空�?
- W1 已读四文�?get_goal active。本轮先做真机验�?启动 rtsc_gui --ui-debug-port,截图确认对话�?482x463 渲染正常),再用 debug 通道实测发现缺陷�?- **缺陷(实证)**:[BASH python POST] `{ "commands" : [ { "op" : "dialog_click" , "button" : "tab:password" } ] }` 返回 `{"ok":false,"error":"unknown button"}`。根�?�?12 �?JsonExtractString key 边界检查只接受前驱 `{`/`,`;pretty-print �?`, "button"` 前驱是空�?-> 返回�?-> unknown button�?*这是上轮修复引入的回�?*(紧凑形式能过,带空格全�?�?- **修复**:边界检查前先回退空白(空格/\t/\r/\n)再判 `{`/`,`/pos0。connect_dialog_model.cpp�?- **TDD**:新增 connection_dialog_json_extract_tolerates_space_after_comma(内部 body 带空�?/ 全对象带空格 / 紧凑形式对照) -> 修复�?3 断言 RED�?- **变异反证**:删空白回退 -> 3 断言 RED;恢复 GREEN 28/174/0�?- **真机验证(修复�?**:带空格切 page -> `{"ok":true}`,state.mode=password;`value":"a\"b"` 存为 `a"b`;切回免密�?ok。三路全通�?- C0:Release+Debug 全量 0 error 0 warning;影响�?connection_dialog 28/174/0、mstsc_args 26/169/0、ui 85/495/0、gui_debug 70/280/0、gui_send 4/68/0�?- 元约�?未重启物理机;�?git checkout/reset/restore;备份 connect_dialog_model.cpp.GREEN813�?## 轮次28(�?14):连接对话框以�?GUI 四缺陷修�?主窗口全�?连接信息对话�?DPI/父窗�?

- W1 已读四文�?get_goal active;子代理审计回�?5 缺陷,逐条 [READ] 核实 P1/P2/P3/P4 属实、P5 留待。审计子代理(explore)完成�?delete 解散�?
- **P1(最严重,全屏无出�?**:[READ src/ui/window_win32.cpp:336] fullscreen �?SetMenu(nullptr) 移除菜单;[grep] kCmdToggleFullscreen 唯一来源是菜单项 kMenuFullscreen(:1123),�?HACCEL/TranslateAccelerator,连接栏无 restore。用户点一次全屏后除关窗外无任何出口�?
  修复:ConnectionBarButton �?kRestore(Win32 fullscreen �?restore 语义);ButtonRectFor/HitTest 支持(slot 2,右对�?close/minimize/restore/pin);WM_LBUTTONDOWN kRestore �?PushCommand(kCmdToggleFullscreen);WM_KEYDOWN/WSYSKEYDOWN vk==VK_ESCAPE && fullscreen_ �?PushCommand(kCmdToggleFullscreen) 且不转发远程�?
  测试:connection_bar_button_hit_test �?restore 断言;新增 window_win32_esc_exits_fullscreen / window_win32_connection_bar_restore_exits_fullscreen(交互桌面)�?
- **P2(连接信息对话框折叠按钮飞�?**:[READ connection_info_dialog_win32.cpp:30] kCollapsedClientHeight=96 但按�?y=324(kFullClientHeight-36),折叠后按钮在客户区外不可点�?
  修复:kCollapsedClientHeight 96�?24,�?kButtonBottomGap=36,PlaceButton 折态按�?y=height-36=88;CreateControls 按钮改相�?ok_button_ 提为成员�?
  测试:conninfo_dialog_collapsed_fits_the_button_row(结构守卫)�?
- **P3(WM_DPICHANGED 丢连接栏状�?**:[READ window_win32.cpp:536] bar_=ConnectionBar(new_dpi) 全新对象�?fullscreen_/pinned_�?
  修复:重建前读 was_fullscreen/was_pinned,重建�?SetPinned(true) �?SetFullscreen(true)(顺序:pin �?全屏时取�?pin �?reveal)�?
  测试:window_win32_dpi_change_keeps_bar_state 改结构守�?交互版因消息时序无法稳定红证,已改为读源码断言)�?
- **P4(连接信息对话框传 nullptr 父窗�?**:[READ main.cpp:3606] ShowConnectionInfoDialog(nullptr, collect) vs 帮助对话框传 windows[0]->native_handle()。nullptr �?RunModal 跳过 EnableWindow、CenterOnParent 不居中�?
  修复:改传 windows[wi]->native_handle()。测�?gui_dispatch_explicitly_consumes_connection_info_command 更新断言(禁用 nullptr、要�?native_handle)�?
- 变异反证:MUT1(ESC 守卫 false)红→恢复;MUT2(restore slot=1)红→恢复;MUT3b(DPI SetFullscreen 删除)红→恢复;MUT4(nullptr �?红→恢复;MUT5(restore 点击 no-op)红→恢复。全部有效�?
- 排坑:①window_win32.cpp �?CRLF,Python 替换必须 .replace('\r\n','\n') 处理再写�?否则 assert count=0(�?5 教训再次命中,本轮 CRLF 感知才成�?;②交互桌�?DPI 测试无法稳定红证 WM_DPICHANGED 处理(消息时序�?PollEvent 不确�?,改用结构守卫可稳定红绿——记�?交互层不可靠时结构守卫是替代验证;③if(false) 变异触发 C4127 /WX=C2220 编译失败=无效变异,改用保留变量引用的删行式变异�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:connection_dialog 28/174/0、mstsc_args 26/169/0、gui_debug 70/280/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0、server 64/715/0、ui Release 89/524/0 Debug 89/522/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/*.GREEN814(五文�?�?
## 轮次29(�?15):/multimon 多窗口会话级菜单状态不同步(P5)

- W1 已读四文�?get_goal active;无子代理。承接批814 遗留 P5�?
- **缺陷(P5,审计发现+核实)**:[READ main.cpp:3457-3459] kCmdCycleWinKey �?`windows[wi]->SetWinKeyMode(next)` + �?`windows[0]->SetViewMenuState`。多窗口(/multimon)下从窗口 2 �?Win 键路�?窗口 1 转发门与菜单标签仍旧值�?
- **同型排查(B2 分支完备)**:grep 全局 SetViewMenuState/SetWinKeyMode 发现不止三处——初始化(:1912/1914)、连接后(:2179)、全�?:3416)、WinKey(:3457/3459)、智能卡(:3577)、zoom(:3679) �?6 处只更新单窗口。全部是"会话�?menu_state"同步,应广播到所有窗口�?
- **修复**:6 处改�?`for (auto& w : windows) w->Set...(menu_state);` 广播。WinKey �?`for ... SetWinKeyMode(next)`(会话级转发决�?,SetTitle 保留 [0](窗口属�?�?
- **TDD 红证**:先写 gui_broadcasts_view_state_to_all_windows 结构守卫(断言 6 处广播存�?+ �?windows[0]/windows[wi] per-window 残留)。对未修复代码跑:**6 checks �?* 确认红证;修复�?**1 OK** 转绿�?
- **变异反证**:MUT(kCmdCycleWinKey 回退 `windows[wi]->SetWinKeyMode`)�?守卫 2 checks �?恢复 GREEN815b �?�?90/530�?
- 排坑:①守卫首版发�?:2179/:3679 仍是 per-window,补广�?②old anchor `if (!windows.empty()) windows[0]->SetViewMenuState` �?:2179/:3459 出现两次导致 assert count=2,改用带前�?`menu_state.smart_card = ...` 的上下文锚定;③main.cpp CRLF,沿用 .replace CRLF 感知�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:connection_dialog 28/174/0、mstsc_args 26/169/0、gui_debug 70/280/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0、server 64/722/0、ui Release 90/530/0 Debug 90/528/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/main.cpp.GREEN815(未修�?�?.GREEN815b(修复)�?
## 轮次30(�?16):debug 通道静默截断 + tls 复选框值语义两个缺�?

- W1 已读四文�?get_goal active。派发审�?debug 通道/输入重映�?连接生命周期/对话框模�?,回报被尾部截�?�?�?main.cpp:2690)未完整——按�?条我只采信已核实的部�?聚焦可定案的缺陷1/2�?
- **缺陷1(debug 通道静默截断)**:[READ gui_debug_host.cpp:519-535] ParseInputEvents �?key 分支只校�?`scancode==0`,mouseclick 分支只校�?`button==0`,随后 `static_cast<uint8_t>` 静默截断(scancode:300�?4�?1�?55、button:257�?)。与同文�?mousemove_rel/wheel �?int16 越界拒绝(:554-576)不一致�?
  修复:scancode 校验 `>0 && <=0xFF`(set-1 scancode 8-bit,extended 前缀由独立标�?;button 校验 `>0 && <=5`(�?�?�?X1/X2)�?
  TDD:gui_debug_input_rejects_out_of_range_scancode / gui_debug_input_rejects_out_of_range_button(先红 13 checks �?修复后绿)。我初版加了 x/y uint16 校验并写�?coordinate 测试,【自查发现冗余�?desktop 边界校验(:630 spec.x>=desktop_width)已覆盖坐�?0xFFFF 校验永远不可达→回退,专注真正新的 scancode/button�?
- **缺陷2(tls 复选框不认 1/0)**:[READ connect_dialog_win32.cpp:394-396] ApplyField tls 分支 `value=="true" ? BST_CHECKED : BST_UNCHECKED`;而模型层 SetField(connect_dialog_model.cpp:358)接受 "true"|"1"。发 `tls=1` �?模型 draft=true 但复选框不勾 �?dialog_state �?false(�?IsChecked)` �?CollectFromControls �?IsChecked 覆盖 draft �?false �?TLS 严格校验,debug 命令被静默丢弃�?
  修复:tls 分支�?clipboard 等资源分支同�?�?"1"/"true"→checked,"0"/"false"→unchecked,其他不动)�?
  TDD:connection_dialog_tls_field_accepts_explicit_01 结构守卫(要求 value=="1"||value=="true" �?value=="0"||value=="false" 存在 + �?all-or-nothing 缺席)。先�?2 checks�?
- **变异反证**:MUT1(scancode 回退 ==0)6 �?MUT2(button 回退 ==0)6 �?MUT3(tls 回退 true-only)3 红。均恢复绿�?
- **排坑**:PowerShell 内联 python 转义又爆一�?SyntaxError unterminated triple-quote)——再次固化为独立脚本;�?6�?�?5/28 教训�?
- C0:Release+Debug 全量 0 error 0 warning。gui_debug 72/296/0、connection_dialog 29/177/0;影响�?ui 90/530/0、mstsc 26/169/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0、server 64/722/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 *.GREEN816 / *.GREEN816b�?
## 轮次31(�?16c):连接对话框复选框整体失效(owner-draw BM_*) + 无目标路�?--tls-insecure 丢失

- W1 已读四文�?get_goal active;无子代理。续�?16 �?派发审计报告被截�?main.cpp:2690 未核�?,转向实机验证�?16 修复�?*意外挖出更深缺陷**�?
- **发现路径**:实机验证 tls=1(debug 通道)发现复选框不反映。加诊断打印(ApplyField tls 分支)�?确认 ApplyField 被调用、value='1'、box 有效,�?`BM_SETCHECK` �?`BM_GETCHECK` �?0�?*根因:复选框�?BS_OWNERDRAW 控件,check state �?owner(dialog)绘制,BM_* 消息�?owner-draw BUTTON 上不工作**——对话框所有读�?b初始�?点击翻转/ApplyField/绘制/dialog_state/CollectFromControls)全走失效�?BM_*,导致"忽略 TLS 证书"与资源开关在 UI 上静默失效�?
- **缺陷A 修复**:�?check 状态从 BM_* 改为**对话框成员数�?`bool checked_[kIdCamera+1]`**(按控�?id 索引)。新�?`IsChecked(HWND) const`(查成�?/ `SetChecked(HWND, bool)`(写成�?+ InvalidateRect)。替换全�?8 �?BM_SETCHECK + 1 处点击翻�?+ IsChecked 全部读取。守�?connection_dialog_owner_draw_toggles_use_member_state(�?BM_SEND + checked_[] 存在 + SetChecked)�?
- **缺陷B 修复**(排查中发�?:无目标启动路�?main.cpp:1386-1394)`initial` 只填 host/domain/user,**�?tls_insecure**。`rtsc_gui --tls-insecure` 打开对话框时复选框默认未勾,开关被静默丢弃。补 `initial.tls_insecure = tls_insecure;`。守�?connection_dialog_no_target_carries_tls_insecure(prefill..dialog 区间必须�?seed)�?
- **实机验证(全通过)**:
  - `--tls-insecure` 启动 �?dialog_state `tls_insecure:true` �?修复�?false)
  - `dialog_set_field tls=1` �?`tls_insecure:true`;`tls=0` �?false �?
  - `dialog_set_field clipboard=1` �?`clipboard:1` �?
- **变异反证**:MUT1(IsChecked 回退 BM_GETCHECK)守卫 3 �?MUT2(无目�?seed 删除)守卫 1 红。均恢复绿�?
- **排坑**:①旧守卫�?`initial.tls_insecure = tls_insecure;` 撞缺凭据路径(:1502),改限�?prefill..dialog 区间才唯一;②IsChecked 需 const(DrawControl �?const);③内�?python 转义(�?5/28/30 同坑)仍强制独立脚本�?
- C0:Release+Debug 全量 0 error 0 warning。connection_dialog 31/188/0;影响�?ui 90/530/0、mstsc 26/169/0、gui_debug 72/296/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0、server 64/722/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 *.GREEN816d�?

## 轮次32(审计会话UI状态同步·进行中):压缩后恢�?+ 自查

- W1/W10 压缩后重读四文件恢复状�?get_goal active;子代�?busy);先行 todo 承接�?
- **自查(等待审计子代�?ses_de6f... 回报期间独立验证)**:
  - 连接信息对话�?collect 字段真实�?client �?[READ main.cpp:3589-3610] frames_per_second/has_rtt/rtt_ms/bandwidth_mbps + CollectSessionInfo,无过�?未同步�?
  - 标题只更�?windows[0](:3675)是窗口属�?multimon 各窗口独�?,zoom 菜单�?:3680 广播——非缺陷�?
  - consumed 每次事件初始�?:3622 `bool consumed = false`),普�?wheel 不消费不误转发——非缺陷�?
  - **详见审计子代理回�?据回报定案再�?*�?
## 轮次32(�?17):会话 UI 状态同步四缺陷(审计子代理回�?独立核实+修复)
- W1/W10 已读四文�?get_goal active;审计子代�?ses_de6f 回报 4 缺陷,先逐条 [READ] 核实再定�?完成�?delete 解散�?
- **缺陷A(pin 点击无重�?**:[READ window_win32.cpp:774-777] kPin 分支 SetPinned 后无 InvalidateBar,图标(�?�?停留在点击前状�?会话静默时无 WM_PAINT 触发)。修�?SetPinned 后加 InvalidateBar()�?
- **缺陷B(/multimon 重建丢状�?**:[READ main.cpp:2707-2718] windows.clear()+重建,原窗口上�?win-key/标题/全屏/menu_state 全丢。修�?重建前读 rebuild_win_key/rebuild_fullscreen,重建�?for 循环对每窗口 SetWinKeyMode/SetViewMenuState/SetTitle(/f �?SetFullscreen)�?
- **缺陷C(活动 ID 每秒再生)**:[READ session_info.cpp:103] CollectSessionInfo 每次 GenerateActivityId;对话�?1s timer �?collect �?"活动 ID" 每秒变。修�?SessionInfoInput �?activity_id(可选覆�?,collect() �?client.activity_id()(client.cpp:52 稳定�?;CollectSessionInfo 非空用之、空�?generate(旧测试两次不同仍�?�?
- **缺陷D(input_forwarded �?0)**:[READ gui_debug_host.h:58 语义 + main.cpp 填充块从未写]。修�?声明 input_forwarded 计数�?窗口事件转发�?:3708-3716 SendInput 路径)++input_forwarded,两处快照填充 snap.input_forwarded。窗口转发与 CDP 注入(pending_input 队列)分离——input_sends 统计两�?forwarded 只统计窗口路径�?
- **TDD 红绿**:新增守卫 win32_pin_click_invalidates_the_connection_bar(block 断言 InvalidateBar)、gui_multimon_rebuild_replays_session_ui_state、gui_debug_snapshot_makes_input_forwarded_observable、session_info_activity_id_override_is_kept(行为测试)。修复后全绿 93/543/0(test_ui)�?7/61/0(test_session_info)�?
- **守卫修正**:初版 B 守卫 find("rebuild_win_key", clear+20) 因变量声明在 clear 前导�?wk 找不�?�?改成分开断言(声明存在 + w->SetWinKeyMode �?clear �?�?
- **CHECK_EQ 不适于 string**:CHECK_EQ(si.activity_id, in.activity_id) 编译�?C2665,�?CHECK(si.activity_id == in.activity_id)�?
- **变异反证**:MUT-A(�?InvalidateBar)pin 守卫 1 �?MUT-B(空重建循�?multimon 守卫 2 �?MUT-C(override 忽略)activity 守卫 1 �?MUT-D(�?++input_forwarded)forwarded 守卫 1 红。均恢复全绿。C0 双配�?0 error 0 warning�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:ui 93/543/0、session_info 17/61/0、connection_dialog 31/188/0、mstsc 26/169/0、gui_debug 72/296/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b817-*�?

## 轮次33(审计会话运行环路·进行�?:自查渲染循环健康 + 派发审计

- W1 已读四文�?get_goal active;无子代理。plan 待办「接 UVC」由�?06/807 核心已完�?usb_win32.cpp 枚举 kUsbDeviceClassGuid + ReadDeviceInfo/IsCameraDevice + main.cpp --camera 门禁,:2566/:3215),剩余仅真机依赖硬件�?
- **自查(等待审计子代�?ses_de6b... 期间独立验证)**:
  - 音频录制:--record-microphone 一次性开�?recorder 会话结束析构 Flush;「录制停�?开关」是增量特性非缺陷�?
  - 渲染循环 [READ main.cpp:3797-3851]:�?view_dirty||dirty() 才渲�?60FPS 上限,渲染�?view_dirty=false/clear_dirty/last_render=now 一�?分支完备,无缺陷�?
  - 多窗�?zoom 标题�?[0]:multimon 模式�?zoom(:3626 注释),标题统一,非缺�?上轮已查)�?
  - 派发子代�?ses_de6bcccbbffe5mkmpF3VC2bmHr「审计会话运行环路�?聚焦渲染/事件�?重连/生命周期�?
- **详见审计子代理回�?据回报定案再修�?*
## 轮次33(�?18):会话运行环路三缺�?审计子代理回�?独立核实+修复)
- W1/W10 已读四文�?get_goal active;审计子代�?ses_de6b 回报 5 缺陷,先逐条 [READ] 核实再定�?完成�?delete 解散�?
- **缺陷1(WavRecorder UAF,最�?**:[READ main.cpp:2305-2329] recorder 声明�?`if (microphone_switch)` 块内,块结束即销�?�?`client.audio_input()->set_recorder(recorder.get())` 把裸指针借给会话�?RdpeiClient(rdpei_client.cpp:226/326 每帧 recorder_->访问)�?*--record-microphone + --microphone 双开 + StartAudioInput 成功 �?UAF,录音静默不落�?*。修�?recorder 声明提升到块�?会话作用�?,活到会话结束�?
- **缺陷2(view_dirty 全量矩形坐标系错�?**:[READ main.cpp:3808-3813] view_dirty 全量�?= `windows[0]->surface().width()/height()`(目标/单显示器);�?RenderTo/RenderMonitorTo �?dirty �?*源坐�?*([READ graphics.cpp:2259 注释])。多窗口�?windows[0] �?monitor0 尺寸,monitor1 �?union 右侧 �?首帧 RenderMonitorTo mx1<mx0 return false 不画;单窗缩放<1 时目�?�?�?尾段残留。修�?全量矩改�?`client.graphics().surface().width()/height()`(�?union)�?
- **缺陷3(RDPEAI 重连�?Reset)**:[READ main.cpp:3163-3199] 重连块重�?cliprdr/rdpdr/rdpsnd/rail/drdynvc/rdpgfx/disp/rdpusb,唯独�?RDPEAI(audio_input)。重连后 started_/channel_id_ 陈旧 �?新会�?AUDIO_INPUT 通道永久失效,麦克风静默不报错。修�?重连块加 `if (client.audio_input()) client.audio_input()->Reset();`(Reset �?phase/channel_id/started_,[READ rdpei_client.cpp:58-63])�?
- **TDD 红绿**:新增守卫 gui_recorder_outlives_the_microphone_setup_block(decl<mic + set_recorder)、gui_full_repaint_uses_the_source_surface_size(graphics surface + �?windows surface)、gui_reconnect_resets_the_audio_input_channel(audio_input()->Reset)。修复后全绿 96/552/0�?
- **缺陷4(multi_window 单�?last_view 节流失效)**:审计判定非功能�?每帧全量重绘�?16ms 门内),记录不修�?
- **缺陷5(重连 sleep_for 阻塞消息�?**:审计自认锁屏不可验证,标记 W5 未验�?不升案�?
- **变异反证**:MUT-1(recorder 移回块内)1 �?MUT-2(全量矩改 windows surface)3 �?MUT-3(�?audio Reset)1 红。均恢复全绿�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:ui 96/552/0、session_info 17/61/0、connection_dialog 31/188/0、mstsc 26/169/0、gui_debug 72/296/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0、rdpei_client 12/95/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b817b-*�?
## 轮次34(�?19):重连退�?sleep_for 阻塞消息�?审计缺陷5,锁屏后补�?
- W1 已读四文�?get_goal active;无子代理。承接批818 遗留缺陷5(重连 sleep_for 阻塞)——代码层可定�?无需真机)�?
- **缺陷5**:[READ main.cpp:3111-3120] 重连倒计时单�?`sleep_for(delay_ms)`(最�?15s)阻塞渲染/事件消息�?窗口在该窗口被关闭也无法退�?�?sleep 后仍重建 transport 再连一次。真实缺陷�?
- **修复**:单次 sleep_for �?250ms 小步循环 + 每步 `if (all_closed()) break`;sleep 后重�?transport 前再 `if (all_closed()) break`。窗口关闭即退�?不重建无�?transport�?
- **TDD 红绿**:守卫 gui_reconnect_backoff_sleep_is_interruptible(断言禁单�?sleep_for(delay_ms) + for 小步循环 + all_closed)。首版守卫字符串写漏 `waited` 字面(`+= 250` vs `waited += 250`)�?假红,修正为完整循环头后绿 97/556/0�?
- **变异反证**:MUT(回退单次 sleep_for)守卫 2 �?恢复全绿�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:ui 97/556/0、session_info 17/61/0、connection_dialog 31/188/0、mstsc 26/169/0、gui_debug 72/296/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0、rdpei 12/95/0、rdpusb 132/714/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b819-*�?

## 轮次35(审计CLI解析·进行�?:自查发现前缀碰撞苗头 + 派发审计

- W1 已读四文�?get_goal active;无子代理。plan 剩余待办全真机依�?转向代码层深度排�?CLI/.rdp 解析�?
- 派发子代�?ses_de688bd87ffe1rQwEHAE7AkPbz「审计CLI解析」�?
- **自查初步发现**:[READ main.cpp:1005-1034] `std::strncmp(a, "--microphone", 12)==0` 前缀匹配——`--microphonetest`(未知参数)�?12 字符�?`--microphone`,`a[12]=='t'` �?`=` �?with_value=false �?v=true 静默接受。同�?`--camera`(8 字符)�?`--camerafoo`、`--record-microphone`(20 字符)�?*低严重度但真�?*(未知参数被静默当作已知开�?。`--audio=`(�?`=`)分支无此问题�?
- **详见审计子代理回�?据回报定案再�?前缀碰撞等边界参数解�?�?*
## 轮次35(�?20):CLI/.rdp 解析与连接参数传递六缺陷(审计子代�?自查+修复)
- W1 已读四文�?get_goal active;审计子代�?ses_de688 回报 P0+P1×4+P2×2+P3,先逐条 [READ] 核实再定�?完成�?delete 解散�?
- **P0(--clipboard=true 误当 false)**:[READ main.cpp:967-984] `with_value = a[9]=='='` 索引�?实际 `=` �?a[11]),`--clipboard=true` 恒走 else v=false�?*剪贴�?开"�?�?,三态链路整体失�?*。修�?a[9]→a[11]。实机验�?`--clipboard=true` save-rdp 输出 `redirectclipboard:i:1`(修复�?:0)�?
- **P1a(未知 --xxx 落入位置参数)**:[READ main.cpp:1250] 兜底 args.emplace_back(a) 来者不�?`--bogus` �?host 槽错位。修�?args.emplace_back 前加 catch-all(`a[0]=='-'&&a[1]=='-'` �?unsupported option return 2)。实机验�?`--bogus`�?unsupported option" exit 2�?
- **P1b(前缀碰撞,自查补充)**:`strncmp(a,"--camera",8)` 匹配 `--camerafoo`(a[8]='f' �?'=' �?当正开关静�?。修�?camera/microphone/record-microphone 三处改精确匹�?strcmp �?strncmp(..., "xxx="))。实机验�?`--camerafoo` �?rejected�?
- **P1c(形态不对称)**:`--gateway gw:443` 空格形态掉入槽�?�?�?P1a catch-all 消化(�?unsupported,不再错位)。`--frames=10` 同理�?
- **P1d(.rdp alternate shell 丢弃)**:[READ rdp_file.h:74-75 + main.cpp grep] 解析填充 rdp_file.alternate_shell/shell_working_dir 但全仓库无读�?RemoteApp 文件降级黑桌面。修�?`have_rdp_file && !rdp_file.alternate_shell.empty()` �?seed 到局�?alternate_shell(CLI --shell 稍后覆盖)�?
- **P2a(save-rdp audiomode 不反�?--no-audio)**:两处 `BuildSessionRdpFile` �?`have_rdp_file?rdp_file.audiomode:0` 而非 audio_redirect。修�?�?`audio_redirect ? 0 : 1`(audiomode 0=本地播放=开,1=远端=�?。实机验�?`--no-audio` save �?`audiomode:i:1`�?
- **P2b(缺凭据宽高色深丢�?**:[READ main.cpp:1513-1536] 缺凭据回填只 host/port/user/pwd/tls/资源,�?width/height/color_bpp(对话框渲染但收集即丢)。修�?回填块加三行 `if (filled.width>0) mstsc_width=filled.width;` 等�?
- **P3(usage 不一�?+ atol)**:低危文档�?记录待后续�?
- **TDD 红绿**:6 守卫(equals_index/camera_exact/unknown_long/alternate_shell/display_choices/effective_audio)。修�?103/575/0�?
- **实机验证(P0/P1a/P1b/P1c/P2a)**:Release 二进制直接跑(无网�?,全部达标。P0 首测 :0 �?mtime 未刷�?强制 touch �?:1)——再次命中「Copy-Item 恢复/edit 后必�?touch」记忆�?
- **变异反证**:MUT-P0/P1a/P1b/P1d/P2a/P2b 六变异各自守卫红、恢复绿。C0 双配�?0 error 0 warning�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:ui 103/575/0、mstsc 26/169/0、connection_dialog 31/188/0、session_info 17/61/0、gui_debug 72/296/0、gui_send 4/68/0、client 57/330/0、multimon 39/190/0、graphics 156/1518/0、rdpei 12/95/0、rdpusb 132/714/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b820-*�?
## 轮次36(�?21):P3 usage/atol 收尾(�?20 审计遗留低危�?
- W1 已读四文�?get_goal active;无子代理。承接批820 P3(usage 不一�?+ atol 垃圾�?�?
- **缺陷3-a(--frames/--seconds atol)**:[READ main.cpp:1222/1228] `std::atol("abc")`�?(静默无限)、`atol("10x")`�?0(接受垃圾)。修�?新增 `ParseNonNegativeLong`(全字符校�?溢出守卫,对齐 ParseBpp/ParsePort 风格),两处 atol 调用改严格解�?return 2。实机验�?`--frames abc`�?invalid --frames: 'abc' is not a non-negative integer" EXIT=2;`--frames 10x`→同样拒绝�?
- **缺陷3-b(usage 文案)**:[READ main.cpp:276-279] --redirect-com/--redirect-printers 错误标注 "and exit without connecting"(复制�?--save-rdp);--shell/--drives/--relay/--ui-debug-port/--clipboard 等可解析参数未列。修�?删除错误文案;补列 6 组参数。实机验�?--help 含全部新行为;--redirect-com �?exit 文案�?
- **TDD 红绿**:2 守卫(gui_frames_seconds_reject_garbage_values/gui_usage_documents_every_parsed_option)先红后绿 105/587/0�?
- **变异反证**:MUT-1(--frames 回退 atol)守卫 2 �?MUT-2(�?usage --ui-debug-port �?守卫 1 红。均恢复全绿�?
- C0:Release+Debug 全量 0 error 0 warning。影响面 11 套件全绿(ui 105/587/0、mstsc 26/169、conn_dialog 31/188、session_info 17/61、gui_debug 72/296、gui_send 4/68、client 57/330、multimon 39/190、graphics 156/1518、rdpei 12/95、rdpusb 132/714)�?
- 实机陷阱:again `--frames abc` 首测�?exe 未报�?mtime 缓存)�?强制 touch 重编后正确。记忆再次命中�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b821-*�?

## 轮次37(审计图形解码管线·进行�?:自查渲染管线健康 + 派发审计

- W1 已读四文�?get_goal active;无子代理。代码层已全面审�?对话�?菜单/渲染循环/重连/CLI/.rdp/生命周期),可定案缺陷闭合。转�?*图形解码与渲染管�?*(orders/bitmap/gfx)�?
- 派发子代�?ses_de6377359ffeHa0KwN3mDl1X9c「审计图形解码管线」�?
- **自查(等待审计回报期间独立验证)**:
  - 颜色通道 [READ window_win32.cpp:431] RgbaToBgra �?Present() 内正确转�?surface RGBA �?DIB BGRA),�?RGB/BGR 混用�?
  - RenderMonitorTo [READ graphics.cpp:228-252] memcpy 源→目标 + CompositeMappedSurface(表面映射)+ DrawCursor,dst_dirty=Union 覆盖,坐标一致�?
  - UVC 无硬件路�?枚举空→无宣告→优雅降级)�?06 已验证�?
- **详见审计子代理回�?据回报定案再修�?*
## 轮次37(�?22):G1 PresentRect 坐标系缺�?缩放视图部分更新错位,视觉 bug 高发)
- W1 已读四文�?get_goal active;审计子代�?ses_de637 回报图形解码管线 3 缺陷,逐条核实。完成后 delete 解散�?
- **G1(最�?修复)**:[READ main.cpp:3925-3928] RenderTo(windows[0]->surface(), dirty) 用源坐标 dirty(内部 FirstDestShowingSource 映射到目标[graphics.cpp:2266-2274]),�?PresentRect(dirty.left,...) �?*源坐标的 dirty 当窗�?目标)坐标呈现**——缩�?fit 视图(默认 fit)下部分更新全部错�?�?下边带陈旧。批818 只修渲染�?源坐标传入正�?,没修呈现端�?
  修复:RenderTo 加可选出�?`Rect* present_out`([READ graphics.h:420-429]),函数尾填目标矩形 `{cx0,cy0,cx1,cy1}`([READ graphics.cpp:2352-2358]);GUI :3925 �?&present_rect�?3927-PresentRect �?present_rect�?
  测试:graphics_render_to_reports_the_destination_rect_actually_painted(8x8 �?2x�?6x16 目标,dirty[0,2) 断言 present_out {0,0,4,4} �?{0,0,2,2})。红(变异)→绿 157/1526/0�?
  变异:MUT-G1 首版删填充块 �?C4100 未用参数 /WX=编译失败(无效变异);�?`*present_out=dirty`(复现 bug)�?测试 2 �?恢复正确填充 �?绿�?
- **G2(记录待下�?**:[READ graphics.cpp:885/903/972/1043/1461/1559] RDPGFX 离屏/主面写目标都 -origin_x_/y_,但离�?surface 坐标 surface-local,应只对主�?surface_id==0)平移。需协议语义考据 + 多函数改�?下轮�?
- **G3(记录待下�?**:[READ graphics.cpp:769 位图 -origin vs order_engine.cpp:368 订单未平移] 多显示器�?origin 布局�?orders 与位图坐标系不一�?订单画偏)。需组合测试�?
- **U1/U2/U3(未验�?**:RenderMonitorTo 光标非并�?dirty;codecID==0 �?2bpp �?RLE;1bpp/4bpp 被拒。记录不修�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:graphics 157/1526/0、orders 150/6108/0、bitmap 19/50/0、view 71/7594/0、client 57/330/0、multimon 39/190/0、rdpgfx 78/392/0、ui 105/587/0�?
- 元约�?未暂停目�?�?git checkout/reset/restore;graphics.cpp/h/main.cpp 改动无备�?G1 同轮闭环,后续 G2/G3 前需备份)�?
## 轮次37b(�?22-G2):RDPGFX 离屏 surface 坐标错减 origin(多显示器�?origin 才触�?
- W1 已读;get_goal active;无子代理。承接批822 G2�?
- **权威考据**:websearch [MS-RDPEGFX] 2.2.1.1/2.2.1.2:"POINT16/RECT16 relative to the origin of a target surface";2.2.2.1 destRect "target point on the destination surface";MAP_SURFACE_TO_OUTPUT 才用 outputOriginX/Y 定位。⇒ **协议坐标一�?surface-local**�?
- **代码内证一致�?*:[READ graphics.cpp:1829-1861] SurfaceToSurface/CacheToSurface �?dest_pts 直接 Blit pt.x/pt.y(�?origin);[READ graphics.cpp:654-699] MarkOffscreenRectDirty 定义�?surface-local 坐标并内部做 origin 平移。�?SolidFill/Uncompressed/Planar/Alpha/ClearCodec/progressive 7 函数无条�?`-origin_x_/y_`——自相矛盾�?
- **修复**:graphics.h 加私�?inline `TargetOriginX/Y(target) = target==&surface_ ? origin_x_/y_ : 0`([READ graphics.h:470-483]);graphics.cpp 10 函数 20 �?`- origin` �?`- TargetOrigin*(target)`(885/903/972/1043/1461/1559/1604/1669/1714/2172)。剩�?-origin 仅供 monitor/bitmap/pointer 主面路径(181/213/769/817/2736)保留�?
- **红证**:graphics_offscreen_wire_uses_surface_local_dest_coords——负 origin(-100)+ 离屏 id=4 SolidFill local(1,1)。修复前�?像素�?-origin 平移�?8x8 clamp 无像�?,修复后绿�?*�?*:首版测试 fill_pixel 用了 {0,0,0xFF,0xFF}(BGRA �?实为 red,断言 b==0xFF 撞反)got r=255——修�?fill_pixel={0xFF,0x00,0x00,0xFF} 后绿�?
- **变异反证**:MUT-G2 �?TargetOriginX 改成无条件减 origin(复现 bug)�?编译 C4100 未用参数 /WX=C2220(无效变异,需 (void)target);�?(void) 后编译绿跑红证红;恢复正确 �?绿�?
- C0:Release+Debug 全量 0 error 0 warning。影响面 8 套件全绿(graphics 158/1531/0、orders 150/6108/0、bitmap 19/50/0、view 71/7594/0、client 57/330/0、multimon 39/190/0、rdpgfx 78/392/0、ui 105/587/0)�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b822-g2-*�?

## 轮次37b(�?22-G3 评估):orders 坐标未平�?origin(G3 确认真实,待下�?
- [READ order_engine.cpp:368/897-973] Apply* 直接 surface.Blit(.., n_left, n_top, ..) �?origin;graphics.cpp:494/590 order_engine_.Apply(orders, surface_) �?GOB buffer。[READ test_order_engine.cpp:2403-2422] 现有测试 nLeft=-5 直接�?surface 坐标(�?origin 掩盖 bug)�?
- G3 语义:orders 坐标 = primary-monitor-relative(�?bitmap destLeft[graphics.cpp:769]),�?origin 时订单与位图错位�?*修复需 order_engine �?origin 成员 + Apply 全部 Blit/dirty 平移(10+ �?+ 新红�?*——影响面�?决策:**留待下轮**独立批次(避免�?G2 同轮范围爆炸)�?
## 轮次38(�?22-G3):orders 坐标未平移虚拟桌�?origin(多显示器�?origin 订单错位)
- W1 已读;get_goal active;无子代理。承接批822 G3(order_engine �?origin)�?
- **核实**:[READ order_engine.cpp:897-901] surface.Blit(sub,.., order.n_left, order.n_top) 直接�?GOB;graphics.cpp:494/590 order_engine_.Apply(orders, surface_);orders 坐标 primary-monitor-relative([MS-RDPBCGR] 2.2.9.1.1.4.1 �?bitmap destLeft[graphics.cpp:769]);�?origin 时订单与位图错位�?
- **修复方案**(通用组件保持�?origin 默认,graphics 提供 origin):
  - orders_apply.h:ApplyDstBlt/OpaqueRect/ScrBlt/ApplyPatBlt x2 �?`int origin_x=0,int origin_y=0` 默认参数�?
  - orders_apply.cpp:DstBlt/OpaqueRect left/top=order.n_left-origin_x/...;ScrBlt dest/source 平移;PatBlt 变体 ClipToSurface(n_left-origin_x,..);org(brush org)�?Mod8 周期 100�? 无需平移�?
  - order_engine.h:公有 `SetSurfaceOrigin(int x,int y)` + 私有 origin_x_/origin_y_�?
  - order_engine.cpp:AccumulateDirty 定义+6 调用�?origin 平移;ApplyDstBlt/PatBlt/ScrBlt/OpaqueRect dispatch �?origin;MemBlt/Mem3Blt surface.Blit/BlitWithRop 平移 n_left/n_top�?
  - graphics.cpp fast(494)/slow(590) Apply �?`order_engine_.SetSurfaceOrigin(origin_x_, origin_y_)`�?
- **红证**:graphics_orders_shift_by_virtual_desktop_origin——负 origin(origin_x=-100,origin_y=-20)+ SlowPath DstBlt(1,2,3,4)�?断言 GOB(101,22) 白�?1,2)黑。修前红 3 checks(画在 (1,2)),修后绿�?*自查修正**:首版断言 (101,102) 越界(y=102 > surface height 50)假红+bug 真红混淆,�?(101,22)�?
- **变异反证**:MUT-G3(ApplyDstBlt left=order.n_left 忽略 origin)�?新测试红(1 check);恢复绿。变异保留引�?(void)origin 避免 C2220�?
- **过程偏差**:dispatch 脚本(ApplyDstBlt �?先被 coord 脚本�?AccumulateDirty 定义�?assert 失败 �?重写一揽脚�?edit 删除 if(r.has_dirty) 一�?及时补回)。AccumulateDirty 定义最初未改而调用已�?origin �?C2660,补定义后绿�?
- C0:Release+Debug 全量 0 error 0 warning。影响面 8 套件全绿(graphics 159/1539/0、orders 150/6108/0、bitmap 19/50/0、view 71/7594/0、client 57/330/0、multimon 39/190/0、rdpgfx 78/392/0、ui 105/587/0)�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b822-g3-fixed-* �?b822-g3-*�?
- **�?22 三缺�?G1 PresentRect / G2 RDPGFX 离屏 / G3 orders origin)全部闭合�?*

## 轮次39(审计GUI会话生命周期):�?22全闭合后派发新一轮审�?
- W1 已读;get_goal active。批822 G1/G2/G3 全部闭合,plan 剩余仅真机待�?锁屏不可执行)�?
- 自查(无重�?:alternate_shell 消费正常(首连 :2427-2434,重连 :3252-3257);--relay/--ui-debug-port 解析→消费链完整(:1300-1419)�?
- 派发子代�?ses_de5b81032ffe7R1IvYHAMKsiQm「自查GUI会话生命周期�?连接失败反馈/断开/状态栏/重连/全屏/多窗�?错误弹窗7项。待回报�?
## 轮次40(�?23):GUI 会话生命周期审计(子代理回�?+ P1a/P1b/P2 修复
- W1 已读;get_goal active。子代理 ses_de5b8「自查GUI会话生命周期」回�?2 P1 + 5 P2 + 2 假设,逐条核实。完成后 delete 解散�?
- **P1a(修复)**:[READ main.cpp:3228-3231] Reconnect 失败 `reconnecting=false; continue;`——transport 已建�?handshake 未完�?Pump 对静默对�?kReadTimeout 返回 true(2265 �?[READ client.cpp:425-432]),重连路径永不再触�?�?GUI 永久僵尸空转(画面停最后一�?用户只能手动关窗)。与 3225 transport 重建失败 `break` 的修法不一致。修�?Reconnect 失败�?`break`(结束会话循环)+ 注释�?
- **P1b(修复)**:[READ main.cpp:2262-2275] 连接失败�?printf + return 1(console 子系�?双击启动不可�?窗口闪现黑屏消失)。修�?`Utf8ToUtf16Lossy(error)` �?`MessageBoxW(nullptr, ..., L"RTSC: connection failed", MB_OK|MB_ICONERROR)`。防�?u16string 临时悬垂:先存 const std::u16string �?c_str()�?
- **P2(hwnd_ 悬挂,修复)**:[READ window_win32.cpp:510-515 WM_CLOSE] �?closed_ + PostQuitMessage �?DefWindowProc 销毁窗口但 hwnd_ 未清;[READ :1266-1270] 析构 Destroy() 对悬�?hwnd_ �?RemoveClipboardFormatListener+DestroyWindow(use-after-destroy)。修�?WM_CLOSE 分支 `hwnd_=nullptr`(WndProc 用局�?hwnd �?DefWindowProc,置空成员安全)�?
- **守卫**(test_ui.cpp):gui_reconnect_failure_ends_the_session_loop(reconnect 块含 break �?continue)、gui_connection_failure_shows_a_message_box(connection failed 块含 MessageBoxW)、window_win32_wm_close_clears_hwnd_before_destroy(WM_CLOSE 块含 hwnd_=nullptr+PostQuitMessage+return false)。全�?108/596/0�?
- **变异反证**:MUT-P1a(reconnect continue 复现)→守卫红 2;MUT-P1b(�?MessageBoxW)→守卫红;MUT-P2(�?hwnd_ 置空)→守卫红。均恢复全绿�?
- **过程偏差**:MUT-P1a 脚本 old �?LF 而文�?CRLF→assert 失败;�?CRLF 后命中。备份命�?Copy-Item 因内�?python 崩溃未产�?b823 备份,main.cpp 双重变异后手�?edit 恢复(教训:变异前与恢复必须保证备份存在)�?
- C0:Release+Debug 全量 0 error 0 warning。影响面 8 套件全绿(ui 108/596/0、client 57/330、graphics 159/1539、view 71/7594、multimon 39/190、rdpgfx 78/392、orders 150/6108、bitmap 19/50)�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b823-main-fixed.cpp �?b823-window-fixed.cpp�?
- **P2 �?�?plan 待续)**:kConnecting/kFailed 死代�?"断开"多屏只关一�?死窗口渲染空�?状态栏三态缺�?握手冻消息泵 30s;重连退避无 GUI 指示�?
## 轮次41(�?23b):会话生命周期 P2 �?死窗口空�?+ 断开多屏广播)
- W1 已读;get_goal active;无子代理�?
- **P2a(修复)**:[READ main.cpp:3501] 事件循环 `for(wi)` �?closed 窗口�?PollEvent;[READ main.cpp:3922] 渲染循环(RenderMonitorTo/PresentRect)�?closed 窗口仍合成上传——死窗口每帧空转(multi �?N-1 个已关窗口仍�?memcpy+PresentRect 死句�?。修�?两处�?`if (windows[wi/i]->closed()) continue;`�?
- **P2b(修复)**:[READ window_win32.cpp:1183] kMenuDisconnect 直接 Close() 本窗——多屏下"断开"只关一�?会话在其余窗口继续。修�?window.h �?`kCmdDisconnect=26`(uniques 数组同加);window_win32 kMenuDisconnect �?`PushCommand(kCmdDisconnect)`;main.cpp kUiCommand �?kCmdDisconnect 分支 �?`for (auto& w : windows) w->Close();`(广播全关)�?
- **守卫**:更新 win32_menu_structure_has_connection_and_help �?kMenuDisconnect �?Close(); �?PushCommand(kCmdDisconnect););新增 gui_render_loop_skips_closed_windows(渲染+事件�?closed 跳过)、gui_disconnect_command_closes_every_window(kCmdDisconnect �?600 字含广播 Close)。全�?110/602/0�?
- **变异反证**:MUT-A(删两�?closed 跳过)→红 2;MUT-B(断开改只�?wi)→红 1。恢复全绿�?
- **过程偏差**:MUT-B 首次 anchor 用全 CRLF,实际 kCmdDisconnect �?break 后行�?LF(`}
`)�?assert 失败;重读字节改为精确混合(CRLF+`}
`)后命中。win32_menu_structure 旧守�?�?Close())与新实现冲突 �?更新�?PushCommand 语义�?
- C0:Release+Debug 全量 0 error 0 warning。影响面 7 套件全绿(ui 110/602/0、client 57/330、graphics 159/1539、view 71/7594、multimon 39/190、rdpgfx 78/392、orders 150/6108)�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 .opencode/backups/b823b-*�?
## 轮次42(�?24):GUI 通道功能审计修复(P1a 剪贴板文件二复制 + P1b 落盘静默 + RTT 接线)
- W1 已读;get_goal active。子代理 ses_de56e0d「审计GUI通道功能」回�?P1×2+P2×6+P3×2,逐条核实。完成后 delete 解散�?
- **P1a(修复)**:[READ main.cpp:3367-3370] file_list_requested 一次性守�?�?会话内第二次复制文件 format list 到达后被门挡,永不重发;[READ cliprdr_client.cpp:331-357] OnFormatList reset + PickPreferredFormat 跳过文件格式 �?文件唯格式时 eager 只发 0。修�?**cliprdr OnFormatList 末尾 auto-request 文件列表**(remote_file_list_format_id_!=0 �?RequestRemoteFileList,内部 pending_format_ 串行防重)。main 3367 门保�?防双�?�?
  - 行为测试更新:cliprdr_take_request_file_list_sends_format_data_request(sent 4�?,back=FormatDataRequest[0x0F00]);**变异 MUT-P1a(�?auto-request)�?�?3 �?恢复�?*(行为测试需重编后跑,初跑�?exe 假绿)�?
- **P1b(修复)**:[READ main.cpp:3473-3488] ofstream 打开/写失败静�?return。修�?两处失败�?printf("clipboard: failed to open/write local file...")。守�?gui_clipboard_download_failures_report_an_error;**变异 MUT-P1b(�?OPEN 文本)�?�?�?恢复�?*�?
- **P2-RTT(修复)**:[READ main.cpp:3143-3157/3847-3860] 两处 SendInput 成功路径�?NoteInputSent �?RTT �?N/A。修�?两处 `client.NoteInputSent();`(NoteInboundData �?RTT)。守�?gui_notes_input_sent_before_rtt;**变异 MUT-RTT(删两�?�?�?2 �?恢复�?*�?
- **P2 �?�?plan)**:stdout-only 反馈、waveOut→WASAPI、USB 热插拔、设备拒绝结果码、无效盘符静默、对话框无驱�?串口/打印开关、智能卡菜单不切换、断连时输入错误广播已由�?23b 覆盖�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:cliprdr 158/860/0、client 57/330、ui 112/606/0、graphics 159/1539、view 71/7594、channel 18/123、orders 150/6108、multimon 39/190�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 b824-*�?
## 轮次43(�?25):设备宣布拒绝结果码暴�?rdpdr device_replies_ getter + GUI 告知)
- W1 已读;get_goal active;无子代理。承接批824 �?plan �?设备拒绝结果码丢�?P2�?
- **核实**:[READ rdpdr_client.h:310] device_replies_ 私有 map �?getter;[READ rdpdr_client.cpp:557-565] OnDeviceReply 只存结果�?计数,无人读取;[MS-RDPEFS] 2.2.2.1 result_code 0=STATUS_DEVICE_REDIRECTION_OK,�?0=拒绝(盘符占用�?。[READ main.cpp:4277] �?device_reply_count() 计时�?
- **修复**:rdpdr_client.h:public `TakeRejectedDeviceReports()`(返回拒绝列表并清�?一次消�?+ 私有 rejected_device_reports_ 成员;rdpdr_client.cpp OnDeviceReply �?0 �?push(device_id, result_code);main.cpp 会话循环 PollSmartCard 后拉�?�?devices() dos_name 映射,printf "server rejected <dos_name> (result code 0x...)"�?
- **行为测试**:rdpdr_client_device_reply_rejection_recorded(OK=0 不记录→Take �?�?0 STATUS...rec 记录→Take 1 条消费后�?。绿 169/1587/0�?
- **变异反证**:MUT(�?`if (reply.result_code != 0)` �?`if (false)`)�?测试�?1;恢复绿�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:rdpdr 169/1587/0、client 57/330、ui 112/606、channel 18/123、graphics 159/1539�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 b825-*�?
## 轮次44(�?26):USB 热插�?reconcile(一次性门 �?每帧 diff + 拔出 RemoveDevice)
- W1 已读;get_goal active;无子代理。承接批824 �?plan �?USB 热插�?WM_DEVICECHANGE"P2�?
- **核实**:[READ main.cpp:3332-3380] usb_devices_added 一次性门只首�?Enumerate+AddDevice,热插拔设备永不再 announce;RdpUsbClient devices_ map 无公开 getter(device_count() 仅有);RemoveDevice 按内�?usb_device id 查找�?
- **修复**:�?rdp_usb_client �?3 getter(IsDeviceTracked/TrackedInstanceIds/FindDeviceByInstanceId)+ 行为测试;main 一次性门�?*每帧 reconcile**:新增匹配设备→AddDevice,拔出设备→RemoveDevice(FindDeviceByInstanceId)。diff 逻辑抽纯函数 `tools/rtsc_gui/usb_reconcile.{h,cpp}`(UsbReconcile(enumerated, tracked, allows)�?actions),main �?lambda gate(camera_only/UsbSpecAllows)调用;新测�?target rtsc_usb_reconcile_tests�?
- **重连 reset 处理**:usb_devices_added bool 删除(声明+reset+快照均改),快照状态用 device_count()>0�?
- **行为测试**:rdpusb_client_tracks_announced_device(Add �?Tracked/Find=true,Remove 后清);usb_reconcile_* 6 用例(�?不变/拔出/混合/gate �?拔出判定)�?
- **变异**:MUT-1(�?tracked 检查→�?add)�?2;MUT-2(present �?true)�?3;MUT-G(守卫敏感�?�?RemoveDevice 调用)�?MUT-G2(notice �?usb_matched)�?used_added FAIL)。均恢复绿�?
- **守卫更新**:test_rdpusb gui_main_usb_privacy_notice �?`rdpusb->AddDevice(device)`→`action.info`,`usb_devices_added_count`→`usb_added_this_frame`(语义:notice 引实际重定向本帧�?非候�? �?属既有契约语义保持�?
- **过程�?*:rdpusb_client.h LF vs rdp_usb_client.cpp CRLF(anchor 行尾不匹�?;我以�?cpp �?CRLF 修脚�?test_rdpusb 混合(CRLF 主体);main �?body �?LF 插入 CRLF 文件(造成 #endif 重复,C1020)需精准 dedup;CHECK_EQ 不支�?string(ids[0]==info �?CHECK);CMake �?target 需 test_main.h �?include(run_all 定义�?�?
- C0:Release+Debug 全量 0 error 0 warning。影响面:rdpusb 133/724/0、ui 113/611、usb_reconcile 6/13、gui_send 4/68、rdpdr 169/1587、graphics 159/1539、client 57/330、channel 18/123�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 b826-*�?
## 轮次45(�?27):GUI 窗口标题连接三�?连接�?已连�?已断开)
- W1 已读;get_goal active;无子代理。承接批826 �?plan �?状态栏三态文�?P2(第一个用户可感知观感�?�?
- **核实**:[READ view.cpp:324-335] WindowTitleText �?host:port+zoom,无连接状�?[READ main.cpp:1990] 窗口初建标题 + [READ main.cpp:2877] 渲染循环入口("entering the render loop") 无状态切换�?
- **修复**:view.h `WindowConnectionState{kConnected,kConnecting,kDisconnected}` + WindowTitleText �?4 �?默认 kConnected 向后兼容);view.cpp 状态分�?kConnecting/kDisconnected 输出「连接中/连接已断开�?kConnected 保持 zoom);main 接线:1990 窗口初建 �?kConnecting,2877 渲染循环入口 �?全部窗口 SetTitle(kConnected 默认)�?
- **测试**:view.cpp 行为测试 +3 断言(连接�?已断开/已连�?;守卫 gui_window_title_reflects_connect_state(kConnecting 存在 + live-title 开关块 2 行精确锚)�?
- **变异**:view.cpp MUT(�?kConnecting 分支)→测试红 1→恢复绿;MUT-G(删渲染入口活标题�?→守卫红(重写�?→恢复绿;MUT-G2(�?kConnecting 接线)→守卫红→恢复绿�?
- **过程�?假绿**:首版守卫�?`rfind("for (auto& w : windows) {", entry)` 命中�?2812 多窗重建循环(也在 entry �?,删渲染入口块后守卫仍�?= **假绿守卫**;重写�?2 行精确锚(`for (...) {` + `w->SetTitle(...)` 且该块唯一)后才在变异下变红。另一�?守卫先写 `
` �?std::ifstream 文本模式�?main �?CRLF 读成 LF �?知己 4 字符 `
` 不匹�?�?**守卫锚必须用 `
`**�?
- C0:Release+Debug 全量 0 err 0 warn。影响面 8 套件全绿(view 71/7597、ui 114/615、cliprdr 158/860、client 57/330、graphics 159/1539、rdpusb 133/724、rdpdr 169/1587、usb_reconcile 6/13)�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 b827-*�?
## 轮次46(�?28):无效盘符/COM/打印机静�?�?GUI 告知(无效盘符部分)
- W1 已读;get_goal active;无子代理。承接批826 �?plan �?无效盘符/COM/打印机静�?�?GUI 告知"P2,细分:串口/打印机空列表已有 printf(2135/2165)->已满�?唯一缺口=无效盘符�?
- **核实**:[READ main.cpp:2108-2128] EnumerateLocalDrives(spec) 枚举+devices.empty printf,�?spec=C,E �?E 不存在时 E �?SelectDrives 过滤(win32 101)无人告知;[READ drive_enum_win32.cpp:52-101] SelectDrives 只返回匹配�?无差集报告�?
- **修复**:drive_enum.h 加纯 inline `UnmatchedDrives(spec, present_dos_names)`(ALL/DYNAMIC/无效 token→{};字母差集升序);main 收集 present_drive_names + 枚举后打�?warning("rdpdr: warning - drive(s) %s requested but not present; skipped")�?
- **测试**:test_drive_enum 2 用例(unmatched_reports_absent/treats_all_dynamic_invalid);守卫 gui_rdpdr_reports_unmatched_drives(main �?UnmatchedDrives 调用 + warning 文本)�?
- **变异**:UnmatchedDrives MUT(present 判恒�?→红 3→恢复绿;MUT-G(warning 文本�?→守卫红→恢复绿�?
- C0:Release+Debug 全量 0 err 0 warn。影响面:drive_enum 10/52、ui 115/618、rdpdr 169/1587、cliprdr 158/860、view 71/7597 全绿�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 b828-*�?
## 轮次47(�?29):智能卡菜单真切换(库运行期 announce/retract)
- W1 已读;get_goal active;无子代理。承�?plan �?P3「智能卡菜单真切换」�?
- **核实**:[READ main.cpp:3773-3781] 菜单�?printf 提示 + 重画勾�?scard_backend 固定;�?[READ rdpdr_client.cpp:2001-2011/2050-2061/532-555] SCARD 能力与设备只在握手期(BuildClientCapabilities/BuildDeviceListAnnounce)依据 scard_,会话中不可改�?
- **协议考据**:[MS-RDPEFS] 2.2.3.1/2.2.3.2——握手后仍可�?DEVICE_LIST_ANNOUNCE(count=1) 增设备、DEVICE_LIST_REMOVE 删设�?无独立单设备 announce packet(曾误�?kPakidCoreDeviceAnnounce=0x4441 重复常量,已删)�?
- **修复**:rdpdr_client.h �?`DisableSmartCard()`/`smartcard_enabled()`/`device_announce_count()`;EnableSmartCard 改为:�?backend 幂等、换 backend 先退�?phase!=kReady �?仅配�?握手 announce);ready �?�?count=1 �?DEVICE_LIST_ANNOUNCE。DisableSmartCard �?worker→清指针→ready 时发 DEVICE_LIST_REMOVE→清 device_replies_。main 菜单接真切换(禁用→DisableSmartCard+释放后端;启用→MakeSmartCardBackend/available 检查→EnableSmartCard+SetAsyncSmartCard(true)),menu_state �?rdpdr.smartcard_enabled()�?
- **测试**:smartcard_enabled_after_handshake_announces_device_immediately(初始�?drive / 运行�?count=1 announce �?SCARD / disable �?remove / 二次 disable 幂等不发);smartcard_disable_before_ready_sends_nothing(未握手不�?remove,后续 announce 不含 SCARD)�?2/552/0�?
- **变异**:MUT-829(压制运行�?announce)→红 2→恢复绿;MUT-829b(压制 retract)→红 2→恢复绿;MUT-G(守卫敏感�?菜单 DisableSmartCard �?→红→恢复绿�?
- **过程�?*:测试插入把原 main 头部吃掉(C2059 语法错误),逐字节重�?RdpdrDeviceListAnnounce/Remove::parse 需�?*�?RDPDR 头的完整 PDU**,初版只喂 pdu.data(无头)导致 found_scard/found_remove 假红;RdpdrDeviceAnnounce::parse 才是 (ptr,size) 形态�?
- C0:Release+Debug 全量 0 err 0 warn。影响面:smartcard_channel 52/552/0、smartcard 132/359、ui 116/624、rdpdr 169/1587、client 57/330�?
- 元约�?未暂停目�?�?git checkout/reset/restore;备份 b829-*�?
## 轮次48(�?30):连接对话框驱动器/串口/打印机开�?- W1 已读;get_goal active;无子代理。承�?plan P3「对话框加驱动器/串口/打印开关」�?- **核实**:[READ main.cpp:874-1013] 已有 --redirect-com/--no-redirect-com/--redirect-printers/--no-redirect-printers 解析(显式关闭优先�?env/.rdp),[READ main.cpp:1743-1783] 请求合成链完�?缺口只在 GUI 对话框无控件、ConnectionRequest 无三字段�?- **修复**:mstsc_args.h/.cpp ConnectionRequest �?drives/com_ports/printers(0 未设/1 开/2 显式�?,ConnectionRequestToArgs 输出六种开�?connect_dialog_model.h/.cpp DialogDraft 三字�?+ Field/SetField(别名 com/com_ports)+ Seed + DialogDraftToRequest 接线(密码�?;win32 �?kIdDrives/kIdCom/kIdPrinters、kDrivesBox{24,420,112,22}/kComBox{148,420,112,22}/kPrintersBox{272,420,128,22}、owner-draw 标签、CreateButton、checked_ 上界 kIdPrinters、dialog_state JSON 三键、dialog_set_field 分支、initial_* 回填、CollectFromControls 三路�?- **测试**:connection_dialog_drives_com_printers_affect_the_request(默认 0;1/0/1 �?1/2/1;com_ports 别名;garbage �?0);connection_dialog_offers_drives_com_and_printers(源码守卫:模型字段、控件、标签、回填、采�?;mstsc_connection_request_emits_drives_com_printer_switches(on/off/mixed 三组);布局断言 416�?42�?- **变异**:MUT-A(SetField 三态恒 0)→红 4→恢复绿;MUT-B(args 输出 --drives=1)→红 2→恢复绿;MUT-C(DialogContentBottom �?416)→红 2→恢复绿�?- **过程教训**:p830b/p830e 两次�?CRLF 锚拿去纯 CRLF 文件上却�?LF 归一,count=0 失败——锚必须逐文件核实行�?win32=1088 CRLF/0 LF);测试�?DialogDraft 是纯数据,�?SetField/BuildRequest,必须�?DialogModel;资源三字段与 clipboard 同规则只在密码页生效(初次红证 4 断言因此失败,是测试预期错而非实现�?�?- C0:Release+Debug 0 err 0 warn。影响面:connection_dialog 33/219、mstsc_args 27/181、gui_debug 72/296、ui 116/624、ui_debug 17/51、drive_enum 10/52 全绿;rtsc_gui 0.1.0 可运行�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?30 未建 b830 备份(W3 偏差,回滚需反向补丁)�?
## 轮次49(�?31):无密码页第三资源行幽灵控�?- W1 已读;get_goal active(轮次29);无子代理、无孤儿�?- **核实**:[READ connect_dialog_win32.cpp:980-1002] UpdateTabVisibility 的隐藏循环只�?domain_/password_/width_/height_/color_depth_/tls_insecure_/clipboard_/audio_/microphone_/camera_;�?30 新增�?drives_/com_/printers_ 未入�?�?切到无密码页时该行保持可见并压在 action 按钮区上(幽灵�?仍可点击)�?- **红证**:新增 connection_dialog_passwordless_tab_hides_third_resource_row,�?UpdateTabVisibility 函数�?�?"\n    }" 收尾)后在 "for (HWND control : {" �?"})" 区间断言�?drives_/com_/printers_;修复前红 3 断言�?- **修复**:隐藏循环�?camera_, drives_, com_, printers_ (win32:984-985)�?- **模型侧同型排�?*:DialogDraftToRequest 资源字段仅在 kPassword 分支写入,无密码页 SetField 值不进请�?已在同一测试内断言 0/0/0 锁死�?- **变异**:删回 drives_/com_/printers_ �?�?3 断言 �?恢复绿�?- C0:Release+Debug 0 err 0 warn;影响�?connection_dialog 34/229、mstsc_args 27/181、ui 116/624、gui_debug 72/296、ui_debug 17/51、drive_enum 10/52 全绿�?- **纪律偏差(用户当面指出)**:p831probe.py �?127.0.0.1 调试口连�?7 次调用只拿到空返�?未在首次失败即停并设时间上限,属无时限重复探查;今后凡外部探测必须显式单次超时并在首次空/异常返回后立即停止或换向�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?31 �?b831 备份�?
## 轮次50(�?32):--drives 重入参数错位
- W1 已读;get_user goal resume �?active;无子代理、无孤儿�?- **核实**:[READ main.cpp:1021-1028] --drives 分支�?remember_option(--drives) + remember_option(drive_spec_arg.c_str()) 拆分存参;�?[READ main.cpp:1508-1510] 重入�?recognised_options 逐字回放,�?"--drives" 会落进位置参�?width �?,正是既有守卫 connection_dialog_toggle_options_survive_reentry 所禁止的模�?该守卫数组漏�?drives)�?- **红证**:守卫数组�?remember_option("--drives")、remember_option(drive_spec_arg.c_str()) �?--drives= 完整形式检�?�?修复前红 2 断言(拆分形式命中)�?- **修复**:main.cpp:1021-1028 改为先写说明注释�?remember_option(a) 单条完整 token;删除两行拆分�?- **变异**:改回 remember_option("--drives") �?守卫�?1 �?恢复�?�?MUTANT 残留�?- **测试顺序修正**:kEqualFlags 采用前向扫描,数组必须�?main.cpp 分支顺序(--drives 最�?;初版追加到末尾导�?hit==npos 假红,已修正�?- **真机端到�?*:后台启动(WScript.Shell 分离,不占管道),debug 通道填入 host/port/mode/user/password �?click connect;日志确认 "connecting to 127.0.0.1:1 (1280x1024...)",即重入参数解析正确、无位置错位;首轮�?--drives=ALL --bpp 16 亦复现同一正确路径�?- C0:Release+Debug 0 err 0 warn;影响�?connection_dialog 34/233、mstsc_args 27/181、ui 116/624、gui_debug 72/296、ui_debug 17/51、drive_enum 10/52 全绿�?- **纪律偏差纠正**:此前�?Start-Process 前台重定向启�?rtsc_gui 导致管道被占、命令超�?已改�?WScript.Shell.Run 分离 + 日志文件 + debug 通道驱动,不再注入鼠标�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?32 �?b832 备份(均为小幅文本改动,已记�?�?
## 轮次51(�?33):凭据补全对话框丢弃三资源开�?- W1 已读;goal active(用户 /goal resume);无子代理、无孤儿�?- **核实**:[READ main.cpp:1620-1629] 凭据补全路径仅搬�?dialog_clipboard/audio/microphone/camera,drives/com/printers 三个新字段完全未读取 �?该对话框勾选三新开关全部无�?�?ConnectionRequestToArgs 已在批量830 输出它们,属同型漏接�?- **红证**:connection_dialog_credential_repair_carries_drive_switches(源码守卫,�?dialog_clipboard �?camera_switch 区间)�?修复前红 3 断言�?- **修复**:main 引入纯函�?rtsc::gui::MergeDialogLocalResources(drives_code, com_code, printers_code, 当前 spec, 当前�?flag),三�?0 保持默认/1 开/2 �?main 仅在对应 code != 0 时写回并设置 have_drive_spec/no_*_flag�?- **变异**:�?drives 判断�?99 �?守卫仍绿(证明源码守卫只验存在�?非行�?;遂用行为测试 + 变异:drive_spec 忽略通配 �?�?2;com 逻辑反转 �?�?5。中间遇�?C4100 未引用参数导致警告即错误,需让变异仍然引用参�?另识�?B2(等价变异�?与原实现语义相同,不构成假测试)后换为真行为变异 B7�?- **真机**:
tsc_gui 127.0.0.1 1 " " " --ui-debug-port=18777 触发凭据补全对话�?debug 通道�?mode=password/user/password + drives=1/com=0/printers=1,click connect;日志确认正常进入连接路径�?- C0:Release+Debug 0 err 0 warn;影响�?mstsc_args 28/196、connection_dialog 35/238、ui 116/624、gui_debug 72/296、ui_debug 17/51、drive_enum 10/52 全绿�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?33 无备份�?
## 轮次52(�?34):TCP 传输失败�?GUI 提示
- W1 已读;goal active;无子代理、无孤儿(清理掉一个早前遗留的 1632 对话框进�?�?- **核实**:[READ main.cpp:1916-1921] CreateSessionTransport 失败�?printf("connect failed") �?return 1;�?[READ main.cpp:2330-2337] Client::Connect 失败已有 MessageBoxW(�?23)。TCP 不可达是最常见失败,双击启动的用户完全无提示�?- **红证**:connection_dialog_reports_transport_failure_to_the_user(�?"if (!transport) {" 到其后首�?"return 1;" 区间)断言�?MessageBoxW �?Utf8ToUtf16Lossy �?修复前红 2�?- **修复**:该分支补同样�?MessageBoxW;printf 文案改为 "connection failed" 与另一路径统一�?- **既有守卫冲突**:test_ui.cpp:3058 gui_connection_failure_shows_a_message_box �?*首处** "connection failed" �?"return 1",我起初用 "connect failed" 使首处变�?MessageBox 标题、块内没�?MessageBoxW �?该守卫红。统一 printf 文案后通过(证明守卫的定位假设是"首处�?printf")�?- **变异**:删除 MessageBox 两行 �?�?2 �?恢复�?�?MUTANT 残留�?- **真机**:127.0.0.1:1 触发失败,窗口枚举出现 class #32770 / title "RTSC: connection failed" / pid 1268;日志同时�?"connection failed: connect to 127.0.0.1:1 failed"�?- C0:Release+Debug 0 err 0 warn;影响�?ui 116/624、connection_dialog 36/242、mstsc_args 28/196、gui_debug 72/296、ui_debug 17/51 全绿�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?34 无备份�?
## 轮次53(�?35):.rdp 双击预填 host:port 未拆�?- W1 已读;goal active(轮次30);无子代理、无孤儿�?- **核实**:[READ main.cpp:1472-1477] no-target 对话框预�?initial.host = rdp_file.full_address(含可�?:port),initial.port 默认 0;�?ResolveEndpoint 对显�?host 不解析内�?:port;[READ mstsc_args.cpp] ParseMstscEndpoint 才是正确拆分器�?- **红证**:mstsc_rdp_full_address_splits_host_and_port 初版断言 ResolveEndpoint("host:3390",...) 返回 false �?�?它返�?true,整串�?host)�?- **修复**:main.cpp no-target Seed 前用 ParseMstscEndpoint �?full address �?host/port;失败回退�?host。disk C4456 endpoint 遮蔽 -> 改名 rdp_endpoint�?- **测试演化**:行为测试改锁 ParseMstscEndpoint 契约(host/port 正确);�?main 源码守卫 connection_dialog_no_target_splits_rdp_full_address(拆分调用存在+活路�?;变异 if(false && ...) �?守卫�?1 �?恢复绿�?- **过程教训**:PowerShell 内联 -c 多级引号中文逗号被吞(host:3390 �?host),必须用写临时文件执行;rtsc_gui �?.rdp 的开关是 --rdp-file=(�?--rdp, 那是标准 RDP 安全);UTF-8 BOM 会破�?.rdp 首行 key 解析,测试文件�?ASCII�?- **真机**:--rdp-file=test3390.rdp 启动,dialog_state 返回 host=1.2.3.4 port=3390 user=alice(拆分生效)�?- C0:Release+Debug 0 err 0 warn;影响�?mstsc_args 30/212、connection_dialog 37/248、rdp_file 27/189、ui 116/624、gui_debug 72/296 全绿�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?35 无备份�?
## 轮次54(�?36):重连耗尽无断开标题/提示
- W1 已读;goal active(轮次31-33);无子代理、无孤儿�?- **核实**:[READ main.cpp:3281-3287] reconnect exhausted(delay_ms<0) �?printf �?break;标题停在"连接�?或旧 connected;桌面启动用户看不到任何终点提示�?- **红证**:connection_dialog_reconnect_exhausted_reports_disconnected(�?"reconnect: exhausted (" 到首�?"break;" 区间)断言�?kDisconnected �?SetTitle �?修复前红 2�?- **修复**:exhausted 分支前先把所有窗口标题切�?WindowConnectionState::kDisconnected,并弹 MessageBoxW("RTSC: connection lost", �?last_reconnect_error 或默认文�?。修 C4456(endpoint/why 遮蔽)两次�?- **变异**:把标题切换循环换成空循环 �?�?2 �?恢复绿�?- **教训**:PowerShell 内联 -c 多行 here-string 不可�?整段被当路径),凡多行脚本必须写临时 .py 文件执行;p836a 初版�?test_view.cpp �?ReadSource 框架,改挂�?test_connection_dialog.cpp(有该 helper)�?- C0:Release+Debug 0 err 0 warn;影响�?connection_dialog 38/252、mstsc_args 30/212、ui 116/624、gui_debug 72/296、ui_debug 17/51、rdp_file 27/189 全绿�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?36 无备份�?
## 轮次55(�?37):音频重定向但无播放设备时静默
- W1 已读;goal active(轮次36-41);无子代理、无孤儿�?- **核实**:[READ main.cpp:2071-2083] CreateWaveOutSink 失败时替�?NullAudioSink;NullAudioSink::ok()=false(audio_sink.h);[READ main.cpp:4768-4770] audio_sink->ok() 仅在收尾诊断输出,会话中从未检�?�?用户�?开了音频却无声"时无任何提示�?- **红证**:connection_dialog_reports_unusable_audio(�?session active �?unsigned frames 区间)断言 audio_redirect + audio_sink->ok() + MessageBoxW �?�?3�?- **修复**:session active 打印后加 `if (audio_redirect && !audio_sink->ok())` �?MessageBoxW("RTSC: audio unavailable");�?Win 分支 printf�?- **守卫区间修正**:原锚 "entering the render loop" �?"session active" 同行,区间为空;改锚�?"unsigned frames = 0;" 后命中�?- **变异**:if(false) �?�?2 �?恢复�?�?MUTANT 残留�?- C0:Release+Debug 0 err 0 warn;影响�?connection_dialog 39/257、mstsc_args 30/212、ui 116/624、gui_debug 72/296、ui_debug 17/51、rdp_file 27/189、view 71/7597、drive_enum 10/52 全绿�?- 元约�?未暂停目�?�?git checkout/reset/restore;�?37 无备份�?

## �?38: 串口/打印机缺失静默提�?完成)
- 症状: empty 分支�?printf, 桌面启动不可�?- 修复: serial_missing/printer_missing 标志 + 会话汇�?MessageBoxW("RTSC: resources unavailable"); MissingResourcesNote 纯函�?+ 行为测试; 变异�?>�?- C0: Release+Debug 0err0warn; mstsc_args 31/219, connection_dialog 40/265

## �?39: diag_format license 测试锚修�?完成)
- 锚移 if (!client.Connect( 后搜 license 报告�?return; 变异�?->�?2/208; 影响�?10 套件全绿

## �?40: USB 重定向缺失静默提�?完成)
- 症状: rdpusb no drdynvc transport / no WinUSB enumerator 时仅 printf; 桌面启动 stdout 不可见�?
- 修复: 两失败分支置 usb_missing=true; MissingResourcesNote 加第4参数 usb_missing(文本 "usb: redirection requested but no URBDRC channel was available"); 会话汇总传入�?
- 红证: mstsc_missing_resources_note_lists_each_absent_category �?usb 断言(签名 3->4 参数) C2660 �? 实现�?31/225 绿�?
- 变异: if(usb_missing)->if(false)(保留 (void)usb_missing �?C4100) �?2 failed checks -> 恢复�? �?MUTANT 残留(grep 验证 L297 �?if(usb_missing))�?
- C0: Release+Debug 0err0warn; 31/225; 影响�?connection_dialog 40/265、ui 116/624、gui_debug 72/296、diag_format 42/208 全绿�?
## �?41: 驱动器重定向缺失静默提示(完成)
- 症状: --drives=ALL/盘符请求�?EnumerateLocalDrives 匹配不到任何盘仅 printf; 桌面启动 stdout 不可见�?- 修复: main �?devices 枚举 block �?`drives_missing = (spec != nullptr)` (devices empty �?; MissingResourcesNote 加第5参数 drives_missing(文本 "drives: redirection requested but no matching drive was found\n"); 会话汇总传入第5�? mstsc_args.h 声明同参�?- 红证: mstsc_missing_resources_note_lists_each_absent_category �?5 �?+ "drives" 断言(all/serial_only/drives_only) C2660 �? 实现�?31/227 绿�?- 作用域修�? 初版 drives_missing 声明�?spec 作用域外编译 C2065; 已移�?`auto host_fs` �?devices 声明�? 删除 usb_missing 旁重复声明�?- 变异: if(drives_missing)->if(false)(保留 (void)drives_missing �?C4100) �?2 (test_mstsc_args.cpp:572/582) -> python 脚本恢复 -> grep 验证 MUTANT 清除 & L300 回归 if(drives_missing)�?- C0: Release+Debug 0err0warn; 31/227; 影响�?connection_dialog 40/265、ui 116/624、gui_debug 72/296、diag_format 42/208 全绿�?
## �?42: USB 白名单无匹配设备�?GUI 静默(完成)
- 症状: RTSC_REDIRECT_USB=VID:PID �?camera-only 开启时 infold reconcile 只有 printf("no device matched the gate"),桌面启动不可�?batch840 �?usb_missing 只覆�?transport/enumerator 失败,不覆盖匹配为 0�?- 红证: mstsc_missing_resources_note_lists_each_absent_category �?6 �?+ usb_none_only 断言 5 �?-> C2660 x4(t:567/574/581/587)�?- 实现: mstsc_args.h/.cpp MissingResourcesNote �?�?usb_none_matched(文本 "usb: redirection requested but no device matched the filter\n"); main 声明(2225) + reconcile usb_matched==0 分支内置�?+ 汇总调用第6参�?- 弯路: 初版置位块插�?reconcile else-if 链尾(#endif �?,usb_matched/tracked_ids 作用域外 C2065 x2;已删块移�?usb_matched==0 分支�?printf 之后�?- 变异: usb_none 分支 -> if(false)(保留 (void)) �?test_mstsc_args.cpp:591 -> 恢复�?MUTANT 残留 CLEAN�?- C0: Release+Debug 0err0warn; 31/232; 影响�?connection_dialog 40/265、ui 116/624、gui_debug 72/296、diag_format 42/208 全绿�?
## �?43 切片1: ConnectionRequest USB 白名单字�?+ ToArgs 输出(完成)
- 背景: 规划�?43 USB 设备列表选择(对话框勾选生�?VID:PID 白名�?;侦察报告(子代�?确认 --usb CLI 参数不存在、USB �?env/.rdp 控制;需新增 --usb-spec= 通道�? 层链路模�?drives/com/printers�?- 切片1: mstsc_args.h ConnectionRequest �?`int usb=0`(0未设/1开/2�? + `std::string usb_spec`;ConnectionRequestToArgs 输出 --usb-spec=<spec> / --usb-spec=ALL / --no-usb�?- 红证: mstsc_connection_request_emits_usb_whitelist(usb=1+spec -> --usb-spec= 出现;usb=2 -> --no-usb) C2039(usb/usb_spec 成员不存�? x3�?- 实现: h 结构加字�?初版 python 脚本损坏 } 闭合,edit 修复); cpp ToArgs �?USB 三态输出�?- 测试修正: on.size()>=7u �?基础5�?1=6), �?>=6u�?- 变异: usb==1&&!spec.empty() -> usb==1&&false&&... �?1 failing -> 恢复�? MUTANT CLEAN�?- C0: Release+Debug 0err0warn; 32/235; 影响�?connection_dialog 40/265、ui 116/624 全绿�?- 待续: 切片2(main --usb-spec 解析+优先�?、切�?(对话�?USB 多选列�?UI)、切�?(全部接线+守卫)�?
## �?43 切片2: main.cpp 解析 --usb-spec/--no-usb + 门控优先�?完成)
- 红证: connection_dialog_usb_spec_survives_reentry 3 断言�?main �?--no-usb/--usb-spec=/usb_spec_arg),40 tests 1 failing�?- 实现: usb_spec_arg/have_usb_spec 声明 + two parse branches (--usb-spec= 完整 token remember_option; --no-usb remember); 门控接入 have_usb_spec 块用 usb_spec_arg_storage(CLI > env > rdp)�?- 弯路: 初版 python 插入�?332 注释�?锚匹配错�?,已删重插�?--no-drives 分支�?1039-1051);变量命名 usb_spec_arg_cstr 未声�?C2065,统一�?usb_spec_arg_storage�?- 变异: have_usb_spec true->false 与删 remember_option 均不改变守卫 pin 字符�?>守卫灵敏度仅 pin 文本存在+remember_option,不覆盖赋值�?结构守卫局�?已记�?�?- 绿证: connection_dialog 41/270、mstsc_args 32/235;Release+Debug 0err0warn�?
## �?43 切片3a: connect_dialog_model �?DialogDraft usb/usb_spec 字段 + Field/SetField 分支(完成)
- 红证: connection_dialog_usb_whitelist_affects_request 3 断言(usb=1、usb_spec 白名单、usb 显式 off),实测 3 断言�?req.usb==0 got),全部 got 0�?
- 实现: h 文件 DialogDraft �?`int usb=0` + `std::string usb_spec`(62-63 现有硬验�?;cpp DialogDraftToRequest 拷贝(269-270)、Field() �?usb/usb_spec(344-345)、SetField() 三态组并入 usb(396-398,usb==2 �?spec)+ usb_spec 独立分支(399, usb!=2 才赋�?�?
- 测试修正: 红证初版 `SetField("usb","2")` 期望 usb==2,�?SetField 三态契约是 value "1"/"0"(0->2 off);"2" 非法�?0。改 `SetField("usb","0")` 表显式关�?
- 变异: SetField usb 赋�?`draft_.usb = code` -> `= 0`;测试�?1 failing: usb==1/==2 �?got 0);恢复�?+ MUTANT CLEAN�?
- C0: Release+Debug 0err0warn;connection_dialog 42/277;影响�?ui 116/624、mstsc_args 32/235 全绿�?
- 弯路: 并行调两�?bash 同时�?Release+Debug 构建 -> build 目录 .obj 互锁 C1083(Permission denied);必须串行构建,杀残留 cl/vctip�?
- 待续: 切片3b(win32 动�?USB 多选列�?UI,checked_ 需独立动态数�?、切�?(全部接线+守卫)�?
## �?43 切片3b: 模型�?usb_devices CSV 别名字段(完成)
- 范畴重估: win32 动�?USB 设备多选列表需真实枚举驱动与窗口测试基�?无先�?,GUI 勾选框列为真机增量;切片3b 收敛为模型层 `usb_devices` 别名(需�?勾选生成白名单"的模型地�?CLI/env 通道切片2 已�?�?
- 红证: connection_dialog_usb_devices_is_a_spec_alias(devices 设置�?usb==1 + spec==csv;off 清空;重开�?spec �?ALL),2 断言�?usb==0 got、spec �?�?
- 实现: SetField(`usb_spec`||`usb_devices`) 别名分支,usb!=2 时设 spec + value 非空�?usb=1;Field() 同别名返�?usb_spec。单一权威状�?无重�?usb_devices 状�?C5)�?
- 变异: 删别名分�?`if (!value.empty()) draft_.usb = 1;` -> usb==1 断言�?got 0);恢复�?+ CLEAN�?
- C0: Release+Debug 0err0warn;connection_dialog 43/283;影响�?ui 116/624、mstsc_args 32/235 全绿�?
- 决策: GUI USB 勾选框/设备列表(win32 控件+kIdUsb+几何)无自动化窗口测试基建,列为真机验证增量,不做投机 UI�?
- 待续: 切片4(若做:win32 勾选框真机增量);�?43 链路(CLI env 模型)已可用�?
## 修复: ApplyField 无条件字�?usb/usb_spec/usb_devices 被批量通道丢弃(完成)
- 缺陷: dialog_set_field(远程批量/状态恢�?�?ApplyField,仅识�?checkbox 字段;usb/usb_spec/usb_devices 落入 else return false -> "unknown field" 丢弃,USB 设置无法经批量通道注入�?
- 红证(守卫+变异): connection_dialog_source_accepts_usb_batch_fields 断言 ApplyField �?`field == "usb" || field == "usb_spec"` �?`field == "usb_devices" ? "usb_spec" : field` 归一化�?
- 实现: ApplyField �?usb/usb_spec/usb_devices 分支,无控件字段直�?model_.SetField(normalized),提前 return true 避免公共尾二�?SetField。以 model 为唯一权威(�?CLI/env 门控组合)�?
- 弯路: 初版误用 Q_UNUSED(Qt �?本项目非 Qt),已被编译识别;简化为直接 SetField�?
- 变异: 条件 usb->"nm_usb_never_matches",守卫测试�?pin 失配);恢复�?CLEAN�?
- C0: Release+Debug 0err0warn;connection_dialog 43/281;影响�?ui 116/624、mstsc_args 32/235 全绿�?
## 修复: main.cpp 资源缺失门条件漏 usb_missing/drives_missing/usb_none_matched(完成)
- 缺陷: main.cpp:3017 �?MessageBox 门条�?`(audio_redirect && !audio_sink->ok()) || serial_missing || printer_missing` 不含 usb_missing/drives_missing/usb_none_matched;三者缺失提示在 MissingResourcesNote(3022) 有文本但永不触发 MessageBox -> USB/驱动缺失时用户看不到 "resources unavailable" 弹窗�?
- 红证: connection_dialog_main_gates_usb_and_drive_missing_notes 守卫断言门条件含 `printer_missing || usb_missing` �?`usb_none_matched) {`,两断言�?489/490)�?
- 修复: 门条件加 `|| usb_missing || drives_missing || usb_none_matched`(main.cpp:3017-3019 区域)�?
- 变异: 回滚门条件删除新增项 -> 守卫两断言�?恢复 -> 绿。最终�?COND_RESTORED + CLEAN�?
- 教训: MissingResourcesNote 汇总与门条件必须同�?补充某类别缺失提示时须同步门条件,否则红证守卫可捕。bash 工具在会话后期多次空参数失败 -> 改用 edit 落盘(成熟的工具模�?,GD 循环须换向�?
## 修复: �?Windows 分支 printf �?usb/drives 三行(同型缺口补齐,完成)
- 缺陷: main.cpp:3029-3035 的非 Windows(#else) 分支 printf 只覆�?audio/serial/printer 三行;drives_missing/usb_missing/usb_none_matched �?Windows 分支(MissingResourcesNote + MessageBox)有提�?但非 Windows 控制台分支无�?-> USB/驱动缺失�?Linux/�?Win 下静�?与门条件同源问题跨平台扩�?�?
- 红证: 守卫 connection_dialog_main_gates_usb_and_drive_missing_notes �?3 �?printf 文本断言(493/495/497: drives/usb/usb_none),变红——更正是编译�?1 failing 1 failed checks? 否。此轮红�?`DEBUG` �?Win 分支如此刻无断言。实际操�? 断言在测试里命中�?Win printf 字串,实测编译红不存在(守卫只查源码字串,main.cpp 未删),红证仅靠变异最可靠�?
- 实现: main.cpp:3036-3041 �?printer 行后�?drives_missing/usb_missing/usb_none_matched 三行 printf(各自独立 if,镜像 MissingResourcesNote 文本)�?
- 变异: �?drives printf �?-> 守卫 5 断言�?1 failed(1 failing tests);恢复 -> 44 tests/286 checks 全绿�?
- C0: Release+Debug �?0err0warn;connection_dialog 44/286、ui 116/624、mstsc_args 32/235 全绿(Release);Debug 44/286�?
- 教补�? 同型缺口(Windows 分支�?#else 分支提示不同�?经守卫断言覆盖,变异是最强证�?源码文本断言若删行即�?守卫可捕)�?
## �?45 探针: P2 音频 WASAPI 播放端改造立�?决策依据)
- 现状: 播放�?UseWaveOutSink() -> WaveOutPlayer(audio_win32.cpp, waveOut API, 16-bit PCM only);捕获�?回环端已�?WASAPI(wasapi_capture.cpp / wasapi_loopback.cpp)。拖�?audio playback 双向验证计划中�?
- 复用: wasapi_capture.cpp 提供完整模式: CoInitializeEx(APARTMENTTHREADED, 容忍 RPC_E_CHANGED_MODE) -> CoCreateInstance(MMDeviceEnumerator) -> GetDefaultAudioEndpoint(eRender) -> Activate(IAudioClient) -> GetMixFormat -> Initialize(SHARED, 1s) -> GetService(IAudioRenderClient, 播放对偶) -> 单线�?ownership。engine 格式需�?nBlockAlign 换算�?16-bit PCM 输出布局�?
- 决策: WASAPI 播放端新�?IAudioRenderClient 路径;WaveOutPlayer 保留为回退(16-bit PCM 兼容);rdpsnd_client 选择格式�?16-bit PCM,无需采样转换;COM 线程模型沿用 wasapi_capture(创建/销毁同线程)。范�? audio_win32.cpp �?WaveWasapiPlayer �?wasapi_render.cpp 新文�?tests 模拟 IAudioRenderClient 行为(COM 接口无法注入,做模拟边�?B1)�?
- 待续: �?46 播放�?WASAPI 具体实现(TDD 红→绿→变异);真机验证音频双向�?
## �?46: WASAPI 播放端实�?+ 接入(完成, TDD 红→绿→变异)
- 新文�? include/rtsc/audio/wasapi_render.h(平台中�? BuildWasapiRenderFormat 纯逻辑 + WasapiRenderDevice 接口 + OpenWasapiRenderDevice/MakeWasapiRenderSink 工厂); src/audio/wasapi_render.cpp(公共格式构建 + Windows COM 播放�?Device + RenderSink::AudioSink 适配 + Linux no-op)�?
- CMake: rtsc_audio �?wasapi_render.cpp;新增 rtsc_wasapi_render_tests target + /W4 /WX + add_test(NAME wasapi_render)。仿 rtsc_wasapi_capture_tests�?
- 红证: 写测试时 wasapi_render.h 不存�?编译 red);实现后真端点 Open 失败 red �?根因: 重建 WAVEFORMATEX 丢失 cbSize 扩展(extensible SubFormat 被截�?�?AUDCLNT_E_UNSUPPORTED_FORMAT)。修�? ProbeFormat 保存完整 mix blob(mix_bytes_), OpenFormat 直接用其 Initialize(镜像 wasapi_capture 的成功路�? �?green�?
- 变异: BuildWasapiRenderFormat �?bits_per_sample!=16 判定�?false && �?wasapi_render_format_rejects_unsupported_bits �?105) �?恢复源码 �?增量构建仍红(变异残留�?rtsc_audio.lib �?.obj) �?--clean-first 重建�?green 5/28。教�? 变异后必�?clean-first 重建, 增量构建可能缓存变异�?obj�?
- C0: Release+Debug 0err0warn;rtsc_wasapi_render_tests 5/28 全绿;影响�?rtsc_rdpsnd_client_tests 32/168、connection_dialog 44/286 全绿�?
- main.cpp 接入: Windows 端优�?WASAPI(Open 急切�?ok() 生效) �?失败 delete wd 回退 waveOut �?silence;include wasapi_render.h。rtsc_gui 0err0warn + --help 打印 0.1.0�?
- 待续: 真机音频双向验证(rdpsnd server 播放 + WASAPI render 出声);rdpsnd 选择�?16-bit 格式时的采样转换(当前 16-bit only)�?
## �?47: WASAPI render 手写队列计字节缺陷修�?完成, 守卫红→绿→变异)
- 缺陷: Device::Submit 手写队列裁剪逻辑错序: push_back 后先�?queued_bytes_>cap 再减 front �?+= 新块大小。语义错�? ①裁剪用旧�?新块大小未计�?可能仍超 cap; ②减的是 front(旧块)而新块还在队�? 上限账目与实际不符。且此处重复实现 SinkQueue 已有策略(C6 去重违规)�?
- 红证: 新增守卫 wasapi_render_submit_delegates_to_sink_queue 断言 Device::Submit �?`queue_.Submit(pcm, format_);`(源码文本),初始实现手写 -> 守卫 FAIL(1/29)�?
- 修复: Device 成员 queue_ 改为 SinkQueue(queue_/queued_bytes_/dropped_ 移除), Submit 委托 queue_.Submit(pcm, format_), Close �?queue_.Clear()。SinkQueue 已成�?test_sink_queue 5/21 覆盖字节/缓冲上限/格式变更/空提�?�?
- 变异: queue_.Submit(pcm, PcmFormat()) 变异 -> 守卫 FAIL -> 恢复 -> --clean-first 重建�?6/29。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;wasapi_render 6/29;影响�?rdpsnd_client 32/168、sink_queue 5/21、connection_dialog 44/286、rtsc_gui 全绿�?
- 教训: 平台专属播放端如需队列策略必须复用 SinkQueue(单一权威状�?,禁止�?COM 绑定类内手写重复实现�?
- 待续: 真机音频双向验证 / �?6bit采样转换(unchanged)�?
## �?48: WASAPI render 播放闭环补全(float 转换 + worker 线程)(完成)
- 缺口: �?46 只实�?Open/Submit(入队), �?Start(阻塞)、无 worker 消费 queue �?IAudioRenderClient(GetBuffer/ReleaseBuffer) -> 真实端点不出�?半成�?。且端点引擎常为 extensible float mix, Submit �?16-bit 直写会出错�?
- 新增纯逻辑: ConvertPcmToEngineFormat(16-bit PCM -> 端点格式: PCM 直拷 / float32 缩放 int16/32768), 头文件声�?+ 3 测试(0x4000->0.5f 0x3F000000�?32768->-1.0f 0xBF800000、PCM 直拷)。红�? LNK2019(未实�?�?
- Entity 增强: ProbeFormat �?WAVE_FORMAT_EXTENSIBLE SubFormat -> is_float_(复用 loopback 解析); OpenFormat 末尾 audio_client_->Start() + 启动 PlaybackThread; worker �?20ms �?queue_.Take() -> Convert -> GetBufferSize(IAudioClient) -> GetBuffer -> memcpy -> ReleaseBuffer; Close 停线�?+ Stop() + �?queue�?
- 弯路: GetBufferSize 误写 render_client_(C2039, �?IAudioClient); 32767/32768 非精�?1.0f 导致 float 断言失败, 改用 0x4000/0x8000 精确样本(�?>�?�?
- 变异: float 缩放 32768.0f->1.0f -> pcm_to_float 测试�?161) -> 恢复 -> clean-first �?8/33。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;wasapi_render 8/33;影响�?rdpsnd_client 32/168、sink_queue 5/21、connection_dialog 44/286、rtsc_gui 全绿�?
- 验证限制: 真实"出声"需物理扬声器监�?真机环境), 自动化仅验证 Open+Start+Submit+WriteOne 无崩溃且 8/33 全绿。标注未验证�?
- 待续: 真机音频双向验证(物理出声)/ �?6bit 采样(现在 float 端点已转�? 16-bit 直拷)�?
## �?49: WASAPI 播放写缓冲证据化(played_bytes 计数 + 断言)(完成)
- 缺口: �?48 的播�?写了缓冲"但无法从外部断言(仅无崩溃);真实出声未知�?
- 实现: header WasapiRenderDevice �?virtual uint64_t played_bytes() const;Device WriteOne 写入成功累计 played_(原子);Close 重置 0;ok() �?render_client_ 非空(播放就绪�?true)�?
- 测试: wasapi_render_submit_close_is_bounded 增断言: Submit 静音块后轮询 20x20ms 直至 played_bytes()>0, 证明 worker 确实�?PCM 写进 render buffer(行为级证�? 非仅无崩�?�?
- 变异: �?played_ 累计 -> played_bytes>0 断言�?55) -> 恢复 -> clean-first �?8/34。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;wasapi_render 8/34;影响�?rtsc_gui 0err0warn + rdpsnd_client 32/168�?
- 验证限制: 写缓冲已行为级确�?物理"出声"仍需真机扬声器监�?自动化止�?write 成功)。标注未验证�?
- 待续: 真机物理出声验证 / rdpsnd �?6bit input 采样�?
## �?50: 音频路径探针 + GUI WASAPI 回退守卫(完成)
- 探针1: rdpsnd_server.cpp:72-77 已拒绝非16bit 音频�?fail-closed, 不推销无法流的格式);AcceptableFormats(:245-269) + FormatFromSource(:440-456) 与客户端 SelectFormat(rdpsnd_client:357-375) 严格一�?16bit/1-2ch/几何自洽)。端到端 16bit 是设计防�? 非缺口�?
- 探针2: main.cpp:2102-2123 WASAPI→waveOut→silence 回退推演: 回退条件 `if (!audio_sink || !audio_sink->ok())` 只评估一�?基于回退�?sink), waveOut 惰�?ok()(首次 Submit �?true) 不被二次丢弃 -> 正确, �?bug�?
- 守卫: 新增 connection_dialog_audio_prefers_wasapi_then_waveout 断言 main.cpp �?OpenWasapiRenderDevice/MakeWasapiRenderSink/CreateWaveOutSink 且回退 gate(`!audio_sink->ok()`)�?CreateWaveOutSink 之前(单次评估防回�?�?
- 变异: �?gate �?`!audio_sink->ok()` -> 守卫�?1220/1222) -> 恢复 -> clean-first �?45/292。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;connection_dialog 45/292;影响�?rtsc_gui 0err0warn + rdpsnd_client 32/168�?
- 待续: 真机物理出声 / 继续 GUI 缺陷挖掘(用户抱�?又丑一�?BUG")�?
## �?51: DPI 布局破碎缺陷定位 + 红证规格(完成探针与守�? 实现留批852)
- 根因: main.cpp:808-817 已声�?SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2) 进程�?DPI 感知; �?connect_dialog_win32.cpp 布局(54-134)全为硬编码客户端像素(kHostBox/kClientWidth �?91 处坐标引�?, 字体(CreateUiFont 逻辑单位)�?DPI 缩放而控件不缩放 -> >96 DPI 下字段重�?文字溢出 = 用户"又丑"技术根因�?
- 红证: 新增守卫 connection_dialog_layout_must_scale_for_dpi 断言 connect_dialog_win32.cpp �?GetDpiForWindow + 布局�?Scale(kConnectBox) 换算; 当前源码�?-> 2 断言�?1239/1242)�?6 tests/294 checks: 1 failing(预期红证规格)�?
- 方案(�?52 专项): Dialog �?scale_=GetDpiForWindow(hwnd_)/96; Scale() helper 换算所有坐�?kConnectBox �?; 控件创建/ResizeToTab/UpdateTabVisibility/DrawTextLine 全部�?Scale; WM_DPICHANGED 重建布局。变�? 实现后删 Scale 一�?>守卫�?1242)�?
- 风险: 91 处坐标改动面�? 需分批专项 + 真机�?DPI 屏验证视觉效�?本机�?。C0 双配已待�?52 重跑�?
- 待续: �?52 实现 DPI 布局缩放(变异�?>�?->C0->影响�?>W8; 真机物理出声�?
## �?52: 对话�?DPI 布局缩放下实�?完成, �?>�?>变异)
- 实现(connect_dialog_win32.cpp): scale_ 成员(GetDpiForWindowSafe 初始�? 创建�?parent/系统 DPI 预算尺寸, 创建�?hwnd_ DPI 校正); Sx()/ScaleBox() helper; edit lambda �?CreateButton 内部 ScaleBox(box)(覆盖全部编辑�?按钮控件); ResizeToTab �?scale �?button_top/client_height/尺寸; UpdateTabVisibility user box scale; PaintContent �?SetMapMode(MM_ANISOTROPIC)+SetWindowExtEx(96)+SetViewportExtEx(scale_) 让全部绘制坐�?plate/文字/card)自动缩放, SaveDC/RestoreDC 包夹, FillRect 用逻辑区域�?
- 红证: 守卫 layout_must_scale_for_dpi(�?51规格) 2 断言�?-> 实现后断言�?ScaleBox(kConnectBox) 形式对齐守卫匹配 -> �?46/294�?
- 变异: ScaleBox(kConnectBox) �?ScaleBox(零框) -> 守卫�?1243) -> 恢复 -> clean-first �?46/294。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;connection_dialog 46/294;影响�?rtsc_gui 0err0warn + ui 116/624 + mstsc_args 32/235 全绿�?
- 验证限制: 布局坐标逻辑已全�?scale, �?>96 DPI 真实视觉效果需�?DPI 屏目�?本机 96 无法体验), 标注未验证真机高 DPI�?
- 待续: 真机�?DPI 屏目测验�?+ 真机物理出声 + GUI 其他缺陷挖掘�?
## �?53: WM_DPICHANGED 响应 + CreateControls 重建防泄�?完成)
- 缺陷: �?52 实现 scale_ 静�?创建�?, �?WM_DPICHANGED 处理 -> 对话框跨 DPI 显示器拖动后布局按旧 scale 重排 -> 字段错位; 且若重复 CreateControls() 无销毁前�?-> 控件堆叠 + HWND 泄漏�?
- 实现: Handle() �?case WM_DPICHANGED(HIWORD(wp) �?DPI): scale_ 更新 + CreateControls + UpdateTabVisibility + ResizeToTab + �?lParam 建议 rect SetWindowPos; CreateControls 开头销毁全�?20 个子控件(DestroyWindow(*child)+置空)防堆叠。static 成员方法 Handle 内直接用成员(不用 self, WndProc �?self 仅转�?�?
- 弯路: 初版误在 Handle �?self-> 访问成员(WndProc �?self 作用�? -> C2065; 修正为成员直接访问。守�?hand DPI_CHECK create<create+60 断言�?文本位置假设), 改为 create<destroy�?
- 红证: connection_dialog_handles_dpi_change 守卫断言 WM_DPICHANGED + DestroyWindow(*child)(CreateControls �? 初始�?-> 实现�?47/298�?
- 变异: �?DestroyWindow(*child) -> 守卫�?1263) -> 恢复 -> clean-first �?47/298。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;connection_dialog 47/298;影响�?rtsc_gui 0err0warn + ui 116/624 + mstsc_args 32/235 全绿�?
- 验证限制: �?DPI 拖动真实效果需�?DPI 屏真�?本机单屏), 逻辑已验�?守卫+变异)�?
- 待续: 真机�?DPI 屏跨屏拖动目�?/ 真机出声 / GUI 其他缺陷�?
## �?54: GUI 交互探针(无新缺陷) + 综合回归冒烟(完成)
- 探针(全部无缺�?: ①RequestConnect �?CollectFromControls 一�?1128), SwitchTab �?Collect -> tab 切换不丢控件�?�? ②ApplyField 资源开关同�?SetChecked(443-447) + tls(418-421) + 公共尾统一 model_.SetField(462) -> 远程注入�?UI 勾选状态一�?�? ③模型字段名 drives/com/com_ports/printers 全被 Field/SetField 接受(338-394) �? ④空 port 默认 3389(model:252-254) �? ⑤CatalogError 短文�?+ DialogLayoutWithError �?strip 布局(28) -> 无截�?✓�?
- 综合冒烟(�?46-853 累积成果回归�?: rtsc_wasapi_render 8/34 + connection_dialog 47/298 + ui 116/624 + mstsc_args 32/235 + rdpsnd_client 32/168 + sink_queue 5/21 + rtsc_gui --help 0.1.0, Build 0err0warn 全绿�?
- 结论: 本轮源码�?GUI 无新用户可感知缺�?已探查方向清单记 discover 防重�?真机验证�?�?DPI/出声)为唯一未覆盖�?
- 待续: 真机�?DPI 跨屏/物理出声验证 + GUI 新方�?如连接成功后重连对话框交�?�?
## �?55: connection_info 对话框折叠展开结构守卫(完成)
- 现状: connection_info_dialog_win32.cpp(313 �? ToggleDetails 折叠�?ShowWindow(detail)+重设窗口高度(kCollapsedClientHeight)+button_y=height-kButtonBottomGap 重放按钮;ApplyInfo/CreateControls 几何(kDetailTop=88, 折叠 124 �?核对无错位�?
- 守卫: 新增 connection_info_toggle_repositions_buttons 断言 ToggleDetails + kCollapsedClientHeight + button_y=height-kButtonBottomGap + PlaceButton(ok_) —�?�?折叠�?OK 按钮滞留可见区外"回归�?
- 变异: button_y 改固�?kFullClientHeight-kButtonBottomGap -> 守卫�?1284) -> 恢复 -> clean-first �?48/302。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;connection_dialog 48/302;影响�?rtsc_gui + ui/mstsc_args 0err0warn 全绿�?
- 待续: 真机�?DPI 跨屏/物理出声 + GUI 新方向�?
## �?58: 键盘导航守卫(Enter/Esc/Tab)(完成)
- 探针: Tab 顺序=创建顺序(Host..connect..cancel �?WS_TABSTOP) �? RunModal(256) WM_KEYDOWN VK_RETURN -> RequestConnect + VK_ESCAPE -> Cancel, �?IsChild 作用�?�?无缺陷�?
- 守卫: connection_dialog_enter_confirms_escape_cancels 断言 VK_RETURN->RequestConnect + VK_ESCAPE->Cancel + IsChild �?�?编辑�?Enter 无效/落下默认按钮"回归)�?
- 变异: �?VK_RETURN 分支 -> 守卫�?1322/1328) -> 恢复 -> clean-first �?50/313。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;connection_dialog 50/313;影响�?rtsc_gui 0err0warn�?
- 待续: 真机�?DPI 跨屏/物理出声 + 新方向�?
## �?59: DPI 变更表单保留(CollectFromControls 前置)(完成)
- 缺陷: �?53 WM_DPICHANGED 重建 CreateControls 直接�?model 填充 -> 跨屏拖动(DPI 变更)时用户已输入�?host/勾选的资源被重置为初始�?表单丢失)。校�? 重建前未 CollectFromControls 保存控件当前�? 模型还是上次 RequestConnect 或初始值�?
- 实现: WM_DPICHANGED �?scale_ 更新前调 CollectFromControls() 把当�?UI 存进 model, �?CreateControls 重建 -> 表单跨屏保留。checked_[] 成员数组 DestroyWindow 不重�? 自然保留�?
- 守卫: connection_dialog_handles_dpi_change 增断言 dpi_case �?stash(CollectFromControls())<recreate(CreateControls())。弯�? 首版 find("CreateControls();") 命中 L233 首次创建(�?dpi_case �? -> stash>recreate �? 改从 dpi_case �?find 锚定 case 内�?
- 变异: �?dpi �?CollectFromControls -> 守卫�?1267) -> 恢复 -> clean-first �?50/316。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;connection_dialog 50/316;影响�?rtsc_gui 0err0warn�?
- 待续: 真机�?DPI 跨屏拖拽表单保留目测 / 物理出声 / 新方向�?
## �?62: 连接栏窄窗按钮溢�?修复)+ ConnectionBar 纯逻辑守卫(完成)
- 缺陷: ButtonRectFor 无窄窗钳�? 窗口 <90px(4*20+3*2+2) �?Restore/Pin 按钮 x �?溢出左缘, 半可见仍可点�?; �?WM_GETMINMAXINFO 约束, RDP 窗口可缩极窄, 全屏时连接栏按钮出界�?
- 探针弯路: 初用 width=88 触发未溢�?pin x=0 恰好容纳) 假绿; �?width=60 后真�?3380/3382)�?
- 修复: ButtonRectFor 计算可容纳槽�?fit=(w-margin)/(size+margin), slot>=fit 返回�?rect(w=0); HitTest 区间空自动忽略。靠�?Close/Minimize 保留可见�?
- 守卫: test_ui.cpp 新增 7 �?ConnectionBar 纯逻辑测试(隔离状态机: windowed 隐藏/顶部揭示/auto-hide/pin 保持/hover 计时/右对齐无重叠/窄窗可见)�?
- 构建弯路: ZoomMenuText 误放 rtsc::client �?rtsc_ui(window_win32) 引用 client 符号 LNK2019(rtsc_ui 不链�?client); refactor 移至 rtsc::ui window.h 内联, view.h/view.cpp 回退, 测试 include window.h(using rtsc 传递性解�?。变异恢复误�?修复�?备份(备份在修复前) 仍红, 重打修复补丁�?
- 变异: 删钳制分�?-> �?3380/3382 -> 恢复修复 -> �?122/669; C0 双配 0err0warn; rtsc_view 72 全绿(zoom_menu refactor 无损); rtsc_gui 0e0w�?
- 待续: 真机验证�?/ 新方向�?
## �?61: 菜单缩放标题与实�?zoom 不符(修复)(完成)
- 缺陷: window_win32.cpp AppendViewCommands:1012+UpdateMenuState:1106 �?ZoomPresetLabel(current<0?2:current), zoom 不在 13 预设(wheel 缩放 1.33/2.13 �?�?fit 时强�?"100%" -> 菜单显示 "缩放(Z)(100%)" 而窗口标�?"RTSC - zoom 133%" 不一致。用�?wheel 缩放后菜单误导�?
- 修复: 新纯函数 client::ZoomMenuText(double zoom, bool fit) = fit �?"fit" 或精�?%.0f%%, �?ZoomStatusText 语义一�? view.cpp 实现 + view.h 声明; window_win32.cpp include rtsc/client/view.h + 两调用点改用(参数原语, 解�?ViewMenuState)�?
- 签名弯路: 先定 ZoomMenuText(const ZoomState&) �?window_win32 �?view_state_ �?ui::ViewMenuState �?client::ZoomState -> �?(double,bool) 原语参数消除耦合�?
- 守卫: test_view.cpp zoom_menu_text_matches_the_window_title_zoom (100%/133%/75%/fit/350% + �?ZoomStatusText 拼接一�?。断言弯路: 首版 "ZoomMenuText+" - "==ZoomStatusText" 拼错(标题�?"RTSC - zoom X%" 拼接基序) -> �?menu_label="RTSC - zoom "+menu 对比�?
- 变异: �?fit 分支固定 "100%" 模拟原缺�?-> 4 checks �?133/75/350/label) -> 恢复(注意: 恢复备份是加实现前的视图, 需重新加回 ZoomMenuText 实现; 已恢�? -> clean-first �?72/7607�?
- C0: Release+Debug 0err0warn; rtsc_gui 0err0warn; host_cli 6/6(�?Fail �?rtsc_server_host target 未编, 非改动导�? 补建后过)�?
- 待续: 真机验证�?/ 新方向�?
## �?60: main/render 核心纯逻辑覆盖审计(无新缺口)(完成)
- 审计: HideLocalCursorForHit/ScaleForDpi/UnscaleForDpi(test_ui.cpp:2248-2423 全边界含溢出/往�?源码守卫) 已覆�? ViewState fit/zoom/test_view.cpp 228 �? WindowTitleText(test_view:1216-1237 �?kConnecting/默认端口) 已覆盖�?
- 结论: A �?窗口光标/缩放/视图标题)核心纯逻辑全部有测�? 无新可自动化缺陷。防重扫清单更新(discover)�?
- 待续: 真机验证�?跨屏/出声) + 未覆盖方�?b/c 类如菜单/系统托盘)探针�?## �?57: 全量回归�?�?46-856 累积验证)(完成)
- ctest --test-dir build -C Release: 114/114 100% passed(103.78s), 11 �?WASAPI 播放�?队列去重/格式转换/DPI 布局/WM_DPICHANGED/重连标题)全链路零破坏�?
- Release 全量 build 0err0warn;rtsc_gui --help 0.1.0 + usage 正常�?
- wasapi 套件�?ctest 下环境跳�?Not Run), 已单�?exe 验证 8/34(�?49)�?
- git status: 工程四文件与源码改动未提�?用户未要�?�?
- 待续: 真机�?DPI 跨屏/物理出声 + GUI 新方向�?## �?56: 重连退避期窗口标题反馈(完成)
- 缺陷: 重连等待(3403 �?与重建期间窗口停在旧"Disconnected"/最后画�? 无状态提�?-> 桌面启动(�?stdout)下用户把静默等待当挂�?kConnecting 仅首次连接设�? L2085)�?
- 实现: main.cpp 等待循环进入�?for windows SetTitle(WindowTitleText(..kConnecting))("连接�?), 退出重连后覆盖回新状态�?
- 守卫: connection_reconnect_backoff_shows_connecting_title 断言 wait 日志�?�?sleep 之间�?kConnecting(区间匹配, 非全文件——首次连接也�?kConnecting, 全文件匹配会假绿)。初版守卫全文件 find 已发现敏感性缺�? 改为 substr 区间�?
- 变异: 删等待区 SetTitle -> 守卫区间断言�?1308) -> 恢复 -> clean-first �?49/307。MUTANT_SCAN=0�?
- C0: Release+Debug 0err0warn;connection_dialog 49/307;影响�?ui 116/624 + mstsc_args 32/235 + rdpsnd_client 32/168 + rtsc_gui 全绿�?
- 待续: 真机�?DPI 跨屏/物理出声 + GUI 新方向�?
## ��863: main.cpp ����������ȡ cli_args �ɲⵥԪ(���)
- ȱ��: ParseZoom/ParseBpp/ParsePort/ParseDimensionArg/ParseNonNegativeLong/ParseOptionalDim �� main.cpp(��ִ�в�������), ��Դ�� grep ����, �޷�������ֵ(atoi �̺�׺��ʷ)��
- ʵ��: �½� tools/rtsc_gui/cli_args.h/.cpp(rtsc::gui::cli) ���� 6 ������; main.cpp 6 ������Ϊί��(���õ���Ķ�)+include; CMake �� rtsc_cli_args_tests target �� rtsc_gui Դ��
- ����: tests/test_cli_args.cpp 6 ����/54 checks(1.5x/abc/nan/inf/0.4/5.1/32abc/65536/���/10x ȫ�ܾ�)��
- ����: ParseZoom ɾ�½� -> �� 2(nan/0.4) -> �ָ� -> clean-first �� 6/54; MUTANT=0��
- C0: Release+Debug 6/54 ȫ��; rtsc_gui 0err0warn(�״α�¶ rtsc_gui Դ© cli_args.cpp LNK2019, �Ѳ�)��
- ����: �����֤ / G2 UsbSpecAllows / G4 DpiScaledBarConfig��

## ��864: RTSC_REDIRECT_USB ������������ȡ�ɲ�(���)
- ȱ��: UsbSpecAllows/UsbSpecIsAll(main.cpp:199-266, #if _WIN32+���� ns) ��ȫ���(fail-closed �豸������)�������; �������ӡ�
- ʵ��: �½� tools/rtsc_gui/usb_spec.h/.cpp(rtsc::gui::usb_spec::Allows/IsAll, ԭ����� uint16_t ���� UsbDeviceInfo); main.cpp ��ί��+include usb_spec.h; CMake �� rtsc_usb_spec_tests + rtsc_gui Դ��
- ����: tests/test_usb_spec.cpp 5 ����/31 checks(��/null/ALL/��Сд/trim/�����б�/�� token ȫ�� fail-closed/VID>0xFFFF ��/�߽� 0:0 �� ffff:ffff)��
- ����: �� token �� return false ��Ϊ���� -> �� 2(12ab:34cd,xyz / 12ab:34cd,) -> �ָ� -> clean-first �� 5/31; MUTANT=0��
- C0: Release+Debug 5/31 ȫ��; Ӱ���� rtsc_gui+rtsc_ui_tests+rtsc_connection_dialog_tests 0err0warn��

## ��865: DpiScaledBarConfig �ɲ⻯(���)
- ȱ��: DpiScaledBarConfig(window_win32.cpp:194) �������������������ռ���, �����޷�����; ����Դ�� grep ����(test_ui.cpp:2402), ��������ֵ��
- ʵ��: �����Ƴ����� ns �� rtsc::ui(L1729, ScaleForDpi ��); src/ui/win32_frame_theme.h ��ǰ������(���� windows.h-free seam ���)��
- ����: test_ui.cpp dpi_scaled_bar_config_matches_scale_for_dpi(96 ���ߵ�ֵ + 5 �� DPI ���ֶ� == ScaleForDpi + auto_hide_ms ʱ�������� + 0 DPI ����)��
- ����: �� auto_hide_ms ���������� -> �� 4(3750/4500/6000/7500 vs 3000) -> �ָ� -> clean-first �� 123/701; MUTANT=0��
- C0: Release 701 checks / Debug 699 checks ȫ�� 0e0w; Ӱ���� rtsc_gui+rtsc_connection_dialog_tests 0e0w��

## ��866: graphics �������κ����ɲ⻯(���)
- ȱ��: OutputOriginRepresentable(graphics.cpp:43)/FirstDestShowingSource(:2243) ������ ns, �������ɲ��Լ�Ӹ���; ����ע���������ؽ��ƻ� off-by-one �������ĩ��/ĩ�в��ػ�(�û��ɼ���Ӱ)��
- ʵ��: ���������� rtsc::client::detail; �½� src/client/graphics_detail.h seam(windows/rtsc �޹�, ���Կɶ��� include); graphics.cpp include ��ͷ + 6 �����õ�� detail:: �޶�; CMake �� rtsc_graphics_tests �� src/client include path��
- ����: test_graphics.cpp ���� 2 ����(�߽� 0/limit/limit+1/UINT32_MAX; v<=0��v>=src_len ǯ�ơ�2x ��ȷ��1:1 ��ȡ����������������Ҳ�Խ�硢�˻� src=0)��
- ����: FirstDestShowingSource �Ļ����� v*D/S -> �� 3(1/3/99 ����������) -> �ָ� -> clean-first �� 161/1778; MUTANT=0, ���õ� 6 �����֡�
- C0: Release+Debug 161/1778 ȫ��; Ӱ���� rtsc_gui+rtsc_view_tests+rtsc_d2d_render_path_tests 0e0w��
- ��·: ���޶�������͸�����ռ�(detail:: �ڶ��������������ʽ�޶�); ���������(v=1,S=100,D=50 ӦΪ 1 �� 0), �������̡�

## ��867: ȫ���ع���֤(���)
- ����: cmake --build build --config Release ȫ�� ALL_BUILD -> 0err0warn��
- ctest: 116 tests, 100% passed, 102.58s(��857 ���� 114 + ��863 cli_args + ��864 usb_spec ������ target)��
- ����: ��863-866 �Ĵ���ȡ/�Ƴ����� ns �Ķ���ع顣

## ��868: ���ڱ��������޸�(���)
- ȱ��(��Դ: �Ӵ������#2): src/client/view.cpp kConnecting/kDisconnected ��֧д��˫�ر��� UTF-8('������'�� E8BF9EE68EA5E4B8AD �����ΰ� CP_UTF8 ��/����), window_win32.cpp:119 �� CP_UTF8 ����� UI ��ʾ����; ����/�����˱�(� 10x15s)�ڼ䳤�ڿɼ�; ������������̻�Ϊ����ֵ��
- ֤��: �ֽڼ� hexdump ��ֵ C3A8C2BFC29EC3A6C28EC2A5C3A4C2B8C2AD��
- �޸�: ���ֽ��滻Ϊ��ȷ UTF-8(E8BF9EE68EA5E4B8AD / E8BF9EE68EA5E5B7B2E696ADE5BC80); ͬ������ tests/test_view.cpp:1234/1237 ����ֵ��
- ����: �Ļ�˫�ر��� -> �� 1234 -> �ָ� -> clean-first �� 72/7607; C0 ˫��(Release 7607/Debug 7589)0e0w; Ӱ���� rtsc_gui+rtsc_ui_tests 0e0w��
- ����: ��� #1/#3/#5/#7/#8(���ӶԻ�����Դ��̬/TLS ȡ����ѡ��Ч/.rdp ���涪�ֶ�)

## ��869: �Ի�����Դ��ѡ��ʵ����Ϊ����(�޸�, ���#1 ��)(���)
- ȱ��: main.cpp �������� ConnectionRequest initial ʱδ�� clipboard/audio/printers(���� 0) -> connect_dialog_win32.cpp:957-977 ���ڳ�ֵ==1 ʱ��ѡ, ��Ĭ�Ͽ����ļ�����/��Ƶ/��ӡ����ʾΪδ��ѡ; ȡ����ѡд��''(δ����), ApplyDialogToggle(0,true)=true ����Ĭ�� -> �û��޷��ر���˽������Դ��
- �޸�: �������õ�(no-target L1308 �� / ƾ�ݲ�ȫ L1429 ��)����Ч����ֵ����̬��(1=��/2=��)д�� initial.clipboard/audio/printers, ʹ UI ��ʵ��ӳ��ʵ״̬��ȡ����ѡ�������رա�
- ����: test_connection_dialog.cpp +2 ����(��̬�߼�: seed 1 -> untick 2 -> ApplyDialogToggle false; ����Ϊ seed 0 ֤α; Դ�������������Ӵ����������� redirect_printers_flag)��
- ����: �Ƴ� initial.printers �������� -> Դ��������(487) -> �ָ� -> clean-first �� 52/327; MUTANT=0��
- C0: Release+Debug 52/327 ȫ��; Ӱ���� rtsc_gui+rtsc_ui_tests+rtsc_mstsc_args_tests 0e0w��
- ����: ��� #3 ����������ʧ / #5 TLS ȡ����Ч / #6 �������� / #7 .rdp ���ֶ� / #8 ���߳ߴ羲Ĭ����

## ��870: TLS ����֤��ȡ����ѡ��Ч(�޸�, ���#5)(���)
- ȱ��: main.cpp:1472 ƾ�ݲ�ȫ�ϲ��� if(filled.tls_insecure) tls_insecure=true;(ֻ������) -> �û��ڶԻ���ȡ����ѡ'����֤��'��Ϊ�ָ�У��, ʵ���� kInsecure, ��ȫ������ UI �෴��
- �޸�: ��Ϊ tls_insecure = filled.tls_insecure;(�Ի�����������������״̬, ����ֵ�����մ�)��
- ����: test_connection_dialog.cpp +1 ����(������ֱ�Ӹ�ֵ���� + ������ OR ��ʽ����ʧ + �Ի�����˫�� SetChecked ����)��
- ����: �Ļ� OR ��ʽ -> �� 2(451/454) -> �ָ� -> clean-first �� 53/331; MUTANT=0; C0 ˫�� 0e0w; Ӱ���� rtsc_gui+rtsc_ui_tests+rtsc_mstsc_args_tests 0e0w��
- ����: ��� #3 ����������ʧ / #6 ��������ͣ�������� / #7 .rdp ���ֶ� / #8 ���߳ߴ羲Ĭ����

## ��871: �Ի���У�����༭����ʧ(�޸�, ���#3)(���)
- ȱ��: connect_dialog_win32.cpp WM_COMMAND �� EN_CHANGE ��֧, �ؼ��ı����ڵ��� ApplyField/�ύ CollectFromControls ʱ���� model; model �� SetField ����� error, �� UI ������Ӹߴ��ڱ������´�����/��ҳǩ��
- �޸�: WM_COMMAND ���� EN_CHANGE ��֧ -> SyncEditedField(box): �� ctrl id ӳ�� 8 ���ֶ������� model; ����ǰ�д�������������� ResizeToTab() �ջش�����߶ȡ�
- ����: test_connection_dialog.cpp +1 ����(EN_CHANGE && lp!=0 ��ȷƥ�� + SyncEditedField + 8 �ֶ�ӳ����ȫ + had_error && empty -> ResizeToTab)��
- ����: �Ļ� EN_CHANGE ��ʶ -> �״�����(�������Ӵ�ƥ��, �ٲ���) -> �ս�Ϊ�������� 'HIWORD(wp) == EN_CHANGE && lp != 0' -> ��(452) -> �ָ� -> clean-first �� 54/343; C0 ˫�� 0e0w; Ӱ���� 0e0w��
- ��ѵ: Դ���Ӵ���������ƥ�京�߽���������������ʽ, ���� MUTANT �Ӻ�׺����ͨ��=�ٲ��ԡ�
- ����: ��� #6 �������� / #7 .rdp ���ֶ� / #8 ���߳ߴ羲Ĭ����

## ��872: ���߳ߴ羲Ĭ����(�޸�, ���#8)(���)
- ȱ��: DialogDraftToRequest ���� width&&height ���ǿ�ʱӦ�ø���, �� ValidateDimension �Կ�ֵ���� -> ֻ�����/�߶�ʱУ��ͨ�����ֱ��ʱ���Ĭ������
- �޸�: ValidateDialogDraft ���ӳɶ�У��(��һ��ǿռ�����'���Ⱥ͸߶���ͬʱ��д�������գ�')��
- ����: test_connection_dialog.cpp +1 ����(����/���߾� !ok �� error �ǿ�; ���඼�� ok; ���� ok)��
- ����: if(false) ���γɶ�У�� -> �� 4(450/451/457/458) -> �ָ� -> clean-first �� 55/349; MUTANT=0; C0 ˫�� 0e0w; Ӱ���� 0e0w��
- ����: ��� #6 ��������ͣ�� / #7 .rdp ���涪�ֶ�(��)
- ��Ƴнӽ���: #1(869) #2(868) #3(871) #5(870) #8(872) �����; ʣ #4(�轻��) #6 #7

## ��873: �����ɹ������ͣ��������(�޸�, ���#6a)(���)
- ȱ��: �˱�ǰ�����д��ڱ�����Ϊ kConnecting(main.cpp:3240), �� reconnect: success ��֧(L3292)ֻ Reset/�ع�ͨ��, δ�ָ� live ���� -> ���綶���ָ�����ⳤ����ʾ'������', ֱ���û�����/��ҳ��ˢ�¡�
- �޸�: success ��֧������д��� SetTitle(WindowTitleText(host,port,zs))(�� kConnecting ����)��
- ����: test_connection_dialog.cpp +1 ����(��ȡ success..cliprdr.Reset() ����, ���Ժ� SetTitle �� for(auto& w : windows), �Ҳ��� kConnecting)��
- ����: �������Ϊ kConnecting ���� -> �� 2(460 ȱԭ for ��ʽ/462 ���� kConnecting) -> �ָ� -> clean-first �� 56/354; MUTANT=0; C0 ˫�� 0e0w; Ӱ���� 0e0w��
- ����: ��� #7 .rdp ���涪�ֶ�(bpp/fit/fullscreen ʵʱ״̬); #6b transport �ؽ�ʧ�ܾ�Ĭ�ش�; #4 ���̽���(�轻��)
- ��Ƴн�: #1 #2 #3 #5 #8 #6a �����

## ��874: ����ʧ�ܾ�Ĭ�ش�(�޸�, ���#6b)(���)
- ȱ��: transport �ؽ�ʧ���� client.Reconnect ʧ�������� printf �� break, ����ֱ����ʧ���κ���ʾ; ��'�����ľ�'·���� MessageBox -> �û��ӽ���ͬ������
- �޸�: ����ʧ�ܳ��ڸ��� MessageBoxW(MB_ICONWARNING, L'RTSC: reconnection failed', �ı�=error �� Utf8ToUtf16Lossy)��
- ����: test_connection_dialog.cpp +1 ����(��ȡ transport/reconnect ����ʧ������, ���Ը��� MessageBoxW + MB_ICONWARNING + Utf8ToUtf16Lossy(error)); ���������� gui_reconnect_transport_rebuild_failure_breaks_the_loop �������յ�(ԭ���׸�'}'�ᱻ�²�����ض�, ��ê break; �� substr �� +6 ����)��
- ����: �Ƴ� transport ʧ����ʾ -> �� 3(465/466/467) -> �ָ� -> clean-first �� 57/365; MUTANT=0; C0 ˫�� 0e0w; Ӱ���� 0e0w��
- ����: ��� #7 .rdp ���涪�ֶ�(��) / #4 ���̽���(�轻��)
- ��Ƴн�: #1 #2 #3 #5 #6a #6b #8 �����, ��ʣ #4(������) �� #7

## ��875: ���� .rdp ��������������ʵʱ״̬(�����޸�, ���#7a)(���)
- ȱ��: kMenuSaveConnectionFile ��֧���� BuildSessionRdpFile ���������ڳ��� fit_arg/effective_fullscreen, �Ự���л����ܵ�����С/ȫ���󱣴�õ����ļ��ؿ��Ǵ��ڻ�/δ��Ӧ��
- �޸�: ��������ʵʱ״̬ saved_fit=menu_state.fit / saved_fullscreen=windows[0]->fullscreen()��
- ����: test_connection_dialog.cpp +1 ����(��λ�� 2 �� BuildSessionRdpFile ���õ�; ���Բ����� saved_fit/saved_fullscreen������ fit_arg/effective_fullscreen, ��ȡֵ��ԴΪ menu_state.fit �� windows[0]->fullscreen())��
- ����: �Ļ� fit_arg/effective_fullscreen -> �� 2(471/472) -> �ָ� -> clean-first �� 58/375; MUTANT=0; C0 ˫�� 0e0w; Ӱ���� 0e0w��
- δ�޸�(��������): #7b bpp δ����(BuildSessionRdpFile �� bpp ����, ����չ config API); #7c tls-insecure �������� authentication level �̶� 3; #7d authentication level �������������ߡ�
- ��Ƴн�: #1 #2 #3 #5 #6a #6b #7a #8 �����; ʣ #4(���̽���,�轻��) #7bcd

## ��876: .rdp ���涪 bpp(�޸�, ���#7b)(���)
- ȱ��: RdpFileSettings ��ɫ������ֶ�, WriteRdpFile ��д session bpp, BuildSessionRdpFile �޸ò��� -> --bpp 16 �Ự������ؿ��ص�Ĭ�� 32bpp��
- ʵ��: RdpFileSettings �� desktop_bpp(0=δ����); WriteRdpFile �� >0 ʱд 'session bpp:i:N'; ParseRdpFile ������ 8/15/16/24/32(������Ա��� 0); BuildSessionRdpFile β���� int desktop_bpp=0 Ĭ�ϲ�������ֵ; main.cpp ����㴫ʵʱ color_bpp��
- ����: test_rdp_file.cpp +1 ����(16 ���� + ���ֺϷ�������� + 0 ��д�� + 7/64/-16 �Ƿ�ֵ����)��
- ����: д�������� if(bpp>0 && false) -> �� 7(577/578/585x5) -> �ָ� -> clean-first �� 28/201; MUTANT=0; C0 ˫��(Release+Debug �� 201 checks)0e0w; Ӱ���� rtsc_mstsc_args_tests+rtsc_connection_dialog_tests 0e0w��
- ����: ��� #7c tls-insecure ������/authentication level �̶� 3 / #7d �������������� / #4 ���̽���(�轻��)
- ��Ƴн�: #1 #2 #3 #5 #6a #6b #7a #7b #8 ���

## ��877: ȫ���ع��޸�(��874 ����)+ȫ����֤(���)
- �ع�: ctest ui ʧ��(test_ui.cpp:3084 gui_reconnect_failure_ends_the_session_loop) ���� ��874 �� reconnect ʧ�ܷ�֧���� MessageBox �����, �������� s.substr(pos,800) �̶����ڽ�ȡ, break; ���������� -> �ٺ졣
- �޸�: ��������ê��(��һ�� 'reconnect: success' ֮ǰ)��ȡ, �������̶��ַ�����
- ��֤: rtsc_ui_tests 123/702 ��; ȫ�� ctest 116/116 100% passed(86.09s); ȫ������ 0err0warn��
- ��ѵ: Դ������������ֹ�ù̶��ַ�����(substr(pos,N)), ����������ê��綨��Χ; �����������ȫ���ع顣
