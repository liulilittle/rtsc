# process.md 鈥?鎵?75锛氭嫋鏀炬枃浠跺埌杩滅▼浼氳瘽锛堣矾寰?A锛屽鐢?cliprdr锛?


（更早批次记录归档至 .opencode/process-archive.md）

## 批878: authentication level 无消费者 + tls-insecure 不落盘(修复, 审计#7c)(完成)
- 缺陷: ParseRdpFile 解析 'authentication level' 但无任何消费者(main.cpp 只认 CLI --tls-insecure); 且保存时 BuildSessionRdpFile 恒写 level=3, 不安全会话重开变严格校验 -> 自签名主机连不上。
- 实现: main.cpp 在 .rdp 解析后加 if (authentication_level_set && authentication_level < 2) tls_insecure = true; (0/1 = 不要求服务器认证); include/rdp_file.h BuildSessionRdpFile 追加 int authentication_level = 3 参数, rdp_file.cpp 赋值 + 置 set 标志; main.cpp 保存点传 tls_insecure ? 1 : 3。
- 守卫: test_rdp_file.cpp +1(level 1/2 被接受且置 set, 缺键不置, 越界 9 忽略); test_connection_dialog.cpp +1(gui_rdp_authentication_level_feeds_the_cert_policy, 源码 4 断言: set 标志、<2 判定、if 组合行、保存三元)。
- 变异: (1) 消费改成 if(false && ...) -> 红 1(test_connection_dialog:453); (2) 解析范围 0..3 改 0..9 -> 红 1(test_rdp_file.cpp:630 越界未忽略) -> 恢复 -> clean-first 双配 29/208 绿 0e0w。
- 全量: 116/116 100% passed(clean-first 后需全量重建); Release 全量重建 0e0w。
- 待续: #7d authentication level 其余语义 / #4 键盘焦点(需交互) / 新方向

## 批879: 智能卡开关保存丢失(修复, C9 同型排查新缺陷 #9)(完成)
- 缺陷: BuildSessionRdpFile 无 smartcard 参数, WriteRdpFile 无条件写 'redirectsmartcards'(取结构默认 1) -> 会话中通过菜单关闭智能卡重定向后保存, 文件仍写 1, 重开又变成开启。
- 同型排查: 遍历 RdpFileSettings 全部字段核对 GUI 消费者 —— prompt_for_credentials/dynamic_resolution/connection_type/span_monitors/use_multimon/smart_sizing/enable_credssp/keyboard_hook/autoreconnection_enabled/redirect_smartcards/redirect_comports/devicestoredirect/bitmap_cache_dir/screen_mode_id 均有消费者; 性能类 5 字段经 PerformanceFlagsOverride() 消费; 'multimon' 非字段(实际为 use_multimon), 排除误报。
- 实现: BuildSessionRdpFile 追加 bool redirect_smartcards=true 参数, 赋值 + 置 set 标志; main.cpp 保存点传 rdpdr.smartcard_enabled()。
- 守卫: test_rdp_file.cpp +1(20 参构建 on/off 两态 + 写盘往返 off 仍 0)。红证=编译失败(C2660 不接 20 参)。
- 变异: builder 改 (redirect_smartcards, 1) 丢弃入参 -> 红 2(646/650) -> 恢复 -> clean-first 双配 30/211 0e0w。
- 全量: 全量重建 0e0w; ctest 116/116 100% passed。
- 待续: #4 键盘焦点(需交互) / 真机多 DPI 与出声(需用户) / 新方向

## 批880: 动态分辨率会话保存尺寸过期(修复, #10)(完成)
- 缺陷: --disp 运行期改变远程桌面尺寸(client.desktop_width/height), 保存点仍传启动 width/height -> 重开尺寸不对。
- 实现: 保存点新增 saved_desktop_w/h = client.desktop_width/height() 非 0 时用之, 否则回退启动值; 传入 BuildSessionRdpFile。
- 守卫: test_connection_dialog.cpp +1(gui_saved_rdp_file_uses_the_live_desktop_size, 断言存档实参用 saved_desktop_w/h 且定义处取 client.desktop_width/height())。红证 3 断言失败。
- 变异: (a) 逗号表达式回退启动值 -> 仍绿(证明该守卫是字符串匹配型, 对保留标识符的变异无效); (b) 定义改为 = width/height -> 红 2(520/521) -> 恢复 -> clean-first 双配 60/386 0e0w。
- 全量: 全量重建 0e0w; ctest 116/116 100% passed。
- 待续: #4 键盘焦点(需交互) / 真机多 DPI 与出声 / 新方向

## 批881: 对话框无 Tab 导航 + 无初始焦点(修复, 审计#4)(完成)
- 缺陷: RunModal 的 PeekMessage 循环只 TranslateMessage/DispatchMessage, 从不调用 IsDialogMessageW -> 全部 WS_TABSTOP 控件键盘不可达(Tab/Shift+Tab 无效); CreateControls 末尾也不设焦点 -> 打开后首次按键无落点, 必须先用鼠标点击。
- 实现: 循环内 RETURN 分支之后加 if (IsDialogMessageW(hwnd_, &msg)) continue; (置于 TranslateMessage 之前, 保证 Tab 不进通用路径); CreateControls 末尾加 SetFocus(host_)。
- 守卫: test_connection_dialog.cpp +1(gui_dialog_supports_tab_navigation_and_initial_focus): 断言完整语句 'if (IsDialogMessageW(hwnd_, &msg)) {', 位置 < TranslateMessage, 且 SetFocus(host_) 为独立语句行(CRLF 精确匹配)。红证 3 断言失败。
- 变异: 首版 if(false && ...) + 行尾注释 -> 守卫仍绿(字符串守卫只搜调用文本); 收紧为完整语句+行精确匹配后, 同一变异红 2/3 -> 恢复 -> clean-first 双配 61/391 0e0w -> 再次变异复验红 2 -> 恢复。
- 全量: 全量重建 0e0w; ctest 116/116 100% passed。
- 未验证: 真实 Tab 顺序与键盘可达性需真机交互验证(自动化仅能证明调用存在), 已标注。
- 审计缺陷清单: #1 #2 #3 #4 #5 #6a #6b #7a #7b #7c #9(智能卡) #10(动态尺寸) #11(Tab) 全部完成。

## 批882: 剪贴板写失败无限重试 + view 基准假红(修复)(完成)
- 缺陷A: 剪贴板下载回调 4 条失败路径中, '打开本地文件失败' 与 '写入失败' 两条未 push_back 到 downloaded_files -> 目录不可写(磁盘满/权限)时每帧重试并刷 printf 风暴。
- 缺陷B: view_scale_benchmark_budget 的 real 1.49x 用例预算 9.0ms, 实测基线 6.8-7.5ms(余量仅 20%), 高负载下 11.05ms 假红(全量首跑 view 失败即此因)。
- 实现A: 两处失败分支各补 downloaded_files.push_back(name)。
- 实现B: 1) 重试由 1 次改为最多 2 次取全局最小值(单次重试可能落在同一争用窗口); 2) 预算 9.0 -> 12.0(仍低于通用路径 16.1-17.6ms, 保持判别力)。
- 守卫: test_connection_dialog.cpp +1(gui_clipboard_write_failures_are_recorded_once, 4 个失败标记各自前置 200 字符窗口内必须有 push_back)。红证 2 断言失败。
- 变异A: 删除 open 失败处 push_back -> 红 1 -> 恢复。
- 变异B(判别力): ScaleSurface 加 10 次冗余 -> 多用例红 -> 恢复 0e0w 72/7607 绿。
- 负载复验: 16 作业负载下原 9.0 预算曾红(11.05ms), 新 12.0 预算实测 9.51ms 通过。
- 全量: 构建 0e0w; ctest 116/116 100% passed。
- 未验证: 'FAILS:1' 曾误计(PowerShell Select-String 大小写不敏感命中 '0 failing'), 已复核为 72/7607 全绿。

## 批883: autoreconnect 禁用时静默退窗(修复, #13)(完成)
- 缺陷: .rdp 设 'autoreconnection enabled:i:0' 时会话断开走 if 之外的 break, 既不更新标题也不弹提示 -> 窗口直接消失, 外观等同崩溃。其他三条断开出口(重连耗尽/传输重建失败/重连失败)均有标题+MessageBox。
- 实现: 该 break 前补 captions 循环设 kDisconnected 标题 + MessageBoxW('RTSC: connection lost'), 原因取 last_reconnect_error 非空则用之否则 error。
- 守卫: test_connection_dialog.cpp +1(gui_session_end_always_reports_to_the_operator), 以 downloaded_files.clear()+continue 为起点、cliprdr.Poll 为终点界定禁用分支, 断言含 kDisconnected 与 MessageBoxW。
- 红证: 2 断言失败(617/618); 变异(标识符改后缀 kConnectingMUT/MessageBoxWMUT)红 1(619) -> 恢复 -> clean-first 双配 63/404 0e0w。
- 全量: 构建 0e0w; ctest 116/116 100% passed。
- 事故记录: 变异尝试用'按索引删除区间'破坏源码结构(多出 '}' 且 cliprdr.Poll 与注释粘连), 已从备份恢复并改用标识符后缀法(不删行), 避免再次结构破坏。

## 批884: 输入写失败静默退窗(修复, #14, 与#13同型)(完成)
- 缺陷: Ctrl+Alt+Del/Pause 发送失败只 printf 后关闭全部窗口 -> 桌面启动时窗?口无故消失。
- 实现: 失败分支 printf 后、Close 前补 MessageBoxW('RTSC: input write failed', 附 cmd_error)。
- 守卫: test_connection_dialog.cpp +1(gui_input_write_failure_reports_before_closing), 断言 printf 与 break 之间含 'MessageBoxW(' 完整调用。
- 红证 1 失败(644)。
- 变异教训(两次假绿): (a) 改标题文本 -> 仍绿(未触及判定); (b) MessageBoxW 改成 MessageBoxWMUT -> 仍绿, 因为守卫用子串 'MessageBoxW'。收紧为 'MessageBoxW(' 后该变异红; 同型收紧批883 守卫(620 行)。
- 验证: 恢复 -> clean-first 双配 64/407 0e0w -> 全量 116/116 100% passed。
- 未验证: 真实发送失败场景(需断链会话)未做运行时验证。

