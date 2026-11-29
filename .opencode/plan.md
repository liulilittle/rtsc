# RTSC 鐠佲�冲灊閿涘潷lan.md閿?

（批 001–877 已完成记录已归档至 .opencode/plan-archive.md，仅保留最近批次与未完成项）

## 批878: #7c authentication level + tls-insecure 落盘(完成)
- [x] main.cpp 消费 level<2 -> tls_insecure; BuildSessionRdpFile 加 level 参数; 保存传 1/3
- [x] 双守卫 + 双变异红证 + clean-first 双配 0e0w + 全量 116/116
- 待续: #7d / #4(需交互) / 真机验证

## 批879: 智能卡保存丢开关(完成)
- [x] 全字段消费者盘点(无其他孤儿字段); BuildSessionRdpFile 加 redirect_smartcards 参数; main 传实时状态; 变异闭环
- [x] 全量 116/116 + 构建 0e0w
- 待续: #4(需交互) / 真机验证

## 批880: 保存实时桌面尺寸(完成)
- [x] saved_desktop_w/h 取 client 实时值; 守卫 + 变异(语义型)闭环; 全量 116/116
- 待续: #4(需交互) / 真机验证

## 批881: 对话框 Tab 导航 + 初始焦点(完成)
- [x] IsDialogMessageW 接入消息循环; SetFocus(host_); 守卫收紧 + 变异复验
- [x] 全量 116/116 + 构建 0e0w
- 待续: 真机交互验证(Tab 顺序/多 DPI/出声)

## 批882: 剪贴板重试风暴 + 基准假红(完成)
- [x] 两处失败分支记录失败名; 基准重试改为取多次最小值 + 预算 12.0
- [x] 判别力变异(10x 冗余)红, 恢复全绿; 负载复验通过; 全量 116/116
- 待续: 真机交互验证 / 新方向

## 批883: autoreconnect 禁用静默退窗(完成)
- [x] break 前补标题 + MessageBox; 守卫以 continue/cliprdr.Poll 语义锚点界定; 变异红 1; 全量 116/116
- 待续: 真机交互验证 / 新方向

## 批884: 输入写失败通知(完成)
- [x] MessageBoxW 补入失败分支; 两处守卫收紧为 'MessageBoxW('; 全量 116/116
- 待续: 真机交互验证 / 新方向

## 批885: 输入队列丢弃事件(完成)
- [x] consumed 计数 + erase 只删已发送; 失败分支补 printf; 主循环 17 出口全枚举; 全量 116/116
- 待续: 真机交互验证(需用户)

## 批886: 保存失败静默(完成)
- [x] 截图 + rdp 三处失败补 MessageBoxW; 守卫仅向后窗口; 变异红; 全量 116/116
- 待续: 真机交互验证(需用户)

## 批887: 智能卡使能失败静默(完成)
- [x] MessageBoxW 补入 winscard 不可用分支; 变异红; 双配 67/421; 全量 116/116
- 待续: 真机交互验证(需用户)

## 批888: 启动期失败无人可见(完成)
- [x] 三处 return 2 前补 MessageBoxW; 三次变异全红; 双配 68/427; 全量 116/116
- 待续: 真机交互验证(需用户)

## 批889: --save-rdp 失败静默(完成)
- [x] 三处失败补 MessageBoxW; 三次变异全红; 双配 69/434; 全量 116/116
- [x] 更正: 启动保存点无 rdpdr, 不能传 live 值(已回退参数化)
- 待续: 真机交互验证(需用户)

## 批890: 多显示器缩放标题过期(完成)
- [x] SetTitle 改为遍历全部窗口; 变异红 2; 双配 70/437; 全量 116/116
- [x] 误报修正: 缩放预设/智能缩放已由 ApplyZoomInput 正确实现(有 13 档全覆盖测试)
- 待续: 真机交互验证(需用户)

## 批891: 连接中标题只设首窗口(完成)
- [x] kConnecting 标题遍历全部窗口; 变异红 2; 双配 71/440; 全量 116/116
- [x] windows[0] 全量分类核对完成(渲染类保留, 标题/菜单类已全覆盖)
- 待续: 真机交互验证(需用户)

## 批892: Debug 崩溃 use-after-free(完成)
- [x] Harness 成员顺序修正(client 最后析构); 红证 EXIT=3 -> 修复 EXIT=0; 变异复现崩溃
- [x] Debug + Release 双配置 116/116 100%; 构建 0e0w
- 待续: 真机交互验证(需用户)

## 批893: 裸指针析构顺序同型排查(完成)
- [x] 27 处借用成员 + 5 析构 + main/Client 声明顺序全核对; 产品侧无同型缺陷
- 待续: 真机交互验证(需用户) / 新的缺陷面

## 批894: CLI 尺寸范围对齐协议(完成)
- [x] ParseDimensionArg 改 200..8192; 既有测试期望同步; 变异红 2; 双配置 116/116
- 待续: 真机交互验证(需用户)

## 批895: --port 0 静默改连(完成)
- [x] 新增 ParseTargetPort(拒绝 0), ParsePort 保留 ephemeral 语义; 位置参数接线; 变异红 1; 双配置 116/116
- 待续: 真机交互验证(需用户)

## 批896: .rdp bpp 漏 4(完成)
- [x] 解析值域加 4; 守卫含 4bpp 往返; 变异红 3; 双配置 116/116
- 待续: 真机交互验证(需用户)

## 批897: 保存丢失 Experience/连接设置(完成)
- [x] 新增 CarryConsumedSettings + WriteRdpFile 补 10 个写出分支; 两处保存点接线; 变异红 1; 双配置 116/116
- 待续: 真机交互验证(需用户)

## 批898: 字段三方对照 + 记忆裁剪(完成)
- [x] builder/Carry/Writer 三方集合求差 = 0 缺口; 写入转义与解析边界核对无缺陷; 渲染脏区源坐标正确
- [x] plan/process 归档裁剪(224KB->3.7KB / 170KB->20KB)
- 待续: 真机交互验证(需用户)

## 批899: 录音结果无人可见(完成)
- [x] 会话结束汇总报告录音路径或失败; 守卫收紧为 recording_path(); 变异红 1; 双配置 116/116
- 待续: 真机交互验证(需用户)

## 批900: 麦克风输入计数无消费者(完成)
- [x] 结束后打印 data blocks / capture bytes; 变异红 2; 双配置 116/116
- [x] C9 扫描 403 getter, 233 零消费者分类完成(绝大多数为测试/服务端/内部诊断)
- 待续: 真机交互验证(需用户)

## 批901: 客户端 getter 审核(误报证伪, 零改动)
- [x] 2 个零消费者 getter 全部核实: SetRejectedPduSink 已在 main.cpp:1949 接线(RTSC_PDU_REJECT_TRACE), audio_input_attached 经返回值对外可见
- [x] 移除条件不成立的误报守卫; 重建 0e0w; 73/443 + 全量 116/116
- 待续: 真机交互验证(需用户)

## 批902: 录音字节数不可见(完成)
- [x] 录音汇总打印 PCM 字节数; 变异红 1; 双配置 116/116
- 待续: 真机交互验证(需用户)

## 批903: --help 未记录尺寸范围(完成)
- [x] usage 补 200-8192 及拒绝理由; 守卫放至有 ReadSource 的 target; 变异红 1; 双配置 116/116
- 待续: 真机交互验证(需用户)

## 批904: --help 缩放快捷键 Ctrl+1..7(#33)(完成)
- [x] usage 补 1..7 与 300/400/500%; 双断言守卫; 变异红 2; 双配 76/447; 全量 116/116

## 批905: --drives='*' 失效(#34)(完成)
- [x] SelectDrives 接受 '*' 与 'ALL'; 守卫 drive_enum_star_matches_the_documented_spec; 变异红 1; 双配 116/116
- 已核对无缺陷: usage 全部 --/斜杠选项均有解析分支(0 缺失), zoom 0.5..5 与 ClampZoom 一致, bpp/port/默认值与实现一致, --shell/--shell-wd 两处保存点均传参