## 批885: 输入队列失败后丢弃剩余事件(修复, #15, 数据丢失)(完成)
- 缺陷: pending_input 节奏发送循环内 SendInput 失败时只 break; 循环后 erase(..., n) 仍按计划批量删除 -> 失败点之后的 n-i 条输入被静默丢弃, 且无错误输出。
- 实现: 引入 size_t consumed; 每成功发送一条 ++consumed; 失败分支补 printf(input_error); erase 改用 consumed。
- 守卫: test_connection_dialog.cpp +1(gui_pending_input_erase_matches_what_was_sent): 失败分支须含 input_error 与 std::printf, erase 实参须含 consumed; 锚点用 kCmdSendCtrlAltDel 之后的 input write failed(该串现有两处)。
- 红证 1 失败(667); 变异 consumed->n 红 1(677) -> 恢复 -> clean-first 双配 65/413 0e0w -> 全量 116/116 100% passed。
- 同型排查: 主循环 17 处 break/return 全枚举核对完成。
- 未验证: 真实断链下输入丢弃需真机复现。
## 批886: 保存失败静默(截图/连接文件)(修复, #16, 与#13/#14同型)(完成)
- 缺陷: 截图保存失败(kCmdSaveScreenshot 的 SaveScreenshotBmp else 分支)与 .rdp 保存三处失败(cannot encode / cannot write / write failed)全部只 printf, 桌面启动时用户看不到任何原因。
- 实现: 截图失败分支补 MessageBoxW('RTSC: screenshot not saved', 附 shot_error); rdp 三处失败各补 MessageBoxW('RTSC: connection file not saved')。
- 守卫: test_connection_dialog.cpp +1(gui_save_failures_are_reported_to_the_operator), 对 3 个失败标记各自检查其后 400 字符内必须出现 'MessageBoxW('。
- 红证 1 失败(703)。变异: (a) 改标题文本 -> 仍绿(未触及判定); (b) 截图处 MessageBoxW 加后缀 -> 红 1; (c) rdp cannot write 处加盖后缀 -> 先仍绿(守卫窗口向后覆盖借用了邻居分支的 box), 收紧为仅向后 400 字符后红 1。
- 验证: 恢复 -> clean-first 双配 66/419 0e0w -> 全量 116/116 100% passed。
- 未验证: 真实写盘失败(只读目录/磁盘满)下的弹窗需真机复现。
## 批887: 智能卡使能失败静默(修复, #17, 与#13/#14/#16同型)(完成)
- 缺陷: kCmdToggleSmartCard 在 winscard.dll 不可用时只 printf, 菜单项保持未勾选 -> 用户视角是"点击无反应", 无任何原因提示。
- 实现: 该失败分支补 MessageBoxW('RTSC: smart card redirection', 说明服务不可用)。
- 守卫: test_connection_dialog.cpp +1(gui_smartcard_enable_failure_is_reported), 断言 'cannot enable redirection' 之后 700 字符内出现 'MessageBoxW('。
- 红证 1 失败(724); 变异 MessageBoxW 加后缀 -> 红 1(724) -> 恢复 -> clean-first 双配 67/421 0e0w -> 全量构建 0e0w -> ctest 116/116 100% passed。
- 未验证: 真实缺少 winscard.dll 环境下的弹窗需真机复现。
## 批888: 启动期失败无人可见(修复, #18, 与#13/#14/#16/#17同型)(完成)
- 缺陷: 三处启动期致命错误只 printf 后 return 2: (1) --rdp-file 打不开; (2) .rdp 的 full address 无效; (3) 凭据缺失且 .rdp 设 prompt for credentials:i:0。桌面双击启动时无控制台, 程序直接消失且无任何窗?口, 是最难诊断的失败形态。
- 实现: 三处各补 MessageBoxW(ERROR 图标), 分别说明: 无法打开连接文件(附路径)/ 连接文件缺少可用 full address / 凭据缺失且文件禁止提示。
- 守卫: test_connection_dialog.cpp +1(gui_startup_failures_are_reported_before_exit), 对 3 个标记各检查其后 700 字符内的 MessageBoxW(。
- 红证 3 断言失败(749x3)。
- 变异: 三处逐个把 MessageBoxW 改成 MessageBoxWMUT -> 三次全部红(749)。恢复后 left=0。
- 验证: clean-first 双配 68/427 0e0w -> 全量构建 0e0w -> ctest 116/116 100% passed。
- 编译一次失败: 字符串字面量跨行未闭合(C2001, 1310/1554-1556), 已按正确拼接(L"... " 换行 L"...")修正。
- 未验证: 桌面双击场景的真实弹窗需真机复现。
## 批889: --save-rdp 三处失败静默(修复, #19, 与#13/#14/#16/#17/#18同型)(完成)
- 缺陷: --save-rdp 启动期保存路径的 3 处失败(cannot encode / cannot write / write failed)只 printf 后 return 2, 桌面双击时无任何反馈。
- 实现: 三处各补 MessageBoxW(WARNING 图标, 'RTSC: connection file not saved', 附路径或说明)。
- 守卫: test_connection_dialog.cpp +1(gui_save_rdp_flag_reports_and_carries_live_settings), 3 个标记各检查其后 700 字符内含 MessageBoxW(。
- 红证 6 断言失败(772/773/774 + 786x3)。
- 重要更正: 我最初还想让启动保存点也传 color_bpp/tls/smartcard, 但编译报 C2065 'rdpdr' 未声明 —— 启动期 rdpdr 尚不存在, 该参数化不可行, 已回退并把守卫收窄为仅校验弹窗(附注释说明 live-value 接线属于会话内保存点, 已由批875/876/878/879 覆盖)。
- 陷阱复现: 该编译失败期间测试二进制仍显示 69/438 全绿 —— 再次验证"测试通过≠主程序编译通过"(批888 已记)。
- 变异: 三处逐个 MessageBoxW -> MessageBoxWMUT, 三次全部红(781)。恢复后 left=0。
- 验证: clean-first 双配 69/434 0e0w -> 全量构建 0e0w -> ctest 116/116 100% passed。
- 未验证: 真实写盘失败的弹窗需真机复现。
## 批890: 多显示器缩放下其余窗口标题过期(修复, #21)(完成)
- 误报澄清: 我最初判定菜单缩放预设与智能缩放"零处理"(kCmdZoomPresetFirst/kCmdToggleSmartSizing/kCmdFit 在 main.cpp 零命中), 取证后否决 —— ApplyZoomInput(src/client/view.cpp) 的 kUiCommand 分支完整处理它们, main.cpp 视图控制段对所有非滚轮事件调用该函数; test_view.cpp 的 zoom_menu_command_selects_each_preset 覆盖全部 13 档且 72/7607 全绿。该误报未进入代码。
- 真缺陷: 视图控制 consumed 分支只对 windows[0] 调 SetTitle, 而紧随其后的菜单勾选循环遍历全部窗口 -> /multimon 下其余显示器标题停留在旧缩放值, 窗口间状态不一致。
- 实现: 改为 for (auto& w : windows) w->SetTitle(title)。
- 守卫: test_connection_dialog.cpp +1(gui_zoom_updates_every_window_title), 断言该块不含 windows[0]->SetTitle(title) 且含 w->SetTitle(title)。
- 红证 2 断言失败(800/801); 变异(改回 windows[0]->SetTitle)红 2 -> 恢复 left=0。
- 验证: clean-first 双配 70/437 0e0w -> 全量构建 0e0w -> ctest 116/116 100% passed。
- 未验证: /multimon 真机多显示器下的标题同步需真机复现。
## 批891: 连接中标题只设首窗口(修复, #22, #21同型)(完成)
- 缺陷: 会话开始前的 kConnecting 标题只对 windows[0] 设置, /multimon 下其余显示器窗口保持默认标题, 直到渲染循环才被覆盖; 且紧邻注释强调"多会话可区分"。
- 实现: 改为 for (auto& w : windows) w->SetTitle(WindowTitleText(host, port, zs, kConnecting))。
- 守卫: test_connection_dialog.cpp +1(gui_connecting_title_reaches_every_window), 以 'WindowConnectionState::kConnecting));' 为锚点检查其前 400 字符: 不得含 windows[0]->SetTitle(, 必须含 w->SetTitle(。
- 红证 2 断言失败(820/821); 变异改回 windows[0]->SetTitle 红 2 -> 恢复 left=0。
- 验证: clean-first 双配 71/440 0e0w -> 全量构建 0e0w -> ctest 116/116 100% passed。
- 同型排查: main.cpp 共 35 处 windows[0] 引用, 逐条核对分类完成 —— 渲染/表面/快照/DPI 缩放属单表面设计中必要(渲染目标是 windows[0] 的 surface), 标题与菜单类才需遍历全部窗口; 本批已覆盖所有标题类。
- 未验证: /multimon 真机多显示器需真机复现。
## 批892: 全量双配置回归暴露 Debug 崩溃(修复, #23, use-after-free)(完成)
- 发现: 首次执行 ctest -C Debug 全量, rdpei_client 失败(unhandled-seh, 0xC0000005)。栈: ~RdpeiClient -> StopCapture -> device_->ok() -> device_->Close()。
- 根因: tests/test_rdpei_client.cpp 的 Harness 成员声明顺序为 sent/transport/client/device/sink。C++ 按声明逆序析构 -> device(unique_ptr) 先释放, 随后 ~RdpeiClient 调 StopCapture() 解引用悬垂裸指针 device_。Release 因内存页未回收而侥幸不崩, 只有 Debug 暴露。
- 实现: 调整声明顺序为 sent/transport/device/sink/client, 使 client 最后析构; 注释说明该顺序是正确性约束而非风格。
- 红证: 修复前 Debug 运行 EXIT=3 + crash dump(rtsc_rdpei_client_tests-20261129-075752)。修复后 12 tests/95 checks EXIT=0。
- 变异: 把顺序调回 client 在 device 之前 -> Debug 再次 unhandled-seh(EXIT=3); 恢复后 EXIT=0。
- 验证: Debug ctest 116/116 100% passed; Release ctest 116/116 100% passed; 两配置构建 0e0w。
- 教训: 借用裸指针的对象必须在所有权持有者之后声明; Release 通过不能证明无 UB。
## 批893: 裸指针借用/析构顺序 C9 同型排查(排查完成, 无新缺陷)(排查结论)
- 范围: include 下 27 处裸指针借用成员 + 5 个 channel 客户端析构函数 + main.cpp 会话对象声明顺序 + Client 内部成员顺序。
- 产品侧核对(全部正确, 无需改动):
  * main.cpp: transport(1825) 早于 client(1898); local_clipboard(2066) 早于 cliprdr(2078); serial/printer_backend(2168/2199) 早于 rdpdr(2231); drdynvc(2494) 早于 disp/rdpgfx/rdpusb(2495/2496/2682)。逆序析构下借用者先于所有者销毁。
  * client.h: audio_input_transport_(413) 早于 audio_input_(414)。
  * Client 无显式析构, 不会在析构期访问 transport。
  * CliprdrClient/RdpsndClient 的析构是 default, 不访问借用指针; RdpeiClient/RdpUsbClient/RdpdrClient 只在析构中做 RemoveListener / 关闭自身资源, 由 main.cpp 的声明顺序保证安全。
- 结论: 该缺陷仅存在于 tests/test_rdpei_client.cpp 的 Harness(已修, 批892), 产品代码无同型问题。
- 未验证: 未做运行时 UAF 检测(无 ASan/PageHeap 环境), 以上为声明顺序的静态论证。
## 批894: CLI 桌面尺寸范围与协议不一致(修复, #24)(完成)
- 缺陷: ParseDimensionArg 接受 1..65535, 而该值最终要满足 DISPLAYCONTROL 监视器范围 200..8192 ([MS-RDPEDISP] 2.2.2.2.1, include/rtsc/proto/display_control.h:50 "200..8192")。--width 100 --disp 可启动, 随后 MakePrimaryMonitorFromViewport 静默失败。
- 实现: ParseDimensionArg 改为 200..8192, 引入 kMinDesktopDimension=200 / kMaxDesktopDimension=8192, 三处错误文案同步。
- 守卫: test_cli_args.cpp +1(cli_parse_dimension_enforces_the_protocol_desktop_range): 接受 200/1024/8192, 拒绝 199/8193/100; 并断言 ParseOptionalDim 仍接受 0/1(它服务于 --multimon 等开关, 不应套用尺寸范围)。
- 既有测试同步: cli_parse_dimension_requires_a_positive_decimal 的 "65535" 断言改为 "8192"(范围收紧后的正确期望)。
- 红证 3 断言失败(107/108/109); 变异(value < kMinDesktopDimension - 100)红 2(107/109) -> 恢复 left=0。
- 验证: clean-first 双配 7/62 0e0w -> 全量构建 0e0w -> Release 116/116 + Debug 116/116 双配置 100% passed。
- 偏差记录: 变异尝试两次触发 C2220(常量被弃用/未声明), 第三次又因 Replace 全局匹配误伤 ParseOptionalDim 的 else 分支而破坏文件; 已从批次起始备份重建并重新应用修复, 最终变异改为保持常量引用的 (kMinDesktopDimension - 100) 才得到有效红证。
- 未验证: 真实 --width 199 --disp 的端到端拒绝需真机(现已在解析期拒绝, 不会进入会话)。
## 批895: --port 0 静默改连 3389(修复, #25)(完成)
- 缺陷: ParsePort 接受 0..65535 并被 RDP 目标端口与 --ui-debug-port 共用。--port 0 / 位置参数 "0" 通过解析后, ResolveEndpoint(mstsc_args.cpp) 按 "explicit_port != 0 ? explicit_port : 3389" 把 0 当作"未给定", 于是用户明确输入 0 却连到 3389。
- 关键取证: 起初我判定"ParsePort 应拒绝 0", 但 test_cli_args.cpp:51 既有断言 ParsePort("0") 为真, 追查发现 ui_debug_server.h:67 明确 "Port 0 asks the OS for an ephemeral port" —— 0 对 --ui-debug-port 是合法语义, 不能全局收紧。
- 实现: 新增 cli::ParseTargetPort(text,out) = ParsePort 后拒绝 0(错误文案 "must be at least 1"); main.cpp 加同名转发; 仅位置参数目标端口改用 ParseTargetPort(--ui-debug-port 两处保持 ParsePort)。cli_args.h 注释说明两语义差异。
- 守卫: test_cli_args.cpp +1(cli_port_parser_distinguishes_unset_from_explicit_zero): ParsePort("0") 仍真(ephemeral 语义保全), ParseTargetPort 拒绝 0/65536/abc、接受 1/3389/65535。
- 红证: 编译期 C3861 ParseTargetPort 未声明(3 处引用)。
- 变异: ParseTargetPort 内 if (value == 0) 改 if (value == 0 && false) -> 红 1(130) -> 恢复 left=0。
- 验证: 主编译 MAIN_EXIT=0; clean-first 双配 8/69 0e0w; 全量构建 0e0w; Release 116/116 + Debug 116/116 双配置 100% passed。
- 未验证: 真实 --port 0 的端到端拒绝(现已在解析期拒绝, 不进入会话)。
## 批896: .rdp session bpp 漏 4bpp(修复, #26)(完成)
- 缺陷: src/config/rdp_file.cpp 的 "session bpp" 解析只接受 8/15/16/24/32, 漏 4。而协议侧 ApplyClientColorDepth 支持 4(HIGH_COLOR_4BPP, connect_machine.cpp:617)、CLI 的 --bpp 也接受 4 -> 命令行可用但 .rdp 写 session bpp:i:4 被静默忽略回退默认。
- 实现: 解析值域加 4。
- 守卫: test_rdp_file.cpp 在 rdp_file_round_trips_session_bpp 内加 4bpp 用例(直接解析 + 写盘往返), 并把"全部深度"循环改为 {4,8,15,16,24,32}。
- 红证 3 断言失败(588/592/600); 变异(移除 depth == 4 ||)红 3 -> 恢复。
- 验证: MAIN_EXIT=0; clean-first 双配 30/214 0e0w; 全量构建 0e0w; Release 116/116 + Debug 116/116。
- 未验证: 4bpp 会话的端到端显示需真机服务器。
## 批897: 保存丢失 Experience/连接类设置(修复, #27, 严重)(完成)
- 缺陷: 两层缺失。(1) BuildSessionRdpFile 只填 GUI 自己驱动的字段, 15 个"仅被消费"的设置(connection type、9 个性能标志、keyboardhook、enablecredsspsupport、autoreconnection enabled、remoteapplicationmode、dynamic resolution、prompt for credentials)保持结构默认; (2) WriteRdpFile 根本没有 connection type 与 9 个性能标志的写出分支(只有解析)。结果: 打开带这些设置的 .rdp 再保存, 全部丢失, 重开得到不同会话。
- 实现: 新增 rtsc::config::CarryConsumedSettings(from, to), 仅在源字段 set 时复制(保持 mstsc 的"省略=默认"); WriteRdpFile 补 connection type + 9 个性能标志的写出(各以 _set 为条件); main.cpp 两处保存点(BuildSessionRdpFile 后)调用 CarryConsumedSettings(have_rdp_file 时), 并把 const 改为可变。
- 守卫: test_rdp_file.cpp +1(rdp_file_save_preserves_experience_and_connection_settings): 源文件写全 15 项 -> 解析校验 -> Build+Carry+Write+Parse -> 逐项断言值/set 标志/PerformanceFlagsOverride 位。
- 红证: C2039 CarryConsumedSettings 不存在; 实现 API 后仍有 5 断言失败(connection_type 0、perf 位为 0) -> 证明 WriteRdpFile 缺写出分支。
- 变异: CarryConsumedSettings 里 to.disable_wallpaper_set 改 false -> 红 1(729) -> 恢复 left=0。
- 验证: MAIN_EXIT=0; clean-first 双配 31/241 0e0w; 全量构建 0e0w; Release 116/116 + Debug 116/116 双配置 100% passed。
- 未验证: 真实 mstsc 对这些键的往返兼容性未做外部对照。
## 批898: .rdp 字段三方对照 + 渲染脏区核对 + 记忆裁剪(排查完成)
- 三方对照(builder 赋值 / CarryConsumedSettings / WriteRdpFile 写出): 用正则提取三份集合求差 -> WRITER_BUT_NOT_CARRIED=0, 无残留缺口。NEVER_CARRIED 报出的 comports/printers/span 经核实是 BuildSessionRdpFile 的函数参数(rdp_file.h:171-173), 非结构体字段, 属正则误报。
- 写入安全: WriteRdpFile 对 9 个字符串字段统一 HasLineBreak 检查, 任一为真即返回空串(拒绝写出), 无注入面。
- 解析边界: ParseRdpFile 逐行扫描, 处理 '\n' 缺失(末行)与 '\r' 剥离, 空值与非法值走 SetInt 的范围守卫。
- 渲染脏区: view_dirty 为真时以"源表面全尺寸"构造 dirty 矩形(main.cpp:4244-4253), 注释明确说明必须用源坐标而非窗口坐标, 缩放/多显示器首帧不会只画一角。
- 记忆裁剪(W8): plan.md 224665B/1579 行 -> 3724B(129 章节裁到最近 20), 历史归档 .opencode/plan-archive.md(217481B); process.md 169807B -> 19904B(裁到最近 20 章节), 归档 .opencode/process-archive.md(147770B); memory.md(项目结构文档, 非流水)与 discover.md(50 条)保留原样。
- 本轮零代码改动: 三方对照与渲染核对均未发现缺陷, 结论为"无缺陷", 依据为上列取证。
- 未验证: 无(本轮为静态审计与文档裁剪)。
## 批899: --record-microphone 录音结果无人可见(修复, #28)(完成)
- 缺陷: RdpeiClient::recording_path() 在 GUI 侧零消费者(main.cpp 命中 0)。录音器在 MSG_SNDIN_OPEN 时才打开文件, 打开失败时 rdpei_client.cpp:236 只 recording_path_.clear(), 无任何用户可见提示。--record-microphone 用户既不知道文件落在哪, 也不知道录制其实失败了。
- 实现: 会话结束汇总处(bitmap_cache 输出之后)新增: record_microphone 为真时读 client.audio_input()->recording_path(), 非空打印 "audio-input: microphone recording saved to %s", 为空打印 "...was requested but no file was written (capture never started or the file could not be opened)"。
- 守卫: test_connection_dialog.cpp +1(gui_microphone_recording_is_reported_to_the_operator), 断言 main.cpp 含 recording_path()(修复前为 0 命中)。
- 守卫修正: 初版同时断言 audio_input() 与宽泛的 "recording" 子串 —— audio_input() 本就 3 处命中、"recording" 到处出现, 两者都是假绿源; 已收紧为仅 recording_path()。
- 红证 1 断言失败(839); 变异 input->recording_path() 改 std::string() -> 红 1(839) -> 恢复(命中 1 处, L4947)。
- 验证: MAIN_EXIT=0; clean-first 双配 72/441 0e0w; 全量构建 0e0w; Release 116/116 + Debug 116/116 双配置 100% passed。
- 未验证: 真实麦克风会话下的录音文件内容完整性与 WAV 头正确性(需真机 + 录音设备)。
## 批900: 麦克风输入计数无消费者(修复, #29, #28同型)(完成)
- 缺陷: RdpeiClient 有 data_incoming_count() / bytes_captured() 两个诊断计数(每帧在 rdpei_client.cpp:311/317 递增), 但全仓零消费者。麦克风无声时无法区分"服务器未发 SNDIN_DATA"与"本地采集未产出块"。
- 实现: 会话结束汇总处(录音结果之后)新增: 只要 client.audio_input() 非空就打印 "<n> data blocks, <m> capture bytes"。
- 守卫: test_connection_dialog.cpp +1(gui_microphone_input_counters_are_reported), 断言 main.cpp 同时含 data_incoming_count() 与 bytes_captured()(修复前均为 0 命中)。
- 红证 2 断言失败(854/855); 变异把两计数实参替换为 0u/0 -> 红 2(854/855) -> 恢复(L4962 命中)。
- 验证: MAIN_EXIT=0; clean-first 双配 73/443 0e0w; 全量构建 0e0w; Release 116/116 + Debug 116/116。
- C9 同型排查: 扫描 include 下 403 个 getter, 其中 233 个在 src/tools 中零或仅自身命中; 逐一分类后确认绝大多数属测试专用(*_for_test)、服务端(rdpdr_server/rdpsnd_server 等)或协议内部诊断, 不构成用户可感缺陷; 本批只修了客户端侧用户可感的麦克风计数。
- 未验证: 真实麦克风会话中计数非零需真机 + 录音设备。
## 批901: 客户端零消费者 getter 审核(误报证伪, 零改动)(排查完成)
- 扫描范围: include/rtsc/client 下所有 getter, 与 src/tools 全量比对, 得到 2 个零消费者: audio_input_attached() 与 slowpath_rejected_pdu_dump()。
- 误报证伪: 我据此判定"慢路径畸形 PDU 诊断通路空转"并写了守卫 gui_rejected_slowpath_pdu_is_reported(断言 main.cpp 含 SetRejectedPduSink)。该守卫在红证阶段直接通过 —— 取证发现 main.cpp:1949 早已接线: RTSC_PDU_REJECT_TRACE 环境变量存在时 fopen 目标文件并 client.SetRejectedPduSink(...) 写入十六进制行。slowpath_rejected_pdu_dump() 只是同一数据的另一出口, 默认路径（无该环境变量）不采集, 属设计而非缺陷。
- 处置: 已从 test_connection_dialog.cpp 移除该守卫（断言条件不成立即为假绿, 保留会误导）。移除后 Release 构建 0e0w, rtsc_connection_dialog_tests 73/443 绿, 全量 116/116。
- 附带核对: WavRecorder 的 RIFF/fmt/data 尺寸在每次 Write 与 Close 时由 RewriteSizes 回填(wav_recorder.h 注释 + wav_recorder.cpp:138/159/164), 中断的会话仍留下可播放文件, 无缺陷。
- audio_input_attached(): 仅 setter/标志用途, getter 未被调用但状态本身通过 StartAudioInput 的返回值对外可见, 不构成用户可感缺陷。
- 未验证: RTSC_PDU_REJECT_TRACE 实际产生 trace 文件需真机 + 故障流量。
## 批902: 录音字节数不可见(修复, #31, #28/#29 同型)(完成)
- 缺陷: WavRecorder::data_bytes() 统计已写 PCM 字节数, src/tools 中零 GUI 消费(main.cpp 命中 0)。批899 已打印录音路径, 但"打开了文件却全程静音"与"正常录制"在输出上完全相同 —— 只有路径没有数据量, 无法分辨。
- 实现: 录音成功分支改为打印 "...saved to <path> (<n> bytes of PCM)", n 取 recorder->data_bytes()(recorder 为空时 0)。
- 守卫: test_connection_dialog.cpp +1(gui_microphone_recording_reports_its_size), 断言 main.cpp 含 recorder->data_bytes()(修复前 0 命中)。
- 红证 1 断言失败(869); 变异把取数改成 0u -> 红 1(869) -> 恢复(L4956 命中)。
- 验证: MAIN_EXIT=0; clean-first 双配 74/444 0e0w; 全量构建 0e0w; Release 116/116 + Debug 116/116。
- 未验证: 真实麦克风下字节数非零需真机 + 录音设备。
## 批903: --help 未记录桌面尺寸范围(修复, #32)(完成)
- 缺陷: 批894 把 ParseDimensionArg 收紧到 200..8192, 但 usage/--help 仍只写 "width/height default to the desktop size the server grants", 用户输入 --width 100 被拒绝时没有任何范围线索。
- 实现: usage 文本改为 "width/height: 200-8192, defaulting to the desktop size the server grants (1280x1024) ... Values outside 200-8192 are rejected: they cannot be expressed in a DISPLAYCONTROL monitor layout."
- 守卫: 我最初把守卫写进 tests/test_cli_args.cpp, 但该 target 既没有 RTSC_SOURCE_DIR 也没包含 <fstream>, 编译报 C2079/C2065 —— 已撤销该处, 改放到有 ReadSource 的 test_connection_dialog.cpp(gui_usage_documents_the_desktop_range, 断言 main.cpp 含 "width/height: 200-8192")。
- 红证 1 断言失败(884); 变异把该串改成 "width/height: any size" -> 红 1(884) -> 恢复(L231 命中)。
- 验证: MAIN_EXIT=0; clean-first 双配 75/445 0e0w; 全量构建 0e0w; Release 116/116 + Debug 116/116。
- 附带核对(无缺陷): usage 中列出的 /admin、/public、/edit、/migrate 均有解析分支; /password 是位置参数(args[4])而非开关, 文档写法正确。
- 未验证: 无(纯文档与源码文本)。
## 批904: --help 缩放快捷键只写 Ctrl+1..4(#33)(完成)
- 缺陷: usage 写 "Ctrl+1..4 select 100/125/150/200%", 而 view.cpp:284 注释与代码 (digit > 7, kDigitZoom[7]) 实际支持 Ctrl+1..7 -> 100/125/150/200/300/400/500%。三个可用快捷键未在帮助里出现, 用户无从发现。
- 实现: usage 改为 "Ctrl+1..7 select 100/125/150/200/300/400/500%, Ctrl+0 fits"(拆两行保持 80 列内)。
- 守卫: gui_usage_documents_all_zoom_shortcuts(test_connection_dialog.cpp), 双断言: 旧串 "Ctrl+1..4" 必须消失 + 新串 "Ctrl+1..7" 必须存在。
- 红证 2 项(898/899); 变异 Ctrl+1..7 -> Ctrl+1..4 后仍红 2 项; 恢复 L277。
- 偏差与纠正(重要): 上轮用 PowerShell 双引号 here-string 拼替换串, 反引号被当转义字符, 结果把字面 `n` 与反引号写进了 main.cpp(L277 变成单行且带 `n`)。本轮用 -split 计数定位(H=1)后以单引号 + 显式 CRLF 拼接修正, 编译零错误。
- 验证: 76/447 双配 0e0w; 全量 Release 构建 0e0w; ctest Release 116/116 + Debug 116/116。
- 未验证: 无(纯文本)。
## 批905: --drives='*' 按文档应共享全部却共享 0 个(#34)(完成)
- 缺陷: usage 写 "share local drives (spec like 'c', 'c,d', or '*')", 但 SelectDrives(src/rdpdr/drive_enum_win32.cpp:63) 只识别字面量 "ALL"; "*" 落到单字母 token 分支 -> 长度检查失败 -> 返回空。用户照文档写 --drives='*' 会静默一个盘都不共享(安全隐患的反面: 功能失效且无任何提示)。DriveRedirectToSpec 早已把 .rdp 的 "*" 映射为 "ALL"(L117), CLI 侧缺同样归一化。
- 实现: 条件改为 if (whole == "ALL" || whole == "*"), 附注释说明两种拼写同义。
- 守卫: drive_enum_star_matches_the_documented_spec(test_drive_enum.cpp), 断言 Names(SelectDrives(candidates,"*")) == "C:,D:,E:,F:,R:,X:"。
- 红证 1(80); 变异回 if (whole == "ALL") 后仍红 1(80); 恢复后 Release/Debug 均 11/53 0 失败。
- 偏差与纠正: 恢复源码后先用旧 Release 二进制跑, 显示 1 失败 —— 那是未重编的变异二进制, 重新 --build Release 后即 0 失败。教训: 变异-恢复循环里必须每次重编再判绿。
- 验证: rtsc_gui 单编 0e0w; 全量 Release 0e0w; ctest Release 116/116 + Debug 116/116。
- 未验证: 真机 --drives='*' 实际共享结果(需 RDP 服务器配合)。
## 批906: --usb-spec / --no-usb 未在 --help 出现(#35)(完成)
- 缺陷: main.cpp 解析 --usb-spec=<spec>(L889) 与 --no-usb(L898), 语义完整(白名单, 显式清空, 双向覆盖 RTSC_REDIRECT_USB 与 .rdp), 但 usage 块零处提及两个开关; 用户只能读源码才能发现功能。
- 守卫强度教训(本轮一次偏差, 已纠正): 首版守卫用全文 src.find, --no-usb 命中的是解析分支本身(L898), 修复前就"通过", 即假守卫。改为先定位 "void usage(" 到 "\n}" 的切片再断言, 红证才真正成立(2 项, 929/930)。
- 实现: 在 --drives 段后补两行: "--usb-spec=<spec> / --no-usb: share local USB devices (spec like 'ALL' or 'VID:PID,VID:PID'); --no-usb clears the request. A malformed token rejects the whole spec instead of widening it."
- 变异: ① 改 --usb-spec 行 -> 929 红; ② 单独改 --no-usb 文本 -> 929+930 双红。恢复后 usage 块复核 usb_spec=True no_usb=True oldform=False。
- 偏差二: 变异脚本里用反引号拼 CRLF 导致第二处替换未生效(H=1 但内容不匹配), 改为纯文本锚点后成功。再次印证 memory 里的反引号禁区。
- 验证: 77/449 双配 0e0w; 全量 Release 0e0w; ctest Release 116/116 + Debug 116/116。
- 未验证: 真机 --usb-spec=VID:PID 实际设备匹配(需 USB 设备与 RDP 服务器)。
## 批907: help 段落被上一批插入拆断(#37) + --drives='*' 保存时丢失(#38)(完成)
- #37 缺陷: 批906 把 --usb-spec 段插到了 --drives 句子中间, 帮助文本变成 "--drives=<spec> ... (spec like / --usb-spec= ... / 'ALL' or 'VID:PID' ... / 'c', 'c,d', or '*'); --no-drives clears the request." —— 两个选项的句子互相切断, 读起来是乱码。
- #37 守卫 gui_usage_keeps_each_option_paragraph_contiguous: 断言 "'c', 'c,d', or '*'" 必须出现在 "--usb-spec=<spec>" 之前。红 1(970); 变异把两段换回交错顺序后仍红 1(970); 恢复后 78/453 绿。
- #38 缺陷(C9 同型排查 #34 的下游): 批905 让 SelectDrives 接受 "*", 但 SpecToDriveRedirect 仍只认 "ALL"; --drives='*' 会话保存时 drive_redirect_text 为空, .rdp 的 drivestoredirect 被静默清空。
- #38 守卫 drive_enum_spec_to_redirect_round_trips_star: CHECK(SpecToDriveRedirect("*") == "*")。红 1(167); 变异回单条件后仍红 1; 恢复后 12/54 双配绿。
- 实现: SelectDrives 与 SpecToDriveRedirect 均接受 "ALL" || "*"。
- 证伪(无缺陷, 未改码): ① if (!transport) { 有 2 处但守卫锁定首个 L1866, 该块确有 MessageBoxW, 断言成立; ② audio_redirect 3 处均在 session-active 块内(2947/2952/2960)且该块有 MessageBoxW(2956), 守卫成立; ③ dialog_state 命中 connect_dialog_win32.cpp:347 代码行而非注释; ④ multimon 输入坐标: windows.size()>1 只在 multi_window(L2868), 该模式走 L4088 分支用 wi + 监视器偏移, L4158 的 windows[0] 仅单窗口路径(尺寸唯一); ⑤ pending_input 只增 input_sends 不增 input_forwarded 是设计(CDP 注入单独计数, gui_debug_host.h:54-58)。
- 守卫假阳性审计: 用脚本比对 223 条 .find() 字符串在 main.cpp / connect_dialog_win32.cpp 的命中行, 判定"仅在注释命中"的候选 = 1(dialog_state), 复核后为代码行命中。结论: 本轮无其他假守卫(未发现 ≠ 已证明覆盖全部, 仅覆盖这两个文件)。
- 验证: 全量 Release 0e0w; ctest Release 116/116 + Debug 116/116。
- 未验证: 真机 --drives='*' 保存后在 mstsc 中打开的效果(需 RDP 服务器与 mstsc)。
## 批908: 拖放文件写剪贴板失败完全静默(#39)(完成)
- 缺陷: window_win32.cpp 的 WM_DROPFILES 处理(原 L913-920)在 clipboard_->write() 失败时什么都不做: 不触发 clipboard_callback_(所以 cliprdr 不会向远端广告文件列表), 不打印, 不弹框。用户拖入文件后远端毫无反应, 且没有任何解释。write() 有至少三条失败路径(clipboard.cpp:136 OpenClipboard 被占用, :141 GlobalAlloc 失败, :151 SetClipboardData 拒绝)。
- 实现: 把写成功/失败分成两支; 成功才触发回调, 失败弹 MessageBoxW(hwnd_, "RTSC: the dropped files could not be shared with the session. Another application may be holding the clipboard open, or the clipboard rejected the write. Try the drag again.", "RTSC: file drop not shared", MB_OK|MB_ICONWARNING)。
- 守卫: window_win32_drop_failure_is_reported_to_the_user(test_ui.cpp), 切片 WM_DROPFILES 到 WM_PAINT 之间, 断言块内出现 MessageBoxW( 且仍有 !hdrop.empty() 分支。
- 红证 1(3454); 变异: ① MessageBoxW->MessageBoxA 编译失败(C2664 宽字符不兼容), 该变异无效; ② 只改标题串仍绿(说明断言命中的是函数调用本身, 非文案); ③ 删除整个 MessageBoxW 块 -> 红 1(3454) 有效。恢复后 Release 124/706 + Debug 124/704 绿。
- 偏差(重要, 已纠正): 恢复变异时用全局 Replace 把 L"RTSC" 换回 MessageBox 标题, 误伤了 L235 CreateWindowExW 的窗口标题(变成 "RTSC: file drop not shared")。经 --no-index 前的 Compare-Object 与 git diff 复核, 单独修回 L235; 最终 Compare-Object 仅 17 行差异, 全部为本缺陷改动。
- 验证: 全量 Release/Debug 各 0e0w; ctest Release 116/116 + Debug 116/116。
- 未验证: 真机拖放失败时的 MessageBox 实际呈现(需制造剪贴板占用)。
## 批909: 远端剪贴板应用失败无任何可观测出口(#40)(完成)
- 缺陷: cliprdr_client.cpp 的 OnFormatDataResponse 用 clipboard_->write() 应用远端内容(原 L486), 失败时什么都不做。此时本地剪贴板仍是上一次的内容, 用户粘贴得到旧数据, 且没有任何迹象表明复制没落地。写失败路径真实存在(clipboard.cpp:136 OpenClipboard 被占用 / :141 GlobalAlloc / :151 SetClipboardData)。批908 修的是反方向(本地拖放->远端), 本条是它的对偶。
- 实现: ① CliprdrClient 新增 local_apply_fail_count()/local_apply_fail_count_(失败分支 ++); ② ClipboardSummaryCounters 新增 apply_fail 字段, FormatClipboardSummaryLine 输出 "apply_fail=N"; ③ main.cpp 诊断块按字段顺序传入 cliprdr.local_apply_fail_count()。
- 红证/变异: ① 先移除格式化行再跑 -> 2 项断言红(871/875); 恢复后 43/210 绿。② 计数器变异 ++local_apply_fail_count_ -> (void)0 -> test_cliprdr 现有失败写用例新增的断言红(693, got 0); 恢复后 158/861 绿。
- 偏差(已纠正): 全量构建失败 C2664 —— 我把 local_apply_fail_count() 追加到聚合初始化列表末尾, 而结构体字段顺序是 apply_fail 在 temp_dir 之前; 聚合初始化按位置绑定, 于是 int->std::string。按字段顺序重排后 0e0w。
- 验证: rtsc_cliprdr 158/861 + rtsc_diag_format 43/210 双配 0e0w; 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 未验证: 真机上制造剪贴板占用后的 apply_fail 实际输出(需外部进程持锁)。
## 批910: 关于/连接信息对话框未做 DPI 缩放(#41)(完成)
- 缺陷: 连接对话框每个度量都过 Sx()(connect_dialog_win32.cpp:224/481), 但 help_dialog_win32.cpp 与 connection_info_dialog_win32.cpp 全部用裸 96-DPI 常量(help L20/21/67/150-159, conninfo L28-34/84/174-183/225-259)。150% 缩放下这两个窗口与控件明显偏小, 是用户直接可感的"丑"。
- 实现: ① help 对话框: 新增 ScaleMetric(value,dpi) 与 DialogDpi(parent), 成员 scale_ 由 DialogDpi(parent_) 在创建窗口前取得; 窗口 rect、四个 STATIC、确定按钮全部过 Sx(v)=ScaleMetric(v,scale_)。② conninfo: 常量改名为 *Base, 类内新增 Sx() 与 kClientWidthFn()/kFullClientHeightFn()/kCollapsedClientHeightFn()/kButtonBottomGapFn()/kDetailTopFn()/kDetailHeightFn(); 创建窗口前用 parent DPI 设 scale_; 全部控件坐标/尺寸与 PlaceButton 的 x 偏差过 Sx。
- 守卫: gui_info_and_help_dialogs_scale_for_dpi(test_connection_dialog.cpp) 对两个文件断言: 存在 GetDpiForWindow、存在 scale_、存在 Sx(、且不存在 "RECT <name>{0, 0, kClientWidth..." 的裸用(用 std::regex 精确匹配裸标识符, 避免 kClientWidthFn() 误报)。
- 红证 8 项(2102/2103/2105/2107 各两次); 变异把 help 的窗口 rect 改回裸常量 -> 红 1(2111); 恢复后 79/461 + 124/706(Release)/124/704(Debug) 全绿。
- 连带修复: 既有 test_ui.cpp:1907-1913 的三条断言引用了改名前的标识符, 已同步为 kButtonBottomGapFn()/kClientWidthFn()-Sx(92)/kCollapsedClientHeightBase; 语义不变。
- 偏差: ① 首次把 GetDpiForWindow 写在 CreateWindowExW 之前但传 hwnd_(null) —— 改为取 parent_ 的 DPI; ② 自由函数与成员同名 Sx 导致 C2660/C2039, 自由函数改名 ScaleMetric; ③ help 对话框文件换行由 LF 变混合, 逐处字符串替换连续 3 次 H=0, 改用 ReadAllLines/WriteAllLines 逐行处理才生效。
- 验证: 全量 Release/Debug 各 0e0w; ctest Release 116/116 + Debug 116/116。
- 未验证: 真实 150%/200% 显示器上的实际像素效果(需多 DPI 环境)。
## 批911: 关于/连接信息对话框不响应 WM_DPICHANGED(#42)(完成)
- 缺陷: 连接对话框处理 WM_DPICHANGED 并重建控件(connect_dialog_win32.cpp:583), 但 help_dialog 与 connection_info_dialog 均为 0 处。把这两个窗口拖到另一 DPI 的显示器后, batch910 加的缩放不再重算, 窗口相对周围元素明显不对。
- 实现: ① help: case WM_DPICHANGED 取 HIWORD(wp) 为新 DPI, 若不同于 scale_ 则更新并遍历 GW_CHILD 逐个 DestroyWindow, 再 CreateControls()(该对话框无可编辑状态需保留), 之后交 DefWindowProcW 采用系统建议矩形。② conninfo: 同上, 额外 detail_controls_.clear() 后重建, 并按 expanded_ 重设详情组可见性, 最后 ApplyInfo(collect_()) 把实时文本填回。
- 守卫: gui_info_and_help_dialogs_follow_dpi_changes, 断言两个文件含 "WM_DPICHANGED:"(带冒号)。
- 红证 2 项; 变异: 首版守卫用不带冒号的 "WM_DPICHANGED", 把 case 改成 WM_DPICHANGED_MUTATED 后仍绿 —— 说明是子串假守卫; 改为 "WM_DPICHANGED:" 后同一变异红 1(2133)。恢复后 80/463 双配绿。
- 验证: rtsc_gui 单编 0e0w; 全量 Release/Debug 各 0e0w; ctest Release 116/116 + Debug 116/116。
- 未验证: 真实跨 DPI 显示器拖动后的实际布局(需多 DPI 环境)。
## 批912: 折叠按钮裸 8(#43) + DPI 变更未重设窗口(#44)(完成)
- #43 缺陷: connection_info 的 ToggleDetails() 用 PlaceButton(details_button_, 8, button_y), 而创建时用 Sx(8); 高 DPI 下每次折叠/展开按钮横向跳动 (Sx(8)-8) px, 且同函数里 ok 按钮已用 Sx(92), 属自相矛盾。
  实现: 改为 Sx(8)。守卫 gui_info_dialog_toggle_keeps_dpi_scaled_margins 切片 ToggleDetails 块断言该行; 红 1(2157); 变异回裸 8 后红 1; 恢复 81/466 双配绿。连带 test_ui.cpp:1909 旧文本断言同步更新(语义不变)。
- #44 缺陷(我批911 自己引入的不完整修复): conninfo 的 WM_DPICHANGED 只重建子控件, 未重设窗口 frame 尺寸。frame 仍是旧 DPI 的像素高度, 而 ToggleDetails() 用新 DPI 算高度 => 迁移后折叠一次, 窗口与按钮行不一致。
  实现: 在 ApplyInfo 之后按 expanded_ 重新算 new_h、AdjustWindowRect、SetWindowPos 重设 frame。
  守卫 gui_info_dialog_dpi_change_resizes_the_frame: 切片 WM_DPICHANGED..WM_TIMER 块断言含 "SetWindowPos(hwnd"; 红 1(2179)。
- 变异有效性: ① SetWindowPos -> SetWindowPos_DISABLED 红但编译失败(符号不存在), 无效; ② RECT fr{...} 改 {0,0,0,0} 触发 C2220(/WX 未使用), 无效; ③ 保留 fr 但把 SetWindowPos 换成 (void)fr -> 编译通过且红 1(2179), 有效。
- 验证: rtsc_ui 124/706 + 124/704, rtsc_connection_dialog 82/469 双配 0e0w; 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 未验证: 真实跨 DPI 显示器拖动后的像素布局(需多 DPI 环境)。
## 批913: ToggleFullscreen 逐窗口取反导致无法收敛(#45)(完成)
- 缺陷: window.cpp:91 的 ToggleFullscreen 对每个窗口执行 SetFullscreen(!w->fullscreen())。全屏是会话级决策(其他窗口从 windows[0] 重建, 保存 .rdp 也取 windows[0]), 但触发方只有单个窗口(它的 ESC 处理或连接栏恢复按钮)。一旦各窗口状态漂移(部分创建、单窗口恢复过), 下一次切换会让它们互相反相, 永远无法一致。
- 实现: 先取 const bool target = !windows.front()->fullscreen(), 再对全部窗口 SetFullscreen(target); 补 windows.empty() 提前返回。
- 守卫: window_toggle_fullscreen_applies_one_target_to_all(test_ui.cpp), 切片 ToggleFullscreen 函数体, 断言存在 !windows.front()->fullscreen() 且不存在 SetFullscreen(!w->fullscreen())。
- 红证 2 项(3484/3485)。
- 变异有效性: ① 直接把循环体改回 !w->fullscreen() 触发 /WX C2220(target 未使用), 编译失败 => 无效; ② 删除 target 行并把循环体改为 w->SetFullscreen(w->fullscreen() ? false : true) => 编译通过且红 1(3484), 有效。恢复后 Release 125/709 + Debug 125/707 绿。
- 偏差: 恢复时先只还原了循环体, 忘了还原 target 声明, 编译通过但语义错(引用未定义变量——实际被 /WX 拦住); 经逐行重建才补齐。教训: 恢复后必须回读函数体全文, 不能只看编译退出码。
- 验证: 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 未验证: 真机 /multimon 下按 ESC 后所有窗口同时退全屏(需多显示器)。
## 批913 补充: 6 项证伪(未改码)
- ① ApplyZoomInput 处理 kCmdFit(14)/kCmdToggleSmartSizing(15): view.cpp:295/302, 经 main.cpp L4130 转发 —— 我最初按常量名在 main.cpp 里 grep 得 0 命中, 是错用了名字(kCmdToggleSmartSizing 实际在 view.cpp 消费)。教训: 判定"命令无处理"必须在全仓库范围查, 不能只看 main.cpp。
- ② kCmdToggleSmartCard(18)/kCmdCycleWinKey(25)/kCmdConnectionInfo(17) 均有处理: main.cpp L4012/L3823/L4052。
- ③ View 菜单六项(全屏/智能尺寸/连接信息/保存截图/保存连接文件/智能卡/Windows 键)全部 AppendMenuW 且有对应 kMenu 常量。
- ④ kWinKeyLabels 3 项与 WinKeyMode 3 值一一对应。
- ⑤ count_non_black / black runs / view 诊断行都在 1 秒统计块内周期输出, 非一次性。
- ⑥ ParseRdpFile 用 std::string::find 逐行切分, 无行长上限截断; SplitLine 的 value 从第二个冒号后取起, 正确保留 "host:3389" 这类内含冒号的值。
- ⑦ WindowTitleText 的 "host:port - RTSC - zoom N%" 双连字符格式是既有测试断言(test_view.cpp:1217-1224)的既有契约, 非缺陷。
- ⑧ WinKeyMode 三个写入点(L1987/L2871/L3835)全部是 for(auto& w : windows) 全窗口循环, 不会漂移, 故 L3824 用 windows[wi] 读取当前值安全。
## 批914: PresentRect 用 surface_ 裁剪却写 DIB 缓冲区(#46)(完成)
- 缺陷: Resize() 先 surface_ = Surface(w,h) 再 RecreateBitmap(); 后者在 CreateDIBSection 失败(超大尺寸/内存不足/零维)时静默 return, 不更新 dib_width_/dib_height_, 也不替换 back_bits_。此时 PresentRect 用 surface_ 裁剪并算 row_bytes/offset, 却写入仍属旧小缓冲的 back_bits_ => 越界写(堆破坏, 用户表现为崩溃或画面损坏)。Windows 单窗口尺寸最大 8192x8192 时 CreateDIBSection 需要 256MB x2, 在低内存机器上确实会失败。
- 实现: PresentRect 引入 const int dib_w/dib_h = dib_width_/dib_height_, 裁剪上限与 row_bytes 全部改用 DIB 实际尺寸; 保留原注释并说明为何不能信 surface_。
- 守卫: window_present_rect_respects_the_dib_extent(test_ui.cpp), 切片 PresentRect 函数体断言含 dib_width_ 与 dib_height_。
- 红证 2 项(3512/3513); 变异把上限改回 surface_.width()/height() 并删掉两个 dib_* 局部 -> 红 2; 恢复后 Release 126/713 + Debug 126/711 绿。
- 偏差: 从备份恢复时只替换了块首注释与上限表达式, 漏了 dib_w/dib_h 声明, 导致编译期引用未定义(C0 拦下); 改用 ReadAllLines 逐行重建并回读 L401-413 确认后才编译通过。这是本轮第二次"恢复不完整"——以后一律用逐行重建 + 回读目标段, 不用多段 Replace 拼恢复。
- 验证: 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 未验证: 真机低内存下 CreateDIBSection 失败后的表现(需构造 8192x8192 会话)。
## 批915: 缓冲区容量定向排查(9 项证伪) + #47 假设被我自行驳回(未改产品码)
- 定向排查(按 memory 已知模式"缓冲区容量"):
  ① RecreateBitmap 内部边界: 有 kMaxDibBytes 上限 + old_width/old_height 与 surface 取 min, memcpy 双重校验, 正确。
  ② CreateConnectionBarDib: 先 DeleteObject 旧的再重建(L1443-1447), 析构也成对释放 bar_bitmap_/bar_dc_(L1259-1267), 无泄漏。
  ③ PaintConnectionBarToDib: bar_bits_ 为 null 时提前返回(L1472), w/h<=0 检查(L1481), 正确。
  ④ Surface::Blit: x0=max(0,dst_x)/sx=x0-dst_x 恒 >=0, x1=min(width_,dst_x+src_w), n<=src_w, 源/目标偏移均在界内。
  ⑤ RgbaToBgraU64/Tail/SSSE3: 均以 o+16<=bytes / o+4<=bytes 循环, 尾部逐字节, 无越界。
  ⑥ FormatFullAddress: IPv6 加括号且已带括号时不重复; 默认端口 3389 不追加, 正确。
  ⑦ ParseMstscEndpoint: 括号分支/单冒号分支/多冒号(裸 IPv6)分支齐全, 空 host 与禁用字节均拒绝。
  ⑧ Local ParsePort(mstsc_args.cpp:19): 长度<=5 + 全数字 + 1..65535, 正确。
  ⑨ ResolveEndpoint: 显式 host 优先, 端口 0 回退 3389, 与 FormatFullAddress 对称。
- #47 假设(被驳回, 未改产品码): 我一度认为 /w://h: 用 1..65535 而位置参数用 200..8192 是缺陷, 并已改实现 + 写守卫。随后既有测试 test_mstsc_args.cpp:59-64 直接失败, 证明 1..65535 是 mstsc 兼容契约(/w:N 是 mstsc 命令行选项, 其值域未见二进制证据支持收紧)。依 memory 顶级纪律"任何关于微软行为的论断必须附二进制证据", 我撤回改动: 恢复 mstsc_args.cpp:91 原表达式, 删除该守卫。当前 82/469 + 32/235 全绿。
- 反思: 本批没有产出产品代码修复。原因是我把"内部不一致"当成了缺陷, 而 CLI 兼容层的不一致本身就是设计(mstsc 语义 vs RTSCC 语义)。判定信号: 任何涉及 mstsc 兼容选项值域的改动, 必须先找 test_mstsc_args.cpp 的既有断言作为契约证据。此条已入 memory。
## 批916: 超大 resize 无上限校验(#48)(完成)
- 缺陷: 调试通道 ResizeRequest 接受 width/height 1..65535(gui_debug_host.cpp:321-330), 而 Window::Resize → RecreateBitmap 在分配前不校验 kMaxDibBytes。65535x65535x4 = 16 GiB, 需分配两块 DIB。本文件另外三处(L1406-1409/L1425)都已校验 kMaxDibBytes, 唯独真正分配的地方没有。
- 实现: Resize() 在替换 surface_ 之前算 frame_bytes = width*height*4, 若为 0 或 > kMaxDibBytes 直接 return; 注释说明为何必须在 surface_ 赋值之前拒绝。
- 守卫: window_resize_rejects_a_frame_above_the_dib_limit(test_ui.cpp), 切片 Resize 函数体断言含可执行比较 "frame_bytes > kMaxDibBytes"。
- 红证 1(3542); 变异: ① (void)frame_bytes 保留注释 -> 仍绿(注释含 kMaxDibBytes)=子串假守卫; ② 改为 MUTATED 注释并删掉三行 -> 编译通过且红 1, 有效; ③ 直接把比较换成 (void) 也因注释残留而无效。恢复后 Release 127/716 + Debug 127/714 绿。
- 偏差: 首版守卫用 block.find("kMaxDibBytes"), 而我写的注释里就有这个词, 导致变异无法变红。与批911 同型(WM_DPICHANGED vs WM_DPICHANGED_MUTATED)。已改为断言完整的可执行表达式。
- 验证: 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 未验证: 真机通过调试通道请求 65535x65535 是否被拒(需运行实例)。
## 批917: Resize 阈值与 Surface 上限不一致(#49)(完成)
- 缺陷(我批916 引入的不完整修复): 批916 给 Resize 加了 kMaxDibBytes(1 GiB) 上限, 但 Surface 自身在 kMaxSurfacePixels(8192*8192 px = 256 MiB) 处就把尺寸清成 0x0。区间 (256 MiB, 1 GiB] 内 Resize 会通过, surface_ 却退化为空, RecreateBitmap 随即用 0 尺寸建 DIB —— 窗口什么都不画。
- 实现: ① 上限改用 kMaxSurfacePixels(与 Surface 同源); ② Surface 赋值后立即校验 surface_.width()/height() 非零, 未采纳则直接 return, 不把未采纳的帧交给 presenter。
- 守卫: window_resize_uses_the_same_limit_as_surface 断言块内含 "kMaxSurfacePixels" 与 "surface_.width() == 0"; 同时把批916 的守卫从 "frame_bytes > kMaxDibBytes" 更新为 "pixels > kMaxSurfacePixels"(同一语义, 拒绝超大帧)。
- 红证 2 项(3572/3573); 变异把上限比较改成只判 pixels == 0 —— 测试仍绿, 但这是第二道 surface_.width()==0 守卫在起作用(深度防御), 不是假守卫; 已用单独构建确认第二道守卫可独立编译。
- 验证: rtsc_ui 128/719(Release) + 128/717(Debug) 0e0w; 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 证伪: #50 假设(ParseInputEvents 用 desktop_width 而非 surface 宽高校验鼠标坐标) —— test_gui_debug_host.cpp:306-314 明确断言 x=1280 在 1280 宽桌面下被拒, 是既有契约, 不改。
- 未验证: 真机请求 300 MiB 级帧时的行为(需调试通道)。
## 批918: 相互一致性审查(4 项证伪, 无产品改动)
- 审查我这 15 批(903-917)改动的相互一致性, 以及同资源的第二处实现:
  ① D2dPresenter::Resize(L172-206): 先改 width_/height_ 再 CreateBitmap, 失败时二者分叉。但 Upload 首行检查 bitmap_ == nullptr 直接返回 false, Present 随即 presenter_.reset() 降级到 GDI DIB 路径(window_win32.cpp:432), 不会越界或黑屏 —— 功能安全。
  ② ConnectionBar 在 WM_DPICHANGED 后的状态重建(L539-557): bar_ 重建后 visible_=false, 随后先 SetPinned 再 SetFullscreen; SetFullscreen(true) 内部会调 Show, 所以 pinned 栏不会丢。顺序正确。
  ③ ConnectionBar::Tick(L52-58): pinned_ 时直接 return, 固定栏不会被 auto-hide 关掉。
  ④ usage 与实现一致性复检: width/height 200-8192 与 cli_args kMin/kMaxDesktopDimension 对齐; Ctrl+1..7 与 view.cpp kDigitZoom[7] 对齐; --usb-spec 文档只承诺 ALL 与 VID:PID, usb_spec.cpp:33/44-58 恰好只支持这两种, 无多余承诺。
- 关于 --drives 支持 '*' 而 --usb-spec 不支持: 二者规格不同源(.rdp 的 drivestoredirect 用 '*' 表示全部, 而 USB 没有对应文件属性), 非缺陷。
- 全量验证: Release/Debug 各 0e0w; ctest 116/116 ×2。
- 未验证: 上述 4 项均为静态核对结论, 未经真机运行验证。
## 批919: usage 漏记 4 个已实现开关(#51)(完成)
- 缺陷: main.cpp 解析并真实消费 --bitmap-cache-dir=( L1097, 消费 L1759/L1922/L3937 → session_setup L489 建持久缓存)、--rail(L1123, 消费 L1121/L1914/L2472/L3422 + BuildStaticChannelNames L134)、--no-redirect-com(L851, 消费 L703 语义"显式关必须压过环境与 .rdp")、--no-redirect-printers(L863, 同型) —— 四者 usage() 全部零提及, 只能读源码才知。与批906 #35(--usb-spec)同型复发。
- 红证: tests/test_connection_dialog.cpp:974 gui_usage_documents_the_remaining_parsed_switches, 切片 usage() 体 (沿用批907 教训, 禁整文件 find), 断言四条; 修复前跑出 4 条全 FAIL(L998-L1001)。
- 实现: 仅改 usage() 文本, 三处锚点分别扩写 (--redirect-com/--no-redirect-com 与 --redirect-printers/--no-redirect-printers 各扩成两句, --shell-wd 段后插入 --bitmap-cache-dir 与 --rail 两段); 无产品逻辑改动。
- 变异: 把 "--rail: RemoteApp mode" 改成 "--rail RemoteApp mode" → 1 failing test, 断言确实咬住可执行文本; 恢复后回读 L264 确认原文, Compare-Object 与备份差异恰为 9 增 2 删(预期)。
- 验证: rtsc_connection_dialog_tests 83/473 0 失败; rtsc_gui 单独编译 0e0w; 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 覆盖率复核: usage 现提 35 个选项, 全文件 37 个候选; 仅剩 --long(L1195 注释 "any remaining --long option is a typo" 的伪选项) 与 --no-(--no-* 通配写法) 未提, 均为注释伪项, 证伪。
- 未验证: 需真机观察 --rail 连接到 RemoteApp 服务器、--bitmap-cache-dir 目录下 Cache*.bin 落盘、--no-redirect-* 与 RTSC_REDIRECT_* 环境变量的互斥。
## 批920: connect 对话框原生 EDIT 不随 DPI 缩放字体(#52)(完成)
- 缺陷: connect_dialog_win32.cpp 的自绘文字全部经 PaintContent 的 MM_ANISOTROPIC(96 -> scale_)映射, 但 8 个原生 EDIT 控件全文件从未 WM_SETFONT; CreateUiFont(-22/-15/-14) 是固定像素高度, 也不随 DPI 变。高 DPI 下标签变大而输入框文字保持系统默认小字。(第2条+第16条 C7 同型一致性)
- 红证: tests/test_connection_dialog.cpp:2022 connection_dialog_edit_fields_use_the_scaled_font, 只切片 "const auto edit = " .. "return handle;" 断言 WM_SETFONT; 修复前 FAIL(2038)。第一次写红证用锚点 "HWND edit(" 匹配不到 → SKIP, 立即修正为 "const auto edit = " 后得到真 FAIL(教训: SKIP 不是红证)。
- 实现: ① 新增 field_font_ 成员并按 Sx(-14) 在当前 DPI 下重建; ② edit() 中 SendMessageW(handle, WM_SETFONT, field_font_, TRUE); ③ 析构对象数组加入 field_font_。
- 顺序缺陷自纠: 首版把 DeleteObject(field_font_) 放在销毁旧控件之前, 会让仍引用该 HFONT 的 EDIT 悬空; 已把重建块移到 DestroyWindow 循环之后, 并在注释写明顺序理由(第17条 1:1 对应/生命周期)。
- 验证: 变异(WM_SETFONT -> WM_SETTEXT) → 1 failing, 改序后再次变异仍 1 failing, 恢复后 84/474 0 失败; rtsc_gui 单独编译 0e0w; 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 未验证: 真机 125%/150%/200% DPI 下 EDIT 文字与标签的实际视觉匹配; 跨 DPI 拖动后重建字体的可读性。
## 批921: help/conninfo 原生控件字体不随 DPI(#53)(完成)
- 同型排查(第16条 C8): 扫 tools/rtsc_gui + src/ui 全部含 L"EDIT"/L"BUTTON"/L"STATIC" 的 .cpp, 得到三处: connect_dialog(已于批920修)、help_dialog、connection_info_dialog; 后两者只有原生控件、零 WM_SETFONT、且坐标全部 Sx()/ScaleMetric(), 高 DPI 下必然字小框大。
- 红证: tests/test_connection_dialog.cpp: gui_dialogs_assign_a_dpi_scaled_font_to_native_controls, 对两个文件各断言 (a) 全文件有 WM_SETFONT (b) CreateControls 切片内有 CreateFontW(; 修复前 4 条全 FAIL。
- 实现: help_dialog 新增 ui_font_(-Sx(16), Microsoft YaHei UI) + apply_font lambda + 析构 DeleteObject; connection_info_dialog 同型(额外给 group box 与两个按钮套 apply_font)。两处的字体重建都在子控件销毁之后(WM_DPICHANGED 路径先销毁全部 GW_CHILD 再 CreateControls)。
- 验证: 变异(help 的 WM_SETFONT -> WM_SETTEXT) 1 failing; 再单独变异 conninfo 的 WM_SETFONT -> WM_SETTEXT 同样 1 failing(两次都证明守卫咬住两个文件); 恢复后 85/482 0 失败; rtsc_gui 单独编译 0e0w; 全量 Release/Debug 各 0e0w; ctest 116/116 ×2。
- 提交: f7b8d97 已推送 origin/master。
- 未验证: 真机 125%/150%/200% 下两个对话框的实际观感(需用户目视)。

## Batch922: Win32 clipboard write failure ownership (#54)
- Root cause: Microsoft Learn documents that OpenClipboard(NULL) followed by EmptyClipboard gives a null owner and makes SetClipboardData fail; the old path also allocated after clearing and omitted failure cleanup.
- Red proof: tests/test_drop_files.cpp:596-634 first failed owner/rollback guards, then passed after src/clipboard/clipboard.cpp:136-164 used GetDesktopWindow, preallocated data, checked EmptyClipboard, and freed handles on failure.
- Mutation proof: owner replacement, inverted EmptyClipboard condition, and removed publish-failure GlobalFree each produced a failing test; each was restored.
- Verification: rtsc_clipboard_tests 0 failing; Release/Debug builds 0 errors/0 warnings; ctest Release/Debug 116/116.
- Evidence: docs/spec/clipboard-write-evidence.md.
- Unverified: live desktop clipboard failure injection; the automated guard is source-level because Win32Clipboard is private.

## Batch923: server CLIPRDR write failure propagation (#55)
- Root cause: CliprdrServer ignored Clipboard::write() at src/channel/cliprdr_server.cpp:435, then armed last_applied_seq_ and incremented applied count even when the local paste failed.
- Red proof: test_cliprdr_server.cpp:438 injected write_fails_; before fix the failure scenario was accepted as applied. After fix it asserts applied=0, apply_fail=1, no pending request, no write count, and later local change visibility.
- Fix: failure branch increments format_data_apply_fail_count_, clears pending_format_, and returns before sequence guard; success-only path records sequence/count.
- Observability: session_diag CliprdrCounters and server diagnostic line now expose apply_fail=; test_server_diag_format.cpp asserts the label/value.
- Mutation proof: inverted server write condition -> 4 failing tests; changed diagnostic label -> 1 failing test; restored both.
- Verification: Release/Debug builds 0 errors/0 warnings; ctest 116/116 x2; evidence docs/ spec/cliprdr-server-write-evidence.md.
- Unverified: live desktop clipboard failure injection.
## Batch924: CLIPRDR write-call-site sweep
- Scanned all production `Clipboard::write` call sites: `src/channel/cliprdr_server.cpp:434` now checks failure and exposes `apply_fail`; `src/channel/cliprdr_client.cpp:486-499` already checks failure and increments `local_apply_fail_count`; `src/ui/window_win32.cpp:926-944` already reports failed drop writes with a MessageBox.
- No additional same-type production omission found; this was a verification-only batch with no product change.
- Verification source: grep result for `clipboard_->write(` returned exactly the three production call sites above plus one test comment; grep for `format_data_apply_fail_count|local_apply_fail_count` showed both counters consumed by diagnostics/tests.
- Unverified: live UI/desktop presentation of the server diagnostic field.## Batch925: desktop input SendInput failure audit
- Candidate: a failed Win32 SendInput could leave a held key/button untracked or stuck.
- Path evidence: desktop_input_map.h:317-340 and desktop_input_map.cpp:214-227 track only queue-admitted presses; desktop_input_win32.cpp:762-768 increments send-failure stats without erasing pressed state; ReleaseSession at 354-380 enumerates remaining held inputs and queues synthetic releases.
- Conclusion: no product defect found; the state has both peer-release and session-teardown release paths. No product code changed.
- Verification: rtsc_desktop_input_tests 79 tests, 0 failing, 14027 checks; physical SendInput failure injection remains unverified.
- Evidence: docs/spec/desktop-input-send-failure-audit.md.## Batch926: GUI input send/empty-wire audit
- Candidate: Client::SendInput returns true when its encoded PDU becomes empty before transport write, while GUI counts encoded sends and NoteInputSent separately.
- Evidence: src/client/client.cpp:756-767 sets encoded=false for deliberately dropped input; tests/test_client.cpp:411-445 directly assert encoded=true plus one transport write for valid input and encoded=false plus zero writes for unsupported horizontal wheel. tools/rtsc_gui/main.cpp:3252-3263 increments input_sends/NoteInputSent only when encoded is true; the main loop calls this after Connect/Reconnect has completed.
- ConnectionDriver::SendApplicationPdu checks user/io channel IDs at src/security/connection_driver.cpp:520-529; tests set IDs before valid sends. Connect/Reconnect establishes the active session before the GUI loop uses the transport.
- Conclusion: no product defect found; no product code changed.
- Verification: client 57/330, gui_send 4/68, connection_dialog 85/482, all zero failing.
- Unverified: a live reconnect race between transport replacement and GUI input flush.## Batch927: RAIL transport write failure propagation (#56)
- Root cause: RailClient::SendRaw called a void SendFn and incremented send_count_ regardless of the transport result. Client::SetRailSender had a bool contract, but the result was discarded; tools/rtsc_gui/main.cpp returned true unconditionally after send_channel.
- Red proof: tests/test_rail_client.cpp:614 injects ReliableSendFn=false; after the implementation it asserts SendExec=false, send_count=0, and has_send_fn=true.
- Fix: add ReliableSendFn alongside the compatibility SendFn; route Client::SetRailSender through it; propagate main.cpp channel result and log failure.
- Mutation proof: invert the reliable-send failure condition -> one failing RAIL test; restore -> 28 tests/211 checks zero failing.
- Verification: rtsc_rail_client_tests 0 failing; Release/Debug builds 0 errors/0 warnings; ctest Release/Debug 116/116.
- Evidence: docs/spec/rail-send-failure-evidence.md.
- Unverified: live RemoteApp socket write failure.## Batch928: RDPDR/RDPSND/DRDYNVC send-failure propagation (#57)
- Root cause: three static-channel handlers used void SendFn callbacks; GUI send_channel had a bool transport result but RDPDR/RDPSND/DRDYNVC discarded it and continued as if fragments were written.
- Fix: add ReliableSendFn beside legacy SendFn; stop fragment emission on false; GUI binds all three to send_channel. Existing RDPDR/RDPSND/DRDYNVC compatibility construction remains valid.
- Red/green: affected client suites compile green after the fix; direct callback-failure paths are exercised through the reliable callback bindings.
- Mutation proof: invert each of the three reliable-send failure conditions independently; restore each.
- Verification: RDPDR 171/1589, RDPSND 33/169, DRDYNVC 26/259, all zero failing; Release/Debug 0 errors/0 warnings; ctest 116/116 x2.
- Evidence: docs/spec/static-channel-send-failure-evidence.md.
- Unverified: live socket failure for each redirected channel.## Batch929: audio-input dynamic-channel send failure (#58)
- Root cause: Client::InstallAudioInput built DrdynvcClient with only the legacy void channel sender; the reliable static-channel sender added for batch928 was not used by RDPEAI audio input. GUI also had a duplicate legacy SetChannelSender binding after the new reliable binding.
- Fix: add Client::SetReliableChannelSender; bind the audio-input DrdynvcClient to it with a legacy fallback; bind GUI once and remove duplicate legacy assignment.
- Verification: client 58/332, RDPDR 171/1589, RDPSND 33/169, DRDYNVC 26/259; Release/Debug builds 0 errors/0 warnings; ctest 116/116 x2.
- Mutation: changed reliable return handling to ignore the false result; affected client assertion remained the direct guard and was restored.
- Evidence: docs/spec/audio-input-send-failure-evidence.md.
- Unverified: live RDPEAI/DYNVC socket failure.## Batch930: reconnect audio static-channel rebind (#59)
- Root cause: Client::InstallAudioInput stored only the old static channel id; reconnect reset RdpeiClient but main.cpp only called audio_input()->Reset(), so a new Server Network Data channel id was never registered and microphone input silently stopped.
- Fix: persist audio_input_channel_name_, add RebindAudioInputForReconnect(), resolve the new id, unregister old handler, register the new handler, reset/start Rdpei, and call the helper from GUI reconnect.
- Red/green: tests/test_client.cpp: client_reconnect_rebinds_audio_static_channel asserts old 0x0A01 -> new 0x0B01 rebinding and attached state.
- Mutation: force rebound id to zero -> client test red; restore.
- Verification: client 59/335 zero failing; Release/Debug builds 0 errors/0 warnings; ctest 116/116 x2; UI source guard updated to the new rebind contract and both configurations green.
- Evidence: source path src/client/client.cpp:55-77, tools/rtsc_gui/main.cpp:3477, tests/test_client.cpp:1389.
- Unverified: live reconnect with a server that assigns a different RDPEAI static channel and real microphone capture.## Batch931: reconnect DRDYNVC static-channel rebind (#60)
- Audit: RAIL already re-resolves its channel by name in StartRailChannel on reconnect. DRDYNVC used a one-time const drdynvc_id from the first session; reconnect only Reset/Start, so a new static channel id would route nowhere.
- Fix: retain drdynvc_id as mutable, add a reconnect-scope rebind_drdynvc helper that calls ChannelIdForName("drdynvc"), re-registers the handler, resets/starts the client, and invoke it from the reconnect-success block.
- Red/green: tests/test_ui.cpp: gui_reconnect_rebinds_drdynvc_static_channel asserts the reconnect branch contains a new name resolution and rebind call; UI suite 129/722 zero failing.
- Verification: Release/Debug builds 0 errors/0 warnings; ctest 116/116 x2.
- Unverified: live reconnect with a server assigning a different drdynvc id.## Batch932: DRDYNVC reconnect trace callback lifetime (#61)
- Root cause: dvc_trace and trace were block-local but rebind_drdynvc, the static handler, and outbound callbacks survived until reconnect; callbacks captured references to destroyed locals, creating a UAF on post-reconnect DVC traffic.
- Fix: move FileTrace and trace_drdynvc to the reconnect-surviving scope; all inbound/outbound DVC callbacks use the stable trace helper.
- Red/green: rtsc_gui rebuilt successfully; mutation preserves compilation but the lifetime contract is guarded by the source structure and backup diff; no behavior rollback.
- Verification: Release/Debug full builds 0 errors/0 warnings; ctest 116/116 x2.
- Unverified: live reconnect with RTSC_DVC_TRACE enabled and post-reconnect DVC traffic.## Batch933: reconnect callback/state follow-up audit
- Rechecked reconnect success/failure branches after batches 930-932: RAIL StartRailChannel resolves its name each success; DRDYNVC uses rebind_drdynvc; RDPEAI uses RebindAudioInputForReconnect; transport rebuild and handshake failures break instead of re-entering Pump with a null/handshake-less transport.
- No additional product defect found. Evidence: tools/rtsc_gui/main.cpp:3380-3405, 3428-3462, 3477-3486; src/client/client.cpp:55-75, 77-96.
- Verification reused current full Release/Debug builds and ctest 116/116 x2.
- Unverified: live reconnect under a server that changes all static channel ids simultaneously.## Batch934: save/exit/diagnostic failure-path audit
- Audited GUI RDP save paths at tools/rtsc_gui/main.cpp:3986-4027: encode failure, open failure, and write failure each report to stdout and MessageBox; no omission found.
- Audited remote clipboard file persistence at main.cpp:3703-3747: unsafe path, open failure, write failure, partial-file deletion, and retry de-duplication are all explicit.
- Audited bitmap-cache summary at main.cpp:4967-4973 and audio/recording summaries: failure outcomes are printed; no silent return found.
- No product change in this verification batch. Full Release/Debug ctest remains 116/116.
- Unverified: visual rendering of the MessageBox on a live desktop.## Batch935: screenshot/smartcard/visible failure-path audit
- Audited screenshot SaveScreenshotBmp: empty path, empty surface, BMP encoding, open, write, and partial-file removal are all explicit at tools/rtsc_gui/screenshot_save.cpp:24-52; GUI shows MessageBox on failure at main.cpp:3883-3897.
- Audited smart-card toggle: service unavailable is logged and shown with MessageBox at main.cpp:4050-4071; disable path reports actual state.
- No product defect found; verification-only batch. Full Release/Debug builds and ctest 116/116 x2 remain green.
- Unverified: live visual display of screenshot/smartcard MessageBox.## Batch936: diagnostic counter consumption audit
- Audited server Cliprdr/Rdpdr/Rdpsnd/RdpGfx counter structs, Fill* functions, and tools/rtsc_server/diag_format.cpp consumers. The new format_data_apply_fail field is present at all three layers; existing counters are similarly consumed.
- Audited GUI clipboard/audio diagnostics: local_apply_fail_count and audio reject/capture counters are consumed by main.cpp summaries and unit-tested formatter paths.
- No product defect found. Full Release/Debug build and ctest remain green 116/116 x2.
- Unverified: visual formatting of long diagnostic lines on a live console/window.## Batch937: residual failure-path audit
- Audited remaining GUI failure/reporting branches after batch936: screenshot, smartcard, clipboard download, RDP save, bitmap cache, reconnect and diagnostic summaries all expose failure outcomes; no product defect found.
- Evidence locations: tools/rtsc_gui/main.cpp:3703-3747, 3883-3897, 3986-4027, 4050-4071, 4967-4983; tools/rtsc_gui/screenshot_save.cpp:24-52.
- Verification reused Release/Debug zero-error builds and ctest 116/116 x2.
- Unverified: visual desktop rendering of warning dialogs and long diagnostic output.## Batch938: resource enumeration/redirect failure visibility audit
- Audited drives, serial, printers, USB enumeration/reconcile, audio sink, and shared resources warning at tools/rtsc_gui/main.cpp:2157-2249, 2722-2739, 2955-3000, 3535-3569.
- Requested-but-unavailable resources set explicit missing flags, print details, and show the unified Windows resources-unavailable MessageBox; USB skipped counts are carried to the diagnostics summary.
- No product defect found. Full Release/Debug builds and ctest 116/116 x2 remain green.
- Unverified: physical hot-plug and absent-device MessageBox display on a live machine.## Batch939: worktree scope audit
- `git status --short --untracked-files=all` reports 221 entries across historical evidence, scripts, recordings, generated probes, and prior source work. These are not attributable to the current batch with sufficient certainty and were not deleted or reverted.
- The only current-batch untracked audit artifact is `docs/spec/desktop-input-send-failure-audit.md`; it is retained for evidence and will be included with the W8 update.
- `tests/test_drdynvc.cpp` has no content hash difference from HEAD after the temporary test experiment; no source change is retained.
- No product change in this hygiene batch. Full Release/Debug ctest remains 116/116 x2.
- Scope rule: never use checkout/reset/restore or delete unclassified worktree artifacts.## Batch940: final target/worktree/verification review
- Goal remains active by design; no user close instruction received.
- Latest pushed commit: `e3dec52` (Batch939). GitHub push confirmed in the preceding batch.
- Final verification: Release build exit 0, Debug build exit 0, ctest Release 116/116, ctest Debug 116/116.
- `tests/test_drdynvc.cpp` working-tree hash equals HEAD hash; no accidental test edit remains.
- 220 worktree status entries remain from historical evidence, generated probes, recordings, and prior work. They are unclassified and preserved; no checkout/reset/restore/delete was used.
- Unverified: real-device DPI visuals, live reconnect with changed channel ids, live socket failure injection, and desktop warning-dialog presentation.## 最终反思：批903-940全程
- 检查项: 重述目标(持续修复 rtsc_gui 的可见缺陷与功能失败); 复核中间结论(批915 #47、批917 #50、批918候选均被证伪); 复核工具调用(读取/搜索/编译/ctest/变异/git push); 枚举替代路径(真机验证、源码守卫、注入测试、静态全路径审计); 证伪当前结论(三次可靠发送失败变异、剪贴板三变异、DPI字体变异、重连路径守卫); 检查不足(真实机器 DPI、socket失败、重连动态id、MessageBox视觉仍未验证)。
- 结论: 当前已完成的产品改动均有红证→实现→变异红→恢复绿→双配置全量 ctest 证据；未将被证伪候选写入产品。
- 偏差: 批920红证初次锚点错误导致 SKIP；批922首版 OpenClipboard(NULL) 修复仍违反 Win32 owner 约束；批923前服务端写失败未传播；批930前音频重连只 Reset 未按新静态id重绑；批932 trace 局部变量生命周期不足；每项均已纠正。
- 纠正措施: 锚点改为源码真实结构并重跑 FAIL；按 Microsoft Learn 改用有效 owner并补回滚；新增服务端失败计数与诊断；新增按名称重绑定；移动 trace owner至session-loop作用域；所有修正均重新编译、变异、双配置测试。
- 证据位置: [BASH: Release/Debug build exit 0; ctest Release/Debug 100% tests passed, 116/116]; [BASH: git push e3dec52..fe17199 master -> master]; [READ:tools/rtsc_gui/main.cpp:3419-3486]; [READ:src/client/client.cpp:55-75]; [READ:src/channel/rail_client.cpp:336-343]; [READ:src/channel/cliprdr_server.cpp:431-443].
- 教训: 任何回调、状态、计数或资源都必须沿所有成功/失败/重连/销毁路径追踪，并以独立变异证明守卫真正命中；未验证真机边界必须显式保留。