## 批906: --usb-spec/--no-usb 未文档化(#35)(完成)
- [x] usage 补两开关及 fail-closed 语义; 守卫限定 usage 块切片(全文搜索会命中解析分支=假守卫); 两条变异均红; 双配 116/116
- 已核对无缺陷: zoom 0.5..5/ClampZoom 一致, bpp/port 默认值一致, --shell/--shell-wd 两处保存点传参, 29 个 -- 选项 + 12 个斜杠选项均有解析分支

## 批907: help 段落拆断(#37) + '*' 保存丢失(#38)(完成)
- [x] 恢复 --drives / --usb-spec 段落顺序; 守卫检测段落交错; 双配 78/453
- [x] SpecToDriveRedirect 接受 '*'; 守卫 round_trips_star; 双配 12/54; 全量 116/116
- [x] 假阳性审计: 223 条源码 find 断言, 注释命中候选 1 条经复核为代码行
- 证伪: multimon 输入坐标/pending_input 计数/transport 块/audio 块/dialog_state 全部无缺陷

## 批908: 拖放写剪贴板失败静默(#39)(完成)
- [x] WM_DROPFILES 失败分支弹 MessageBoxW 并给出原因; 守卫切片 WM_DROPFILES..WM_PAINT; 删除块变异红 1; 双配 124/706 + 124/704; 全量 116/116
- 新面: 剪贴板上传其他静默点、window_win32 其他 MessageBox 缺口

## 批909: 远端剪贴板应用失败无出口(#40)(完成)
- [x] local_apply_fail_count + apply_fail= 诊断字段 + main 接线; 红证 2/1; 变异红; 双配 158/861 + 43/210; 全量 116/116
## 批910: 关于/连接信息对话框 DPI 缩放(#41)(完成)
- [x] help_dialog + connection_info_dialog 全部度量过 DPI 缩放; 守卫精确匹配裸常量(regex); 变异红 1; 双配 79/461 + 124/706; 全量 116/116
- 已核对无缺陷: diag_format 19 个结构体的 main 接线(脚本差异全为三元/嵌套误判), usage 的 %% 只在 printf 族内, help 对话框不假装是帮助查看器为顶级纪律下的有意设计
## 批911: 两个对话框响应 WM_DPICHANGED(#42)(完成)
- [x] help/conninfo 均处理 WM_DPICHANGED 并重建控件; 守卫改为精确 "WM_DPICHANGED:"; 变异红 1; 双配 80/463; 全量 116/116
## 批912: 折叠按钮裸 8(#43) + DPI 变更未重设窗口(#44)(完成)
- [x] ToggleDetails 用 Sx(8); WM_DPICHANGED 重设 frame; 守卫各红 1; 双配 82/469 + 124/706; 全量 116/116
## 批913: ToggleFullscreen 逐窗口取反(#45)(完成)
- [x] 改为单一 target 应用于全部窗口; 守卫双断言; 可编译变异红 1; 双配 125/709 + 125/707; 全量 116/116
## 批914: PresentRect 裁剪基准错误(#46)(完成)
- [x] 裁剪与 row_bytes 改用 dib_width_/dib_height_; 守卫双断言; 变异红 2; 双配 126/713 + 126/711; 全量 116/116
## 批916: 超大 resize 无上限校验(#48)(完成)
- [x] Resize 在替换 surface_ 前校验 kMaxDibBytes; 守卫断言可执行比较; 变异红 1; 双配 127/716 + 127/714; 全量 116/116
- 契约表已建立: 116 个测试套件用例数已盘点(见 process.md)
## 批917: Resize 阈值与 Surface 上限不一致(#49)(完成)
- [x] 上限统一为 kMaxSurfacePixels + Surface 采纳校验; 双守卫; 双配 128/719 + 128/717; 全量 116/116
## 批918: 相互一致性审查(4 项证伪)(完成)
- [x] D2dPresenter::Resize / ConnectionBar DPI 重建顺序 / Tick pinned / usage 三处文案 全部核对无缺陷; 全量 116/116 ×2
## 批919: usage 漏记 4 个已实现开关(#51)(完成)
- [x] --bitmap-cache-dir / --rail / --no-redirect-com / --no-redirect-printers 补齐 usage; 红证 4 条先 FAIL 后 OK; 变异 1 failing; 全量 116/116 ×2
## 批920: connect 对话框原生 EDIT 字体不随 DPI(#52)(完成)
- [x] field_font_ 按 Sx(-14) 重建 + WM_SETFONT + 析构登记; 红证先 FAIL 后 OK; 变异 1 failing(改序后再验证仍 1); 全量 116/116 ×2
## 批921: help/conninfo 原生控件字体不随 DPI(#53)(完成)
- [x] 两对话框补 ui_font_(-Sx(16)) + apply_font + 析构; 红证 4 条先 FAIL 后 OK; 双文件各自变异各 1 failing; 全量 116/116 ×2; 已推送 f7b8d97

## Batch922: Win32 clipboard write failure ownership (#54)
- [x] Source guard, owner/rollback/free repair, three mutation reds, Release/Debug builds and ctest 116/116.

## Batch923: server CLIPRDR write failure propagation
- [x] Failure path, diagnostic counter, red/green test, two mutations, Release/Debug ctest 116/116.
## Batch924: CLIPRDR write-call-site sweep [x]
- [x] All three production Clipboard::write consumers checked; no omitted failure branch found; no product change.## Batch925: desktop input SendInput failure audit [x]
- [x] Traced pressed-state lifetime through admission, SendInput failure, peer release, and ReleaseSession; candidate falsified; desktop input suite green.## Batch926: GUI input send/empty-wire audit [x]
- [x] Traced encoded flag, transport write, channel-id precondition, and GUI counters; candidate falsified; affected suites green.## Batch927: RAIL transport write failure propagation (#56) [x]
- [x] Reliable sender, GUI propagation, red/green test, mutation red, Release/Debug ctest 116/116.## Batch928: static-channel send-failure propagation (#57) [x]
- [x] RDPDR/RDPSND/DRDYNVC reliable send callbacks, GUI wiring, suite verification, three mutations, ctest 116/116 x2.## Batch929: audio-input dynamic-channel send failure (#58) [x]
- [x] Reliable channel sender propagated into audio-input DrdynvcClient; duplicate GUI sender removed; client and full ctest green.## Batch930: reconnect audio static-channel rebind (#59) [x]
- [x] Persist channel name, rebind new server-assigned id after reconnect, update UI guard, mutation red, full ctest 116/116 x2.## Batch931: reconnect DRDYNVC static-channel rebind (#60) [x]
- [x] Name-based re-resolve, handler re-registration, reset/start on reconnect; UI guard green; ctest 116/116 x2.## Batch932: DRDYNVC reconnect trace callback lifetime (#61) [x]
- [x] Move trace owner/helper outside dynamic-channel block; reconnect callbacks no longer reference block-local state; full ctest 116/116 x2.## Batch933: reconnect callback/state follow-up audit [x]
- [x] Rechecked RAIL/DRDYNVC/RDPEAI rebind and failure exits; no new defect; full ctest remains green.## Batch934: save/exit/diagnostic failure-path audit [x]
- [x] RDP save, clipboard download, bitmap cache, audio/recording summary failure paths audited; no new defect.## Batch935: screenshot/smartcard visible failure-path audit [x]
- [x] Screenshot and smart-card failure branches audited; no silent failure found; full ctest green.## Batch936: diagnostic counter consumption audit [x]
- [x] Server and GUI diagnostic counter write/fill/format consumption audited; no omitted field found; ctest green.## Batch937: residual failure-path audit [x]
- [x] Remaining GUI save, resource, reconnect and diagnostic failure branches audited; no new defect; full ctest green.## Batch938: resource enumeration/redirect failure visibility audit [x]
- [x] Drive/serial/printer/USB/audio missing states and user-visible diagnostics audited; no new defect; full ctest green.## Batch939: worktree scope audit [x]
- [x] Classified current status, preserved unclassified historical artifacts, retained only the current-batch desktop input audit document; full ctest green.## Batch940: final target/worktree/verification review [x]
- [x] Goal active, latest push e3dec52, source hash check clean for accidental test edit, Release/Debug build and ctest 116/116 x2.